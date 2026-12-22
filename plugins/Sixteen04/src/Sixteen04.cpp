// Sixteen04 - four 1601-style step sequencer pages for MPC OS (official plugin SDK).
//
// Grown from Sixteen01 (one page): 4 pages x 16 steps, split into LINES (lines.h):
//   CHAIN pages join the MAIN line (global ORDER / STEP LENGTH, up to 64 steps); a LANE page is its own 16-step
//   line (its own ORDER / LENGTH); a STANDALONE stage (8 steps) leaves its page's line and loops on its own at the
//   stage's LENGTH. Up to 13 line slots, each with its own step order (step_order.h), clock, note and voice.
//
// Per line, per step boundary (all locked to the MPC transport, never early, see process()):
//     next step (FW / BW / RND / OSC, stage RND, CONTROL: REST / SKIP / RESET)
//     -> note = base (or the last pad/key with Follow) + fader quantized to the semitone range
//     -> bus = the step's BUSES line: bus 1, bus 2, or the stage's bus -> MIDI channel and built-in voice
//     -> the plugin's ALSA port "Sixteen04 Out" and the bus's mono voice (oscillator -> SVF -> ADSR, EQ, sends)
//   Outputs: 12 stereo pairs, as Sixteen01: MIX / buses 2-8 (Separate) / SEND 1-4.
//   Playhead: one parameter per stage (0 = none, 1..8 = its step), so several lines can light at once.
//   Choice parameters of the top switch row are ordered so the TOP position is the HIGHEST value.

#include "mpc_plugin.h"
#include "alsa_seq.h"
#include "step_order.h"
#include "lines.h"
#include "fx.h"
#include "shape_osc.h"
#include "env.h"
#include "dsp/adsr.h"
#include "dsp/oscillator.h"
#include "dsp/svf.h"
#include "svf_fast.h"
#include "dsp/math.h"
#include "dsp/noise.h"
#include "dsp/biquad.h"
#if defined(SIXTEEN04_DESKTOP) && !defined(SIXTEEN04_HQ)
#define SIXTEEN04_HQ 1
#endif
#ifdef SIXTEEN04_HQ
// HQ-capable build (desktop CLAP always; the MPC since 0.3.0 via tools/build_mpc.py): Surge's filters and effects
// (GPL-3.0), see desktop/hq_dsp.h. QUALITY (a parameter) picks them at run time: ECO = the plain engine below.
#include "hq_dsp.h"
using FxDelay = sixteen04hq::Delay;
using FxReverb = sixteen04hq::Reverb;
#else
using FxDelay = sixteen04::PingPong;
using FxReverb = sixteen04::Reverb;
#endif

#include <algorithm>
#include <functional>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <mutex>
#include <thread>
#include <vector>

namespace {
const char* kNoteNames[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
std::string noteName(int n)
{
    n = n < 0 ? 0 : (n > 127 ? 127 : n);
    return std::string(kNoteNames[n % 12]) + std::to_string(n / 12 - 2);   // MPC naming: note 60 = C3
}
// Appended only (saved choices are indices): 1/32T .. 1/128 came in 0.3.0.
const double kDivBeats[] = { 4.0, 2.0, 1.0, 0.5, 1.0 / 3.0, 0.25, 1.0 / 6.0, 0.125, 1.0 / 12.0, 1.0 / 16.0, 1.0 / 24.0, 1.0 / 32.0 };
constexpr int kNumDivs = (int)(sizeof(kDivBeats) / sizeof(kDivBeats[0]));
const std::vector<std::string> kDivNames = { "1/1", "1/2", "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32", "1/32T", "1/64", "1/64T", "1/128" };
const std::vector<std::string> kBusNames = { "Bus 1", "Bus 2", "Bus 3", "Bus 4", "Bus 5", "Bus 6", "Bus 7", "Bus 8" };
const std::vector<std::string> kOrderNames = { "FW", "BW", "RND", "OSC" };
constexpr int kBuses = 8, kVP = 22;
constexpr int kPageBaseLo = 12;                          // per-page BASE NOTE: C0 (12) .. C5 (84)

// STACK stereo SPREAD (Eugene 2026-12-05). Voices pair off left / right; with an odd count voice 1 stays centred.
// Numbered from 1: 1 centre, 2 left 3 right, 4 left 5 right ... (even count: 1 left 2 right, 3 left 4 right ...).
// SPREAD s (0..2 = 0..200 %) puts the FIRST pair at s (capped at 100 %); later pairs move proportionally less, the
// last pair at half of it, so it keeps opening after the first pair stopped and reaches 100 % at SPREAD 200 %.
//   pair j of P: position = min(1, s / (1 + j / (P - 1)))      (P = 1: min(1, s))
// Returns the pan of voice k (0-based) of nv: -1 hard left .. +1 hard right.
inline float stackPan(int k, int nv, float s)
{
    const bool centre = nv % 2 == 1;
    if (centre && k == 0) return 0.0f;
    const int idx = centre ? k - 1 : k, pairs = nv / 2, j = idx / 2;
    const float f = pairs > 1 ? 1.0f / (1.0f + (float)j / (float)(pairs - 1)) : 1.0f;
    const float pos = std::min(1.0f, s * f);
    return idx % 2 == 0 ? -pos : pos;
}
// Per-bus voice STACK (Eugene 2026-12-05): up to 8 oscillators per bus; voice k plays the note + k x INTERVAL
// semitones ("climb": +12 octave towers, +7 stacked fifths), DETUNE spreads them in cents; every voice plays the
// same blend of the main WAVE and the BLEND WAVE (BLEND = how much of the second).
#ifdef SIXTEEN04_HQ
constexpr int kSP = 5, kMaxStack = 16;                  // HQ builds: 16, like a UB-Xa in unison (ECO caps at 8)
#else
constexpr int kSP = 5, kMaxStack = 8;
#endif
const char* const kVoiceCapNames[3] = { "4", "8", "16" };
const char* const kVersionText = "0.4.0";             // keep in step with makeInfo().version and plugin.json
const std::vector<std::string> kModelNames = { "CLEAN", "OB 12", "OB 24", "LADDER", "DIODE", "K35", "WARM", "SURGE" };
#ifdef SIXTEEN04_HQ
using StackFilter = sixteen04hq::StackFilter;           // a filter per stack voice: the chosen Surge model, 4 voices per SIMD
#else
// The MPC's filter per stack voice (2026-12-06, ANALOG on the MPC): one SDK SVF each - the same calls as the
// desktop's sixteen04hq::StackFilter, so the voice code is shared.
class StackFilter
{
public:
    void setSampleRate(double sr) { f_.setSampleRate(sr); }
    void setDrive(float d) { f_.setDrive(d); }
    void set(int k, float cutoffHz, float svfRes, float) { f_.set(k, cutoffHz, svfRes); }
    // voices 0..n-1 on one cutoff (no ANALOG spread): tan() once, the coefficients copied
    void setSame(int n, float cutoffHz, float svfRes, float) { f_.setSame(n, cutoffHz, svfRes); }
    void reset() { f_.reset(); }
    void process(float* x, int n, mpc::dsp::SVF::Mode) { f_.lowpass(x, n); }   // (always the low-pass)
private:
    sixteen04::SvfBank<kMaxStack> f_;
};
#endif
// FILTER envelope (Eugene 2026-12-05: "second page for ADSR - this will be filter envelope"): its own ADSR per bus drives
// ENV AMT (and the accent sweep). Defaults = the bus's amp envelope, so a bus sounds as it did with one envelope.
constexpr int kFEP = 4;
enum { kFeAtk = 0, kFeDec, kFeSus, kFeRel };
// Per-bus LFO (Eugene 2026-12-05: "per bus LFO is money"): shape, sync, free rate, retrigger on each note.
constexpr int kLP = 4;
enum { kLfoShape = 0, kLfoSync, kLfoRate, kLfoRetrig };
const std::vector<std::string> kLfoShapes = { "Sine", "Triangle", "Saw Up", "Saw Down", "Square", "S&H" };
const std::vector<std::string> kLfoSyncs = { "Free", "4 Bars", "2 Bars", "1 Bar", "1/2", "1/4", "1/8", "1/16", "1/4T", "1/8T", "1/16T" };
const double kLfoBeats[11] = { 0.0, 16.0, 8.0, 4.0, 2.0, 1.0, 0.5, 0.25, 2.0 / 3.0, 1.0 / 3.0, 1.0 / 6.0 };   // beats per cycle

// PATCH page (Eugene 2026-12-05): a patchbay of 64 columns, 4 rows of 16. Column k has OUT k on top, IN k below and
// a switch between them: N (normal: OUT k feeds IN k until either jack holds a cable), H (half-normal: only a cable
// in IN k breaks it; a cable taken from OUT k leaves the normal in place), T (thru: never connected unless patched).
// One cable per jack, like hardware. Every cable has one of 16 colours. Signals are control voltages: envelopes
// 0..1, LFOs / random / noise -1..1, gates 0 / 1, pitch 1.0 = one octave. Each IN has a DEPTH (-100..100 %).
// Rows 1-2 work now (voices, LFOs, live / FX); rows 3-4 (pages, stages) are laid out and come next.
constexpr int kJacks = 48, kCols = 12, kLiveJacks = kJacks, kColours = 16;   // 4 rows x 12 (Eugene 2026-12-06: bigger text)
enum { kModeN = 0, kModeH, kModeT };
enum { kOutPadNote = 24, kOutPadVel, kOutPressure, kOutRandom, kOutNoise, kOutBeat, kOutBar, kOutPlaying };
inline std::string jackName(bool out, int k)
{
    const std::string n1 = std::to_string(k % 16 / 2 + 1);
    if (k < 16) return out ? (k % 2 ? "FENV " : "AMP ") + n1 : (k % 2 ? "CUT " : "VCA ") + n1;
    if (k < 24) return (out ? "LFO " : "PITCH ") + std::to_string(k - 15);
    if (k < 32)
    {
        static const char* o[8] = { "PAD NOTE", "PAD VEL", "PRESSURE", "RANDOM", "NOISE", "BEAT", "BAR", "PLAYING" };
        static const char* i[8] = { "DRIVE", "CHORUS", "DLY FB", "REV SIZE", "TRANSP", "GATE", "HUMANIZE", "VOLUME" };
        return out ? o[k - 24] : i[k - 24];
    }
    if (k < 48)
    {
        static const char* o[4] = { " CLK", " GATE", " CV", " END" };
        static const char* i[4] = { " STEP", " RESET", " TRANSP", " RND" };
        return "P" + std::to_string((k - 32) / 4 + 1) + (out ? o[(k - 32) % 4] : i[(k - 32) % 4]);
    }
    static const char* o[2] = { " GATE", " CV" };
    static const char* i[2] = { " STEP", " TRANSP" };
    return "S" + std::to_string((k - 48) / 2 + 1) + (out ? o[(k - 48) % 2] : i[(k - 48) % 2]);
}
// Defaults: H where a normal exists (like a synth: taking a signal from an OUT never silences its own IN), T elsewhere.
// Jack roles (Eugene 2026-12-05: "we can always change any jack designation from an organized list"): every OUT
// and IN of rows 1-2 has a role, picked by group (TYPE) and ITEM. The default layout is the factory one above.
// OUT roles = the 64 factory OUT names (ids as above). IN roles (dest ids):
enum { kDVca = 0, kDCut = 8, kDPitch = 16, kDShape = 24, kDReso = 32, kDLevel = 40, kDLfoRate = 48,
       kDDrive = 56, kDChorus, kDDlyFb, kDRevSize, kDTransp, kDGate, kDHuman, kDVolume, kDPages = 64, kDStages = 80, kDMode = 96, kInRoles = 104 };   // MODE b: added 2026-12-06 (after the rest: ids stay)
constexpr int kOutRoles = 80;                    // + GATE b (64..71): bus b's note is sounding; NOTE b (72..79): its pitch, 1.0 = an octave from C3
struct RoleGroup { const char* name; int first, count; };
constexpr int kOutGroupCount = 8, kInGroupCount = 12;
const RoleGroup kOutGroups[kOutGroupCount] = { { "ENVELOPE", 0, 16 }, { "LFO", 16, 8 }, { "PADS", 24, 3 }, { "CLOCK", 27, 5 }, { "PAGES", 32, 16 },
                                               { "STAGES", 48, 16 }, { "BUS GATE", 64, 8 }, { "BUS NOTE", 72, 8 } };
const RoleGroup kInGroups[kInGroupCount] = { { "VCA", 0, 8 }, { "CUTOFF", 8, 8 }, { "PITCH", 16, 8 }, { "SHAPE", 24, 8 }, { "RESO", 32, 8 }, { "LEVEL", 40, 8 },
                                  { "LFO RATE", 48, 8 }, { "FX", 56, 4 }, { "GLOBAL", 60, 4 }, { "PAGES", 64, 16 }, { "STAGES", 80, 16 },
                                  { "FILTER MODE", 96, 8 } };
inline std::string inRoleName(int d)
{
    if (d < 56) { static const char* g[7] = { "VCA ", "CUT ", "PITCH ", "SHAPE ", "RESO ", "LEVEL ", "RATE " }; return g[d / 8] + std::to_string(d % 8 + 1); }
    if (d < 64) { static const char* f[8] = { "DRIVE", "CHORUS", "DLY FB", "REV SIZE", "TRANSP", "GATE", "HUMANIZE", "VOLUME" }; return f[d - 56]; }
    if (d < 80) { static const char* q[4] = { " STEP", " RESET", " TRANSP", " RND" }; return "P" + std::to_string((d - 64) / 4 + 1) + q[(d - 64) % 4]; }
    if (d >= kDMode) return "MODE " + std::to_string(d - kDMode + 1);
    static const char* q[2] = { " STEP", " TRANSP" };
    return "S" + std::to_string((d - 80) / 2 + 1) + q[(d - 80) % 2];
}
inline std::string outRoleName(int s) { return s < 64 ? jackName(true, s) : (s < 72 ? "GATE " : "NOTE ") + std::to_string(s % 8 + 1); }
inline int roleGroup(bool out, int id)
{
    const RoleGroup* g = out ? kOutGroups : kInGroups; const int n = out ? kOutGroupCount : kInGroupCount;
    for (int t = n - 1; t >= 0; --t) if (id >= g[t].first) return t;
    return 0;
}
// INIT layout (Eugene 2026-12-05/06, from his studio patchbay): each column is one unit - its OUT and its IN belong
// to the same thing - and every switch starts on T, so nothing is committed. 4 rows x 12, blocks of three:
//   rows 1-2  bus 1..8, three columns each: AMP -> VCA, FENV -> CUT, LFO -> SHAPE
//   row 3     page 1..4: CLK -> STEP, GATE -> RESET, CV -> TRANSP
//   row 4     stages, OUT shifted by one like his pedal chain - S1 GATE over S2 STEP ... S8 GATE over S1 STEP (switch
//             one to N / H and that stage steps on the previous one's notes, no cable); then 4 live: PAD NOTE -> TRANSP,
//             PAD VEL -> VOLUME, PRESSURE -> DRIVE, BEAT -> REV SIZE. Anything else: double tap a name (roles).
inline int defOutRole(int k)
{
    if (k < 24) { const int b = k / 12 * 4 + k % 12 / 3, u = k % 3; return u == 0 ? 2 * b : u == 1 ? 2 * b + 1 : 16 + b; }
    if (k < 36) { const int pg = (k - 24) / 3, u = (k - 24) % 3; return 32 + 4 * pg + u; }
    if (k < 44) return 48 + 2 * (k - 36);
    static const int live[4] = { 24, 25, 26, 29 };
    return live[k - 44];
}
inline int defInRole(int k)
{
    if (k < 24) { const int b = k / 12 * 4 + k % 12 / 3, u = k % 3; return (u == 0 ? kDVca : u == 1 ? kDCut : kDShape) + b; }
    if (k < 36) { const int pg = (k - 24) / 3, u = (k - 24) % 3; return kDPages + 4 * pg + u; }
    if (k < 44) return kDStages + 2 * ((k - 36 + 1) % 8);
    static const int live[4] = { kDTransp, kDVolume, kDDrive, kDRevSize };
    return live[k - 44];
}
constexpr int kMaxFeeds = 8;
inline int defMode(int) { return kModeT; }
inline float defDepth(int k)
{
    const int d = defInRole(k);
    return d < kDPitch || d == kDTransp || (d >= kDPages && d < kDMode) ? 100.0f : d < kDShape ? 10.0f : 50.0f;   // PITCH 10 % = +-1.2 st
}
enum { kStVoices = 0, kStDetune, kStInterval, kStBlendWave, kStBlend };   // per-bus voice settings, in this order:
enum { kIdxWave = 0, kIdxAttack, kIdxDecay, kIdxSustain, kIdxRelease, kIdxCutoff, kIdxRes, kIdxEnvAmt,
       kIdxKeyTrk, kIdxVelFilt, kIdxGlide, kIdxLevel, kIdxBusVoice, kIdxSend1, kIdxSend2, kIdxSend3, kIdxSend4,
       kIdxMode, kIdxDrive, kIdxAccent, kIdxEqLow, kIdxEqHigh };
// Cutoff is stored as 0..100 % of a LOG scale: every % is the same musical step (30 Hz .. 16 kHz).
// CUTOFF fader: 60 Hz .. 12 kHz, log (Eugene 2026-12-06: with 30 Hz .. 16 kHz only the middle did anything - below
// ~130 Hz most notes sound closed, above ~8 kHz it is only air). The envelope / key track / cables still reach 20 Hz..18 kHz.
constexpr float kCutLoHz = 60.0f, kCutHiHz = 12000.0f;
inline float cutoffHz(float pct) { return kCutLoHz * std::pow(kCutHiHz / kCutLoHz, pct / 100.0f); }
inline float cutoffPct(float hz) { const float x = 100.0f * std::log(hz / kCutLoHz) / std::log(kCutHiHz / kCutLoHz); return x < 0.0f ? 0.0f : (x > 100.0f ? 100.0f : x); }
// presets' numbers were written on the old 30 Hz .. 16 kHz scale: the same Hz on the new one
inline float oldCutoffPct(float oldPct) { return std::round(cutoffPct(30.0f * std::pow(16000.0f / 30.0f, oldPct / 100.0f)) * 10.0f) / 10.0f; }
// Starting sounds per bus (plain values, in kVoiceParams order):
//   wave (0 sine, 1 triangle, 2 saw, 3 square, 4 pulse 25 %, 5 noise), attack ms, decay ms, sustain %, release ms, cutoff Hz, resonance %, env amt %, key trk %, vel>filt %,
//   glide ms, level %, voice on, send 1-4 %, filter mode (0 LP, 1 BP, 2 HP), drive %, accent %, EQ low dB, EQ high dB
//   (cutoff in % of the log scale: 54 % = 900 Hz, 65 % = 1.8 kHz, 67 % = 2 kHz, 37 % = 300 Hz)
const float kBusPresets[kBuses][kVP] = {
    { 2, 3, 250, 60, 150,   54, 30, 50, 50, 30,  0, 80, 1, 0, 0, 0, 0, 0, 0, 50, 0, 0 },   // 1 saw pluck
    { 3, 5, 400, 70, 250,   65, 45, 40, 50, 30, 60, 70, 1, 0, 0, 0, 0, 0, 0, 50, 0, 0 },   // 2 square lead with glide
    { 0, 2, 300, 80, 120,   67,  0,  0,  0,  0,  0, 85, 1, 0, 0, 0, 0, 0, 0, 50, 0, 0 },   // 3 sine sub
    { 2, 1, 180, 10, 200,   37, 75, 80, 30, 50,  0, 70, 1, 0, 0, 0, 0, 0, 0, 50, 0, 0 },   // 4 resonant saw sweep
    { 2, 3, 250, 60, 150,   54, 30, 50, 50, 30,  0, 80, 1, 0, 0, 0, 0, 0, 0, 50, 0, 0 },
    { 2, 3, 250, 60, 150,   54, 30, 50, 50, 30,  0, 80, 1, 0, 0, 0, 0, 0, 0, 50, 0, 0 },
    { 2, 3, 250, 60, 150,   54, 30, 50, 50, 30,  0, 80, 1, 0, 0, 0, 0, 0, 0, 50, 0, 0 },
    { 2, 3, 250, 60, 150,   54, 30, 50, 50, 30,  0, 80, 1, 0, 0, 0, 0, 0, 0, 50, 0, 0 },
};
} // namespace

class Sixteen04 : public mpc::Plugin
{
public:
#ifdef SIXTEEN04_DESKTOP
    // the sequence's notes (OUTPUT on) for the CLAP wrapper's note-out port: on/off, channel, note, velocity
    std::function<void(bool, int, int, int)> noteOut_;
    int noteFrame() const { return noteFrame_; }               // the block frame of the note being sent (CLAP timestamps)
    // parameters the engine changes itself (worker thread): the CLAP wrapper reports them to the host, which on the MPC
    // hostNotify() does (on the desktop the VST2 callback is never set)
    std::function<void(int)> paramOut_;
#endif
    // Per destination: which sources reach it (through the IN jacks with that role) and at what depth.
    struct Routes { int n[kInRoles]; int src[kInRoles][kMaxFeeds]; float dep[kInRoles][kMaxFeeds]; bool jack[kInRoles]; bool used[kOutRoles]; };
    static const int kSteps = sixteen04::kMaxSteps, kPages = sixteen04::kPages, kStages = sixteen04::kStages;
    static const int kNProxy = kVP + kFEP + kSP + kLP + 4;   // VOICE stand-ins: voice, filter env, stack, LFO, spread, shape, analog, model
    static const int kLines = sixteen04::kLines;
    // Parameter indices (contiguous: parameters are added in this order). Free to change until the first release.
    enum
    {
        kVolume = 0, kLayer, kOrder, kStepBtn, kResetBtn, kVoice, kPort, kBase, kQuant, kDiv, kGate, kFollow,
        kAccent, kPadBus, kVelocity, kHumanize, kLoopSync, kOutMode, kFilterPage, kDiagXport, kDiagSteps, kPages_,
        kPageLane0,                         // per page: Chain / Lane
        kPageOrder0 = kPageLane0 + kPages,  // per page: its ORDER when a Lane
        kPageDiv0 = kPageOrder0 + kPages,   // per page: its LENGTH when a Lane
        kStageRnd0 = kPageDiv0 + kPages,    // per stage: RND
        kStandalone0 = kStageRnd0 + kStages,// per stage: STANDALONE
        kStageDiv0 = kStandalone0 + kStages,// per stage: LENGTH when standalone
        kStageBus0 = kStageDiv0 + kStages,  // per stage: the bus of its line-3 steps
        kPlayhead0 = kStageBus0 + kStages,  // per stage: 0 = not playing, 1..8 = the step sounding (UI)
        kPitch0 = kPlayhead0 + kStages,     // per step: fader (0..1)
        kBus0 = kPitch0 + kSteps,           // per step: BUSES layer: 2 = bus 1, 1 = bus 2, 0 = stage bus
        kPlay0 = kBus0 + kSteps,            // per step: PLAY layer: 2 = play, 1 = accent, 0 = tie
        kCtl0 = kPlay0 + kSteps,            // per step: CONTROL position: 2 = rest, 1 = skip, 0 = reset
        kCtlOn0 = kCtl0 + kSteps,           // per step: CONTROL on
        kBusVoice0 = kCtlOn0 + kSteps,      // per bus b, setting k: kBusVoice0 + b * kVP + k
        kFx0 = kBusVoice0 + kBuses * kVP,   // built-in send effects (FX page):
        kFxMode = kFx0,                     //   Internal (SEND 1-4 -> the effects below) / Outputs (pairs 9-12)
        kDrvAmt, kDrvTone, kDrvLowCut, kDrvRet,
        kChRate, kChDepth, kChDelay, kChRet,
        kDlTime, kDlFb, kDlTone, kDlRet,
        kRvSize, kRvDamp, kRvPre, kRvRet,
        kStack0,                            // per bus b, setting k (kSt...): kStack0 + b * kSP + k  (VOICE page, right side)
        kPageMute0 = kStack0 + kBuses * 5,  // per page: MUTE (steps keep running, silent)
        kStageMute0 = kPageMute0 + kPages,  // per stage: MUTE
        kPageUse0 = kStageMute0 + kStages,  // per page: in the main chain (PAGES IN USE switches); kPages_ is unused
        kPageBase0 = kPageUse0 + kPages,    // per page: BASE NOTE (index 0 = note 12 = C0, for bass); kBase is unused
        kPageRange0 = kPageBase0 + kPages,  // per page: the note range, read-only text for the skin
        kSpread0 = kPageRange0 + kPages,    // per bus: STACK stereo SPREAD 0-200 % (appended: saved states keep their indices)
        kPageLock0 = kSpread0 + kBuses,     // per page: LOCK the range in Follow (the key moves by octaves into it)
        kStageShare0 = kPageLock0 + kPages, // per stage, read-only: bit b set = it plays on bus b+1, which another part also uses
        kEnvPage = kStageShare0 + kStages,  // VOICE page ENVELOPE section: 0 = AMP, 1 = FILTER (UI only)
        kFEnv0,                             // per bus b, FILTER envelope k (kFE...): kFEnv0 + b * kFEP + k
        kLfo0 = kFEnv0 + kBuses * kFEP,     // per bus b, LFO setting k (kLfo...): kLfo0 + b * kLP + k
        kCable0 = kLfo0 + kBuses * kLP,     // PATCH, per IN k: the OUT its cable comes from, -1 = no cable
        kCableCol0 = kCable0 + kJacks,      //   per IN k: that cable's colour 0..15
        kColMode0 = kCableCol0 + kJacks,    //   per column: N / H / T
        kDepth0 = kColMode0 + kJacks,       //   per IN: DEPTH -100..100 %
        kOutJack0 = kDepth0 + kJacks,       //   display, per OUT: 0 empty, 1..16 plug colour, +17 = picked
        kInJack0 = kOutJack0 + kJacks,      //   display, per IN: the same; its text = where the cable comes from
        kColView0 = kInJack0 + kJacks,      //   display, per column: mode * 2 + (normal live)
        kJackTap = kColView0 + kJacks,      //   a jack was tapped: 1..64 OUT, 65..128 IN (reset to 0 at once)
        kPatchArmed,                        //   display: 1 = a jack is picked, waiting for the other end
        kPatchMsg,                          //   display: the help line's text
        kPatchSel,                          //   the jack shown in the side panel (0..63 OUT, 64..127 IN); before the proxies
        kPatchInfo,                         //   display: the side panel's cable text
        kSelDepth, kSelMode, kSelColour,    //   side panel controls: proxies of the selected IN's depth / column's switch / cable colour
        kUnpatch,                           //   side panel UNPATCH button
        kShape0,                            // per bus: SHAPE 0..100 % (pulse width, skew, bend, fold, noise colour)
        kOutRole0 = kShape0 + kBuses,       // PATCH, per OUT: its role (0..63)
        kInRole0 = kOutRole0 + kJacks,      //   per IN: its role (dest id 0..95)
        kSelType = kInRole0 + kJacks, kSelItem,   // side panel TYPE / ITEM
        kShowSwitches,                      //   PATCH: the back of the bay - one big N / H / T per column instead of the jacks of the selected jack's role (after the roles: loads stay consistent)
        kPitchShown0,                       // per step, UI: the fader cap you see - on the nearest tick while quantized (Eugene
                                            //   2026-12-06: the touched fader moved freely; the lit cap sat above / below it)
#ifdef SIXTEEN04_DESKTOP
        kFModel0 = kPitchShown0 + kSteps,   // desktop only, per bus: FILTER MODEL (CLEAN = the MPC's filter, or a Surge model)
        kAnalog0 = kFModel0 + kBuses,       //   per bus: ANALOG 0-100 % (stack voices differ, drift, sum saturates)
#else
        kAnalog0 = kPitchShown0 + kSteps,   // per bus: ANALOG 0-100 % (the MPC since 2026-12-06; the desktop has FILTER MODEL first)
#endif
        kNoteIn0 = kAnalog0 + kBuses,       // per page: NOTE ENTRY - the next 16 notes played set this page's faders (2026-12-07)
        kNoteStep = kNoteIn0 + kPages,      //   display: the step the next note goes to (0 = off)
        kCopy0,                             // per stage: COPY (momentary; the engine keeps the source)
        kPaste0 = kCopy0 + kStages,         // per stage: PASTE (momentary)
        kCopyState0 = kPaste0 + kStages,    // per stage, display: 0 = COPY, 1 = the copied stage (COPY lit), 2 = PASTE shown
        kCellView0 = kCopyState0 + kStages, // OUT matrix, per stage s and bus b (s * 8 + b), display: (the stage's line-3 bus)
                                            //   + 2 * (0 not played / 1 the stage plays there / 2 ... and another part too)
        kDlSync = kCellView0 + kStages * kBuses,   // DELAY: SYNC (TIME = note lengths) / FREE (FREE TIME in ms, down to 0.2 ms:
        kDlFree,                            //   with high feedback the delay rings at a pitch, a resonator) (0.3.0)
        kFollowFb,                          // FOLLOW MODE: NORMAL / FEEDBACK (each note played becomes the next FOLLOW key) (0.3.0)
        kQuality,                           // QUALITY: ECO (the MPC default) / HQ (desktop default): Surge filter models + FX,
        kMaxVoices,                         //   16 stack voices; MAX VOICES per bus 4 / 8 / 16 (ECO: at most 8) (0.3.0)
#ifdef SIXTEEN04_DESKTOP
        kEditBus,
#else
        kFModel0,                           // the MPC's FILTER MODEL per bus (0.3.0; the desktop has it before ANALOG)
        kEditBus = kFModel0 + kBuses,
#endif
        // ONE VOICE page (Eugene 2026-12-07: "one voice page and the selector to tap is better than scrolling through 8
        // pages"; skins cannot switch tabs): EDIT BUS picks the bus, and the page's controls are these stand-ins, which
        // always mirror that bus's own parameters (written through to it, refreshed from it). Order: busParam().
        kVProxy0,
        // PATCH role picker (2026-12-08: the MPC's MenuOverlay lists no names for any plugin, the SDK's own example
        // included, so the skin draws its own list over the bay): a tap on a jack's name, the picker (0 shut / 1 OUT /
        // 2 IN), the group it shows, a tap on one of its items, and which item is the jack's role (0 none, 1..16)
        kRolePick = kVProxy0 + kNProxy, kPickOpen, kPickGroup, kPickItem, kPickMark,
        // PORT NOTICE (0.4.0, MPC only; BBrigadier's CPU notice): 0 hidden / 1 shown / 2 GOT IT tapped. The worker shows it
        // while MIDI OUT is on until GOT IT, then port-notice-seen.txt in the plugin folder keeps it hidden on this MPC.
        kPortNotice,
        kNumParams
    };

    Sixteen04() : mpc::Plugin(makeInfo())
    {
        addParam(mpc::floatParam("volume", "Volume", 0.0f, 1.0f, 0.6f));
        addParam(mpc::choiceParam("layer", "Top Row", { "BUSES", "PLAY", "CONTROL" }, 0));
        addParam(mpc::choiceParam("order", "Order", kOrderNames, 0));
        addParam(mpc::boolParam("stepbtn", "Step", false));
        addParam(mpc::boolParam("resetbtn", "Reset", false));
        addParam(mpc::boolParam("voice", "Voice", true));
        #ifdef SIXTEEN04_DESKTOP
        addParam(mpc::boolParam("port", "MIDI Port", true));     // desktop: the host's note output, never looped back
#else
        addParam(mpc::boolParam("port", "MIDI Port", false));    // MPC (0.4.0): off; on = PORT NOTICE (no echo filter)
#endif
        { std::vector<std::string> notes; for (int n = 24; n <= 84; ++n) notes.push_back(noteName(n));
          addParam(mpc::choiceParam("base", "Follow Key", notes, 60 - 24)); }  // index 0 = note 24: FOLLOW's home note (2026-12-06; was the unused Base Note)
        addParam(mpc::choiceParam("quant", "Quantize Pitch", { "Free", "1 Oct", "2 Oct" }, 2));
        addParam(mpc::choiceParam("div", "Step Length", kDivNames, 5));
        addParam(mpc::floatParam("gate", "Gate", 5.0f, 100.0f, 50.0f, "%", 0));
        addParam(mpc::choiceParam("follow", "Follow", { "Off", "Hold", "Gate" }, 1));   // HOLD: the pad pressed = the start note
        addParam(mpc::intParam("accent", "Accent Vel", 1, 127, 127));
        // EDIT (default): pads play the bus whose VOICE / STACK controls were touched last (Eugene 2026-12-05: "play the
        // bus i'm adjusting"). The plugin cannot see which VOICE tab is on screen, only which bus's controls move.
        addParam(mpc::choiceParam("padbus", "Pad Bus", { "1", "2", "3", "4", "5", "6", "7", "8", "Edit" }, 8));
        addParam(mpc::intParam("velocity", "Velocity", 1, 127, 100));
        addParam(mpc::floatParam("humanize", "Humanize", 0.0f, 100.0f, 0.0f, "%", 0));
        addParam(mpc::choiceParam("loopsync", "Loop Sync", { "Free", "Restart" }, 0));
        addParam(mpc::choiceParam("outmode", "Outputs", { "Mix", "Separate" }, 0));
        { mpc::Param p = mpc::choiceParam("filterpage", "Filter Page", { "1", "2" }, 0); p.automatable = false; addParam(p); }
        { mpc::Param p = mpc::intParam("diag_xport", "Transport", 0, 1, 0); p.automatable = false; addParam(p); }
        { mpc::Param p = mpc::intParam("diag_steps", "Engine", 0, 1, 0); p.automatable = false; addParam(p); }
        addParam(mpc::choiceParam("pages", "Pages", { "1", "2", "3", "4" }, 0));
        auto n1 = [](const char* fmt, int k) { char b[32]; std::snprintf(b, sizeof b, fmt, k + 1); return std::string(b); };
        for (int p = 0; p < kPages; ++p) addParam(mpc::choiceParam(n1("page%dlane", p).c_str(), n1("Page %d Mode", p).c_str(), { "Chain", "Lane" }, 0));
        for (int p = 0; p < kPages; ++p) addParam(mpc::choiceParam(n1("page%dorder", p).c_str(), n1("Page %d Order", p).c_str(), kOrderNames, 0));
        for (int p = 0; p < kPages; ++p) addParam(mpc::choiceParam(n1("page%ddiv", p).c_str(), n1("Page %d Length", p).c_str(), kDivNames, 5));
        for (int s = 0; s < kStages; ++s) addParam(mpc::boolParam(n1("stage%drnd", s).c_str(), n1("Stage %d RND", s).c_str(), false));
        for (int s = 0; s < kStages; ++s) addParam(mpc::boolParam(n1("stage%dalone", s).c_str(), n1("Stage %d Alone", s).c_str(), false));
        for (int s = 0; s < kStages; ++s) addParam(mpc::choiceParam(n1("stage%ddiv", s).c_str(), n1("Stage %d Length", s).c_str(), kDivNames, 3));
        for (int s = 0; s < kStages; ++s) addParam(mpc::choiceParam(n1("stagebus%d", s).c_str(), n1("Stage %d Bus", s).c_str(), kBusNames, s));
        for (int s = 0; s < kStages; ++s)
        { mpc::Param p = mpc::intParam(n1("playhead%d", s).c_str(), n1("Playhead %d", s).c_str(), 0, 8, 0); p.automatable = false; addParam(p); }
        // Default pattern on every page: J. S. Bach, Prelude in C major BWV 846, bar 1 (public domain).
        // Init (Eugene 2026-12-05): every step on the base note; page 1 alone in the chain; Follow HOLD
        for (int i = 0; i < kSteps; ++i) addParam(mpc::floatParam(n1("pitch%d", i).c_str(), n1("Step %d", i).c_str(), 0.0f, 1.0f, 0.0f));
        for (int i = 0; i < kSteps; ++i) addParam(mpc::choiceParam(n1("bus%d", i).c_str(), n1("Bus %d", i).c_str(), { "Stage Bus", "Bus 2", "Bus 1" }, 2));
        for (int i = 0; i < kSteps; ++i) addParam(mpc::choiceParam(n1("play%d", i).c_str(), n1("Play %d", i).c_str(), { "Tie", "Accent", "Play" }, 2));
        for (int i = 0; i < kSteps; ++i) addParam(mpc::choiceParam(n1("ctl%d", i).c_str(), n1("Control %d", i).c_str(), { "Reset", "Skip", "Rest" }, 1));
        for (int i = 0; i < kSteps; ++i) addParam(mpc::boolParam(n1("ctlon%d", i).c_str(), n1("Control %d On", i).c_str(), false));
        for (int b = 0; b < kBuses; ++b)                          // every bus: its own voice, from its preset
        {
            const float* pr = kBusPresets[b];
            auto nm = [b](const char* n) { return "B" + std::to_string(b + 1) + " " + n; };
            auto id = [b](const char* n) { return "b" + std::to_string(b + 1) + "_" + n; };
            addParam(mpc::choiceParam(id("wave").c_str(), nm("Wave").c_str(), { "Sine", "Triangle", "Saw", "Square", "Pulse", "Noise" }, (int)pr[kIdxWave]));
            addParam(mpc::logParam(id("attack").c_str(), nm("Attack").c_str(), 0.5f, 10000.0f, pr[kIdxAttack], "ms", 1));
            addParam(mpc::floatParam(id("decay").c_str(), nm("Decay").c_str(), 0.0f, 100.0f, sixteen04::oldMsFader(pr[kIdxDecay]), "", 1));   // shown in ms / s
            addParam(mpc::floatParam(id("sustain").c_str(), nm("Sustain").c_str(), 0.0f, 100.0f, sixteen04::sustainFader(pr[kIdxSustain]), "%", 0));   // level = fader squared
            addParam(mpc::floatParam(id("release").c_str(), nm("Release").c_str(), 0.0f, 100.0f, sixteen04::oldMsFader(pr[kIdxRelease]), "", 1));   // shown in ms / s
            addParam(mpc::floatParam(id("cutoff").c_str(), nm("Cutoff").c_str(), 0.0f, 100.0f, oldCutoffPct(pr[kIdxCutoff]), "", 1));   // log scale, shown in Hz
            addParam(mpc::floatParam(id("res").c_str(), nm("Resonance").c_str(), 0.0f, 100.0f, sixteen04::oldResFader(pr[kIdxRes]), "%", 0));   // even in dB
            addParam(mpc::floatParam(id("envamt").c_str(), nm("Env Amt").c_str(), 0.0f, 100.0f, pr[kIdxEnvAmt], "%", 0));
            addParam(mpc::floatParam(id("keytrk").c_str(), nm("Key Trk").c_str(), 0.0f, 100.0f, pr[kIdxKeyTrk], "%", 0));
            addParam(mpc::floatParam(id("velflt").c_str(), nm("Vel>Filt").c_str(), 0.0f, 100.0f, pr[kIdxVelFilt], "%", 0));
            addParam(mpc::floatParam(id("glide").c_str(), nm("Glide").c_str(), 0.0f, 1000.0f, pr[kIdxGlide], "ms", 0, 0.4f));
            addParam(mpc::floatParam(id("level").c_str(), nm("Level").c_str(), 0.0f, 100.0f, pr[kIdxLevel], "%", 0));
            addParam(mpc::boolParam(id("on").c_str(), nm("Voice").c_str(), pr[kIdxBusVoice] >= 0.5f));
            for (int q = 0; q < 4; ++q)
            {
                const std::string sid = "send" + std::to_string(q + 1), snm = "Send " + std::to_string(q + 1);
                addParam(mpc::floatParam(id(sid.c_str()).c_str(), nm(snm.c_str()).c_str(), 0.0f, 100.0f, pr[kIdxSend1 + q], "%", 0));
            }
            addParam(mpc::floatParam(id("mode").c_str(), nm("Filter").c_str(), 0.0f, 100.0f, pr[kIdxMode] * 50.0f, "", 0));   // LP 0 .. BP 50 .. HP 100
            addParam(mpc::floatParam(id("drive").c_str(), nm("Drive").c_str(), 0.0f, 100.0f, pr[kIdxDrive], "%", 0));
            addParam(mpc::floatParam(id("accent").c_str(), nm("Accent").c_str(), 0.0f, 100.0f, pr[kIdxAccent], "%", 0));
            addParam(mpc::floatParam(id("eqlow").c_str(), nm("EQ Low").c_str(), -12.0f, 12.0f, pr[kIdxEqLow], "dB", 1));
            addParam(mpc::floatParam(id("eqhigh").c_str(), nm("EQ High").c_str(), -12.0f, 12.0f, pr[kIdxEqHigh], "dB", 1));
        }
        addParam(mpc::choiceParam("fxmode", "FX Mode", { "Internal", "Outputs" }, 0));
        addParam(mpc::floatParam("drvamt", "Drive", 0.0f, 100.0f, 60.0f, "%", 0));
        addParam(mpc::floatParam("drvtone", "Drive Tone", 0.0f, 100.0f, 75.0f, "%", 0));
        addParam(mpc::floatParam("drvlow", "Drive Low Cut", 0.0f, 100.0f, 30.0f, "%", 0));
        addParam(mpc::floatParam("drvret", "Drive Return", 0.0f, 100.0f, 50.0f, "%", 0));
        addParam(mpc::floatParam("chrate", "Chorus Rate", 0.05f, 10.0f, 0.8f, "Hz", 2, 0.4f));
        addParam(mpc::floatParam("chdepth", "Chorus Depth", 0.0f, 100.0f, 50.0f, "%", 0));
        addParam(mpc::floatParam("chdelay", "Chorus Delay", 0.0f, 100.0f, 40.0f, "%", 0));
        addParam(mpc::floatParam("chret", "Chorus Return", 0.0f, 100.0f, 50.0f, "%", 0));
        addParam(mpc::choiceParam("dltime", "Delay Time", { "1/16", "1/8", "1/8D", "1/4", "1/4D", "1/2" }, 2));
        addParam(mpc::floatParam("dlfb", "Delay Feedback", 0.0f, 95.0f, 55.0f, "%", 0));
        addParam(mpc::floatParam("dltone", "Delay Tone", 0.0f, 100.0f, 60.0f, "%", 0));
        addParam(mpc::floatParam("dlret", "Delay Return", 0.0f, 100.0f, 50.0f, "%", 0));
        addParam(mpc::floatParam("rvsize", "Reverb Size", 0.0f, 100.0f, 60.0f, "%", 0));
        addParam(mpc::floatParam("rvdamp", "Reverb Damp", 0.0f, 100.0f, 50.0f, "%", 0));
        addParam(mpc::floatParam("rvpre", "Reverb Pre-Delay", 0.0f, 100.0f, 10.0f, "ms", 0));
        addParam(mpc::floatParam("rvret", "Reverb Return", 0.0f, 100.0f, 50.0f, "%", 0));
        for (int b = 0; b < kBuses; ++b)
        {
            auto nm = [b](const char* n) { return "B" + std::to_string(b + 1) + " " + n; };
            auto id = [b](const char* n) { return "b" + std::to_string(b + 1) + "_" + n; };
            addParam(mpc::intParam(id("voices").c_str(), nm("Voices").c_str(), 1, kMaxStack, 1));
            addParam(mpc::floatParam(id("detune").c_str(), nm("Detune").c_str(), 0.0f, 100.0f, 12.0f, "ct", 0));
            addParam(mpc::intParam(id("interval").c_str(), nm("Interval").c_str(), 0, 12, 0, "st"));
            addParam(mpc::choiceParam(id("blendwave").c_str(), nm("Blend Wave").c_str(), { "Sine", "Triangle", "Saw", "Square", "Pulse", "Noise" }, 3));
            addParam(mpc::floatParam(id("blend").c_str(), nm("Blend").c_str(), 0.0f, 100.0f, 0.0f, "%", 0));
        }
        for (int p = 0; p < kPages; ++p) addParam(mpc::boolParam(n1("page%dmute", p).c_str(), n1("Page %d Mute", p).c_str(), false));
        for (int st = 0; st < kStages; ++st) addParam(mpc::boolParam(n1("stage%dmute", st).c_str(), n1("Stage %d Mute", st).c_str(), false));
        for (int p = 0; p < kPages; ++p) addParam(mpc::boolParam(n1("page%duse", p).c_str(), n1("Page %d In Use", p).c_str(), p == 0));
        {
            std::vector<std::string> notes; for (int n = kPageBaseLo; n <= 84; ++n) notes.push_back(noteName(n));
            for (int p = 0; p < kPages; ++p) addParam(mpc::choiceParam(n1("page%dbase", p).c_str(), n1("Page %d Base", p).c_str(), notes, 60 - kPageBaseLo));
            for (int p = 0; p < kPages; ++p)
            { mpc::Param q = mpc::intParam(n1("page%drange", p).c_str(), n1("Page %d Range", p).c_str(), 0, 1, 0); q.automatable = false; addParam(q); }
        }
        for (int b = 0; b < kBuses; ++b)
            addParam(mpc::floatParam(("b" + std::to_string(b + 1) + "_spread").c_str(), ("B" + std::to_string(b + 1) + " Spread").c_str(), 0.0f, 200.0f, 0.0f, "%", 0));
        for (int p = 0; p < kPages; ++p) addParam(mpc::boolParam(n1("page%dlock", p).c_str(), n1("Page %d Lock", p).c_str(), false));
        for (int st = 0; st < kStages; ++st)
        { mpc::Param q = mpc::intParam(n1("stage%dshare", st).c_str(), n1("Stage %d Shares Bus", st).c_str(), 0, 255, 0); q.automatable = false; addParam(q); }
        { mpc::Param q = mpc::choiceParam("envpage", "Envelope Page", { "Amp", "Filter" }, 0); q.automatable = false; addParam(q); }
        for (int b = 0; b < kBuses; ++b)
        {
            const float* pr = kBusPresets[b];
            auto nm = [b](const char* n) { return "B" + std::to_string(b + 1) + " " + n; };
            auto id = [b](const char* n) { return "b" + std::to_string(b + 1) + "_" + n; };
            addParam(mpc::logParam(id("fattack").c_str(), nm("F Attack").c_str(), 0.5f, 10000.0f, pr[kIdxAttack], "ms", 1));
            addParam(mpc::floatParam(id("fdecay").c_str(), nm("F Decay").c_str(), 0.0f, 100.0f, sixteen04::oldMsFader(pr[kIdxDecay]), "", 1));   // shown in ms / s
            addParam(mpc::floatParam(id("fsustain").c_str(), nm("F Sustain").c_str(), 0.0f, 100.0f, pr[kIdxSustain], "%", 0));
            addParam(mpc::floatParam(id("frelease").c_str(), nm("F Release").c_str(), 0.0f, 100.0f, sixteen04::oldMsFader(pr[kIdxRelease]), "", 1));   // shown in ms / s
        }
        for (int b = 0; b < kBuses; ++b)
        {
            auto nm = [b](const char* n) { return "B" + std::to_string(b + 1) + " " + n; };
            auto id = [b](const char* n) { return "b" + std::to_string(b + 1) + "_" + n; };
            addParam(mpc::choiceParam(id("lfoshape").c_str(), nm("LFO Shape").c_str(), kLfoShapes, 0));
            addParam(mpc::choiceParam(id("lfosync").c_str(), nm("LFO Sync").c_str(), kLfoSyncs, 0));
            addParam(mpc::floatParam(id("lforate").c_str(), nm("LFO Rate").c_str(), 0.05f, 20.0f, 5.0f, "Hz", 2, 0.4f));
            addParam(mpc::boolParam(id("lforetrig").c_str(), nm("LFO Retrig").c_str(), false));
        }
        {
            auto quiet = [this](mpc::Param q) { q.automatable = false; addParam(q); };
            for (int k = 0; k < kJacks; ++k) quiet(mpc::intParam(n1("cable%d", k).c_str(), ("Cable " + std::to_string(k + 1)).c_str(), -1, kJacks - 1, -1));
            for (int k = 0; k < kJacks; ++k) quiet(mpc::intParam(n1("cablecol%d", k).c_str(), ("Colour " + std::to_string(k + 1)).c_str(), 0, kColours - 1, 0));
            for (int k = 0; k < kJacks; ++k) quiet(mpc::choiceParam(n1("colmode%d", k).c_str(), ("Switch " + std::to_string(k + 1)).c_str(), { "N", "H", "T" }, defMode(k)));
            for (int k = 0; k < kJacks; ++k) addParam(mpc::floatParam(n1("depth%d", k).c_str(), ("Depth " + std::to_string(k + 1)).c_str(), -100.0f, 100.0f, defDepth(k), "%", 0));
            for (int k = 0; k < kJacks; ++k) quiet(mpc::intParam(n1("outjack%d", k).c_str(), ("Out " + std::to_string(k + 1)).c_str(), 0, 2 * (kColours + 1) - 1, 0));
            for (int k = 0; k < kJacks; ++k) quiet(mpc::intParam(n1("injack%d", k).c_str(), ("In " + std::to_string(k + 1)).c_str(), 0, 2 * (kColours + 1) - 1, 0));
            for (int k = 0; k < kJacks; ++k) quiet(mpc::intParam(n1("colview%d", k).c_str(), ("View " + std::to_string(k + 1)).c_str(), 0, 12, 0));
            quiet(mpc::intParam("jacktap", "Jack Tap", 0, 2 * kJacks, 0));
            quiet(mpc::intParam("patcharmed", "Patch Armed", 0, 1, 0));
            quiet(mpc::intParam("patchmsg", "Patch Help", 0, 1, 0));
            quiet(mpc::intParam("patchsel", "Patch Selected", 0, 2 * kJacks - 1, 0));
            quiet(mpc::intParam("patchinfo", "Patch Info", 0, 1, 0));
            addParam(mpc::floatParam("seldepth", "Cable Depth", -100.0f, 100.0f, defDepth(0), "%", 0));
            quiet(mpc::choiceParam("selmode", "Switch", { "N", "H", "T" }, defMode(0)));
            quiet(mpc::intParam("selcolour", "Cable Colour", 0, kColours - 1, 0));
            quiet(mpc::boolParam("unpatch", "Unpatch", false));
            for (int b = 0; b < kBuses; ++b)
                addParam(mpc::floatParam(("b" + std::to_string(b + 1) + "_shape").c_str(), ("B" + std::to_string(b + 1) + " Shape").c_str(), 0.0f, 100.0f, 50.0f, "%", 0));
            for (int k = 0; k < kJacks; ++k) quiet(mpc::intParam(n1("outrole%d", k).c_str(), ("Out Role " + std::to_string(k + 1)).c_str(), 0, kOutRoles - 1, defOutRole(k)));
            for (int k = 0; k < kJacks; ++k) quiet(mpc::intParam(n1("inrole%d", k).c_str(), ("In Role " + std::to_string(k + 1)).c_str(), 0, kInRoles - 1, defInRole(k)));
            quiet(mpc::intParam("seltype", "Jack Type", 0, kInGroupCount - 1, roleGroup(true, defOutRole(0))));
            quiet(mpc::intParam("selitem", "Jack Item", 0, 15, 0));
            quiet(mpc::boolParam("showswitches", "Show Switches", false));
            for (int i = 0; i < kSteps; ++i) quiet(mpc::floatParam(n1("pshown%d", i).c_str(), n1("Shown %d", i).c_str(), 0.0f, 1.0f, 0.0f));
#ifdef SIXTEEN04_DESKTOP
            for (int b = 0; b < kBuses; ++b) addParam(mpc::choiceParam(n1("fmodel%d", b).c_str(), n1("B%d Filter Model", b).c_str(), kModelNames, 0));
#endif
            for (int b = 0; b < kBuses; ++b) addParam(mpc::floatParam(n1("analog%d", b).c_str(), n1("B%d Analog", b).c_str(), 0.0f, 100.0f, 0.0f, "%", 0));
            for (int p = 0; p < kPages; ++p) quiet(mpc::boolParam(n1("notein%d", p).c_str(), n1("P%d Note Entry", p).c_str(), false));
            { std::vector<std::string> st{ "" }; for (int k = 1; k <= 16; ++k) st.push_back("NEXT: STEP " + std::to_string(k));
              quiet(mpc::choiceParam("notestep", "Note Entry Step", st, 0)); }
            for (int s = 0; s < kStages; ++s) quiet(mpc::boolParam(n1("copy%d", s).c_str(), n1("S%d Copy", s).c_str(), false));
            for (int s = 0; s < kStages; ++s) quiet(mpc::boolParam(n1("paste%d", s).c_str(), n1("S%d Paste", s).c_str(), false));
            for (int s = 0; s < kStages; ++s) quiet(mpc::intParam(n1("copystate%d", s).c_str(), n1("S%d Copy State", s).c_str(), 0, 2, 0));
            for (int k = 0; k < kStages * kBuses; ++k)
                quiet(mpc::intParam(("cell" + std::to_string(k / kBuses + 1) + "_" + std::to_string(k % kBuses + 1)).c_str(),
                                    ("S" + std::to_string(k / kBuses + 1) + " Bus " + std::to_string(k % kBuses + 1) + " View").c_str(), 0, 5, 0));
        }
        addParam(mpc::choiceParam("dlsync", "Delay Sync", { "Sync", "Free" }, 0));
        addParam(mpc::floatParam("dlfree", "Delay Free Time", 0.0f, 100.0f, 62.0f));   // 0.2 ms * 10000^(v/100): 50 = 20 ms
        addParam(mpc::choiceParam("followfb", "Follow Mode", { "Normal", "Feedback" }, 0));
#ifdef SIXTEEN04_DESKTOP
        addParam(mpc::choiceParam("quality", "Quality", { "ECO", "HQ" }, 1));
        addParam(mpc::choiceParam("maxvoices", "Max Voices", { "4", "8", "16" }, 2));
#else
        addParam(mpc::choiceParam("quality", "Quality", { "ECO", "HQ" }, 0));
        addParam(mpc::choiceParam("maxvoices", "Max Voices", { "4", "8", "16" }, 1));
        for (int b = 0; b < kBuses; ++b) addParam(mpc::choiceParam(n1("fmodel%d", b).c_str(), n1("B%d Filter Model", b).c_str(), kModelNames, 0));
#endif
        {
            std::vector<std::string> bn; for (int b = 1; b <= kBuses; ++b) bn.push_back("Bus " + std::to_string(b));
            addParam(mpc::choiceParam("editbus", "Voice Edit Bus", bn, 0));
            for (int i = 0; i < kNProxy; ++i)
            { mpc::Param q = param(busParam(0, i)); q.id = "ed_" + q.id; q.name = "Edit " + q.name; addParam(q); }
        }
        {
            auto quiet = [this](mpc::Param q) { q.automatable = false; addParam(q); };
            quiet(mpc::intParam("rolepick", "Role Tap", 0, 2 * kJacks, 0));
            quiet(mpc::intParam("pickopen", "Role Picker", 0, 2, 0));
            quiet(mpc::intParam("pickgroup", "Role Group", 0, kInGroupCount - 1, 0));
            quiet(mpc::intParam("pickitem", "Role Pick", 0, 16, 0));
            quiet(mpc::intParam("pickmark", "Role Mark", 0, 16, 0));
            quiet(mpc::choiceParam("portnotice", "Port Notice", { "Hidden", "Shown", "Dismissed" }, 0));
        }
        if (numParams() != kNumParams) std::fprintf(stderr, "Sixteen04: %d params added, enum says %d\n", numParams(), (int)kNumParams);
        addPrograms();
        drive_.prepare(44100.0f); chorus_.prepare(44100.0f); delay_.prepare(44100.0f); reverb_.prepare(44100.0f); comb_.prepare(44100.0f); reverbEco_.prepare(44100.0f);   // until prepare()
#ifndef SIXTEEN04_DESKTOP
        port_.open("Sixteen04", "Out");                     // (desktop: notes go to the host's note output instead)
#endif
        worker_ = std::thread([this] { workerLoop(); });
    }

    // Built-in programs (the MPC's preset list). Values are plain, in parameter order; start from the defaults.
    std::vector<float> defaults() const
    {
        std::vector<float> v((size_t)numParams());
        for (int i = 0; i < numParams(); ++i) v[(size_t)i] = param(i).def;
        return v;
    }
    void addPrograms()
    {
        addProg("Init", defaults());          // plain: page 1, every step on the base note, Follow HOLD

        // Public-domain classics. setNote: MIDI note -> fader value for the program's base / quantize range.
        auto setNote = [](std::vector<float>& v, int g, int midi, int baseMidi, int range)
        { v[kPitch0 + g] = (float)(midi - baseMidi) / (float)range; };
        auto voice = [](std::vector<float>& v, int bus, int idx, float val)
        {
            // preset numbers are written in the old units (the sound they were made with): converted here (2026-12-06)
            const float t = idx == kIdxDecay || idx == kIdxRelease ? sixteen04::oldMsFader(val) : idx == kIdxRes ? sixteen04::oldResFader(val) : idx == kIdxCutoff ? oldCutoffPct(val)
                          : idx == kIdxMode ? val * 50.0f : val;   // old LP / BP / HP 0 / 1 / 2 -> the MODE fader
            v[kBusVoice0 + bus * kVP + idx] = idx == kIdxSustain ? sixteen04::sustainFader(val) : t;
            if (idx >= kIdxAttack && idx <= kIdxRelease) v[kFEnv0 + bus * kFEP + (idx - kIdxAttack)] = t;   // filter env follows
        };
        [[maybe_unused]] auto rest = [](std::vector<float>& v, int g) { v[kCtlOn0 + g] = 1; v[kCtl0 + g] = 2; };   // (desktop presets)
        auto sends = [&](std::vector<float>& v, int bus, float drv, float cho, float dly, float rev)
        { voice(v, bus, kIdxSend1, drv); voice(v, bus, kIdxSend2, cho); voice(v, bus, kIdxSend3, dly); voice(v, bus, kIdxSend4, rev); };
        // Defaults (Eugene 2026-12-05): sends 0 %, returns 50 %. The classics keep the mix they had under the old
        // defaults (every send 100 %, delay return 35 %, reverb 30 %): delay send 70 %, reverb send 60 % at return 50 %.
        auto classicMix = [&](std::vector<float>& v) { for (int bus = 0; bus < kBuses; ++bus) sends(v, bus, 0, 0, 70, 60); };
        {   // J. S. Bach, Prelude in C major BWV 846 (1722): the first four bars' broken chords over all 64 steps
            // (the old Init's pattern, which was bar 1). Pages 1-4 chained, 1/16, base B2, 2 OCT. Best at 70-90 BPM.
            std::vector<float> b = defaults();
            b[kFollow] = 0; b[kQuant] = 2; b[kDiv] = 5;
            for (int p = 0; p < kPages; ++p) { b[kPageUse0 + p] = 1; b[kPageBase0 + p] = 59 - kPageBaseLo; }
            b[kBase] = 59 - 24;                                               // FOLLOW KEY = the base
            const int chords[4][5] = { { 60, 64, 67, 72, 76 },      // C        C E G C E
                                       { 60, 62, 69, 74, 77 },      // Dm7/C    C D A D F
                                       { 59, 62, 67, 74, 77 },      // G7/B     B D G D F
                                       { 60, 64, 67, 72, 76 } };    // C
            const int shape[8] = { 0, 1, 2, 3, 4, 2, 3, 4 };         // Bach's figure, twice per bar
            for (int g = 0; g < kSteps; ++g) setNote(b, g, chords[g / 16][shape[g % 8]], 59, 24);
            classicMix(b); addProg("Prelude", b);
        }
        // "Mission" (original, for demos): a 5/4 spy-thriller ostinato. Base D2, 2 OCT; each line loops 10 steps (RESET
        // on step 11). Page 1 = main line, bus 1, 1/8: bass, one 5/4 bar. Page 2 = LANE, bus 2, 1/4: lead with glide,
        // two 5/4 bars over it. Best around 130-150 BPM.
        std::vector<float> m = defaults();
        for (int p = 0; p < kPages; ++p) m[kPageBase0 + p] = 50 - kPageBaseLo;   // D2 on every page
        m[kBase] = 50 - 24;                                                   // FOLLOW KEY = the base
        m[kQuant] = 2; m[kDiv] = 3;              // 2 OCT, 1/8
        m[kPageLane0 + 1] = 1; m[kPageDiv0 + 1] = 2;              // page 2 a lane at 1/4 (lanes always play)
        m[kGate] = 45; m[kFollow] = 0;
        // semitones above D2; -1 = REST; accent / tie marks
        const int bass[10] = { 0, 12, 0, 3, 0, 5, 0, 7, 6, 5 };
        const bool bassAcc[10] = { true, false, false, false, false, true, false, false, false, false };
        const int lead[10] = { 19, 22, 24, 24, 22, 21, 19, 18, 19, -1 };
        const bool leadTie[10] = { false, false, false, true, false, false, false, false, false, false };
        const bool leadAcc[10] = { true, false, false, false, false, false, true, false, false, false };
        auto put = [&](int g, int semis, bool acc, bool tie, int busChoice)
        {
            if (semis < 0) { m[kCtlOn0 + g] = 1; m[kCtl0 + g] = 2; }                // REST
            else m[kPitch0 + g] = (float)semis / 24.0f;
            m[kPlay0 + g] = tie ? 0.0f : (acc ? 1.0f : 2.0f);
            m[kBus0 + g] = (float)busChoice;                                       // 2 = bus 1, 1 = bus 2
        };
        for (int k = 0; k < 10; ++k) put(k, bass[k], bassAcc[k], false, 2);
        for (int k = 0; k < 10; ++k) put(16 + k, lead[k], leadAcc[k], leadTie[k], 1);
        for (int g : { 10, 26 }) { m[kCtlOn0 + g] = 1; m[kCtl0 + g] = 0; }        // RESET on step 11 of each page
        classicMix(m); addProg("Mission", m);

        {   // J. Pachelbel, Canon in D (c. 1680): ground bass + first violin entry, two ALONE stages at 1/4.
            // Range D2..F#5 needs Quantize FREE (5 octaves, base C1 = MIDI 36). Best at 60-80 BPM.
            std::vector<float> c = defaults();
            for (int p = 0; p < kPages; ++p) c[kPageBase0 + p] = 36 - kPageBaseLo;   // C1
            c[kBase] = 36 - 24;                                               // FOLLOW KEY = the base
            c[kQuant] = 0; c[kGate] = 90; c[kFollow] = 0;
            const int bass[8] = { 50, 45, 47, 42, 43, 38, 43, 45 };          // D3 A2 B2 F#2 G2 D2 G2 A2
            const int violin[8] = { 78, 76, 74, 73, 71, 69, 71, 73 };        // F#5 E5 D5 C#5 B4 A4 B4 C#5
            for (int k = 0; k < 8; ++k)
            {
                setNote(c, k, bass[k], 36, 60);       c[kBus0 + k] = 2;      // bus 1
                setNote(c, 8 + k, violin[k], 36, 60); c[kBus0 + 8 + k] = 1;  // bus 2
            }
            for (int st = 0; st < 2; ++st) { c[kStandalone0 + st] = 1; c[kStageDiv0 + st] = 2; }   // both ALONE at 1/4
            classicMix(c); addProg("Canon", c);
        }
        {   // L. van Beethoven, Fuer Elise (1810), opening phrase as one 24-step line of 16ths over pages 1-2.
            // Right hand on bus 1; the left-hand notes on the stage bus = bus 3 (sine). E3..E5 = 2 OCT from E3.
            // Best at 90-110 BPM.
            std::vector<float> e = defaults();
            for (int p = 0; p < kPages; ++p) e[kPageBase0 + p] = 52 - kPageBaseLo;   // E3
            e[kBase] = 52 - 24;                                               // FOLLOW KEY = the base
            e[kQuant] = 2; e[kDiv] = 5; e[kPageUse0 + 1] = 1; e[kGate] = 60; e[kFollow] = 0;   // pages 1 + 2 chained
            //                      E5  D#5 E5  B4  D5  C5 | A4  E3  A3  C4  E4  A4 | B4  E3  G#3 E4  G#4 B4 | C5  E3  A3  E4  E5  D#5
            const int notes[24] = { 76, 75, 76, 71, 74, 72,  69, 52, 57, 60, 64, 69,  71, 52, 56, 64, 68, 71,  72, 52, 57, 64, 76, 75 };
            const bool left[24] = { 0,0,0,0,0,0, 0,1,1,0,0,0, 0,1,1,0,0,0, 0,1,1,0,0,0 };
            for (int g = 0; g < 24; ++g) { setNote(e, g, notes[g], 52, 24); e[kBus0 + g] = left[g] ? 0.0f : 2.0f; }
            for (int st = 0; st < 3; ++st) e[kStageBus0 + st] = 2;           // stage bus = bus 3
            e[kCtlOn0 + 24] = 1; e[kCtl0 + 24] = 0;                           // RESET on step 25
            classicMix(e); addProg("Elise", e);
        }
        {   // E. Grieg, In the Hall of the Mountain King (Peer Gynt, 1875) - the showcase. Four parts, each with its own
            // clock, voice and effects; B minor; every page LOCKed, Follow HOLD: a pad transposes the whole piece and each
            // part stays in its register. Speed the MPC up while it plays for Grieg's accelerando. 100-150 BPM.
            //   Pages 1-2  CHAIN, 1/8, bus 1: the theme (32 eighths = 4 bars). Plucked saw, 2-voice octave stack spread
            //              wide, a little delay.
            //   Page 3     LANE, 1/4, bus 3: the bass, 4 bars of quarters. Sine sub, dry.
            //   Stage 7    ALONE, 1/2, bus 5: a PAD on the chord roots, each note TIEd over the next half (Eugene's idea):
            //              B ~ | C# C | B ~ | D ~. Slow saws, 3-voice octave stack spread wide, chorus + reverb.
            //   Stage 8    ALONE, 1/16, stage RND, bus 6: a sparkle of B D F# picked at random; 3-voice stack
            //              (octaves), full spread, delay + reverb.
            std::vector<float> k = defaults();
            k[kFollow] = 1; k[kQuant] = 2; k[kDiv] = 3; k[kGate] = 55;
            const int base[4] = { 59, 59, 35, 47 };                          // B2 theme, B0 bass, B1 stabs + sparkle
            for (int p = 0; p < kPages; ++p) { k[kPageBase0 + p] = (float)(base[p] - kPageBaseLo); k[kPageLock0 + p] = 1; }
            k[kBase] = (float)(59 - 24);                                     // FOLLOW KEY B2: B minor
            k[kPageUse0 + 0] = 1; k[kPageUse0 + 1] = 1;
            // theme: 0 = tie (held), MIDI notes otherwise; accents on each bar's first note
            //  | B  C# D  E  F# D  F#  ~ | E# C# E#  ~  E  C  E  ~ | B  C# D  E  F# D  F# B | A  F# D  F#  A  ~  ~  ~ |
            const int theme[32] = { 59, 61, 62, 64, 66, 62, 66, 0,  65, 61, 65, 0, 64, 60, 64, 0,
                                    59, 61, 62, 64, 66, 62, 66, 71, 69, 66, 62, 66, 69, 0, 0, 0 };
            int last = 59;
            for (int g = 0; g < 32; ++g)
            {
                const bool tie = theme[g] == 0; if (!tie) last = theme[g];
                setNote(k, g, last, 59, 24);
                k[kPlay0 + g] = tie ? 0.0f : (g % 8 == 0 ? 1.0f : 2.0f);
                k[kBus0 + g] = 2;                                            // bus 1
            }
            // bass, quarters: | B F# B F# | C# G# C C | B F# B F# | D A F# F# |
            const int bass[16] = { 35, 42, 35, 42, 37, 44, 36, 36, 35, 42, 35, 42, 38, 45, 42, 42 };
            k[kPageLane0 + 2] = 1; k[kPageDiv0 + 2] = 2;                     // LANE at 1/4
            for (int j = 0; j < 16; ++j)
            {
                setNote(k, 32 + j, bass[j], 35, 24); k[kBus0 + 32 + j] = 0;  // the stage bus...
                k[kPlay0 + 32 + j] = j % 4 == 0 ? 1.0f : 2.0f;
            }
            k[kStageBus0 + 4] = 2; k[kStageBus0 + 5] = 2;                    // ...= bus 3
            // pad (stage 7, steps 49-56), halves: B2 ~ C#3 C3 B2 ~ D3 ~   (0 = TIE: the note carries on)
            const int pad[8] = { 59, 0, 61, 60, 59, 0, 62, 0 };
            k[kStandalone0 + 6] = 1; k[kStageDiv0 + 6] = 1; k[kStageBus0 + 6] = 4;   // ALONE 1/2, bus 5
            for (int j = 0, held = 59; j < 8; ++j)
            {
                const int g = 48 + j; k[kBus0 + g] = 0;
                if (pad[j]) held = pad[j];
                setNote(k, g, held, 47, 24); k[kPlay0 + g] = pad[j] ? 2.0f : 0.0f;
            }
            // sparkle (stage 8, steps 57-64), sixteenths, random among B2 D3 F#3 B3 (+ the stack's octaves)
            const int spark[8] = { 59, 62, 66, 71, 59, 66, 62, 71 };
            k[kStandalone0 + 7] = 1; k[kStageDiv0 + 7] = 5; k[kStageBus0 + 7] = 5; k[kStageRnd0 + 7] = 1;   // ALONE 1/16, bus 6
            for (int j = 0; j < 8; ++j) { const int g = 56 + j; k[kBus0 + g] = 0; setNote(k, g, spark[j], 47, 24); }
            // voices.  bus 1 theme: pluck, octave pair spread wide
            voice(k, 0, kIdxCutoff, 58); voice(k, 0, kIdxDecay, 220); voice(k, 0, kIdxSustain, 35);
            k[kStack0 + 0 * kSP + kStVoices] = 2; k[kStack0 + 0 * kSP + kStInterval] = 12; k[kStack0 + 0 * kSP + kStDetune] = 8;
            k[kSpread0 + 0] = 70;
            sends(k, 0, 0, 30, 35, 25);
            // bus 3 bass: sine sub, dry, a touch of drive for grit
            voice(k, 2, kIdxLevel, 90); sends(k, 2, 25, 0, 0, 0);
            // bus 5 pad: slow saws, soft filter, held; 3 voices in octaves, detuned, spread wide
            voice(k, 4, kIdxAttack, 350); voice(k, 4, kIdxDecay, 600); voice(k, 4, kIdxSustain, 90); voice(k, 4, kIdxRelease, 900);
            voice(k, 4, kIdxCutoff, 48); voice(k, 4, kIdxRes, 10); voice(k, 4, kIdxEnvAmt, 15); voice(k, 4, kIdxLevel, 45);
            k[kStack0 + 4 * kSP + kStVoices] = 3; k[kStack0 + 4 * kSP + kStInterval] = 12; k[kStack0 + 4 * kSP + kStDetune] = 25;
            k[kSpread0 + 4] = 120;
            sends(k, 4, 0, 60, 15, 70);
            // bus 6 sparkle: triangle, quick, 3 voices in octaves, full spread, echoes
            voice(k, 5, kIdxWave, 1); voice(k, 5, kIdxAttack, 1); voice(k, 5, kIdxDecay, 90); voice(k, 5, kIdxSustain, 0);
            voice(k, 5, kIdxRelease, 120); voice(k, 5, kIdxCutoff, 80); voice(k, 5, kIdxLevel, 40);
            k[kStack0 + 5 * kSP + kStVoices] = 3; k[kStack0 + 5 * kSP + kStInterval] = 12; k[kStack0 + 5 * kSP + kStDetune] = 15;
            k[kSpread0 + 5] = 200;
            sends(k, 5, 0, 40, 80, 60);
            // effects: dotted-eighth delay, a medium hall, drive returned
            k[kDlTime] = 2; k[kDlFb] = 45; k[kDlRet] = 40; k[kRvSize] = 70; k[kRvRet] = 35; k[kDrvRet] = 40; k[kChRet] = 30;
            k[kVolume] *= 0.75f;                                              // four parts at once: headroom
            addProg("Mountain King", k);

            // PATCHBAY MADNESS (Eugene 2026-12-05: the elaborate routing belongs in a showcase preset, not in INIT):
            // Mountain King with cables. col(b, u) = bus b's block column u (0 AMP/VCA, 1 FENV/CUT, 2 LFO/SHAPE).
            std::vector<float> z = k;
            auto col = [](int b, int u) { return b / 4 * kCols + b % 4 * 3 + u; };
            auto cable = [&](int out, int in, int colour, float depth) { z[kCable0 + in] = (float)out; z[kCableCol0 + in] = (float)colour; z[kDepth0 + in] = depth; };
            voice(z, 4, kIdxWave, 3);                                             // the pad on a square ...
            z[kLfo0 + 4 * kLP + kLfoShape] = 0; z[kLfo0 + 4 * kLP + kLfoSync] = 2;   // ... its width swept over 2 bars
            cable(col(4, 2), col(4, 2), 8, 45.0f);                                // LFO 5 -> SHAPE 5 (PWM)
            cable(47, 47, 2, 30.0f);                                              // BEAT -> REV SIZE: the room breathes
            // three live jacks re-assigned (double tap a name) for the rest:
            z[kInRole0 + 45] = (float)(kDPitch + 0);                              // IN 46: PITCH 1
            z[kLfo0 + 0 * kLP + kLfoRate] = 5.5f;
            cable(col(0, 2), 45, 9, 3.0f);                                        // LFO 1 -> PITCH 1: a little vibrato on the theme
            z[kOutRole0 + 46] = 27.0f;                                            // OUT 47: RANDOM
            cable(46, col(5, 1), 13, 40.0f);                                      // RANDOM -> CUT 6: the sparkle flickers
            z[kOutRole0 + 45] = 64.0f + 2.0f;                                     // OUT 46: GATE 3 (the bass)
            z[kInRole0 + 46] = (float)(kDLevel + 4);                              // IN 47: LEVEL 5
            cable(45, 46, 0, -40.0f);                                             // GATE 3 -> LEVEL 5: the bass ducks the pad
            addProg("Patchbay Madness", z);

            // DREAM WINGS (original, 2026-12-06; Eugene: "in the spirit of" mid-90s dream trance). D minor, Dm Bb F C, one
            // chord a bar; built for an MPC kick at 136-140 BPM. Every part on its own clock:
            //   Pages 1-2  CHAIN, 1/8, bus 1: the lead - a singing top line over a pedal note, piano-like pluck,
            //              octave pair, dotted-eighth echoes.
            //   Page 3     LANE, 1/16, bus 2: a rolling D minor pentatonic arpeggio (fits all four chords); LFO 2 sweeps
            //              its FILTER MODE between low-pass and the band, over 4 bars.
            //   Stage 7    ALONE, 1/2, bus 3: the sub bass on the roots, tied; LFO 3 (saw, 1/4) pumps its LEVEL.
            //   Stage 8    ALONE, 1/2, bus 5: the pad, three saws in fifths (root, 5th, 9th), detuned, wide; pumps too.
            // Turn PAGES 1-2 off for an intro / breakdown: arpeggio, bass and pad keep going.
            std::vector<float> w = defaults();
            w[kFollow] = 0; w[kQuant] = 2; w[kDiv] = 3; w[kGate] = 60; w[kHumanize] = 8;
            const int wbase[4] = { 57, 57, 62, 34 };                         // A3 lead, D4 arpeggio, Bb1 bass + pad
            for (int pg = 0; pg < kPages; ++pg) { w[kPageBase0 + pg] = (float)(wbase[pg] - kPageBaseLo); w[kPageUse0 + pg] = pg < 2 ? 1.0f : 0.0f; w[kPageLock0 + pg] = 1; }
            w[kBase] = (float)(62 - 24);                                     // FOLLOW KEY D3: D minor (pads transpose from D, every page LOCKed)
            //                 | Dm                       | Bb                       | F                        | C                        |
            const int wlead[32] = { 77, 62, 76, 62, 74, 62, 69, 62,  77, 58, 74, 58, 72, 58, 74, 58,  81, 57, 79, 57, 77, 57, 72, 57,  76, 60, 74, 60, 76, 60, 79, 60 };
            for (int g = 0; g < 32; ++g) { setNote(w, g, wlead[g], 57, 24); w[kBus0 + g] = 2; w[kPlay0 + g] = g % 8 == 0 ? 1.0f : 2.0f; }
            const int warp[16] = { 62, 69, 72, 74, 77, 74, 72, 69,  67, 69, 72, 77, 79, 77, 72, 69 };   // D A C D F D C A | G A C F G F C A
            w[kPageLane0 + 2] = 1; w[kPageDiv0 + 2] = 5;                     // page 3: LANE at 1/16
            for (int j = 0; j < 16; ++j) { setNote(w, 32 + j, warp[j], 62, 24); w[kBus0 + 32 + j] = 1; w[kPlay0 + 32 + j] = j % 4 == 0 ? 1.0f : 2.0f; }
            const int wbass[8] = { 38, 0, 34, 0, 41, 0, 36, 0 }, wpad[8] = { 50, 0, 46, 0, 53, 0, 48, 0 };   // D Bb F C, each tied over a bar
            for (int st = 6; st < 8; ++st) { w[kStandalone0 + st] = 1; w[kStageDiv0 + st] = 1; }        // both ALONE at 1/2
            w[kStageBus0 + 6] = 2; w[kStageBus0 + 7] = 4;                    // bass on bus 3, pad on bus 5
            for (int j = 0, hb = 38, hp = 50; j < 8; ++j)
            {
                if (wbass[j]) { hb = wbass[j]; hp = wpad[j]; }
                setNote(w, 48 + j, hb, 34, 24); w[kBus0 + 48 + j] = 0; w[kPlay0 + 48 + j] = wbass[j] ? 2.0f : 0.0f;
                setNote(w, 56 + j, hp, 34, 24); w[kBus0 + 56 + j] = 0; w[kPlay0 + 56 + j] = wpad[j] ? 2.0f : 0.0f;
            }
            // bus 1 lead: triangle with a third sine, a piano-ish pluck, octave pair, echoes
            voice(w, 0, kIdxWave, 1); voice(w, 0, kIdxAttack, 1); voice(w, 0, kIdxDecay, 650); voice(w, 0, kIdxSustain, 12); voice(w, 0, kIdxRelease, 500);
            voice(w, 0, kIdxCutoff, 64); voice(w, 0, kIdxRes, 15); voice(w, 0, kIdxEnvAmt, 35); voice(w, 0, kIdxLevel, 70); voice(w, 0, kIdxAccent, 35);
            w[kStack0 + 0 * kSP + kStVoices] = 2; w[kStack0 + 0 * kSP + kStInterval] = 12; w[kStack0 + 0 * kSP + kStDetune] = 6;
            w[kStack0 + 0 * kSP + kStBlendWave] = 0; w[kStack0 + 0 * kSP + kStBlend] = 35; w[kSpread0 + 0] = 50;
            sends(w, 0, 0, 20, 55, 45);
            // bus 2 arpeggio: a narrow pulse, plucky filter envelope, wide pair; its MODE swept by LFO 2
            voice(w, 1, kIdxWave, 3); voice(w, 1, kIdxGlide, 0); voice(w, 1, kIdxAttack, 1); voice(w, 1, kIdxDecay, 160); voice(w, 1, kIdxSustain, 5);
            voice(w, 1, kIdxRelease, 180); voice(w, 1, kIdxCutoff, 52); voice(w, 1, kIdxRes, 35); voice(w, 1, kIdxEnvAmt, 45); voice(w, 1, kIdxLevel, 42);
            w[kShape0 + 1] = 35;
            w[kStack0 + 1 * kSP + kStVoices] = 2; w[kStack0 + 1 * kSP + kStDetune] = 10; w[kSpread0 + 1] = 160;
            sends(w, 1, 0, 0, 40, 50);
            // bus 3 sub: sine + a quarter saw, round, sustained (tied), dry
            voice(w, 2, kIdxWave, 0); voice(w, 2, kIdxAttack, 5); voice(w, 2, kIdxSustain, 90); voice(w, 2, kIdxRelease, 200); voice(w, 2, kIdxLevel, 85);
            w[kStack0 + 2 * kSP + kStBlendWave] = 2; w[kStack0 + 2 * kSP + kStBlend] = 25;   // a quarter saw: it speaks on small speakers (Eugene 2026-12-06)
            sends(w, 2, 0, 0, 0, 0);
            // bus 5 pad: three saws in fifths, slow, soft, wide, lots of room
            voice(w, 4, kIdxWave, 2); voice(w, 4, kIdxAttack, 450); voice(w, 4, kIdxDecay, 900); voice(w, 4, kIdxSustain, 85); voice(w, 4, kIdxRelease, 1600);
            voice(w, 4, kIdxCutoff, 46); voice(w, 4, kIdxRes, 10); voice(w, 4, kIdxEnvAmt, 10); voice(w, 4, kIdxLevel, 38);
            w[kStack0 + 4 * kSP + kStVoices] = 3; w[kStack0 + 4 * kSP + kStInterval] = 7; w[kStack0 + 4 * kSP + kStDetune] = 18; w[kSpread0 + 4] = 170;
            sends(w, 4, 0, 50, 10, 80);
            // the patchbay: three live INs re-assigned (double tap a name), three LFO cables
            auto wcol = [](int b, int u) { return b / 4 * kCols + b % 4 * 3 + u; };
            auto wcable = [&](int out, int in, int colour, float depth) { w[kCable0 + in] = (float)out; w[kCableCol0 + in] = (float)colour; w[kDepth0 + in] = depth; };
            w[kInRole0 + 44] = (float)(kDMode + 1);                          // IN 45: MODE 2
            w[kLfo0 + 1 * kLP + kLfoShape] = 0; w[kLfo0 + 1 * kLP + kLfoSync] = 1;   // LFO 2: sine over 4 bars
            w[kBusVoice0 + 1 * kVP + kIdxMode] = 22.0f;
            wcable(wcol(1, 2), 44, 10, 22.0f);                               // LFO 2 -> MODE 2: the arpeggio breathes through the band
            w[kInRole0 + 46] = (float)(kDLevel + 2);                         // IN 47: LEVEL 3
            w[kLfo0 + 2 * kLP + kLfoShape] = 2; w[kLfo0 + 2 * kLP + kLfoSync] = 5;   // LFO 3: saw up, 1/4
            wcable(wcol(2, 2), 46, 1, 20.0f);                                // LFO 3 -> LEVEL 3: the bass pumps (gently: 45 % was too much, Eugene 2026-12-06)
            w[kInRole0 + 47] = (float)(kDLevel + 4);                         // IN 48: LEVEL 5
            w[kLfo0 + 4 * kLP + kLfoShape] = 2; w[kLfo0 + 4 * kLP + kLfoSync] = 5;   // LFO 5: saw up, 1/4
            wcable(wcol(4, 2), 47, 8, 40.0f);                                // LFO 5 -> LEVEL 5: the pad pumps with it
            // effects: dotted-eighth echoes, a big soft hall, a little chorus
            w[kDlTime] = 2; w[kDlFb] = 42; w[kDlRet] = 45; w[kRvSize] = 85; w[kRvDamp] = 45; w[kRvRet] = 42; w[kChRet] = 35;
            w[kVolume] *= 0.8f;
            for (int b = 0; b < kBuses; ++b) w[kAnalog0 + b] = 100.0f;      // ANALOG 100 % on every bus (Eugene 2026-12-06)
            addProg("Dream Wings", w);
#ifdef SIXTEEN04_DESKTOP
            // ---- desktop only: the Surge filter models (FILTER MODEL: 0 CLEAN, 1 OB 12, 2 OB 24, 3 LADDER, 4 DIODE,
            //      5 K35, 6 WARM, 7 SURGE). Same notes, analogue voicing.
            {
                std::vector<float> a = w;                                    // Dream Wings, analogue
                const int fm[8] = { 1, 4, 3, 0, 2, 0, 0, 0 };                // lead OB 12, arpeggio DIODE, sub LADDER, pad OB 24
                for (int b = 0; b < kBuses; ++b) a[kFModel0 + b] = (float)fm[b];
                addProg("Dream Wings Analog", a);
                std::vector<float> m2 = k;                                   // Mountain King, analogue
                const int fk[8] = { 1, 0, 3, 0, 2, 5, 0, 0 };                // theme OB 12, bass LADDER, pad OB 24, sparkle K35
                for (int b = 0; b < kBuses; ++b) m2[kFModel0 + b] = (float)fk[b];
                addProg("Mountain King Analog", m2);
            }
            {   // ACID WINGS (original, 2026-12-06): a 303-style line for the DIODE ladder. A minor, 1/16, one page;
                // accents open the filter (ACCENT 80 %), LFO 1 breathes the resonance over 2 bars. Around 124-130 BPM.
                std::vector<float> c = defaults();
                c[kFollow] = 0; c[kQuant] = 2; c[kDiv] = 5; c[kGate] = 55;
                for (int pg = 0; pg < kPages; ++pg) c[kPageBase0 + pg] = (float)(33 - kPageBaseLo);   // A1
                c[kBase] = (float)(33 - 24);                                  // FOLLOW KEY A1
                //                  A   A   A'  -   C   A   C'  A   G   A   E'  -   D   A   A'  G      (-1 = rest)
                const int acid[16] = { 0,  0, 12, -1,  3,  0, 15,  0, 10,  0, 19, -1,  5,  0, 12, 10 };
                const bool acc[16] = { 1,  0,  0,  0,  0,  0,  1,  0,  0,  0,  1,  0,  0,  0,  1,  0 };
                for (int g = 0; g < 16; ++g)
                {
                    c[kBus0 + g] = 2;
                    if (acid[g] < 0) { rest(c, g); continue; }
                    c[kPitch0 + g] = (float)acid[g] / 24.0f; c[kPlay0 + g] = acc[g] ? 1.0f : 2.0f;
                }
                voice(c, 0, kIdxWave, 2); voice(c, 0, kIdxAttack, 1); voice(c, 0, kIdxDecay, 180); voice(c, 0, kIdxSustain, 0); voice(c, 0, kIdxRelease, 60);
                voice(c, 0, kIdxCutoff, 35); voice(c, 0, kIdxRes, 80); voice(c, 0, kIdxEnvAmt, 65); voice(c, 0, kIdxAccent, 80); voice(c, 0, kIdxLevel, 75);
                voice(c, 0, kIdxDrive, 30); voice(c, 0, kIdxKeyTrk, 30);
                c[kFModel0 + 0] = 4;                                         // DIODE
                sends(c, 0, 0, 0, 25, 15);
                c[kInRole0 + 44] = (float)(kDReso + 0);                      // IN 45: RESO 1
                c[kLfo0 + 0 * kLP + kLfoShape] = 0; c[kLfo0 + 0 * kLP + kLfoSync] = 2;   // LFO 1: sine over 2 bars
                c[kCable0 + 44] = 2.0f; c[kCableCol0 + 44] = 5.0f; c[kDepth0 + 44] = 18.0f;   // LFO 1 (OUT 3) -> RESO 1
                c[kDlTime] = 2; c[kDlFb] = 35; c[kDlRet] = 40; c[kRvSize] = 45; c[kRvRet] = 30;
                c[kBusVoice0 + kIdxRes] = 58.0f; c[kBusVoice0 + kIdxLevel] = 100.0f;   // (new units) a singing diode; one voice: full level
                c[kVolume] = 0.85f;                                          // (0..1)
                addProg("Acid Wings", c);
            }
            {   // SIXTEEN VOICES (original, 2026-12-06): one bus, a 16-voice unison stack in the analog manner - each voice
                // its own OB-X 24 dB filter, ANALOG 45 % (voice-card tolerances, drift, a saturating sum), spread wide.
                // A minor eighths over A1 / F / G / E; the filter envelope gives every note a little bite.
                std::vector<float> c = defaults();
                c[kFollow] = 0; c[kQuant] = 2; c[kDiv] = 3; c[kGate] = 85;
                for (int pg = 0; pg < kPages; ++pg) c[kPageBase0 + pg] = (float)(33 - kPageBaseLo);   // A1
                c[kBase] = (float)(33 - 24);                                  // FOLLOW KEY A1
                const int riff[16] = { 0, 0, 12, 0,  8, 8, 12, 8,  10, 10, 15, 10,  7, 7, 12, 5 };
                for (int g = 0; g < 16; ++g) { c[kBus0 + g] = 2; c[kPitch0 + g] = (float)riff[g] / 24.0f; c[kPlay0 + g] = (g % 4 == 0) ? 1.0f : 2.0f; }
                voice(c, 0, kIdxWave, 2); voice(c, 0, kIdxAttack, 3); voice(c, 0, kIdxDecay, 450); voice(c, 0, kIdxSustain, 60); voice(c, 0, kIdxRelease, 250);
                voice(c, 0, kIdxCutoff, 42); voice(c, 0, kIdxRes, 22); voice(c, 0, kIdxEnvAmt, 38); voice(c, 0, kIdxAccent, 40); voice(c, 0, kIdxLevel, 80);
                voice(c, 0, kIdxKeyTrk, 40);
                c[kStack0 + 0 * kSP + kStVoices] = 16; c[kStack0 + 0 * kSP + kStDetune] = 18; c[kSpread0 + 0] = 160;
                c[kFModel0 + 0] = 2; c[kAnalog0 + 0] = 45;                   // OB 24, ANALOG 45 %
                // Eugene 2026-12-07: cutoff up to 2.8 kHz and a 40 % PULSE blend under the saw: "a nice lush sound"
                c[kBusVoice0 + kIdxCutoff] = 72.5f;                          // (new units: 60 Hz * 200^(pct/100) = 2.8 kHz)
                c[kStack0 + 0 * kSP + kStBlendWave] = 4; c[kStack0 + 0 * kSP + kStBlend] = 40;   // PULSE, 40 %
                sends(c, 0, 0, 10, 0, 22);
                c[kRvSize] = 60; c[kRvRet] = 35; c[kChRet] = 30;
                addProg("Sixteen Voices", c);
            }
#endif
            // CPU TEST presets (0.3.0; Open MPC asks for CPU figures): play one, watch SET > STATUS or read
            // sixteen04-cpu.txt next to the plugin (mpc_remote.py export). 1 = the lightest useful load, 2 = all 8 buses
            // sounding at once with 8-voice ANALOG stacks and every send effect (ECO's worst case), 3 / 4 = the same in HQ
            // with 16 voices per bus and a Surge filter model per voice (4: LADDER, the heaviest model).
            auto bench = [&](const char* name, int buses, int voices, int quality, int model) {
                std::vector<float> c = defaults();
                c[kFollow] = 0; c[kGate] = 100; c[kQuality] = (float)quality; c[kMaxVoices] = voices > 8 ? 2.0f : 1.0f;
                static const int chord[8] = { 0, 7, 12, 16, 19, 24, 28, 31 };       // C major spread over 3 octaves
                for (int st = 0; st < buses; ++st)
                {
                    c[kStandalone0 + st] = 1; c[kStageDiv0 + st] = 2;               // ALONE, 1/4: every bus always sounding
                    c[kStageBus0 + st] = (float)st;
                    for (int g = 0; g < 8; ++g) { const int i = st * 8 + g; c[kBus0 + i] = 0; c[kPitch0 + i] = (float)(chord[st] + (g % 2) * 2) / 24.0f; }
                    voice(c, st, kIdxWave, 2); voice(c, st, kIdxSustain, 90); voice(c, st, kIdxRelease, 300); voice(c, st, kIdxLevel, buses > 1 ? (voices > 8 ? 11 : 15) : 60);   // 8 buses together: clean, not driven
                    c[kStack0 + st * kSP + kStVoices] = (float)voices; c[kStack0 + st * kSP + kStDetune] = voices > 1 ? 25.0f : 0.0f;
                    c[kAnalog0 + st] = voices > 1 ? 100.0f : 0.0f; c[kFModel0 + st] = (float)model;
                    c[kSpread0 + st] = voices > 1 ? 150.0f : 0.0f;
                    if (buses > 1) sends(c, st, 6, 30, 30, 30);    // every effect runs (CPU), the drive only a touch
                }
                for (int pg = 0; pg < kPages; ++pg) { c[kPageUse0 + pg] = 0; c[kPageBase0 + pg] = (float)(36 - kPageBaseLo); }   // C1
                c[kPageUse0] = 1;
                addProg(name, c);
            };
            bench("CPU Test 1 Light", 1, 1, 0, 0);
            bench("CPU Test 2 Full ECO", 8, 8, 0, 0);
            bench("CPU Test 3 Full HQ", 8, 16, 1, 2);
            bench("CPU Test 4 HQ Ladder", 8, 16, 1, 3);
        }
    }

    ~Sixteen04() override
    {
        quit_.store(true);
        if (worker_.joinable()) worker_.join();
    }

    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo i;
        i.name = "Sixteen04";
        i.vendor = "esazhin";
        i.uniqueId = MPC_FOURCC('E', 'S', '0', '4');
        i.version = 400;                 // 0.4.0
        i.isInstrument = true;
        i.numInputs = 0;
        i.numOutputs = 24;               // 12 stereo pairs: mix / buses 2-8 / sends 1-4
        return i;
    }

    void prepare(double sampleRate, int maxBlock) override
    {
        sr_ = (float)sampleRate; srLog_.store(sr_);
        hostReady_.store(true);                                   // the worker may talk to the host now
        for (Voice& v : voices_)
        {
            v.env.setSampleRate(sampleRate); v.fenv.setSampleRate(sampleRate);
            for (int k = 0; k < kMaxStack; ++k) { v.osc[k].setSampleRate(sampleRate); v.oscB[k].setSampleRate(sampleRate); }
            v.sf.setSampleRate(sampleRate);
            v.lowCut.setSampleRate(sampleRate);
        }
        for (int b = 0; b < kBuses; ++b)                  // the voices' tolerances: fixed, the same every time it loads
        {
            uint32_t r = 0x2545F491u * (uint32_t)(b + 1);
            auto u = [&r] { r = r * 1664525u + 1013904223u; return (float)(r >> 8) / 8388608.0f - 1.0f; };   // -1..1
            for (int k = 0; k < kMaxStack; ++k) { Voice& v = voices_[b]; v.tolSemi[k] = u(); v.tolCut[k] = u(); v.tolLvl[k] = u(); v.driftTo[k] = u(); v.drift[k] = v.driftTo[k]; }
        }
        (void)maxBlock;                                   // the render works in chunks of at most kChunk frames
        drive_.prepare(sr_); chorus_.prepare(sr_); delay_.prepare(sr_); reverb_.prepare(sr_); comb_.prepare(sr_); reverbEco_.prepare(sr_);
    }
    void reset() override
    {
        for (Voice& v : voices_)
        {
            v.env.reset(); v.fenv.reset();
            v.sf.reset(); v.lowCut.reset();
        }
        drive_.reset(); chorus_.reset(); delay_.reset(); reverb_.reset(); comb_.reset(); reverbEco_.reset();
        for (int& o : voiceOwner_) o = kNoOwner;
    }

    // VOICE stand-in i of bus b (the order of the kVProxy0 block)
    int busParam(int b, int i) const
    {
        if (i < kVP) return kBusVoice0 + b * kVP + i;                 i -= kVP;
        if (i < kFEP) return kFEnv0 + b * kFEP + i;                   i -= kFEP;
        if (i < kSP) return kStack0 + b * kSP + i;                    i -= kSP;
        if (i < kLP) return kLfo0 + b * kLP + i;                      i -= kLP;
        switch (i) { case 0: return kSpread0 + b; case 1: return kShape0 + b; case 2: return kAnalog0 + b; default: return kFModel0 + b; }
    }
    int editBus() const { const int b = getInt(kEditBus); return b < 0 ? 0 : (b >= kBuses ? kBuses - 1 : b); }
    void syncVoiceProxies() { const int b = editBus(); for (int i = 0; i < kNProxy; ++i) psetq(kVProxy0 + i, get(busParam(b, i))); }
    // presets: the stand-ins start equal to their EDIT BUS's own values (else loading one would write defaults over it)
    void addProg(const char* name, std::vector<float> c)
    {
        if ((int)c.size() >= kNumParams)
        { const int b = std::clamp((int)std::lround(c[kEditBus]), 0, kBuses - 1); for (int i = 0; i < kNProxy; ++i) c[kVProxy0 + i] = c[busParam(b, i)]; }
        addProgram(name, std::move(c));
    }

    void parameterChanged(int index, float plain) override
    {
        if (tlQuiet()) return;                                         // our own patch-state writes
        if (index == kEditBus) { syncVoiceProxies(); touched_.fetch_or(1u << editBus()); return; }
        if (index >= kVProxy0 && index < kVProxy0 + kNProxy)          // a VOICE control: through to the bus it shows
        { const int b = editBus(); psetq(busParam(b, index - kVProxy0), plain); touched_.fetch_or(1u << b); return; }
        if ((index >= kJackTap && index <= kUnpatch) || index == kSelType || index == kSelItem || index == kShowSwitches
            || (index >= kRolePick && index <= kPickItem))
        { if (onAudioThread()) deferPatch(index, plain); else patchControl(index, plain); return; }
        // A cable / colour / switch / depth / role written by the host (a saved state, automation): the side panel's
        // proxies follow at once, not at the worker's next pass - a state saved in between kept stale TYPE / ITEM
        // proxies, and loading it wrote them back over the selected jack's role (host_sim round trip, 2026-12-07).
        if ((index >= kCable0 && index < kOutJack0) || (index >= kOutRole0 && index < kSelType))
        {   // never lock on the audio thread (CLAP automation of a DEPTH): the worker syncs on its next pass
            if (onAudioThread()) { deferPatch(-1, 0.0f); return; }
            std::lock_guard<std::mutex> lk(patchMu_); syncProxies(); return;
        }
        if (index >= kNoteIn0 && index < kNoteIn0 + kPages)          // NOTE ENTRY on a page (one page at a time)
        {
            const int p = index - kNoteIn0;
            if (plain >= 0.5f) { noteInStep_.store(0); noteInPage_.store(p); }
            else if (noteInPage_.load() == p) noteInPage_.store(-1);
            return;
        }
        if (index >= kCopy0 && index < kCopy0 + kStages) { if (plain >= 0.5f) copyReq_.store(index - kCopy0); return; }
        if (index >= kPaste0 && index < kPaste0 + kStages) { if (plain >= 0.5f) pasteReq_.store(index - kPaste0); return; }
        if (index >= kCtl0 && index < kCtl0 + kSteps)                 // a step's CONTROL switch moved (see ctlOnWorker)
        {
            const int st = index - kCtl0; int cur = -1;
            if (!ctlTouch_.compare_exchange_strong(cur, st) && cur != st) ctlTouch_.store(-2);
        }
        else if (index >= kCtlOn0 && index < kCtlOn0 + kSteps) ctlTouch_.store(-2);   // its on/off pill too: leave it be
        if (index == kStepBtn && plain >= 0.5f) stepReq_.store(true);
        if (index == kResetBtn && plain >= 0.5f) resetReq_.store(true);
        if (index == kFollow && plain < 0.5f) { followBase_ = -1; followPad_ = -1; }   // Follow Off: back to the Base Note
        int b = -1;                                                    // a bus's VOICE / STACK control moved
        if (index >= kBusVoice0 && index < kBusVoice0 + kBuses * kVP) b = (index - kBusVoice0) / kVP;
        else if (index >= kStack0 && index < kStack0 + kBuses * kSP) b = (index - kStack0) / kSP;
        else if (index >= kSpread0 && index < kSpread0 + kBuses) b = index - kSpread0;
        else if (index >= kFEnv0 && index < kFEnv0 + kBuses * kFEP) b = (index - kFEnv0) / kFEP;
        if (b >= 0) touched_.fetch_or(1u << b);
        if (b < 0)
        {
            if (index >= kLfo0 && index < kLfo0 + kBuses * kLP) b = (index - kLfo0) / kLP;
            else if (index >= kShape0 && index < kShape0 + kBuses) b = index - kShape0;
            else if (index >= kAnalog0 && index < kAnalog0 + kBuses) b = index - kAnalog0;
            else if (index >= kFModel0 && index < kFModel0 + kBuses) b = index - kFModel0;
        }
        if (b >= 0 && b == editBus()) syncVoiceProxies();              // automation / a state: the VOICE page follows
    }

    bool formatValue(int index, float plain, std::string& out) override
    {
        if (index >= kVProxy0 && index < kVProxy0 + kNProxy)         // a VOICE stand-in reads like the bus param it shows
            return formatValue(busParam(editBus(), index - kVProxy0), plain, out);
        if (index == kDlFree)
        {
            const float ms = dlFreeMs(plain); char b[24];
            if (ms < 10.0f) { std::snprintf(b, sizeof b, "%.1f ms", ms); out = b; } else out = sixteen04::msText(ms);
            return true;
        }
        if (index >= kInJack0 && index < kInJack0 + kJacks)
        { const int c = getInt(kCable0 + index - kInJack0); out = c >= 0 ? "<" + colName(true, c) : ""; return true; }
        if (index >= kOutRole0 && index < kOutRole0 + kJacks) { out = outRoleName((int)std::lround(plain)); return true; }
        if (index >= kInRole0 && index < kInRole0 + kJacks) { out = inRoleName((int)std::lround(plain)); return true; }
        if (index == kSelType || index == kSelItem)
        {
            const int j = getInt(kPatchSel); const bool o = j < kJacks;
            const int role = o ? getInt(kOutRole0 + j) : getInt(kInRole0 + j - kJacks);
            out = index == kSelType ? (o ? kOutGroups : kInGroups)[roleGroup(o, role)].name : (o ? outRoleName(role) : inRoleName(role));
            return true;
        }
        if (index >= kShape0 && index < kShape0 + kBuses)
        {
            static const char* what[6] = { "FOLD", "SKEW", "BEND", "PW", "PW", "COLOUR" };
            const int b = index - kShape0, w = (int)std::lround(vset(b, kIdxWave));
            const float pct = (w == 4) ? plain * 0.5f : plain;
            char t[24]; std::snprintf(t, sizeof t, "%s %.0f %%", what[w < 0 ? 0 : (w > 5 ? 5 : w)], pct); out = t; return true;
        }
        if (index == kPatchMsg || index == kPatchInfo)
        { std::lock_guard<std::mutex> lk(msgMu_); out = index == kPatchMsg ? patchMsg_ : patchInfo_; return true; }
        if (index == kPatchSel) { const int j = (int)std::lround(plain); out = (j < kJacks ? "OUT  " : "IN  ") + colName(j < kJacks, j % kJacks); return true; }
        if (index == kCable0 || (index > kCable0 && index < kCable0 + kJacks))
        { const int c = (int)std::lround(plain); out = c >= 0 ? colName(true, c) : "-"; return true; }
        if (index >= kPitch0 && index < kPitch0 + kSteps) { out = noteName(noteForValue(plain, base((index - kPitch0) / 16))); return true; }
        if (index >= kBusVoice0 && index < kBusVoice0 + kBuses * kVP && ((index - kBusVoice0) % kVP == kIdxDecay || (index - kBusVoice0) % kVP == kIdxRelease))
        { out = sixteen04::msText(sixteen04::faderMs(plain)); return true; }
        if (index >= kBusVoice0 && index < kBusVoice0 + kBuses * kVP && (index - kBusVoice0) % kVP == kIdxMode)
        {   // the band it passes, at this bus's cutoff knob
            const float m = plain / 100.0f, fc = cutoffHz(get(index - kIdxMode + kIdxCutoff));
            auto hz = [](float f) { char b[16]; if (f >= 9950.0f) std::snprintf(b, sizeof b, "%.0fk", f / 1000.0f); else if (f >= 1000.0f) std::snprintf(b, sizeof b, "%.1fk", f / 1000.0f); else std::snprintf(b, sizeof b, "%.0f", f); return std::string(b); };
            if (m < 0.01f) out = "LP";
            else if (m > 0.99f) out = "HP";
            else if (std::fabs(m - 0.5f) < 0.01f) out = "BP";
            else if (m < 0.5f) out = hz(std::pow(10.0f, 1.0f - 2.0f * m) * std::pow(fc, 2.0f * m)) + "-" + hz(fc);
            else out = hz(fc) + "-" + hz(std::pow(fc, 2.0f - 2.0f * m) * std::pow(20000.0f, 2.0f * m - 1.0f));
            return true;
        }
        if (index >= kFEnv0 && index < kFEnv0 + kBuses * kFEP && ((index - kFEnv0) % kFEP == kFeDec || (index - kFEnv0) % kFEP == kFeRel))
        { out = sixteen04::msText(sixteen04::faderMs(plain)); return true; }
        if (index >= kStageShare0 && index < kStageShare0 + kStages)
        {   // a stage can use up to 3 buses (BUS 1, BUS 2, its stage bus): list every shared one
            const int m = (int)std::lround(plain); out.clear();
            int count = 0; for (int b = 0; b < kBuses; ++b) count += m >> b & 1;
            for (int b = 0; b < kBuses; ++b)
                if (m >> b & 1) out += (out.empty() ? (count > 1 ? "SHARED " : "SHARED BUS ") : ", ") + std::to_string(b + 1);
            return true;                                   // "SHARED BUS 1" / "SHARED 1, 2, 5" (fits after stage 8's MUTE)
        }
        if (index >= kPageRange0 && index < kPageRange0 + kPages)
        {
            const int lo = base(index - kPageRange0), hi = std::min(127, lo + rangeSemis());
            out = noteName(std::max(0, lo)) + "-" + noteName(hi); return true;
        }
        if (index >= kBusVoice0 && index < kBusVoice0 + kBuses * kVP && (index - kBusVoice0) % kVP == kIdxCutoff)
        {
            const float hz = cutoffHz(plain); char b[16];
            // no decimal from 10 kHz: squeezed into the label, "16.0 kHz" read as "160 kHz" on the MPC (Eugene 2026-12-06)
            if (hz >= 9950.0f) std::snprintf(b, sizeof b, "%.0f kHz", hz / 1000.0f);
            else if (hz >= 1000.0f) std::snprintf(b, sizeof b, "%.1f kHz", hz / 1000.0f); else std::snprintf(b, sizeof b, "%.0f Hz", hz);
            out = b; return true;
        }
        if (index >= kPlayhead0 && index < kPlayhead0 + kStages)
        { int s = (int)std::lround(plain); out = s ? "Step " + std::to_string((index - kPlayhead0) * 8 + s) : "-"; return true; }
        if (index == kDiagXport || index == kDiagSteps)
        {
            std::lock_guard<std::mutex> lk(diagMu_);
            out = index == kDiagXport ? diagXport_ : diagSteps_;
            return true;
        }
        return false;
    }

    void process(mpc::ProcessContext& ctx) override
    {
        audioThread_.store(std::this_thread::get_id(), std::memory_order_relaxed);
        noteFrame_ = 0;
        const auto cpuT0 = std::chrono::steady_clock::now();      // DSP load meter (log + SET STATUS), see cpuDone()
        struct CpuDone { Sixteen04* p; std::chrono::steady_clock::time_point t0; int n; ~CpuDone() { p->cpuDone(t0, n); } } cpuDone{ this, cpuT0, ctx.numFrames };
        {   // exactly one bus touched since the last block = the user is editing it (a preset / state load touches all)
            const unsigned m = touched_.exchange(0u);
            if (m && !(m & (m - 1))) { int b = 0; while (!(m >> b & 1u)) ++b; editBus_ = b; }
        }
        const int n = ctx.numFrames;
        const mpc::Transport& t = ctx.transport;
        const long long nowUs = (long long)std::chrono::duration_cast<std::chrono::microseconds>(
                                    std::chrono::steady_clock::now().time_since_epoch()).count();
        if (lastCallUs_ > 0)
        {
            const int callUs = (int)(nowUs - lastCallUs_);
            atomicMax(wCallMaxUs_, callUs);
        }
        lastCallUs_ = nowUs;
        dBlockUs_.store((int)((long long)n * 1000000 / (long long)sr_), std::memory_order_relaxed);

        // Pads / keys on the plugin's track.
        for (int i = 0; i < ctx.numMidiEvents; ++i)
        {
            const mpc::MidiEvent& e = ctx.midi[i];
            if (e.isAllNotesOff()) { clearHeld(); allLinesOff(); releasePad(); trace('A', 0, 0); continue; }   // MPC panic / stop
            if (e.isNoteOff())
            {
                const int nt = e.note() & 127;
                if (held_[nt] && --held_[nt] == 0 && --heldCount_ == 0) { pressure_ = 0.0f; if (getInt(kFollow) == 2) allLinesOff(); }   // presses - releases
                trace('r', nt, 0);
                if (padNote_ == e.note()) { releasePad(); dCuts_.fetch_add(1); }
                continue;
            }
            if (e.isAftertouch()) { pressure_ = (float)e.data[1] / 127.0f; continue; }          // PRESSURE jack
            if (e.status() == 0xA0) { pressure_ = (float)e.data[2] / 127.0f; continue; }        // poly pressure
            if (!e.isNoteOn()) continue;
            dPadIn_.fetch_add(1);
            padCv_ = (float)(e.note() - 60) / 12.0f; padVel_ = (float)e.velocity() / 127.0f;     // PAD NOTE / PAD VEL jacks
            if (held_[e.note() & 127]++ == 0) ++heldCount_;     // a count per key (the same key pressed twice: released twice)
            trace('P', e.note(), e.velocity());
            const bool entry = noteInPage_.load(std::memory_order_relaxed) >= 0;   // NOTE ENTRY: the note goes to a fader
            if (entry) { const unsigned w = noteQW_.load(std::memory_order_relaxed); noteQ_[w % kNoteQ] = e.note(); noteQW_.store(w + 1, std::memory_order_release); }
            if (getInt(kFollow) >= 1 && !entry) { followBase_ = e.note(); followPad_ = e.note(); }   // Hold / Gate: the sequence moves there
            else if (getBool(kVoice))                                          // Follow = Off: play the Pad Bus voice
            {
                const int b = getInt(kPadBus) >= kBuses ? editBus_ : getInt(kPadBus);
                if (b != padVoice_) releasePad();                              // one pad voice: the old bus must not drone on
                padVoice_ = b; voiceOn(padVoice_, e.note(), e.velocity()); voiceOwner_[padVoice_] = kPadOwner; padNote_ = e.note();
            }
        }

        plan();                                                                // which line each step is on (cheap)
        if (resetReq_.exchange(false))
        {
            for (int l = 0; l < kLines; ++l) { lines_[l].order.restart(); setPos(l, -1); }
            if (!(t.valid && t.playing)) { clearHeld(); allLinesOff(); }       // RESET while stopped also stops a Gate free-run
        }
        if (stepReq_.exchange(false))                                          // manual step holds until the next one
            for (int l = 0; l < kLines; ++l) if (plan_.active[l]) { lineOff(l); doStep(l); lines_[l].offPpq = 1e30; }

        // Follow = Gate: sounds only while a key is held; with the MPC stopped, holding a key runs the lines on the
        // plugin's own clock at the MPC tempo, from their first steps (like an arpeggiator).
        const bool hostPlaying = t.valid && t.playing;
        if (hostWasPlaying_ && !hostPlaying) clearHeld();                       // MPC stopped: no key counts as held
        hostWasPlaying_ = hostPlaying;
        const bool gateMode = getInt(kFollow) == 2;
        const bool freeRun = gateMode && heldCount_ > 0 && !(t.valid && t.playing);
        const bool playing = (t.valid && t.playing) || freeRun;
        if (freeRun && !wasPlaying_) { ppq_ = 0.0; lastBlk_ = 0.0; }
        dValid_.store(t.valid); dPlaying_.store(t.playing); dPpqValid_.store(t.ppqValid);
        dHostPpq_.store(t.ppqPos); dBpm_.store(t.bpm);
        if (t.valid && t.bpm > 1.0) bpm_ = t.bpm;
        if (playing)
        {
            const double blk = (double)n * (t.bpm > 1.0 ? t.bpm : 120.0) / (60.0 * (double)sr_);
            // Song position (community docs/MIDI_TIMING.md): ppqPos jitters, steps back a little on tempo changes and
            // sometimes repeats a value. So each line plays its boundaries in (sentTo, ppq] once (a high-water mark);
            // only a jump back of more than a beat is a loop; a host position frozen for 4+ blocks is replaced by our own count.
            double ppq = (t.ppqValid && !freeRun) ? t.ppqPos : ppq_ + lastBlk_;
            if (!wasPlaying_)
            {
                for (int l = 0; l < kLines; ++l) { chase(l, ppq, blk); lines_[l].wasActive = plan_.active[l]; }
                hw_ = ppq; frozen_ = 0; lastStepFrame_ = -1; lastStepUs_ = 0; dGapMin_.store(0); dGapMax_.store(0);
            }
            else
            {
                if (freeRun) { }
                else if (t.ppqValid && std::fabs(t.ppqPos - lastHostPpq_) < 1e-9) { if (++frozen_ >= 4) ppq = ppq_ + lastBlk_; }
                else { frozen_ = 0; dHostMoves_.fetch_add(1); }
                if (ppq < hw_ - 1.0)                                                // looped (or located backwards)
                {
                    // A boundary plays at the first block start at or after it (never early), so the loop's downbeat
                    // plays after the jump, as the first step (Live III 2026-12-04: early = double step 1 + slip).
                    for (int l = 0; l < kLines; ++l)
                    {
                        Line& L = lines_[l];
                        L.offPpq -= hw_ - ppq;                                      // the sounding note ends on time
                        if (getInt(kLoopSync) == 1) { L.order.restart(); setPos(l, -1); }
                        const double len = lineLen(l), b = std::floor(ppq / len + 1e-9) * len;
                        L.sentTo = (ppq - b < blk) ? b - 1e-9 : ppq;
                    }
                    hw_ = ppq;
                    dLoops_.fetch_add(1);
                }
                else if (ppq > hw_ + 1.0)                                           // located forwards
                    for (int l = 0; l < kLines; ++l) { lines_[l].sentTo = ppq - 1e-9; lines_[l].offPpq = ppq; }
            }
            if (ppq > hw_) hw_ = ppq;
            lastHostPpq_ = t.ppqPos; lastBlk_ = blk; ppq_ = ppq;
            renderPpq_ = ppq;
            dOwnPpq_.store(ppq);
            int timed = -1;                                                         // the line the gap diagnostics follow
            for (int l = 0; l < kLines; ++l)
            {
                Line& L = lines_[l];
                if (!plan_.active[l])
                {
                    if (L.wasActive) { lineOff(l); setPos(l, -1); L.wasActive = false; }
                    continue;
                }
                if (!L.wasActive) { L.order.restart(); setPos(l, -1); L.sentTo = ppq; L.wasActive = true; }   // joins at its next boundary
                if (timed < 0) timed = l;
                const double len = lineLen(l);
                if (ppq >= L.sentTo)
                {
                    const long long k = (long long)std::floor(ppq / len + 1e-9);
                    if ((double)k * len > L.sentTo)                                 // a boundary in (sentTo, ppq]
                    {
                        if (l == timed) noteGap(nowUs);
                        doStep(l);
                        L.offPpq = (double)k * len + len * (double)gatePct() / 100.0;
                        L.lastBound = (double)k * len;
                    }
                    L.sentTo = ppq;
                    if ((double)k * len > L.sentTo) L.sentTo = (double)k * len;     // ppq a hair below the boundary it just played
                }
                if (L.note >= 0 && ppq + 1e-9 >= L.offPpq && !tieNext(l)) lineOff(l);
            }
            segPpq_ = ppq; segBlk_ = blk;
            cycleEnd_ = (t.cycling && t.cycleEndPpq > t.cycleStartPpq) ? t.cycleEndPpq : -1.0;
        }
        else if (wasPlaying_) { allLinesOff(); for (int l = 0; l < kLines; ++l) setPos(l, -1); }
        wasPlaying_ = playing;

        renderPlaying_ = playing;
        barBeats_ = (t.valid && t.timeSigDenominator > 0) ? (double)t.timeSigNumerator * 4.0 / (double)t.timeSigDenominator : 4.0;
        renderVoice(ctx, playing);
        frames_ += n;
    }

private:
    static constexpr int kNoOwner = -1, kPadOwner = -2;
    struct Line
    {
        sixteen01::StepOrder order;
        int pos = -1, note = -1, chan = 0, voice = -1;
        unsigned steps = 0;                                   // boundaries played (tests, diagnostics)
        double offPpq = 0.0, sentTo = 0.0, lastBound = -1.0;   // lastBound: the grid point of the last step (tests)
        bool wasActive = false;
        bool sent = false;                                    // its note went out of the MIDI port: the note-off goes too
    };

    // --- step logic (same rules as the HTML mockup) -------------------------
    int ctl(int i) const { return getBool(kCtlOn0 + i) ? 2 - getInt(kCtl0 + i) : -1; }   // -1 none, 0 rest, 1 skip, 2 reset
    int busLine(int i) const { return 2 - getInt(kBus0 + i); }                           // 0 bus 1, 1 bus 2, 2 stage bus
    int playMode(int i) const { return 2 - getInt(kPlay0 + i); }                         // 0 play, 1 accent, 2 tie
    bool muted(int i) const { return getBool(kPageMute0 + i / 16) || getBool(kStageMute0 + i / 8); }   // runs, silent
    int busOf(int i) const { int l = busLine(i); return l == 0 ? 1 : l == 1 ? 2 : getInt(kStageBus0 + i / 8) + 1; }
    // FOLLOW (Eugene 2026-12-05, clarified 2026-12-06): an UNLOCKED page starts on the key pressed (it collapses onto
    // it: the played note is the new base). A LOCKed page keeps its register and TRANSPOSES: it moves by the interval
    // from the FOLLOW KEY (the song's home note, the old unused Base Note parameter) to the key pressed, by whole
    // octaves into the octave from its own BASE NOTE up. So locked parts keep their relationships (Dream Wings: lead
    // on A, arpeggio on D, bass on Bb, home D - before, every locked page started on the key's note, which only
    // transposes when all pages sit on the same note: "a mess"). Eugene's example, home A: bass A0 / part A2 /
    // high A3, C2 pressed -> C1 / C3 / C4.
    int followKey() const { return getInt(kBase) + 24; }
    int base(int page) const { return baseFor(page, followBase_.load(std::memory_order_relaxed)); }
    int baseFor(int page, int f) const
    {
        const int own = getInt(kPageBase0 + page) + kPageBaseLo;
        if (f < 0) return own;
        if (!getBool(kPageLock0 + page)) return f;           // unlocked: the page starts on the key
        const int d = f - followKey();
        return own + (d % 12 + 12) % 12;
    }
    int rangeSemis() const { return getInt(kQuant) == 0 ? 60 : getInt(kQuant) == 1 ? 12 : 24; }
    int noteForValue(float v, int b) const
    {
        const int semis = getInt(kQuant) == 0 ? 60 : getInt(kQuant) == 1 ? 12 : 24;
        int note = b + (int)std::lround(v * (float)semis);
        return note < 0 ? 0 : (note > 127 ? 127 : note);
    }
    void plan()
    {
        bool lane[kPages], alone[kStages];
        for (int p = 0; p < kPages; ++p) lane[p] = getInt(kPageLane0 + p) == 1;
        for (int s = 0; s < kStages; ++s) alone[s] = getBool(kStandalone0 + s);
        bool use[kPages];
        for (int p = 0; p < kPages; ++p) use[p] = getBool(kPageUse0 + p);
        plan_ = sixteen04::planLines(use, lane, alone);
        // A step that just moved to another line (a stage made standalone, a page made a lane) is no longer this
        // line's: let go of it without touching the LED, unless no line now has a step in that stage.
        for (int l = 0; l < kLines; ++l)
        {
            Line& L = lines_[l];
            if (L.pos < 0 || plan_.lineOf[L.pos] == l) continue;
            const int st = L.pos / 8;
            L.pos = -1;
            bool shared = false;
            for (int m = 0; m < kLines; ++m) shared |= lines_[m].pos >= 0 && lines_[m].pos / 8 == st;
            if (!shared) phOut_[st].store(0, std::memory_order_relaxed);
        }
    }
    // A line's settings: main = global ORDER / STEP LENGTH; a LANE page = its own; a standalone stage = its own
    // LENGTH and the ORDER of the line it left.
    int lineDir(int l) const
    {
        if (l >= 1 + kPages) l = plan_.parentOf[l];
        return l == 0 ? getInt(kOrder) : getInt(kPageOrder0 + (l - 1));
    }
    double lineLen(int l) const
    {
        const int d = l == 0 ? getInt(kDiv) : (l <= kPages ? getInt(kPageDiv0 + l - 1) : getInt(kStageDiv0 + l - 1 - kPages));
        return kDivBeats[d < 0 ? 0 : (d >= kNumDivs ? kNumDivs - 1 : d)];
    }
    // Step order lives in step_order.h; a line sees the steps of other lines as SKIP.
    void syncOrder(int l)
    {
        sixteen01::StepOrder& o = lines_[l].order;
        o.n = kSteps;
        for (int i = 0; i < kSteps; ++i) o.ctl[i] = plan_.lineOf[i] == l ? ctl(i) : sixteen01::kSkip;
        o.dir = lineDir(l);
        for (int s = 0; s < kStages; ++s) o.stageRnd[s] = getBool(kStageRnd0 + s);
    }
    // Will the coming step TIE the current note? Only when no randomness decides it.
    bool tieNext(int l)
    {
        if (lines_[l].note < 0) return false;
        syncOrder(l);
        if (!lines_[l].order.nextIsPredictable()) return false;
        const int nx = lines_[l].order.peekCursor();
        return nx >= 0 && playMode(nx) == 2 && ctl(nx) != 0 && !muted(nx);
    }
    // Which buses each stage shares with ANOTHER part (line): a bit mask, bit b = bus b+1. One voice per bus: two parts on a bus cut each other
    // off (Eugene 2026-12-05: TIEd pad notes on the theme's bus "stop instead of tie"). Counts only steps that can
    // sound: in the plan, before the line's first RESET, not SKIP / REST, not muted. Pure: params in, nothing changed.
    void sharedBuses(int out[kStages], int* played = nullptr) const   // played: per stage, the buses its steps sound on
    {
        bool lane[kPages], alone[kStages], use[kPages];
        for (int p = 0; p < kPages; ++p) { lane[p] = getInt(kPageLane0 + p) == 1; use[p] = getBool(kPageUse0 + p); }
        for (int st = 0; st < kStages; ++st) alone[st] = getBool(kStandalone0 + st);
        const sixteen04::LinePlan pl = sixteen04::planLines(use, lane, alone);
        unsigned lineBuses[kLines] = {}; int stepBus[kSteps];
        for (int l = 0; l < kLines; ++l)
        {
            bool ended = false;
            for (int i = 0; i < kSteps; ++i)
            {
                if (l == 0) stepBus[i] = -1;
                if (pl.lineOf[i] != l || ended) continue;
                const int c = ctl(i);
                if (c == 2) { ended = true; continue; }          // RESET: the rest of this line never plays
                if (c == 0 || c == 1 || muted(i)) continue;
                const int b = busOf(i) - 1;
                stepBus[i] = b; lineBuses[l] |= 1u << b;
            }
        }
        for (int st = 0; st < kStages; ++st)
        {
            out[st] = 0;
            if (played) played[st] = 0;
            for (int i = st * 8; i < st * 8 + 8; ++i)
            {
                if (stepBus[i] < 0) continue;
                if (played) played[st] |= 1 << stepBus[i];
                for (int l = 0; l < kLines; ++l)
                    if (l != pl.lineOf[i] && (lineBuses[l] >> stepBus[i] & 1u)) { out[st] |= 1 << stepBus[i]; break; }
            }
        }
    }
    uint32_t rnd() { rng_ ^= rng_ << 13; rng_ ^= rng_ >> 17; rng_ ^= rng_ << 5; return rng_; }
    int humanized(int vel)
    {
        const float h = std::min(1.0f, std::max(0.0f, get(kHumanize) / 100.0f + noteMod(kDHuman)));   // + HUMANIZE jack
        if (h <= 0.0f) return vel;
        const float r = (float)(rnd() & 0xFFFF) / 65535.0f * 2.0f - 1.0f;      // -1..1
        const int v = (int)std::lround((float)vel + r * h * 63.0f);           // 100 % = +-63
        return v < 1 ? 1 : (v > 127 ? 127 : v);
    }
    // The sounding step of line l (its stage's playhead LED).
    void setPos(int l, int pos)
    {
        Line& L = lines_[l];
        if (L.pos >= 0 && (pos < 0 || pos / 8 != L.pos / 8)) phOut_[L.pos / 8].store(0, std::memory_order_relaxed);
        L.pos = pos;
        if (pos >= 0) phOut_[pos / 8].store(pos % 8 + 1, std::memory_order_relaxed);
    }
    void noteGap(long long nowUs)
    {
        dSteps_.fetch_add(1);
        if (lastStepFrame_ >= 0)
        {
            const int ms = (int)((frames_ - lastStepFrame_) * 1000 / (long long)sr_);
            if (dGapMin_.load() == 0 || ms < dGapMin_.load()) dGapMin_.store(ms);
            if (ms > dGapMax_.load()) dGapMax_.store(ms);
        }
        lastStepFrame_ = frames_;
        if (lastStepUs_ > 0)
        {
            const int ms = (int)((nowUs - lastStepUs_) / 1000);
            atomicMin(wGapMin_, ms);
            atomicMax(wGapMax_, ms);
        }
        lastStepUs_ = nowUs;
    }

    // PLAY: put line l where the song position says, as if it had run from the song's start (2026-12-06: a host
    // position a hair past the downbeat made every line miss beat 1 and wait for its next boundary - the 1/2 bass
    // two beats after the 1/8 lead, one step out for good; a start mid-song did the same). A boundary up to one
    // block before the position plays now (hosts jitter); earlier ones pass silently, the order moving on.
    void chase(int l, double ppq, double blk)
    {
        Line& L = lines_[l];
        L.order.restart(); setPos(l, -1);
        if (ppq < 0.0) { L.sentTo = ppq - 1e-9; return; }        // pre-roll: the downbeat plays when it comes
        const double len = lineLen(l);
        const long long kb = (long long)std::floor(ppq / len + 1e-9);   // the last boundary at or before ppq
        const bool now = ppq - (double)kb * len < blk;
        syncOrder(l);
        const long long skip = (now ? kb : kb + 1) % L.order.period();
        for (long long j = 0; j < skip; ++j) L.order.next();
        L.sentTo = now ? (double)kb * len - 1e-9 : ppq;
    }
    void doStep(int l)
    {
        Line& L = lines_[l];
        ++L.steps;
        syncOrder(l);
        const int pos = L.order.next();
        setPos(l, pos);
        if (pos < 0) { lineOff(l); return; }                   // nothing playable (all SKIP, or RESET first)
        if (getInt(kFollow) == 2 && heldCount_ == 0) { lineOff(l); return; }   // Gate: no key held, no note
        const int c = ctl(pos);
        const int pm = playMode(pos);
        if (c == 0 || muted(pos)) { lineOff(l); return; }      // REST, or a muted page / stage: silent step
        if (pm == 2 && L.note >= 0) return;                    // TIE: the previous note carries on
        lineOff(l);
        const int note = std::min(127, std::max(0, noteForValue(get(kPitch0 + pos), base(pos / 16)) + (int)std::lround(noteMod(kDTransp) * 12.0f)));
        const int vel = humanized(pm == 1 ? getInt(kAccent) : getInt(kVelocity));
        const int vb = busOf(pos) - 1;
        L.sent = getBool(kPort);
        if (L.sent) portNote(true, vb, note, vel);
        L.note = note; L.chan = vb;
        // FOLLOW FEEDBACK (Eugene 2026-12-05 found it by accident: NOTE REPEAT + the track hearing its own output made the
        // sequence run away upward, a pad pulling it back): the note just played is the next FOLLOW key, on purpose and
        // without the MPC loop-back. Folded into C1..C7 so it climbs and wraps instead of leaving the keyboard.
        if (getInt(kFollow) >= 1 && getInt(kFollowFb) == 1)
        { int k = note; while (k > 96) k -= 12; while (k < 24) k += 12; followBase_.store(k, std::memory_order_relaxed); }
        if (getBool(kVoice) && vset(vb, kIdxBusVoice) >= 0.5f) { voiceOn(vb, note, vel, pm == 1); voiceOwner_[vb] = l; L.voice = vb; }
    }
    // NO ECHO FILTER (0.4.0, Eugene 2026-12-18). If the plugin's track listens to all MIDI inputs it also hears
    // "Sixteen04 Out", its own notes. Up to 0.3.2 a note-on with the pitch and velocity of a note sent < 1 s earlier was
    // dropped as that echo: a guess that also ate real presses (Bitwig: a duplicated clip's note, Follow = Gate went
    // silent; the MPC: a pad or sequence event on the same note and velocity). Now MIDI OUT is off by default on the MPC
    // and switching it on shows the PORT NOTICE (set the track's MIDI input to the pads); every note in is a note.
    void lineOff(int l)
    {
        Line& L = lines_[l];
        // a note-off only for a note that went out (review 2026-12-08: MIDI OUT off still sent offs), and always for one
        // that did, even if MIDI OUT was switched off since (no hanging notes on the gear)
        if (L.note >= 0 && L.sent) portNote(false, L.chan, L.note, 0);
        L.note = -1; L.sent = false;
        if (L.voice >= 0 && voiceOwner_[L.voice] == l) { voices_[L.voice].env.noteOff(); voices_[L.voice].fenv.noteOff(); voiceOwner_[L.voice] = kNoOwner; }
        L.voice = -1;
    }
    void allLinesOff() { for (int l = 0; l < kLines; ++l) lineOff(l); }
    // Every note to the ALSA port goes through here (tests watch it).
#ifdef SIXTEEN04_DESKTOP
    void portNote(bool on, int ch, int note, int vel) { if (noteOut_) noteOut_(on, ch, note, vel); if (noteTap_) noteTap_(on, note, vel); }
#else
    void portNote(bool on, int ch, int note, int vel)
    {   // timed: the worst send per 5 s goes to the CPU log (review 2026-12-08: is the ALSA write on the audio thread slow?)
        const auto t0 = std::chrono::steady_clock::now();
        port_.note(on, ch, note, vel);
        atomicMax(midiMaxUs_, (int)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count());
        midiSends_.fetch_add(1, std::memory_order_relaxed);
        if (noteTap_) noteTap_(on, note, vel);
    }
#endif
    void clearHeld() { for (auto& h : held_) h = 0; heldCount_ = 0; }
    // every voice the pads own lets go (a pad's key-up, all-notes-off, the pad voice moving to another bus)
    void releasePad()
    {
        for (int b = 0; b < kBuses; ++b)
            if (voiceOwner_[b] == kPadOwner) { voices_[b].env.noteOff(); voices_[b].fenv.noteOff(); voiceOwner_[b] = kNoOwner; }
        padNote_ = -1;
    }
    // MIDI-in trace for the log: P key press, r key release, A all-notes-off.
    // Audio thread writes a ring; the worker reads it (a torn entry only garbles one log line).
    struct Ev { char kind; unsigned char note, vel, held; long long frame; };
    void trace(char kind, int note, int vel)
    { evs_[evHead_ & 63] = { kind, (unsigned char)note, (unsigned char)vel, (unsigned char)std::min(heldCount_.load(), 255), frames_ }; evHead_.fetch_add(1); }

    // --- built-in voices: one per bus ---------------------------------------------
    struct Voice
    {
        sixteen04::Env env, fenv;
        sixteen04::ShapeOsc osc[kMaxStack], oscB[kMaxStack]; sixteen04::NoiseColour ncol; mpc::dsp::WhiteNoise noise;
        float cur = 60.0f, target = 60.0f, vel = 0.8f;
        bool accent = false;
        float lvlS = 1.0f, vcaS = 0.0f;                     // LEVEL and a patched VCA input, slewed (renderChunk)
        float runG = 1.0f;                                  // a free-fed VCA's gate: closes on STOP (renderChunk)
        mpc::dsp::Biquad eqLo, eqHi;
        mpc::dsp::Biquad eqLoR, eqHiR;                     // the right side, used when the stack is spread
        // a filter per stack voice (like a polysynth in unison), and what ANALOG scales: each voice's fixed
        // "component tolerance" (-1..1: tuning, cutoff, level; set once per bus, like voice cards) and its slow drift
        StackFilter sf; sixteen04::SvfBank<kMaxStack> lowCut;   // the low cut per stack voice
        float tolSemi[kMaxStack] = {}, tolCut[kMaxStack] = {}, tolLvl[kMaxStack] = {};
        float drift[kMaxStack] = {}, driftTo[kMaxStack] = {}; int driftLeft[kMaxStack] = {};
    };
    float vset(int b, int k) const { return get(kBusVoice0 + b * kVP + k); }   // bus b's voice setting k (plain)

    // Mono per bus: a new note retriggers that bus's ADSR from its current level; glide slides the pitch.
    void voiceOn(int b, int note, int vel, bool accent = false)
    {
        Voice& v = voices_[b];
        v.target = (float)note;
        if (vset(b, kIdxGlide) <= 0.0f || !v.env.isActive()) v.cur = v.target;
        v.vel = (float)vel / 127.0f;
        v.accent = accent;
        // a fresh note (Eugene 2026-12-06: "avoid cancellations"): wave A and wave B of a voice always share a phase
        // (BLEND is a crossfade, never a comb). Without DETUNE every voice starts together - INTERVAL stacks line up
        // like one instrument; with DETUNE each voice starts at a random phase, like free-running analog oscillators
        // (no loud burst at the start: they drift anyway). Not evenly spread (the golden-ratio offsets used before
        // were close to even, and evenly spaced saws cancel their low harmonics: a hollow start, then a slow swell -
        // up to -16 dB at the onset and 30 dB of swing with 8 voices; "severe phase issues", 2026-12-06).
        if (!v.env.isActive())
        {
            const bool together = get(kStack0 + b * kSP + kStDetune) < 0.5f && get(kAnalog0 + b) < 0.5f;   // ANALOG: free-running
            for (int k = 0; k < kMaxStack; ++k)
            {
                phRng_ = phRng_ * 1664525u + 1013904223u;                // its own generator: the sequencer's RND stays put
                const float ph = together ? 0.0f : (float)(phRng_ >> 8) / 16777216.0f;
                v.osc[k].resetPhase(ph); v.oscB[k].resetPhase(ph);
            }
        }
        v.env.noteOn(); v.fenv.noteOn();
        if (getBool(kLfo0 + b * kLP + kLfoRetrig)) { lfoPh_[b] = 0.0; lfoSh_[b] = rndBi(); }
    }
    // Audio: zero the outputs, then render in chunks (the send buffers hold kChunk frames).
    // Steps inside the block (sample-accurate): the block start was handled in process(); later boundaries and
    // note ends split the render, so short lengths (down to 1/128) play every step on time, not one per block.
    // A boundary on a bar line waits for the next block start, as before 0.3.0: a loop end is a bar line and the
    // host only wraps at a block start (firing it mid-block would play the downbeat twice, Live III 2026-12-04).
    double frameOf(double b, int n) const { return std::ceil((b - segPpq_) / segBlk_ * (double)n - 1e-6); }
    bool onBar(double b) const { const double r = std::fmod(b + 1e-7, barBeats_); return r < 2e-7; }
    int nextEvent(int done, int n) const
    {
        int best = n;
        for (int l = 0; l < kLines; ++l)
        {
            if (!plan_.active[l]) continue;
            const Line& L = lines_[l];
            const double len = lineLen(l);
            const double nb = (std::floor(L.sentTo / len + 1e-9) + 1.0) * len;     // its next boundary
            if (!onBar(nb) && (cycleEnd_ < 0.0 || nb < cycleEnd_ - 1e-9))
            { const double f = frameOf(nb, n); if (f > done && f < best) best = (int)f; }
            if (L.note >= 0 && L.offPpq < 1e29) { const double f = frameOf(L.offPpq, n); if (f > done && f < best) best = (int)f; }
        }
        return best;
    }
    void stepAt(int f, int n)
    {
        noteFrame_ = f;                                       // notes sent from here sit at frame f of the block
        const double ppq = segPpq_ + segBlk_ * (double)f / (double)n;
        for (int l = 0; l < kLines; ++l)
        {
            if (!plan_.active[l]) continue;
            Line& L = lines_[l];
            const double len = lineLen(l);
            const long long k = (long long)std::floor(ppq / len + 1e-9);
            if ((double)k * len > L.sentTo && !onBar((double)k * len) && (cycleEnd_ < 0.0 || (double)k * len < cycleEnd_ - 1e-9))
            {
                doStep(l);
                L.offPpq = (double)k * len + len * (double)gatePct() / 100.0;
                L.sentTo = (double)k * len;
                L.lastBound = L.sentTo;
            }
            if (L.note >= 0 && ppq + 1e-9 >= L.offPpq && !tieNext(l)) lineOff(l);
        }
    }
    void renderVoice(mpc::ProcessContext& ctx, bool playing)
    {
        const int n = ctx.numFrames;
        for (int c = 0; c < ctx.numOutputs; ++c) if (float* o = ctx.outputs[c]) for (int i = 0; i < n; ++i) o[i] = 0.0f;
        int done = 0;
        while (done < n)
        {
            const int end = (playing && segBlk_ > 0.0) ? nextEvent(done, n) : n;
            for (int off = done; off < end; off += kChunk) renderChunk(ctx, off, std::min(kChunk, end - off));
            done = end;
            if (done < n) stepAt(done, n);
        }
    }
    void renderChunk(mpc::ProcessContext& ctx, int off, int n)
    {
        // output channel c from this chunk's first frame, or nullptr if the host gave none
        auto out = [&](int c) -> float* { return c < ctx.numOutputs && ctx.outputs[c] ? ctx.outputs[c] + off : nullptr; };
        const float vol = get(kVolume);
        const bool separate = getInt(kOutMode) == 1;
        const bool internal = getInt(kFxMode) == 0;               // sends feed the built-in effects, not pairs 9-12
        if (internal) for (auto& sb : send_) std::fill(sb.begin(), sb.begin() + n, 0.0f);
        // PATCH: every source for this chunk (the envelopes run here, so any bus's envelope can feed any IN), then
        // what feeds each IN. Untouched, VCA b = AMP ENV b and CUTOFF b = FILTER ENV b: the voice as before.
        bool wasOn[kBuses][2];
        for (int b = 0; b < kBuses; ++b) { wasOn[b][0] = voices_[b].env.isActive(); wasOn[b][1] = voices_[b].fenv.isActive(); }
        Routes& R = routes_; buildRoutes(R);
        chunkVoices_ = 0;
        computeSources(off, n);
        auto sum = [&](int d, int i) { float a = 0.0f; for (int q = 0; q < R.n[d]; ++q) a += src_[R.src[d][q]][i] * R.dep[d][q]; return a; };
        float volMod[kChunk];
        // LEVEL / VOLUME / a cable into a VCA move like an analog VCA: a 2 ms slew (2026-12-06, Dream Wings' bass
        // "clipped": LFO 3, a rising saw on LEVEL 3, dropped the sine bass by 60 % within one sample on every beat)
        const float slewK = 1.0f - std::exp(-1.0f / (0.002f * sr_));
        for (int i = 0; i < n; ++i)
        {
            const float t = R.n[kDVolume] ? std::min(2.0f, std::max(0.0f, 1.0f + sum(kDVolume, i))) : 1.0f;
            volS_ += (t - volS_) * slewK; volMod[i] = volS_;
        }
        for (int b = 0; b < kBuses; ++b)
        {
            Voice& v = voices_[b];
            // Like a semi-modular: VCA and CUTOFF keep their own envelope behind the jack until something actually
            // arrives (a cable, or a normal switched to N / H). So the all-T INIT sounds like the plain voice.
            const bool vcaJack = R.n[kDVca + b] > 0, cutJack = R.n[kDCut + b] > 0;
            // A VCA held open by a free-running source (an LFO, RANDOM ... in its jack) plays while the song plays or a
            // pad holds this bus; on STOP it fades out in 10 ms (2026-12-06: LFO 2 -> VCA 3 kept Dream Wings' bass
            // pulsing with the MPC / DAW stopped). Envelopes in the jack behave as always (they release).
            const bool running = wasPlaying_ || voiceOwner_[b] == kPadOwner;
            bool live = !vcaJack ? wasOn[b][0] : false, freeFed = false;
            for (int q = 0; vcaJack && q < R.n[kDVca + b]; ++q)
            {
                const int sq = R.src[kDVca + b][q];
                if (sq < 16) live = live || wasOn[sq / 2][sq % 2];
                else freeFed = true;
            }
            if (freeFed && (running || v.runG > 1e-4f)) live = true;
            if (!vcaJack || !freeFed) v.runG = 1.0f;              // (nothing free in the jack: no gate)
            else if (!live) v.runG = 0.0f;
            if (!live) continue;                                  // VCA closed: silent voices cost nothing
            const float runTo = (vcaJack && freeFed && !running) ? 0.0f : 1.0f, gateK = 1.0f - std::exp(-1.0f / (0.01f * sr_));
            const float* ownAmp = src_[2 * b]; const float* ownFe = src_[2 * b + 1];
            const float shapeKnob = get(kShape0 + b) / 100.0f;
            float p[kVP]; for (int k = 0; k < kVP; ++k) p[k] = vset(b, k);
            auto st = [&](int k) { return get(kStack0 + b * kSP + k); };
            const float detune = st(kStDetune), interval = std::round(st(kStInterval));
            // VOICES on one pitch (no DETUNE, no INTERVAL) are copies: render one (2026-12-06: they combed, up to -17 dB)
            // ANALOG (2026-12-06, "borrow from the analog world" - a UB-Xa in unison): 0 = the clean stack; up from there
            // every voice gets its own small tuning / cutoff / level offset and a slow random drift, the stack sums
            // louder and the sum saturates softly. With ANALOG up, voices on one pitch are no longer copies.
            const float analog = get(kAnalog0 + b) / 100.0f;
            const int nv = detune < 0.5f && interval == 0.0f && analog < 0.005f ? 1 : std::max(1, std::min(voiceCap(), (int)std::lround(st(kStVoices))));
            chunkVoices_ += nv;
            const float blend = st(kStBlend) / 100.0f;
            const int wave = (int)std::lround(p[kIdxWave]), waveB = (int)std::lround(st(kStBlendWave));
            const bool noiseA = wave == 5, noiseB = waveB == 5, useB = blend > 0.001f;
            // level: 1 / sqrt(N) keeps a clean stack at one voice's level; ANALOG lets it grow (to N^-1/4: 16 voices +6 dB)
            const float wA = 1.0f - blend, wB = blend, stackGain = std::pow((float)nv, -0.5f + 0.25f * analog);
            float lvlK[kMaxStack];                        // each voice's level into its filter (ANALOG: +-1 dB at 100 %)
            for (int k = 0; k < nv; ++k) lvlK[k] = stackGain * (1.0f + 0.12f * analog * v.tolLvl[k]);
            const float driftK = 1.0f - std::exp(-16.0f / (0.35f * sr_));   // drift glides (16-sample ticks)
            const float satD = 1.0f + 2.0f * analog;      // the sum's soft saturation (none at 0)
            float offs[kMaxStack];                        // each voice's pitch offset in semitones
            // stereo: equal-power pan per voice, scaled so a centred voice gives 1 / 1 (= the old mono level)
            const float spreadS = get(kSpread0 + b) / 100.0f;
            const bool stereo = nv > 1 && spreadS > 0.001f;
            float gL[kMaxStack], gR[kMaxStack];
            for (int k = 0; k < nv; ++k)
            {
                const float th = (stackPan(k, nv, spreadS) + 1.0f) * 0.78539816f;
                gL[k] = 1.41421356f * std::cos(th); gR[k] = 1.41421356f * std::sin(th);
            }
            for (int k = 0; k < nv; ++k)
            {
                const float spread = nv > 1 ? ((float)k / (float)(nv - 1)) * 2.0f - 1.0f : 0.0f;   // -1 .. +1
                offs[k] = (float)k * interval + spread * detune * 0.005f;                          // DETUNE = total cents
            }
            const float glideK = p[kIdxGlide] <= 0.0f ? 1.0f : 1.0f - std::exp(-1.0f / (p[kIdxGlide] * 0.001f * sr_));
            const float cutoff = cutoffHz(p[kIdxCutoff]), resKnob = p[kIdxRes] / 100.0f, envAmt = p[kIdxEnvAmt] / 100.0f;
            float shapeNow = shapeKnob, levelNow = 1.0f;
            const float keyTrack = p[kIdxKeyTrk] / 100.0f, velFilt = p[kIdxVelFilt] / 100.0f;
            // ACCENT (303-style): louder, and the envelope opens the filter further (a sweep on every accent)
            const float acc = v.accent ? p[kIdxAccent] / 100.0f : 0.0f;
            const float gain = (0.25f + 0.75f * std::pow(v.vel, 1.3f)) * (1.0f + 0.9f * acc) * (p[kIdxLevel] / 100.0f) * vol * 0.5f;
            // MODE (Eugene 2026-12-06): one fader, LP 0 % -> BP 50 % -> HP 100 %. Two stages, always in the same order:
            // a low cut (its edge climbs from 10 Hz to the cutoff over the lower half) and the main low-pass (its edge
            // rises from the cutoff to 20 kHz over the upper half). Resonance sits on whichever edge is at the cutoff,
            // shared across the middle so the sweep never jumps.
            const float modeKnob = p[kIdxMode] / 100.0f;
            float modeNow = modeKnob;
            const bool modeJack = R.n[kDMode + b] > 0;
            const float drv = 1.0f + 9.0f * p[kIdxDrive] / 100.0f;
            v.lowCut.setDrive(drv);
            v.sf.setDrive(1.0f);
            using FM = mpc::dsp::SVF::Mode;
            const bool eq = std::fabs(p[kIdxEqLow]) > 0.05f || std::fabs(p[kIdxEqHigh]) > 0.05f;
            if (eq)
            {
                v.eqLo.setCoeffs(mpc::dsp::BiquadCoeffs::lowShelf(sr_, 200.0f, 0.7071f, p[kIdxEqLow]));
                v.eqHi.setCoeffs(mpc::dsp::BiquadCoeffs::highShelf(sr_, 4000.0f, 0.7071f, p[kIdxEqHigh]));
                v.eqLoR.setCoeffs(mpc::dsp::BiquadCoeffs::lowShelf(sr_, 200.0f, 0.7071f, p[kIdxEqLow]));
                v.eqHiR.setCoeffs(mpc::dsp::BiquadCoeffs::highShelf(sr_, 4000.0f, 0.7071f, p[kIdxEqHigh]));
            }
            const int pair = separate ? b : 0;                    // its dry output pair
            float* dL = out(2 * pair); float* dR = out(2 * pair + 1);
            float* sL[4]; float* sR[4]; float sAmt[4];
            for (int q = 0; q < 4; ++q)
            {
                sL[q] = internal ? nullptr : out(2 * (8 + q)); sR[q] = internal ? nullptr : out(2 * (8 + q) + 1);
                sAmt[q] = p[kIdxSend1 + q] / 100.0f;
            }
            for (int i = 0; i < n; ++i)
            {
                v.cur += (v.target - v.cur) * glideK;
                const float vca = vcaJack ? sum(kDVca + b, i) : ownAmp[i];                  // the VCA's input
                if ((i & 15) == 0)                                // pitch, shape, cutoff, level every 16 samples
                {
                    const float pm = sum(kDPitch + b, i) * 12.0f;                               // PITCH: 1.0 = an octave
                    const float fe = cutJack ? sum(kDCut + b, i) : ownFe[i];                    // CUTOFF
                    shapeNow = std::min(1.0f, std::max(0.0f, shapeKnob + sum(kDShape + b, i)));
                    levelNow = std::min(2.0f, std::max(0.0f, 1.0f + sum(kDLevel + b, i)));
                    for (int k = 0; k < nv; ++k)
                    {
                        // drift: each oscillator wanders to a new random spot every 0.3-1.5 s (+-6 cents at 100 %),
                        // on top of its fixed tuning offset (+-4 cents): beats never repeat, nothing cancels for long
                        if (--v.driftLeft[k] <= 0)
                        {
                            phRng_ = phRng_ * 1664525u + 1013904223u; v.driftTo[k] = (float)(phRng_ >> 8) / 8388608.0f - 1.0f;
                            phRng_ = phRng_ * 1664525u + 1013904223u; v.driftLeft[k] = (int)((0.3f + 1.2f * (float)(phRng_ >> 8) / 16777216.0f) * sr_ / 16.0f);
                        }
                        v.drift[k] += (v.driftTo[k] - v.drift[k]) * driftK;
                        const float hz = mpc::noteToHz(v.cur + offs[k] + pm + analog * (0.04f * v.tolSemi[k] + 0.06f * v.drift[k]));
                        v.osc[k].setFrequency(hz); v.osc[k].set(wave, shapeNow);
                        if (useB) { v.oscB[k].setFrequency(hz); v.oscB[k].set(waveB, shapeNow); }
                    }
                    const float res = std::min(1.0f, std::max(0.0f, resKnob + sum(kDReso + b, i)));
                    if (modeJack) modeNow = std::min(1.0f, std::max(0.0f, modeKnob + sum(kDMode + b, i)));
                    const float oct = envAmt * 5.0f * fe + acc * 2.5f * ownFe[i] + keyTrack * (v.cur - 60.0f) / 12.0f + velFilt * 2.0f * (v.vel - 0.6f);
                    float fc = cutoff * std::exp2(oct);
                    fc = fc < 20.0f ? 20.0f : (fc > 18000.0f ? 18000.0f : fc);
                    const float lo = modeNow <= 0.0f ? 10.0f : modeNow < 0.5f ? std::pow(10.0f, 1.0f - 2.0f * modeNow) * std::pow(fc, 2.0f * modeNow) : fc;
                    const float hi = modeNow >= 1.0f ? 20000.0f : modeNow > 0.5f ? std::pow(fc, 2.0f - 2.0f * modeNow) * std::pow(20000.0f, 2.0f * modeNow - 1.0f) : fc;
                    const float w = std::min(1.0f, std::max(0.0f, (modeNow - 0.4f) / 0.2f));   // resonance: main -> low cut
                    const float rLo = sixteen04::svfResonance(res * w, lo), rHi = sixteen04::svfResonance(res * (1.0f - w), hi);
#ifdef SIXTEEN04_HQ
                    v.sf.setModel(hq() ? getInt(kFModel0 + b) : 0);   // ECO: the plain filter whatever the model says
#endif
                    v.lowCut.setSame(nv, lo, rLo);                // the low cut: one edge for every voice
                    if (analog < 0.005f) v.sf.setSame(nv, std::min(0.45f * sr_, hi), rHi, res * (1.0f - w));   // (exp2(0) = 1)
                    else
                        for (int k = 0; k < nv; ++k)              // each voice its own filter (ANALOG: cutoff +-0.12 oct)
                            v.sf.set(k, std::min(0.45f * sr_, hi * std::exp2(0.12f * analog * v.tolCut[k])), rHi, res * (1.0f - w));
                }
                // the VCA (after the 16-sample update above, so LEVEL is current - it used to read 1.0 on each
                // chunk's first sample); a cable into it and LEVEL slew, the voice's own envelope does not
                float vin = std::min(2.0f, std::max(0.0f, vca));
                if (vcaJack) { v.vcaS += (vin - v.vcaS) * slewK; vin = v.vcaS; } else v.vcaS = vin;
                v.lvlS += (levelNow - v.lvlS) * slewK;
                v.runG += (runTo - v.runG) * gateK;
                const float e = vin * volMod[i] * v.lvlS * v.runG;
                // every voice through its own low cut and main filter, then panned (one shared noise, split evenly)
                const float nz = (noiseA || (useB && noiseB)) ? v.ncol.process(v.noise.process(), shapeNow) * ((noiseA ? wA : 0.0f) + (useB && noiseB ? wB : 0.0f)) / (float)nv : 0.0f;
                float xs[kMaxStack];
                for (int k = 0; k < nv; ++k)
                {
                    float o = 0.0f;
                    if (!noiseA) o += wA * v.osc[k].process();
                    if (useB && !noiseB) o += wB * v.oscB[k].process();
                    xs[k] = o * lvlK[k] + nz;
                }
                v.lowCut.highpass(xs, nv);
                v.sf.process(xs, nv, FM::Lowpass);
                float x = 0.0f, xr = 0.0f;
                if (stereo) for (int k = 0; k < nv; ++k) { x += xs[k] * gL[k]; xr += xs[k] * gR[k]; }
                else { for (int k = 0; k < nv; ++k) x += xs[k]; xr = x; }
                if (eq) { x = v.eqHi.process(v.eqLo.process(x)); if (stereo) xr = v.eqHiR.process(v.eqLoR.process(xr)); else xr = x; }
                x *= e * gain; xr *= e * gain;
                if (analog > 0.005f) { x = std::tanh(satD * x) / satD; xr = stereo ? std::tanh(satD * xr) / satD : x; }   // the mixer / VCAs pile up
                if (dL) dL[i] += x;
                if (dR) dR[i] += xr;
                for (int q = 0; q < 4; ++q)
                    if (sAmt[q] > 0.0f)
                    {
                        if (internal) send_[q][(size_t)i] += 0.5f * (x + xr) * sAmt[q];   // built-in FX take mono
                        else { if (sL[q]) sL[q][i] += x * sAmt[q]; if (sR[q]) sR[q][i] += xr * sAmt[q]; }
                    }
            }
        }
        if (internal) renderFx(out(0), out(1), n, R);
    }
    // The four send effects, returned into the main pair (pair 1). Each runs only while its return is up.
    void renderFx(float* L, float* R, int n, const Routes& rt)
    {
        static const double kDelayBeats[6] = { 0.25, 0.5, 0.75, 1.0, 1.5, 2.0 };
        const float ret[4] = { get(kDrvRet) / 100.0f, get(kChRet) / 100.0f, get(kDlRet) / 100.0f, get(kRvRet) / 100.0f };
        // DRIVE / CHORUS / DLY FB / REV SIZE jacks: added to the knob, once per chunk (mid-chunk value)
        auto mod = [&](int d, float knob, float hi) {
            float v = knob; for (int q = 0; q < rt.n[d]; ++q) v += src_[rt.src[d][q]][n / 2] * rt.dep[d][q];
            return std::min(hi, std::max(0.0f, v)); };
        drive_.set(mod(kDDrive, get(kDrvAmt) / 100.0f, 1.0f), get(kDrvTone) / 100.0f, get(kDrvLowCut) / 100.0f);
        chorus_.set(get(kChRate), mod(kDChorus, get(kChDepth) / 100.0f, 1.0f), get(kChDelay) / 100.0f);
        const int dt = getInt(kDlTime);
        const bool dlFree = getInt(kDlSync) == 1;
        if (dlFree)          // FREE: our own ping-pong on every platform (exact short taps: a comb / resonator)
        {
            // FEEDBACK = how long it rings: below 20 ms it is the feedback per 40 ms (one echo pair at 20 ms), so a 2 ms
            // comb rings as long as a 20 ms echo instead of dying 10 times faster (the gain per pass rises towards 1).
            const float ms = dlFreeMs(get(kDlFree)), fb = mod(kDDlyFb, get(kDlFb) / 100.0f, 0.97f);
            const float g = ms < 20.0f ? std::min(0.998f, std::pow(fb, ms / 20.0f)) : fb;
            comb_.set(ms * 0.001f, g, get(kDlTone) / 100.0f);
            if (!combWas_) comb_.reset();
        }
        combWas_ = dlFree;
        const bool hqFx = hq();
        if (!hqFx && !dlFree)    // ECO, SYNC: our own ping-pong at the note length
        {
            comb_.set((float)(kDelayBeats[dt < 0 ? 0 : (dt > 5 ? 5 : dt)] * 60.0 / bpm_), mod(kDDlyFb, get(kDlFb) / 100.0f, 0.95f), get(kDlTone) / 100.0f);
            if (ecoFxWas_ != 1) comb_.reset();
        }
        if (hqFx != (ecoFxWas_ == 0)) { delay_.reset(); reverb_.reset(); reverbEco_.reset(); }   // a switch starts clean
        ecoFxWas_ = hqFx ? 0 : 1;
        const bool ownDelay = dlFree || !hqFx;
        if (!ownDelay) delay_.set((float)(kDelayBeats[dt < 0 ? 0 : (dt > 5 ? 5 : dt)] * 60.0 / bpm_), mod(kDDlyFb, get(kDlFb) / 100.0f, 0.95f), get(kDlTone) / 100.0f);
        if (hqFx) reverb_.set(mod(kDRevSize, get(kRvSize) / 100.0f, 1.0f), get(kRvDamp) / 100.0f, get(kRvPre));
        else reverbEco_.set(mod(kDRevSize, get(kRvSize) / 100.0f, 1.0f), get(kRvDamp) / 100.0f, get(kRvPre));
        // One effect at a time, summed in the same order as before. An effect sleeps once its input has been silent and its
        // output below -120 dB for 8 s (longer than any delay time, so no echo is cut), and wakes with the next sound
        // (review 2026-12-08: the effects ran on silence, most of the idle CPU).
        float lb[kChunk], rb[kChunk];
        std::fill(lb, lb + n, 0.0f); std::fill(rb, rb + n, 0.0f);
        const int sleepAfter = (int)(8.0f * sr_);
        for (int q = 0; q < 4; ++q)
        {
            if (ret[q] <= 0.0f) { fxQuiet_[q] = 0; continue; }
            const float* in = send_[q].data();
            bool silentIn = true; for (int i = 0; i < n; ++i) if (in[i] != 0.0f) { silentIn = false; break; }
            if (silentIn && fxQuiet_[q] >= sleepAfter) continue;  // asleep
            float peak = 0.0f, a, b;
            for (int i = 0; i < n; ++i)
            {
                switch (q)
                {
                    case 0: a = b = drive_.process(in[i]); break;
                    case 1: chorus_.process(in[i], a, b); break;
                    case 2: if (ownDelay) comb_.process(in[i], a, b); else delay_.process(in[i], a, b); break;
                    default: if (hqFx) reverb_.process(in[i], a, b); else reverbEco_.process(in[i], a, b); break;
                }
                if (q == 0) { const float y = a * ret[0]; lb[i] += y; rb[i] += y; }
                else { lb[i] += a * ret[q]; rb[i] += b * ret[q]; }
                peak = std::max(peak, std::max(std::fabs(a), std::fabs(b)));
            }
            fxQuiet_[q] = silentIn && peak < 1e-6f ? fxQuiet_[q] + n : 0;
        }
        for (int i = 0; i < n; ++i) { if (L) L[i] += lb[i]; if (R) R[i] += rb[i]; }
    }

    // --- PATCH: sources, routing ---------------------------------------------
    float rndBi() { return (float)(rnd() & 0xFFFF) / 32767.5f - 1.0f; }
    // What feeds IN k: its cable; else its own OUT k through the switch (N: unless either jack holds a cable;
    // H: unless the IN does; T: never). -1 = nothing. Rows 3-4 have no sources yet.
    void route(int* eff) const
    {
        bool outBusy[kJacks] = {};
        for (int k = 0; k < kJacks; ++k) { const int c = getInt(kCable0 + k); if (c >= 0 && c < kJacks) outBusy[c] = true; }
        for (int k = 0; k < kJacks; ++k)
        {
            const int c = getInt(kCable0 + k), m = getInt(kColMode0 + k);
            int s = c >= 0 ? c : (m == kModeT || (m == kModeN && outBusy[k])) ? -1 : k;
            eff[k] = s < kLiveJacks ? s : -1;
        }
    }
    int effSrc(int in) const { int e[kJacks]; route(e); return e[in]; }
    // Per destination: which sources reach it (through the IN jacks with that role) and at what depth.
    void buildRoutes(Routes& r) const
    {
        for (int d = 0; d < kInRoles; ++d) { r.n[d] = 0; r.jack[d] = false; }
        for (bool& u : r.used) u = false;
        int eff[kJacks]; route(eff);
        for (int k = 0; k < kLiveJacks; ++k)
        {
            const int d = getInt(kInRole0 + k);
            if (d < 0 || d >= kInRoles) continue;
            r.jack[d] = true;
            if (eff[k] < 0 || r.n[d] >= kMaxFeeds) continue;
            const int s = getInt(kOutRole0 + eff[k]);
            if (s < 0 || s >= kOutRoles) continue;
            r.src[d][r.n[d]] = s; r.dep[d][r.n[d]] = get(kDepth0 + k) / 100.0f; ++r.n[d]; r.used[s] = true;
        }
    }
    // A note-time destination (TRANSP / GATE / HUMANIZE): the sum of its sources' latest values x DEPTH.
    float noteMod(int d) const
    {
        // only destination d, the same rules as buildRoutes() (review 2026-12-08: a whole 7 KB Routes table on the
        // audio thread's stack, three times a step)
        int eff[kJacks]; route(eff);
        float a = 0.0f; int n = 0;
        for (int k = 0; k < kLiveJacks && n < kMaxFeeds; ++k)
        {
            if (getInt(kInRole0 + k) != d || eff[k] < 0) continue;
            const int s = getInt(kOutRole0 + eff[k]);
            if (s < 0 || s >= kOutRoles) continue;
            a += srcNow_[s] * (get(kDepth0 + k) / 100.0f); ++n;
        }
        return a;
    }
    std::string colName(bool out, int k) const { return out ? outRoleName(getInt(kOutRole0 + k)) : inRoleName(getInt(kInRole0 + k)); }
    float gatePct() const { return std::min(100.0f, std::max(5.0f, get(kGate) + noteMod(kDGate) * 100.0f)); }
    void computeSources(int off, int n)
    {
        const double bpm = bpm_ > 1.0 ? bpm_ : 120.0, beatsPerSample = bpm / (60.0 * (double)sr_);
        const double ppq0 = renderPlaying_ ? renderPpq_ + (double)off * beatsPerSample : -1.0;
        for (int b = 0; b < kBuses; ++b)                          // envelopes (sample-accurate: they also drive the VCAs)
        {
            Voice& v = voices_[b];
            const float sus = vset(b, kIdxSustain) / 100.0f;      // amp SUSTAIN: even in dB (50 % = -12 dB, 75 % = -5 dB)
            v.env.set(vset(b, kIdxAttack), sixteen04::faderMs(vset(b, kIdxDecay)), sus * sus, sixteen04::faderMs(vset(b, kIdxRelease)));
            auto fe = [&](int k) { return get(kFEnv0 + b * kFEP + k); };
            v.fenv.set(fe(kFeAtk), sixteen04::faderMs(fe(kFeDec)), fe(kFeSus) / 100.0f, sixteen04::faderMs(fe(kFeRel)));
            float* a = src_[2 * b]; float* f = src_[2 * b + 1];
            if (v.env.isActive()) for (int i = 0; i < n; ++i) a[i] = v.env.process();   // idle: process() returns its level
            else std::fill(a, a + n, v.env.level());
            if (v.fenv.isActive()) for (int i = 0; i < n; ++i) f[i] = v.fenv.process();
            else std::fill(f, f + n, v.fenv.level());
        }
        for (int b = 0; b < kBuses; ++b)                          // LFOs
        {
            const int shape = getInt(kLfo0 + b * kLP + kLfoShape), sync = getInt(kLfo0 + b * kLP + kLfoSync);
            const bool retrig = getBool(kLfo0 + b * kLP + kLfoRetrig);
            const double beats = sync > 0 && sync < 11 ? kLfoBeats[sync] : 0.0;
            double inc = beats > 0.0 ? beatsPerSample / beats : (double)get(kLfo0 + b * kLP + kLfoRate) / (double)sr_;
            {   // LFO RATE jack: +-4 octaves of rate at 100 % (latest source values)
                float m = 0.0f; for (int q = 0; q < routes_.n[kDLfoRate + b]; ++q) m += srcNow_[routes_.src[kDLfoRate + b][q]] * routes_.dep[kDLfoRate + b][q];
                if (m != 0.0f) inc *= std::exp2(std::min(4.0f, std::max(-4.0f, 4.0f * m)));
            }
            if (beats > 0.0 && ppq0 >= 0.0 && !retrig)            // synced and playing: locked to the song position
            {
                const double ph = std::fmod(ppq0 / beats, 1.0);
                if (ph < lfoPh_[b] && lfoPh_[b] - ph < 0.5) lfoSh_[b] = rndBi();   // (wrapped while re-locking)
                lfoPh_[b] = ph < 0.0 ? ph + 1.0 : ph;
            }
            float* o = src_[16 + b];
            if (!routes_.used[16 + b])                            // no cable reads it: keep its phase, skip the samples
            {
                for (int i = 0; i < n; ++i) { lfoPh_[b] += inc; if (lfoPh_[b] >= 1.0) { lfoPh_[b] -= std::floor(lfoPh_[b]); lfoSh_[b] = rndBi(); } }
                std::fill(o, o + n, 0.0f);
                continue;
            }
            for (int i = 0; i < n; ++i)
            {
                const float x = (float)lfoPh_[b];
                switch (shape)
                {
                    case 0: o[i] = std::sin(6.2831853f * x); break;
                    case 1: o[i] = x < 0.5f ? 4.0f * x - 1.0f : 3.0f - 4.0f * x; break;
                    case 2: o[i] = 2.0f * x - 1.0f; break;
                    case 3: o[i] = 1.0f - 2.0f * x; break;
                    case 4: o[i] = x < 0.5f ? 1.0f : -1.0f; break;
                    default: o[i] = lfoSh_[b]; break;
                }
                lfoPh_[b] += inc;
                if (lfoPh_[b] >= 1.0) { lfoPh_[b] -= std::floor(lfoPh_[b]); lfoSh_[b] = rndBi(); }
            }
        }
        const double sixteenth = 0.25;
        std::fill(src_[kOutPadNote], src_[kOutPadNote] + n, padCv_); std::fill(src_[kOutPadVel], src_[kOutPadVel] + n, padVel_);
        std::fill(src_[kOutPressure], src_[kOutPressure] + n, pressure_);
        if (routes_.used[kOutNoise]) for (int i = 0; i < n; ++i) src_[kOutNoise][i] = rndBi();
        else std::fill(src_[kOutNoise], src_[kOutNoise] + n, 0.0f);
        const bool noiseUsed = routes_.used[kOutNoise];   // (unused: rnd() still steps once a sample, keeping every other random value)
        const bool clocks = routes_.used[kOutRandom] || routes_.used[kOutBeat] || routes_.used[kOutBar] || routes_.used[kOutPlaying];
        if (!clocks)                                              // nothing reads RANDOM / BEAT / BAR / PLAYING
        {
            for (int i = 0; i < n; ++i)                           // only the RANDOM clock (its draws share the generator)
            {
                if (!noiseUsed) (void)rnd();
                long long tick;
                if (ppq0 >= 0.0) tick = (long long)std::floor((ppq0 + (double)i * beatsPerSample) / sixteenth);
                else { freeBeats_ += beatsPerSample; tick = (long long)std::floor(freeBeats_ / sixteenth); }
                if (tick != randTick_) { randTick_ = tick; randVal_ = rndBi(); }
            }
            for (int k : { (int)kOutRandom, (int)kOutBeat, (int)kOutBar, (int)kOutPlaying }) std::fill(src_[k], src_[k] + n, 0.0f);
        }
        for (int i = 0; clocks && i < n; ++i)
        {
            if (!noiseUsed) (void)rnd();
            const double q = ppq0 >= 0.0 ? ppq0 + (double)i * beatsPerSample : -1.0;
            long long tick;                                       // RANDOM: a new value every 1/16 (free-running when stopped)
            if (q >= 0.0) tick = (long long)std::floor(q / sixteenth);
            else { freeBeats_ += beatsPerSample; tick = (long long)std::floor(freeBeats_ / sixteenth); }
            if (tick != randTick_) { randTick_ = tick; randVal_ = rndBi(); }
            src_[kOutRandom][i] = randVal_;
            src_[kOutBeat][i] = q >= 0.0 && std::fmod(q, 1.0) < 0.5 ? 1.0f : 0.0f;
            src_[kOutBar][i] = q >= 0.0 && std::fmod(q, barBeats_) < 0.5 ? 1.0f : 0.0f;
            src_[kOutPlaying][i] = q >= 0.0 ? 1.0f : 0.0f;
        }
        for (int b = 0; b < kBuses; ++b)                          // GATE b / NOTE b
        {
            const float g = voiceOwner_[b] != kNoOwner ? 1.0f : 0.0f, nt = (voices_[b].target - 60.0f) / 12.0f;
            std::fill(src_[64 + b], src_[64 + b] + n, g); std::fill(src_[72 + b], src_[72 + b] + n, nt);
        }
        for (int k = 0; k < kOutRoles; ++k) srcNow_[k] = src_[k][n - 1];
    }

    // --- PATCH: the jacks (host / UI thread). Every write here is "quiet": it does not re-enter parameterChanged.
    static bool& tlQuiet() { static thread_local bool q = false; return q; }
    void psetq(int i, float v) { tlQuiet() = true; set(i, v); tlQuiet() = false; }
    int cableOf(int in) const { return getInt(kCable0 + in); }
    int cableFrom(int out) const { for (int k = 0; k < kJacks; ++k) if (cableOf(k) == out) return k; return -1; }
    int selIn() const   // the IN the side panel edits: the selected IN, or the IN the selected OUT's cable goes to (else its own)
    { const int j = getInt(kPatchSel); if (j >= kJacks) return j - kJacks; const int c = cableFrom(j); return c >= 0 ? c : j; }
    int freeColour() const
    {
        int used[kColours] = {};
        for (int k = 0; k < kJacks; ++k) if (cableOf(k) >= 0) ++used[getInt(kCableCol0 + k) & 15];
        int best = 0; for (int c = 1; c < kColours; ++c) if (used[c] < used[best]) best = c;   // the first unused, else the least used
        return best;
    }
    static constexpr size_t kMsgMax = 31;   // the SDK hands the MPC at most 31 characters of a value text (mpc_plugin.h kStr)
    // the cut is only a safety net: tests/textlen_test checks tooLong_ == 0 (a message must fit whole, not be cut)
    void say(const std::string& m)
    { std::lock_guard<std::mutex> lk(msgMu_); if (m.size() > kMsgMax) { ++tooLong_; tooLongLast_ = m; } patchMsg_ = m.substr(0, kMsgMax); ++msgSeq_; }
    void syncProxies()
    {
        const int in = selIn();
        psetq(kSelDepth, get(kDepth0 + in)); psetq(kSelMode, (float)getInt(kColMode0 + getInt(kPatchSel) % kJacks));
        if (cableOf(in) >= 0) psetq(kSelColour, (float)getInt(kCableCol0 + in));
        seenDepth_ = get(kDepth0 + in); seenMode_ = getInt(kColMode0 + getInt(kPatchSel) % kJacks); seenCol_ = getInt(kCableCol0 + in);
        syncRoleProxies();
    }
    void syncRoleProxies()
    {
        const int j = getInt(kPatchSel); const bool o = j < kJacks;
        const int role = o ? getInt(kOutRole0 + j) : getInt(kInRole0 + j - kJacks), t = roleGroup(o, role);
        psetq(kSelType, (float)t); psetq(kSelItem, (float)(role - (o ? kOutGroups : kInGroups)[t].first)); seenRole_ = role;
        markPick();
    }
    // the picker's lit item: the jack's role, when the picker shows that role's group
    void markPick()
    {
        const int j = getInt(kPatchSel); const bool o = j < kJacks;
        const int role = o ? getInt(kOutRole0 + j) : getInt(kInRole0 + j - kJacks), t = roleGroup(o, role);
        psetq(kPickMark, getInt(kPickGroup) == t ? (float)(role - (o ? kOutGroups : kInGroups)[t].first + 1) : 0.0f);
    }
    // a role from the TYPE / ITEM boxes or the picker: group t, item (clamped to the group)
    void setRole(int t, int item)
    {
        const int j = getInt(kPatchSel); const bool o = j < kJacks;
        const int rp = o ? kOutRole0 + j : kInRole0 + j - kJacks;
        const RoleGroup* g = o ? kOutGroups : kInGroups; const int ng = o ? kOutGroupCount : kInGroupCount;
        t = std::clamp(t, 0, ng - 1); item = std::clamp(item, 0, g[t].count - 1);
        psetq(rp, (float)(g[t].first + item));
        psetq(kSelType, (float)t); psetq(kSelItem, (float)item);
        seenRole_ = g[t].first + item;
        markPick();
        say((o ? "OUT " : "IN ") + std::to_string(j % kJacks + 1) + " is now " + colName(o, j % kJacks));
    }
    void connect(int out, int in)
    {
        const std::string a = colName(true, out), b = colName(false, in);
        if (cableOf(in) == out) { say(a + " -> " + b + " already"); return; }
        int col = -1; std::string how = "patched";            // (every message <= kMsgMax: the MPC shows 31 characters)
        const int old = cableFrom(out);                       // one cable per jack: an OUT's cable moves
        if (old >= 0) { col = getInt(kCableCol0 + old); psetq(kCable0 + old, -1.0f); how = "moved"; }
        const int prev = cableOf(in);                         // ... and an IN's old cable comes out
        if (prev >= 0 && old < 0) how = "replaced";
        if (col < 0) col = freeColour();
        psetq(kCable0 + in, (float)out); psetq(kCableCol0 + in, (float)col);
        if (get(kDepth0 + in) == 0.0f) psetq(kDepth0 + in, 25.0f);   // a cable into a closed DEPTH would do nothing
        say(a + " -> " + b + " " + how);
    }
    void patchControl(int index, float plain)
    {
        std::lock_guard<std::mutex> lk(patchMu_);
        const int v = (int)std::lround(plain);
        if (index == kJackTap || index == kShowSwitches) psetq(kPickOpen, 0.0f);   // the bay again: the picker shuts
        if (index == kRolePick)                               // a jack's name: its picker opens on its role's group
        {
            if (v < 1 || v > 2 * kJacks) return;
            const int j = v - 1; const bool o = j < kJacks;
            psetq(kRolePick, 0.0f); tapSeq_.fetch_add(1);
            armed_ = -1; psetq(kPatchSel, (float)j); syncProxies();
            psetq(kPickGroup, get(kSelType)); markPick();
            psetq(kPickOpen, o ? 1.0f : 2.0f);
            say(colName(o, j % kJacks) + ": pick a new role");
        }
        else if (index == kPickOpen) { if (!v) say("Tap an OUT or an IN to patch."); }
        else if (index == kPickGroup)
        {
            const int ng = getInt(kPatchSel) < kJacks ? kOutGroupCount : kInGroupCount;
            if (v >= ng) psetq(kPickGroup, (float)(ng - 1));
            markPick();
        }
        else if (index == kPickItem)                          // an item: the jack takes it, the picker shuts
        {
            if (v < 1) return;
            psetq(kPickItem, 0.0f); tapSeq_.fetch_add(1);
            const bool o = getInt(kPatchSel) < kJacks;
            const int t = getInt(kPickGroup);
            if (t >= (o ? kOutGroupCount : kInGroupCount) || v > (o ? kOutGroups : kInGroups)[t].count) return;   // an empty square
            setRole(t, v - 1);
            psetq(kPickOpen, 0.0f);
        }
        else if (index == kJackTap)
        {
            if (v < 1 || v > 2 * kJacks) return;
            const int j = v - 1; const bool isOut = j < kJacks;
            psetq(kJackTap, 0.0f); tapSeq_.fetch_add(1);
            if (getBool(kShowSwitches))                       // back of the bay: select a column; tap it again = next switch
            {
                const int col = j % kJacks;
                if (getInt(kPatchSel) % kJacks == col)
                {
                    const int m = (getInt(kColMode0 + col) + 1) % 3;
                    psetq(kColMode0 + col, (float)m);
                    say("Column " + std::to_string(col + 1) + ": " + "NHT"[m] + (m == kModeN ? " (normal)" : m == kModeH ? " (half-normal)" : " (thru)"));
                }
                else say("Column " + std::to_string(col + 1) + ": tap for N/H/T");
                psetq(kPatchSel, (float)j);
                armed_ = -1; syncProxies(); patchDirty_.store(true);
                return;
            }
            psetq(kPatchSel, (float)j);
            if (armed_ < 0) { armed_ = j; say(colName(isOut, j % kJacks) + (isOut ? " picked: tap an IN" : " picked: tap an OUT")); }
            else if ((armed_ < kJacks) == isOut) { armed_ = -1; say("Cancelled - nothing patched."); }
            else { const int out = isOut ? j : armed_, in = (isOut ? armed_ : j) - kJacks; armed_ = -1; connect(out, in); }
            syncProxies();
        }
        else if (index == kPatchSel) syncProxies();           // restored by a preset / saved state
        else if (index == kShowSwitches)
        { armed_ = -1; say(v ? "Tap a column: N / H / T" : "Tap an OUT or an IN to patch."); }
        else if (index == kSelType || index == kSelItem)
        {
            const int j = getInt(kPatchSel); const bool o = j < kJacks;
            const int role = o ? getInt(kOutRole0 + j) : getInt(kInRole0 + j - kJacks), cur = roleGroup(o, role);
            if (index == kSelType) setRole(v, v == cur ? role - (o ? kOutGroups : kInGroups)[cur].first : 0);   // a new group starts at its first item
            else setRole(cur, v);
        }
        else if (index == kSelDepth) { psetq(kDepth0 + selIn(), plain); seenDepth_ = plain; }
        else if (index == kSelMode) { psetq(kColMode0 + getInt(kPatchSel) % kJacks, (float)v); seenMode_ = v; }
        else if (index == kSelColour)
        {
            const int in = selIn();
            if (cableOf(in) >= 0) { psetq(kCableCol0 + in, (float)v); seenCol_ = v; }   // no cable here: nothing to colour
        }
        else if (index == kUnpatch && v)
        {
            psetq(kUnpatch, 0.0f); tapSeq_.fetch_add(1);
            const int in = selIn(), c = cableOf(in);
            if (c >= 0) { psetq(kCable0 + in, -1.0f); say(colName(true, c) + " -> " + colName(false, in) + " removed"); }
            else say("Nothing to unpatch here.");
            armed_ = -1; syncProxies();
        }
        patchDirty_.store(true);
    }
    std::string infoText() const
    {
        const int j = getInt(kPatchSel), k = j % kJacks;
        const int role = j < kJacks ? getInt(kOutRole0 + k) : getInt(kInRole0 + k);
        const bool soon = j < kJacks ? (role >= 32 && role < 64) : (role >= kDPages && role < kDMode);   // pages / stages: wired next update
        return infoBase(j, k) + (soon ? " (soon)" : "");
    }
    std::string infoBase(int j, int k) const
    {
        if (j < kJacks)
        {
            const int c = cableFrom(k);
            if (c >= 0) return "cable to " + colName(false, c);
            const int m = getInt(kColMode0 + k);
            return m == kModeT ? "no cable (switch T)" : "normal to " + colName(false, k);
        }
        const int c = cableOf(k);
        if (c >= 0) return "cable from " + colName(true, c);
        const int e = effSrc(k);
        return e == k ? "normal from " + colName(true, k) : "nothing in";
    }
    // Worker: jack pictures, help line, side panel. Notifies only what changed.
    // The host hears the changes after patchMu_ is released (review 2026-12-08: calling back into the MPC while holding
    // the lock that the screen's parameter writes also take could deadlock, or stall the audio thread behind the host).
    // PATCH writes the host made on the audio thread (review 2026-12-14: it must not wait on patchMu_), run here.
    // One producer (the audio thread), one consumer (the worker); index -1 = re-sync the side panel's proxies.
    bool onAudioThread() const { return audioThread_.load(std::memory_order_relaxed) == std::this_thread::get_id(); }
    void deferPatch(int index, float plain)
    {
        const unsigned w = patchQW_.load(std::memory_order_relaxed);
        if (w - patchQR_.load(std::memory_order_acquire) >= kPatchQ) return;    // full: dropped (never happens at 8 ms)
        patchQ_[w % kPatchQ] = { index, plain };
        patchQW_.store(w + 1, std::memory_order_release);
    }
    void runDeferredPatch()
    {
        unsigned r = patchQR_.load(std::memory_order_relaxed);
        const unsigned w = patchQW_.load(std::memory_order_acquire);
        for (; r != w; ++r)
        {
            const PatchReq q = patchQ_[r % kPatchQ];
            if (q.index < 0) { std::lock_guard<std::mutex> lk(patchMu_); syncProxies(); }
            else patchControl(q.index, q.plain);
        }
        patchQR_.store(r, std::memory_order_release);
    }
    void patchWorker(int* lastOut, int* lastIn, int* lastView, int* lastSrc, int* lastNote, unsigned& lastSeq, std::string& lastInfo)
    {
        runDeferredPatch();
        static constexpr int kMaxNotes = 3 * kJacks + kNProxy + kNSideProxies + 8;
        int toNotify[kMaxNotes]; int nn = 0;
        auto notify = [&](int i) { if (nn < kMaxNotes) toNotify[nn++] = i; };
        {
            std::lock_guard<std::mutex> lk(patchMu_);
            auto put = [&](int idx, int val, int& last) { if (val != last || getInt(idx) != val) { last = val; psetq(idx, (float)val); notify(idx); } };
            int eff[kJacks]; route(eff);
            for (int k = 0; k < kJacks; ++k)
            {
                const int from = cableFrom(k), c = cableOf(k);
                put(kOutJack0 + k, (from >= 0 ? (getInt(kCableCol0 + from) & 15) + 1 : 0) + (armed_ == k ? kColours + 1 : 0), lastOut[k]);
                const int iv = (c >= 0 ? (getInt(kCableCol0 + k) & 15) + 1 : 0) + (armed_ == kJacks + k ? kColours + 1 : 0);
                const int key = c < 0 ? -1 : c * 100 + getInt(kOutRole0 + c);
                if (key != lastSrc[k]) { lastSrc[k] = key; lastIn[k] = -1; }   // the label text changes with the source (or its role)
                put(kInJack0 + k, iv, lastIn[k]);
                const bool live = c < 0 && (k >= kLiveJacks ? getInt(kColMode0 + k) != kModeT && from < 0 : eff[k] == k);
                const bool back = getBool(kShowSwitches), sel = getInt(kPatchSel) % kJacks == k;
                put(kColView0 + k, back ? 1 + getInt(kColMode0 + k) * 2 + (live ? 1 : 0) + (sel ? 6 : 0) : 0, lastView[k]);
            }
            put(kPatchArmed, armed_ >= 0 ? 1 : 0, lastNote[0]);
            // side panel follows Q-Link / automation / preset changes to the selected IN
            const int in = selIn(), col = getInt(kPatchSel) % kJacks;
            if (get(kDepth0 + in) != seenDepth_) { seenDepth_ = get(kDepth0 + in); psetq(kSelDepth, seenDepth_); }
            if (getInt(kColMode0 + col) != seenMode_) { seenMode_ = getInt(kColMode0 + col); psetq(kSelMode, (float)seenMode_); }
            if (cableOf(in) >= 0 && getInt(kCableCol0 + in) != seenCol_) { seenCol_ = getInt(kCableCol0 + in); psetq(kSelColour, (float)seenCol_); }
            {   // a role changed elsewhere (the full-screen list, a preset): TYPE / ITEM follow
                const int j = getInt(kPatchSel);
                const int role = j < kJacks ? getInt(kOutRole0 + j) : getInt(kInRole0 + j - kJacks);
                if (role != seenRole_) syncRoleProxies();
            }
            for (int i = 0; i < kNProxy; ++i)                              // VOICE stand-ins: the host hears what they now show
            { const float v = get(kVProxy0 + i); if (v != lastVProxy_[i]) { lastVProxy_[i] = v; notify(kVProxy0 + i); } }
            static const int proxies[kNSideProxies] = { kPatchSel, kSelDepth, kSelMode, kSelColour, kJackTap, kUnpatch, kSelType, kSelItem,
                                                        kRolePick, kPickOpen, kPickGroup, kPickItem, kPickMark };
            // A tap is reset to 0 at once (quietly); the host must hear the 0 too, or it still holds the tapped value and
            // ignores the next tap on the same jack / UNPATCH (Eugene 2026-12-07: could not re-patch LFO 1 after unpatching it).
            const unsigned taps = tapSeq_.load();
            const bool tapped = taps != lastTapSeq_; lastTapSeq_ = taps;
            for (int q = 0; q < kNSideProxies; ++q)
            {
                const float v = get(proxies[q]);
                const bool momentary = proxies[q] == kJackTap || proxies[q] == kUnpatch || proxies[q] == kRolePick || proxies[q] == kPickItem;
                if (v != lastProxy_[q] || (momentary && tapped)) { lastProxy_[q] = v; notify(proxies[q]); }
            }
            unsigned seq; { std::lock_guard<std::mutex> m(msgMu_); seq = msgSeq_; }
            if (seq != lastSeq) { lastSeq = seq; psetq(kPatchMsg, getInt(kPatchMsg) ? 0.0f : 1.0f); notify(kPatchMsg); }
            const std::string info = infoText();
            if (info != lastInfo)
            {
                lastInfo = info; { std::lock_guard<std::mutex> m(msgMu_); patchInfo_ = info; }
                psetq(kPatchInfo, getInt(kPatchInfo) ? 0.0f : 1.0f); notify(kPatchInfo);
            }
        }
        for (int i = 0; i < nn; ++i) hostNotify(toNotify[i]);
    }

    // --- NOTE ENTRY and stage COPY / PASTE (worker) ------------------------------------
    void hostNotify(int i)
    {
        notifyHostParameterChanged(i);
#ifdef SIXTEEN04_DESKTOP
        if (paramOut_) paramOut_(i);
#endif
    }
    void setN(int i, float v) { if (get(i) != v) { set(i, v); hostNotify(i); } }
    void pulse(int i) { set(i, 0.0f); hostNotify(i); }   // a momentary button: the host must hear the 0
    // A note into the page's fader: on the page's own BASE NOTE and range (FOLLOW is ignored while entering), folded by
    // octaves into the range.
    float faderFor(int note, int page) const
    {
        const int lo = getInt(kPageBase0 + page) + kPageBaseLo, semis = rangeSemis();
        int d = note - lo;
        while (d < 0) d += 12;
        while (d > semis) d -= 12;
        return (float)d / (float)semis;
    }
    void editWorker(int& lastStep)
    {
        int p = noteInPage_.load();
        for (const unsigned w = noteQW_.load(std::memory_order_acquire); noteQR_ != w; ++noteQR_)
        {
            const int note = noteQ_[noteQR_ % kNoteQ];
            if (p < 0) continue;                                       // entry ended: drop what is left
            const int k = noteInStep_.load();
            if (k < 16) setN(kPitch0 + 16 * p + k, faderFor(note, p));
            if (k + 1 >= 16) { noteInPage_.store(-1); p = -1; } else noteInStep_.store(k + 1);
        }
        for (int q = 0; q < kPages; ++q) setN(kNoteIn0 + q, q == p ? 1.0f : 0.0f);
        const int step = p >= 0 ? noteInStep_.load() + 1 : 0;
        if (step != lastStep) { lastStep = step; set(kNoteStep, (float)step); hostNotify(kNoteStep); }
        const int c = copyReq_.exchange(-1);
        if (c >= 0) { pulse(kCopy0 + c); copySrc_ = copySrc_ == c ? -1 : c; }   // COPY again on the source = cancel
        const int t = pasteReq_.exchange(-1);
        if (t >= 0)
        {
            pulse(kPaste0 + t);
            if (copySrc_ >= 0 && copySrc_ != t)
            {
                for (int i = 0; i < 8; ++i)
                    for (int base : { (int)kPitch0, (int)kBus0, (int)kPlay0, (int)kCtl0, (int)kCtlOn0 })
                        setN(base + 8 * t + i, get(base + 8 * copySrc_ + i));
                for (int base : { (int)kStageRnd0, (int)kStandalone0, (int)kStageDiv0, (int)kStageBus0 })
                    setN(base + t, get(base + copySrc_));
                copySrc_ = -1;
            }
        }
        for (int st = 0; st < kStages; ++st)
            setN(kCopyState0 + st, copySrc_ < 0 ? 0.0f : st == copySrc_ ? 1.0f : 2.0f);
    }

    // --- playhead LEDs --------------------------------------------------------
    // The audio thread only stores the steps; a worker reports them to the MPC (never host calls from process()).
    // PORT NOTICE (worker): shown while MIDI OUT is on, until GOT IT; then a flag file keeps it hidden on this MPC
    // (a project or preset putting another value back is corrected here). An update replaces the plugin folder, so the
    // notice comes back once after each install. Desktop: always hidden (a CLAP host never loops our notes back).
    void portNoticeWorker()
    {
        static std::atomic<int> seen{ -1 };                   // every instance in the process: -1 not looked yet, 0 no flag file, 1 seen
#ifdef SIXTEEN04_DESKTOP
        const int want = 0;
#else
        const std::string folder = mpc::pluginFolder();
        const std::string flag = folder.empty() ? std::string() : folder + "/port-notice-seen.txt";
        if (seen.load() < 0)
        {
            FILE* f = flag.empty() ? nullptr : std::fopen(flag.c_str(), "r");
            seen.store(f ? 1 : 0);
            if (f) std::fclose(f);
        }
        if (seen.load() == 0 && getInt(kPortNotice) == 2)
        {
            seen.store(1);                                        // until the MPC app restarts, even if the file can't be written
            if (FILE* f = flag.empty() ? nullptr : std::fopen(flag.c_str(), "w"))
            {
                std::fputs("Sixteen04: the MIDI OUT notice was dismissed. Delete this file to see it again.\n", f);
                std::fclose(f);
            }
        }
        const int want = (seen.load() == 0 && getBool(kPort)) ? 1 : 0;
#endif
        if (getInt(kPortNotice) != want) { set(kPortNotice, (float)want); hostNotify(kPortNotice); }
    }
    // Moving a step's CONTROL switch turns its control on (2026-12-20: switches were set to SKIP / RESET and all
    // 16 steps kept playing - the switch only counts once its step number is red, and the switch is drawn lit either
    // way). Only a lone switch counts: a preset or project load moves many switches and pills at once, so a touch
    // acts after a quiet worker cycle with nothing else touched since (a burst split across cycles stays "several").
    void ctlOnWorker()
    {
        const int t = ctlTouch_.exchange(-1);
        if (t != -1) { ctlPending_ = (ctlPending_ == -1 || ctlPending_ == t) ? t : -2; return; }
        const int s = ctlPending_; ctlPending_ = -1;
        if (s >= 0 && !getBool(kCtlOn0 + s)) { set(kCtlOn0 + s, 1.0f); hostNotify(kCtlOn0 + s); }
    }
    void workerLoop()
    {
        using clock = std::chrono::steady_clock;
        int shown[kStages]; for (int& s : shown) s = -1;
        int lastQuant = -1, lastBase = -1;
        float seen[kSteps]; clock::time_point since[kSteps];
        for (int i = 0; i < kSteps; ++i) { seen[i] = -1.0f; since[i] = clock::now(); }
#ifdef SIXTEEN04_DESKTOP
        const std::string logPath, cpuPath;                 // desktop: no log files next to the plugin
#else
        const std::string logPath = mpc::pluginFolder().empty() ? std::string() : mpc::pluginFolder() + "/sixteen04-log.txt";
        const std::string cpuPath = mpc::pluginFolder().empty() ? std::string() : mpc::pluginFolder() + "/sixteen04-cpu.txt";
#endif
        // Log files (MPC only): appended every 5 s, started afresh on load and past 2 MB (review 2026-12-08: the
        // whole file was rewritten every 500 ms - flash wear, and stalls on the worker that drives the LEDs)
        // Every instance in the MPC process writes the same two files: each line carries the instance's number (#1, #2 ...
        // in load order), and only the first instance loaded starts the files afresh.
        static std::atomic<int> instances{ 0 };
        const int me = ++instances;
        const std::string tag = "#" + std::to_string(me) + " ";
        struct LogFile
        {
            std::string path; std::vector<std::string> pending; long bytes = 0; bool fresh = true;
            void flush(const std::string& header)
            {
                if (path.empty() || pending.empty()) return;
                const bool restart = fresh || bytes > 2L * 1024 * 1024;
                if (FILE* f = std::fopen(path.c_str(), restart ? "w" : "a"))
                {
                    if (restart) { bytes = 0; bytes += std::fprintf(f, "%s\n", header.c_str()); }
                    for (const std::string& h : pending) bytes += std::fprintf(f, "%s\n", h.c_str());
                    std::fclose(f); fresh = false;
                }
                pending.clear();
            }
        } evLog{ logPath }, cpuLog{ cpuPath };
        evLog.fresh = cpuLog.fresh = me == 1;
        unsigned evShown = 0; int logTicks = 0;
        struct { long long us = 0, blk = 0; int peak = 0, voices = 0, ticks = 0; } cpuWin;
        const auto started = std::chrono::steady_clock::now();
        auto lastDiag = clock::now();
        int pOut[kJacks], pIn[kJacks], pView[kJacks], pSrc[kJacks], pNote[1] = { -1 };
        for (int k = 0; k < kJacks; ++k) { pOut[k] = pIn[k] = pView[k] = -1; pSrc[k] = -2; }
        unsigned pSeq = ~0u; std::string pInfo = "?"; int noteStepShown = -1;
        // The worker starts in the constructor, before the SDK has stored the host's callback (review 2026-12-08: a
        // data race on host_ / effect_): it waits for the host's first prepare(), which comes after that.
        while (!quit_.load() && !hostReady_.load()) std::this_thread::sleep_for(std::chrono::milliseconds(8));
        while (!quit_.load())
        {
            patchWorker(pOut, pIn, pView, pSrc, pNote, pSeq, pInfo);
            editWorker(noteStepShown);
            portNoticeWorker();
            ctlOnWorker();
            // 1. playhead LEDs, one per stage
            for (int s = 0; s < kStages; ++s)
            {
                const int ph = phOut_[s].load(std::memory_order_relaxed);
                if (ph != shown[s]) { shown[s] = ph; set(kPlayhead0 + s, (float)ph); hostNotify(kPlayhead0 + s); }
            }
            // 2. a fader let go off the semitone grid settles onto the nearest tick (after 300 ms without change)
            const int q = getInt(kQuant);
            const int semis = q == 1 ? 12 : (q == 2 ? 24 : 0);
            // 2a. the cap you see sits on the note that plays - it jumps tick to tick while you drag (the MPC draws the
            //     touched fader where the finger is: that one is only a faint ghost now)
            for (int i = 0; i < kSteps; ++i)
            {
                const float v = get(kPitch0 + i), shownV = semis ? std::round(v * (float)semis) / (float)semis : v;
                if (std::fabs(get(kPitchShown0 + i) - shownV) > 1e-5f) { set(kPitchShown0 + i, shownV); hostNotify(kPitchShown0 + i); }
            }
#ifdef SIXTEEN04_DESKTOP
            // desktop: the host owns the faders' values (automation); the notes are quantized when they play anyway
            for (int i = 0; false && i < kSteps; ++i)
#else
            for (int i = 0; semis && i < kSteps; ++i)
#endif
            {
                const float v = get(kPitch0 + i);
                if (v != seen[i]) { seen[i] = v; since[i] = clock::now(); continue; }
                const float snapped = std::round(v * (float)semis) / (float)semis;
                if (std::fabs(v - snapped) > 1e-4f && clock::now() - since[i] > std::chrono::milliseconds(300))
                {
                    set(kPitch0 + i, snapped); hostNotify(kPitch0 + i); seen[i] = snapped;
                }
            }
            // 2b. shared-bus warnings per stage
            {
                int sh[kStages], pl[kStages]; sharedBuses(sh, pl);
                for (int st = 0; st < kStages; ++st)
                {
                    if (sh[st] != getInt(kStageShare0 + st)) { set(kStageShare0 + st, (float)sh[st]); hostNotify(kStageShare0 + st); }
                    for (int b = 0; b < kBuses; ++b)                  // the OUT page's matrix square
                        setN(kCellView0 + st * kBuses + b, (float)((getInt(kStageBus0 + st) == b ? 1 : 0)
                                                                   + 2 * ((sh[st] >> b & 1) ? 2 : (pl[st] >> b & 1) ? 1 : 0)));
                }
            }
            // 3. note names under the faders follow Quantize / Base Note
            // Keyed on the last PRESSED key, not followBase_: FOLLOW FEEDBACK moves that on every step, and a
            // requestDisplayUpdate() per step closes an open preset list (review 2026-12-14).
            const int fp = followPad_.load(std::memory_order_relaxed);
            const int bases = baseFor(0, fp) + 128 * (baseFor(1, fp) + 128 * (baseFor(2, fp) + 128 * baseFor(3, fp)));   // any page's base moved
            if (q != lastQuant || bases != lastBase) { lastQuant = q; lastBase = bases; requestDisplayUpdate(); }

            // 4. diagnostics: SET page text + a log file in the plugin folder (read it back with mpc_remote.py export)
            if (clock::now() - lastDiag > std::chrono::milliseconds(500))
            {
                lastDiag = clock::now();
                char x[160], st[220];
                const long long cu = cpuUs_.exchange(0), cb = cpuBlkUs_.exchange(0);
                const int cpk = cpuPeakPm_.exchange(0), cvo = cpuVoices_.exchange(0);
                const double cavg = cb > 0 ? 100.0 * (double)cu / (double)cb : 0.0;
                std::snprintf(x, sizeof x, "%s%s%s ppq %.2f %.1fbpm  CPU %.0f%% peak %.0f%%", dValid_.load() ? "" : "NOINFO ", dPlaying_.load() ? "PLAY" : "stop",
                              dPpqValid_.load() ? "" : " noppq", dHostPpq_.load(), dBpm_.load(), cavg, cpk / 10.0);
                // CPU log: one line per 5 s (sixteen04-cpu.txt, next to the plugin): preset, quality, voices, load
                cpuWin.us += cu; cpuWin.blk += cb; cpuWin.peak = std::max(cpuWin.peak, cpk); cpuWin.voices = std::max(cpuWin.voices, cvo);
                if (++cpuWin.ticks >= 10 && !cpuPath.empty() && cpuWin.blk > 0)
                {
                    const long long secs = (long long)std::chrono::duration_cast<std::chrono::seconds>(clock::now() - started).count();
                    char c[300];
                    std::snprintf(c, sizeof c, "%6llds  %-22s %s  max %s/bus  voices %3d  avg %5.1f%%  peak %5.1f%%  block %d @%.0f  %s  midi %d sends, slowest %d us",
                                  secs, programName(currentProgram()), getInt(kQuality) ? "HQ " : "ECO", kVoiceCapNames[std::min(2, std::max(0, getInt(kMaxVoices)))],
                                  cpuWin.voices, 100.0 * (double)cpuWin.us / (double)cpuWin.blk, cpuWin.peak / 10.0,
                                  (int)(dBlockUs_.load() * srLog_.load() / 1e6 + 0.5), srLog_.load(), dPlaying_.load() ? "playing" : "stopped",
                                  midiSends_.exchange(0), midiMaxUs_.exchange(0));
                    cpuLog.pending.push_back(tag + c);
                    cpuLog.flush(std::string("Sixteen04 ") + kVersionText + " CPU log: process() time / the block's real time, per 5 s. avg = mean, peak = worst block.\n"
                                 "Preset = the last one chosen in the list (edits since are not shown). voices = stack voices sounding at the peak.");
                    cpuWin = {};
                }
                const int wmin = wGapMin_.exchange(1 << 30), wmax = wGapMax_.exchange(0), cmax = wCallMaxUs_.exchange(0);
                char phs[kStages + 1]; for (int s = 0; s < kStages; ++s) phs[s] = (char)('0' + shown[s]); phs[kStages] = 0;
                std::snprintf(st, sizeof st, "steps %u loops %u gap %d-%dms real %d-%dms call max %.1f/%.1fms pad %u cut %u ph %s",
                              dSteps_.load(), dLoops_.load(), dGapMin_.load(), dGapMax_.load(), wmin == (1 << 30) ? 0 : wmin, wmax,
                              cmax / 1000.0, dBlockUs_.load() / 1000.0, dPadIn_.load(), dCuts_.load(), phs);
                // Not requestDisplayUpdate(): the MPC answers it by rebuilding an open preset list, which closed and
                // reopened every 500 ms (Eugene 2026-12-05). Instead flip the two diagnostic params, only when their
                // text changed, so just those labels re-read their text.
                bool changed;
                char xs[40], ss[40];                          // the SET STATUS lines: <= 31 characters (the MPC's limit)
                std::snprintf(xs, sizeof xs, "%s %.0f bpm  CPU %.0f%% pk %.0f%%", dPlaying_.load() ? "PLAY" : "STOP", dBpm_.load(), cavg, cpk / 10.0);
                std::snprintf(ss, sizeof ss, "%s  %s/bus  voices %d", getInt(kQuality) ? "HQ" : "ECO",
                              kVoiceCapNames[std::min(2, std::max(0, getInt(kMaxVoices)))], cvo);
                xs[kMsgMax] = ss[kMsgMax] = 0;
                { std::lock_guard<std::mutex> lk(diagMu_); changed = diagXport_ != xs || diagSteps_ != ss; diagXport_ = xs; diagSteps_ = ss; }
                if (changed)
                    for (int d : { (int)kDiagXport, (int)kDiagSteps }) { set(d, getInt(d) ? 0.0f : 1.0f); hostNotify(d); }
                {
                    const unsigned head = evHead_.load();
                    if (head - evShown > 64) evShown = head - 64;
                    std::string line;
                    for (; evShown != head; ++evShown)
                    {
                        const Ev& v = evs_[evShown & 63]; char b[40];
                        std::snprintf(b, sizeof b, " %c%d%s%d h%d", v.kind, v.note, v.kind == 'P' ? "v" : "", v.kind == 'P' ? v.vel : 0, v.held);
                        line += b;
                    }
                    if (!line.empty() && !logPath.empty()) evLog.pending.push_back(tag + " midi in:" + line + std::string(" | follow ") + std::to_string(getInt(kFollow)) + " held " + std::to_string(heldCount_.load()));
                }
                if (!logPath.empty() && ++logTicks >= 10)     // a status line and the MIDI seen since, every 5 s
                {
                    logTicks = 0;
                    evLog.pending.push_back(tag + x + " | " + st);
                    evLog.flush("port: " + port_.status());
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(8));
        }
    }

    alsa::OutPort port_;
    std::thread worker_;
    std::atomic<bool> quit_{ false }, stepReq_{ false }, resetReq_{ false }, hostReady_{ false };
    std::atomic<int> phOut_[kStages] = {};

    float sr_ = 44100.0f;
    std::atomic<float> srLog_{ 44100.0f };                   // sr_ for the worker's log (prepare() writes both)
    // a running maximum / minimum shared by the audio thread and the worker's exchange(): no lost update
    static void atomicMax(std::atomic<int>& a, int v) { int c = a.load(std::memory_order_relaxed); while (v > c && !a.compare_exchange_weak(c, v, std::memory_order_relaxed)) {} }
    static void atomicMin(std::atomic<int>& a, int v) { int c = a.load(std::memory_order_relaxed); while (v < c && !a.compare_exchange_weak(c, v, std::memory_order_relaxed)) {} }
    Line lines_[kLines];
    sixteen04::LinePlan plan_ = {};
    int voiceOwner_[kBuses] = { kNoOwner, kNoOwner, kNoOwner, kNoOwner, kNoOwner, kNoOwner, kNoOwner, kNoOwner };
    std::atomic<int> followBase_{ -1 };   // written by the audio thread, read by the label worker
    std::atomic<int> followPad_{ -1 };    // the same, but only from key presses (FEEDBACK leaves it): the labels' refresh key
    double ppq_ = 0.0, lastHostPpq_ = 0.0, lastBlk_ = 0.0, hw_ = 0.0;
    int frozen_ = 0;
    std::atomic<unsigned> dLoops_{ 0 };
    int padNote_ = -1, padVoice_ = 0, editBus_ = 0;
    float lastVProxy_[kNProxy] = {};                             // VOICE stand-ins as the host last heard them (worker)
    std::atomic<int> ctlTouch_{ -1 };                      // CONTROL switch touched: -1 none, step, -2 several (any thread)
    int ctlPending_ = -1;                                   // worker only
    std::atomic<unsigned> touched_{ 0u };                  // buses whose VOICE / STACK params moved (any thread)
    unsigned char held_[128] = {};                        // per key: note-ons minus note-offs (0 = up)
    std::atomic<int> heldCount_{ 0 };                        // audio thread writes, the log reads
    std::function<void(bool, int, int)> noteTap_;          // tests only
    Ev evs_[64] = {};
    std::atomic<unsigned> evHead_{ 0 };
    long long lastStepFrame_ = -1;
    std::atomic<int> dGapMin_{ 0 }, dGapMax_{ 0 };
    std::atomic<int> wGapMin_{ 1 << 30 }, wGapMax_{ 0 }, wCallMaxUs_{ 0 }, dBlockUs_{ 0 };
    long long lastCallUs_ = 0, lastStepUs_ = 0;
    long long frames_ = 0;
    int noteFrame_ = 0;                                       // the block frame of the notes being sent (desktop CLAP timestamps)
    std::atomic<unsigned> dPadIn_{ 0 }, dCuts_{ 0 };
    std::atomic<bool> dValid_{ false }, dPlaying_{ false }, dPpqValid_{ false };
    std::atomic<double> dHostPpq_{ 0.0 }, dBpm_{ 0.0 }, dOwnPpq_{ 0.0 };
    std::atomic<unsigned> dSteps_{ 0 }, dHostMoves_{ 0 };
    std::mutex diagMu_;
    std::string diagXport_ = "-", diagSteps_ = "-";
    bool wasPlaying_ = false, hostWasPlaying_ = false;
    uint32_t rng_ = 0x9E3779B9u;
    float volS_ = 1.0f;                                    // VOLUME modulation, slewed
    uint32_t phRng_ = 12345u;                              // stack voices' start phases (voiceOn)

    Voice voices_[kBuses];
    static constexpr int kChunk = 256;                       // (blocks are 128 on the MPC; longer ones render in parts)
    // PATCH
    int fxQuiet_[4] = {};                                    // per effect: frames of silent input and output (renderFx)
    float src_[kOutRoles][kChunk] = {};                   // every OUT role's signal over the current chunk (32+: not yet, 0)
    float srcNow_[kOutRoles] = {};                        // ... and its latest value (note-time jacks)
    double lfoPh_[kBuses] = {}; float lfoSh_[kBuses] = {};
    float padCv_ = 0.0f, padVel_ = 0.0f, pressure_ = 0.0f, randVal_ = 0.0f;
    long long randTick_ = -1; double freeBeats_ = 0.0;
    double renderPpq_ = 0.0, barBeats_ = 4.0; bool renderPlaying_ = false;
    double segPpq_ = 0.0, segBlk_ = 0.0, cycleEnd_ = -1.0;       // this block's start and length in beats (playing)
    std::mutex patchMu_, msgMu_;
    std::atomic<std::thread::id> audioThread_{};                 // the thread process() runs on
    struct PatchReq { int index; float plain; };
    static constexpr unsigned kPatchQ = 256;
    PatchReq patchQ_[kPatchQ] = {};
    std::atomic<unsigned> patchQW_{ 0 }, patchQR_{ 0 };
    int tooLong_ = 0; std::string tooLongLast_;                  // say(): messages over kMsgMax (tests)
    int armed_ = -1;                                      // the picked jack waiting for its other end (0..127), -1 none
    std::string patchMsg_ = "Tap an OUT or an IN to patch.", patchInfo_;
    unsigned msgSeq_ = 1;
    float seenDepth_ = -999.0f; int seenMode_ = -1, seenCol_ = -1;
    static constexpr int kNSideProxies = 13;
    float lastProxy_[kNSideProxies] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
    std::atomic<unsigned> tapSeq_{ 0 }; unsigned lastTapSeq_ = 0;
    // NOTE ENTRY / stage COPY-PASTE (2026-12-07): the host thread records the request, the worker does the edits and
    // tells the host (never host calls from setParameter or the audio thread).
    static constexpr int kNoteQ = 64;
    std::atomic<int> noteInPage_{ -1 }, noteInStep_{ 0 }, copyReq_{ -1 }, pasteReq_{ -1 };
    int noteQ_[kNoteQ] = {}; std::atomic<unsigned> noteQW_{ 0 }; unsigned noteQR_ = 0;
    int copySrc_ = -1;   // jack taps / UNPATCH presses, for the worker
    int seenRole_ = -1;
    Routes routes_ = {};
    std::atomic<bool> patchDirty_{ true };
    std::vector<float> send_[4] = { std::vector<float>(kChunk), std::vector<float>(kChunk), std::vector<float>(kChunk), std::vector<float>(kChunk) };
    sixteen04::Drive drive_; sixteen04::Chorus chorus_; FxDelay delay_; FxReverb reverb_;
    // DSP load meter (0.3.0; Open MPC asks for CPU figures): process() time against the block's real time.
    int chunkVoices_ = 0;                                          // stack voices rendered in the last chunk
    std::atomic<int> midiMaxUs_{ 0 }, midiSends_{ 0 };          // MIDI port sends: the slowest (us), how many (CPU log)
    std::atomic<long long> cpuUs_{ 0 }, cpuBlkUs_{ 0 }; std::atomic<int> cpuPeakPm_{ 0 }, cpuVoices_{ 0 };   // peak in 1/10 %
    void cpuDone(std::chrono::steady_clock::time_point t0, int n)
    {
        const long long us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
        const long long blk = sr_ > 0 ? (long long)n * 1000000 / (long long)sr_ : 0;
        if (blk <= 0) return;
        cpuUs_.fetch_add(us, std::memory_order_relaxed); cpuBlkUs_.fetch_add(blk, std::memory_order_relaxed);
        const int pm = (int)(us * 1000 / blk);
        atomicMax(cpuPeakPm_, pm);
        atomicMax(cpuVoices_, chunkVoices_);
    }
    sixteen04::PingPong comb_; bool combWas_ = false;               // DELAY in FREE mode, and in ECO
    sixteen04::Reverb reverbEco_; int ecoFxWas_ = -1;              // REVERB in ECO (HQ builds: reverb_ is Surge's)
#ifdef SIXTEEN04_HQ
    bool hq() const { return getInt(kQuality) == 1; }
#else
    bool hq() const { return false; }                              // a plain build has the ECO engine only
#endif
    // stack voices per bus: MAX VOICES (4 / 8 / 16), ECO at most 8
    int voiceCap() const { static const int cap[3] = { 4, 8, 16 }; const int m = getInt(kMaxVoices); int c = cap[m < 0 ? 0 : (m > 2 ? 2 : m)]; if (!hq()) c = std::min(c, 8); return std::min(c, kMaxStack); }
    static float dlFreeMs(float v) { return 0.2f * std::pow(10000.0f, std::clamp(v, 0.0f, 100.0f) / 100.0f); }
    double bpm_ = 120.0;
};

MPC_PLUGIN_ENTRY(Sixteen04)
