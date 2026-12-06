// Sixteen01 - a 1601-style analog step sequencer for MPC OS (official plugin SDK).
//
// v0.1 "device skin test": one page of 16 steps, one lane, locked to the MPC transport.
//
// Signal flow
//   MPC transport (ppqPos) -> step boundaries (one step per "Step Length")
//     -> next step (SEQ/RND, per-stage RND, CONTROL layer: REST / SKIP / RESET)
//     -> note = base (or the last pad/key with Follow = Hold) + fader quantized to the semitone range
//     -> channel = the step's playback bus (line 1 = bus 1, line 2 = bus 2, line 3 = the stage's bus)
//     -> sent to the plugin's own ALSA port "Sixteen01 Out" (other tracks pick it as MIDI input)
//        and to the built-in voice (switchable off): a mono synth in the 2600 / Odyssey mould -
//        anti-aliased oscillator (sine / saw / square) -> 12 dB resonant low-pass (SDK SVF) -> amp,
//        one ADSR driving both amp and filter (Env Amount), key tracking, velocity -> filter, glide.
//        The step's Gate length sets when the release starts; TIE steps glide on without retriggering.
//        EIGHT voices, one per playback bus: a step plays through the voice of its bus, so each bus has its
//        own sound (and its own voice on/off). Every bus has its own 17 parameters (104 + bus * 17 + k);
//        the VOICE tab has one sub-tab per bus (the MPC's dots), each bound to that bus's parameters.
//        Pads (Follow = Off) play through "Pad Bus".
//   Outputs (24 channels = 12 stereo pairs, routable on the MPC's mixer):
//        pair 1        MIX: every bus (Outputs = Mix, the default: plays with no routing) or bus 1 (Separate)
//        pairs 2-8     buses 2-8 (Outputs = Separate), each with its own MPC channel and 4 insert slots
//        pairs 9-12    SEND 1-4: each bus sends to them by its own Send 1-4 amount (default 100 %). Route each
//                      to an MPC return / submix with the effects you like: the sends set how much of every
//                      bus reaches each of those 4 effects.
//   The current step is published as the "Playhead" parameter; the skin lights that step's fader
//   cap blue (a second, blue-capped slider shown only while Playhead == step).
//
// The top row of switches has three layers, chosen by "Top Row": BUSES (bus line), PLAY
// (play / accent / tie) and CONTROL (rest / skip / reset + on/off). Choice parameters are ordered
// so that the TOP switch position is the HIGHEST value (dragging up raises a value on the MPC).

#include "mpc_plugin.h"
#include "alsa_seq.h"
#include "step_order.h"
#include "dsp/adsr.h"
#include "dsp/oscillator.h"
#include "dsp/svf.h"
#include "dsp/math.h"
#include "dsp/noise.h"
#include "dsp/biquad.h"

#include <algorithm>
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
const double kDivBeats[6] = { 1.0, 0.5, 1.0 / 3.0, 0.25, 1.0 / 6.0, 0.125 };
constexpr int kBuses = 8, kVP = 22;   // per-bus voice settings, in this order:
enum { kIdxWave = 0, kIdxAttack, kIdxDecay, kIdxSustain, kIdxRelease, kIdxCutoff, kIdxRes, kIdxEnvAmt,
       kIdxKeyTrk, kIdxVelFilt, kIdxGlide, kIdxLevel, kIdxBusVoice, kIdxSend1, kIdxSend2, kIdxSend3, kIdxSend4,
       kIdxMode, kIdxDrive, kIdxAccent, kIdxEqLow, kIdxEqHigh };
// Cutoff is stored as 0..100 % of a LOG scale: every % is the same musical step (30 Hz .. 16 kHz).
inline float cutoffHz(float pct) { return 30.0f * std::pow(16000.0f / 30.0f, pct / 100.0f); }
// Starting sounds per bus (plain values, in kVoiceParams order):
//   wave (0 sine, 1 triangle, 2 saw, 3 square, 4 pulse 25 %, 5 noise), attack ms, decay ms, sustain %, release ms, cutoff Hz, resonance %, env amt %, key trk %, vel>filt %,
//   glide ms, level %, voice on, send 1-4 %, filter mode (0 LP, 1 BP, 2 HP), drive %, accent %, EQ low dB, EQ high dB
//   (cutoff in % of the log scale: 54 % = 900 Hz, 65 % = 1.8 kHz, 67 % = 2 kHz, 37 % = 300 Hz)
const float kBusPresets[kBuses][kVP] = {
    { 2, 3, 250, 60, 150,   54, 30, 50, 50, 30,  0, 80, 1, 100, 100, 100, 100, 0, 0, 50, 0, 0 },   // 1 saw pluck
    { 3, 5, 400, 70, 250,   65, 45, 40, 50, 30, 60, 70, 1, 100, 100, 100, 100, 0, 0, 50, 0, 0 },   // 2 square lead with glide
    { 0, 2, 300, 80, 120,   67,  0,  0,  0,  0,  0, 85, 1, 100, 100, 100, 100, 0, 0, 50, 0, 0 },   // 3 sine sub
    { 2, 1, 180, 10, 200,   37, 75, 80, 30, 50,  0, 70, 1, 100, 100, 100, 100, 0, 0, 50, 0, 0 },   // 4 resonant saw sweep
    { 2, 3, 250, 60, 150,   54, 30, 50, 50, 30,  0, 80, 1, 100, 100, 100, 100, 0, 0, 50, 0, 0 },
    { 2, 3, 250, 60, 150,   54, 30, 50, 50, 30,  0, 80, 1, 100, 100, 100, 100, 0, 0, 50, 0, 0 },
    { 2, 3, 250, 60, 150,   54, 30, 50, 50, 30,  0, 80, 1, 100, 100, 100, 100, 0, 0, 50, 0, 0 },
    { 2, 3, 250, 60, 150,   54, 30, 50, 50, 30,  0, 80, 1, 100, 100, 100, 100, 0, 0, 50, 0, 0 },
};
} // namespace

class Sixteen01 : public mpc::Plugin
{
public:
    static const int kSteps = 16;
    // Parameter indices. Not released yet, so still free to change; after the first release they are permanent.
    enum
    {
        kVolume = 0, kLayer, kPlayhead, kOrder, kStepBtn, kResetBtn, kStageRnd1, kStageRnd2,
        kVoice, kPort, kBase, kQuant, kDiv, kGate, kFollow, kAccent,
        kPitch0 = 16,             // 16..31  fader per step (0..1)
        kBus0 = 32,               // 32..47  BUSES layer: 2 = line 1 (bus 1), 1 = line 2 (bus 2), 0 = line 3 (stage bus)
        kPlay0 = 48,              // 48..63  PLAY layer: 2 = play, 1 = accent, 0 = tie
        kCtl0 = 64,               // 64..79  CONTROL layer position: 2 = rest, 1 = skip, 0 = reset
        kCtlOn0 = 80,             // 80..95  CONTROL on (lit red) / off (dim)
        kStageBus1 = 96, kStageBus2 = 97,
        kDiagXport = 98, kDiagSteps = 99,   // read-only diagnostics on the SET page
        kPadBus = 100,            // pads (Follow = Off) play through this bus's voice: 0..7 = bus 1..8
        kVelocity = 101,          // velocity of a PLAY step (ACCENT steps use Accent Vel)
        kHumanize = 102,          // random velocity spread, 0..100 %
        kLoopSync = 103,          // MPC loop point: Free (pattern runs through it) / Restart (back to step 1)
        kBusVoice0 = 104,         // 104..279: per bus b (0..7) and setting k (kIdx...): 104 + b * 22 + k
        kOutMode = 280,           // Mix (all buses on pair 1) / Separate (bus n on pair n)
        kFilterPage = 281,        // VOICE page: which filter page shows (UI only)
        kNumParams
    };

    Sixteen01() : mpc::Plugin(makeInfo())
    {
        addParam(mpc::floatParam("volume", "Volume", 0.0f, 1.0f, 0.6f));
        addParam(mpc::choiceParam("layer", "Top Row", { "BUSES", "PLAY", "CONTROL" }, 0));
        { mpc::Param p = mpc::intParam("playhead", "Playhead", 0, kSteps, 0); p.automatable = false; addParam(p); }
        addParam(mpc::choiceParam("order", "Order", { "FW", "BW", "RND", "OSC" }, 0));
        addParam(mpc::boolParam("stepbtn", "Step", false));
        addParam(mpc::boolParam("resetbtn", "Reset", false));
        addParam(mpc::boolParam("stage1rnd", "Stage 1 RND", false));
        addParam(mpc::boolParam("stage2rnd", "Stage 2 RND", false));
        addParam(mpc::boolParam("voice", "Voice", true));
        addParam(mpc::boolParam("port", "MIDI Port", true));
        { std::vector<std::string> notes; for (int n = 24; n <= 84; ++n) notes.push_back(noteName(n));
          addParam(mpc::choiceParam("base", "Base Note", notes, 60 - 24)); }   // a choice: index 0 = note 24
        addParam(mpc::choiceParam("quant", "Quantize Pitch", { "Free", "1 Oct", "2 Oct" }, 2));
        addParam(mpc::choiceParam("div", "Step Length", { "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32" }, 3));
        addParam(mpc::floatParam("gate", "Gate", 5.0f, 100.0f, 50.0f, "%", 0));
        addParam(mpc::choiceParam("follow", "Follow", { "Off", "Hold", "Gate" }, 0));
        addParam(mpc::intParam("accent", "Accent Vel", 1, 127, 127));
        // Default pattern: J. S. Bach, Prelude in C major BWV 846, bar 1 (public domain): C E G C E G C E, twice.
        const float defPitch[kSteps] = { 0, 4, 7, 12, 16, 7, 12, 16, 0, 4, 7, 12, 16, 7, 12, 16 };
        for (int i = 0; i < kSteps; ++i)
        {
            char id[24], nm[24];
            std::snprintf(id, sizeof id, "pitch%d", i + 1); std::snprintf(nm, sizeof nm, "Step %d", i + 1);
            addParam(mpc::floatParam(id, nm, 0.0f, 1.0f, defPitch[i] / 24.0f));
        }
        for (int i = 0; i < kSteps; ++i)
        {
            char id[24], nm[24];
            std::snprintf(id, sizeof id, "bus%d", i + 1); std::snprintf(nm, sizeof nm, "Bus %d", i + 1);
            addParam(mpc::choiceParam(id, nm, { "Stage Bus", "Bus 2", "Bus 1" }, 2));
        }
        for (int i = 0; i < kSteps; ++i)
        {
            char id[24], nm[24];
            std::snprintf(id, sizeof id, "play%d", i + 1); std::snprintf(nm, sizeof nm, "Play %d", i + 1);
            addParam(mpc::choiceParam(id, nm, { "Tie", "Accent", "Play" }, 2));
        }
        for (int i = 0; i < kSteps; ++i)
        {
            char id[24], nm[24];
            std::snprintf(id, sizeof id, "ctl%d", i + 1); std::snprintf(nm, sizeof nm, "Control %d", i + 1);
            addParam(mpc::choiceParam(id, nm, { "Reset", "Skip", "Rest" }, 1));
        }
        for (int i = 0; i < kSteps; ++i)
        {
            char id[24], nm[24];
            std::snprintf(id, sizeof id, "ctlon%d", i + 1); std::snprintf(nm, sizeof nm, "Control %d On", i + 1);
            addParam(mpc::boolParam(id, nm, false));
        }
        addParam(mpc::choiceParam("stagebus1", "Stage 1 Bus", { "Bus 1", "Bus 2", "Bus 3", "Bus 4", "Bus 5", "Bus 6", "Bus 7", "Bus 8" }, 0));
        addParam(mpc::choiceParam("stagebus2", "Stage 2 Bus", { "Bus 1", "Bus 2", "Bus 3", "Bus 4", "Bus 5", "Bus 6", "Bus 7", "Bus 8" }, 1));
        { mpc::Param p = mpc::intParam("diag_xport", "Transport", 0, 1, 0); p.automatable = false; addParam(p); }
        { mpc::Param p = mpc::intParam("diag_steps", "Engine", 0, 1, 0); p.automatable = false; addParam(p); }
        addParam(mpc::choiceParam("padbus", "Pad Bus", { "1", "2", "3", "4", "5", "6", "7", "8" }, 0));
        addParam(mpc::intParam("velocity", "Velocity", 1, 127, 100));
        addParam(mpc::floatParam("humanize", "Humanize", 0.0f, 100.0f, 0.0f, "%", 0));
        addParam(mpc::choiceParam("loopsync", "Loop Sync", { "Free", "Restart" }, 0));
        for (int b = 0; b < kBuses; ++b)                          // every bus: its own voice, from its preset
        {
            const float* pr = kBusPresets[b];
            auto nm = [b](const char* n) { return "B" + std::to_string(b + 1) + " " + n; };
            auto id = [b](const char* n) { return "b" + std::to_string(b + 1) + "_" + n; };
            addParam(mpc::choiceParam(id("wave").c_str(), nm("Wave").c_str(), { "Sine", "Triangle", "Saw", "Square", "Pulse", "Noise" }, (int)pr[kIdxWave]));
            addParam(mpc::floatParam(id("attack").c_str(), nm("Attack").c_str(), 0.5f, 5000.0f, pr[kIdxAttack], "ms", 1, 0.3f));
            addParam(mpc::floatParam(id("decay").c_str(), nm("Decay").c_str(), 1.0f, 5000.0f, pr[kIdxDecay], "ms", 0, 0.3f));
            addParam(mpc::floatParam(id("sustain").c_str(), nm("Sustain").c_str(), 0.0f, 100.0f, pr[kIdxSustain], "%", 0));
            addParam(mpc::floatParam(id("release").c_str(), nm("Release").c_str(), 1.0f, 5000.0f, pr[kIdxRelease], "ms", 0, 0.3f));
            addParam(mpc::floatParam(id("cutoff").c_str(), nm("Cutoff").c_str(), 0.0f, 100.0f, pr[kIdxCutoff], "", 1));   // log scale, shown in Hz
            addParam(mpc::floatParam(id("res").c_str(), nm("Resonance").c_str(), 0.0f, 100.0f, pr[kIdxRes], "%", 0));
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
            addParam(mpc::choiceParam(id("mode").c_str(), nm("Filter").c_str(), { "LP", "BP", "HP" }, (int)pr[kIdxMode]));
            addParam(mpc::floatParam(id("drive").c_str(), nm("Drive").c_str(), 0.0f, 100.0f, pr[kIdxDrive], "%", 0));
            addParam(mpc::floatParam(id("accent").c_str(), nm("Accent").c_str(), 0.0f, 100.0f, pr[kIdxAccent], "%", 0));
            addParam(mpc::floatParam(id("eqlow").c_str(), nm("EQ Low").c_str(), -12.0f, 12.0f, pr[kIdxEqLow], "dB", 1));
            addParam(mpc::floatParam(id("eqhigh").c_str(), nm("EQ High").c_str(), -12.0f, 12.0f, pr[kIdxEqHigh], "dB", 1));
        }
        addParam(mpc::choiceParam("outmode", "Outputs", { "Mix", "Separate" }, 0));
        { mpc::Param p = mpc::boolParam("filterpage", "Filter Page", false); p.automatable = false; addParam(p); }

        port_.open("Sixteen01", "Out");
        worker_ = std::thread([this] { workerLoop(); });
    }

    ~Sixteen01() override
    {
        quit_.store(true);
        if (worker_.joinable()) worker_.join();
    }

    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo i;
        i.name = "Sixteen01";
        i.vendor = "esazhin";
        i.uniqueId = MPC_FOURCC('E', 'R', 'T', '5');
        i.version = 401;                 // 0.4.1.0
        i.isInstrument = true;
        i.numInputs = 0;
        i.numOutputs = 24;               // 12 stereo pairs: mix / buses 2-8 / sends 1-4
        return i;
    }

    void prepare(double sampleRate, int maxBlock) override
    {
        sr_ = (float)sampleRate;
        for (Voice& v : voices_) { v.env.setSampleRate(sampleRate); v.osc.setSampleRate(sampleRate); v.filt.setSampleRate(sampleRate); }
        (void)maxBlock;
    }
    void reset() override
    {
        for (Voice& v : voices_) { v.env.reset(); v.filt.reset(); }
        seqVoice_ = -1;
    }



    void parameterChanged(int index, float plain) override
    {
        if (index == kStepBtn && plain >= 0.5f) stepReq_.store(true);
        if (index == kResetBtn && plain >= 0.5f) resetReq_.store(true);
        if (index == kFollow && plain < 0.5f) followBase_ = -1;      // Follow Off: back to the Base Note
    }

    bool formatValue(int index, float plain, std::string& out) override
    {
        if (index >= kPitch0 && index < kPitch0 + kSteps) { out = noteName(noteForValue(plain, base())); return true; }
        if (index >= kBusVoice0 && index < kBusVoice0 + kBuses * kVP && (index - kBusVoice0) % kVP == kIdxCutoff)
        {
            const float hz = cutoffHz(plain); char b[16];
            if (hz >= 1000.0f) std::snprintf(b, sizeof b, "%.1f kHz", hz / 1000.0f); else std::snprintf(b, sizeof b, "%.0f Hz", hz);
            out = b; return true;
        }
        if (index == kPlayhead) { int s = (int)std::lround(plain); out = s ? "Step " + std::to_string(s) : "-"; return true; }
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
        const int n = ctx.numFrames;
        const mpc::Transport& t = ctx.transport;
        // Wall-clock diagnostics: if the MPC renders the plugin in bursts, notes sent to the ALSA port leave
        // at uneven real times even though the steps are even in samples. Windowed; the worker resets them.
        const long long nowUs = (long long)std::chrono::duration_cast<std::chrono::microseconds>(
                                    std::chrono::steady_clock::now().time_since_epoch()).count();
        if (lastCallUs_ > 0)
        {
            const int callUs = (int)(nowUs - lastCallUs_);
            if (callUs > wCallMaxUs_.load(std::memory_order_relaxed)) wCallMaxUs_.store(callUs, std::memory_order_relaxed);
        }
        lastCallUs_ = nowUs;
        dBlockUs_.store((int)((long long)n * 1000000 / (long long)sr_), std::memory_order_relaxed);

        // Pads / keys on the plugin's track.
        for (int i = 0; i < ctx.numMidiEvents; ++i)
        {
            const mpc::MidiEvent& e = ctx.midi[i];
            if (e.isNoteOff())
            {
                if (echoOffs_[e.note() & 127]) { --echoOffs_[e.note() & 127]; continue; }   // the echo's note-off
                if (held_[e.note() & 127]) { held_[e.note() & 127] = false; if (--heldCount_ == 0 && getInt(kFollow) == 2) allOff(); }
                if (padNote_ == e.note()) { voices_[padVoice_].env.noteOff(); padNote_ = -1; dCuts_.fetch_add(1); }
                continue;
            }
            if (!e.isNoteOn()) continue;
            if (isEcho(e.note(), e.velocity())) { dEchoes_.fetch_add(1); continue; }       // our own port's note coming back in
            dPadIn_.fetch_add(1);
            if (!held_[e.note() & 127]) { held_[e.note() & 127] = true; ++heldCount_; }
            if (getInt(kFollow) >= 1) followBase_ = e.note();                  // Hold / Gate: the sequence moves there
            else if (getBool(kVoice)) { padVoice_ = getInt(kPadBus); voiceOn(padVoice_, e.note(), e.velocity()); padNote_ = e.note(); }   // Follow = Off: play the Pad Bus voice
        }

        if (resetReq_.exchange(false)) { order_.restart(); pos_ = -1; publish(1); }
        if (stepReq_.exchange(false)) { allOff(); doStep(); offPpq_ = 1e30; }  // manual step holds until the next one

        const double stepLen = kDivBeats[getInt(kDiv)];
        // Follow = Gate: the sequence sounds only while a key is held. With the MPC stopped, holding a key runs it
        // on the plugin's own clock at the MPC tempo, from step 1 (like an arpeggiator).
        const bool gateMode = getInt(kFollow) == 2;
        const bool freeRun = gateMode && heldCount_ > 0 && !(t.valid && t.playing);
        const bool playing = (t.valid && t.playing) || freeRun;
        if (freeRun && !wasPlaying_) { ppq_ = 0.0; lastBlk_ = 0.0; }
        dValid_.store(t.valid); dPlaying_.store(t.playing); dPpqValid_.store(t.ppqValid);
        dHostPpq_.store(t.ppqPos); dBpm_.store(t.bpm);
        if (playing)
        {
            const double blk = (double)n * (t.bpm > 1.0 ? t.bpm : 120.0) / (60.0 * (double)sr_);
            // Song position, following docs/MIDI_TIMING.md of the community repo: ppqPos jitters, steps back a
            // little on tempo changes and sometimes repeats a value for a block. So:
            //  - play each block's interval [sentTo_, ppq + blk) once; sentTo_ is a high-water mark, nothing
            //    before it is played again (a small step back plays nothing instead of re-firing a step);
            //  - only a jump back of more than one beat is a loop (start the pattern again);
            //  - count from the tempo ourselves only if the host position stands still for 4+ blocks.
            double ppq = (t.ppqValid && !freeRun) ? t.ppqPos : ppq_ + lastBlk_;
            if (!wasPlaying_)
            {
                order_.restart(); pos_ = -1; sentTo_ = ppq - 1e-9; frozen_ = 0; lastStepFrame_ = -1; lastStepUs_ = 0; dGapMin_.store(0); dGapMax_.store(0);
            }
            else
            {
                if (freeRun) { }
                else if (t.ppqValid && std::fabs(t.ppqPos - lastHostPpq_) < 1e-9) { if (++frozen_ >= 4) ppq = ppq_ + lastBlk_; }
                else { frozen_ = 0; dHostMoves_.fetch_add(1); }
                if (ppq < sentTo_ - 1.0)                                            // looped (or located backwards)
                {
                    // Steps play at the first block start at or after their boundary (never early inside a block),
                    // so the loop's downbeat is played only after the jump, as step 1 (Live III, 2026-12-04: playing
                    // it early made step 1 sound twice and the pattern slip one step after every loop).
                    offPpq_ -= sentTo_ - ppq;                                       // the sounding note ends on time
                    if (getInt(kLoopSync) == 1) { order_.restart(); pos_ = -1; }   // Restart; Free runs through
                    const double b = std::floor(ppq / stepLen + 1e-9) * stepLen;    // a downbeat crossed by the jump
                    sentTo_ = (ppq - b < blk) ? b - 1e-9 : ppq;
                    dLoops_.fetch_add(1);
                }
                else if (ppq > sentTo_ + 1.0) { sentTo_ = ppq - 1e-9; offPpq_ = ppq; }   // located forwards
            }
            lastHostPpq_ = t.ppqPos; lastBlk_ = blk; ppq_ = ppq;
            dOwnPpq_.store(ppq);
            // Play a boundary in (sentTo_, ppq]: i.e. once the host position has reached it.
            const double from = sentTo_;
            if (ppq >= from)
            {
                long long k = (long long)std::floor(ppq / stepLen + 1e-9);
                if ((double)k * stepLen > from)                                     // a step boundary in (from, ppq]
                {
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
                        if (ms < wGapMin_.load(std::memory_order_relaxed)) wGapMin_.store(ms, std::memory_order_relaxed);
                        if (ms > wGapMax_.load(std::memory_order_relaxed)) wGapMax_.store(ms, std::memory_order_relaxed);
                    }
                    lastStepUs_ = nowUs;
                    doStep();
                    offPpq_ = (double)k * stepLen + stepLen * (double)get(kGate) / 100.0;
                }
                sentTo_ = ppq;                                                      // a step is >= 1/32 note, a block far shorter
                if ((double)k * stepLen > sentTo_) sentTo_ = (double)k * stepLen;  // ppq a hair below the boundary it just played
            }
            if (noteOn_ >= 0 && ppq + blk >= offPpq_ && !tieNext()) allOff();
        }
        else if (wasPlaying_) { allOff(); publish(0); }
        wasPlaying_ = playing;

        renderVoice(ctx);
        frames_ += n;
    }

private:
    // --- step logic (same rules as the HTML mockup) -------------------------
    int ctl(int i) const { return getBool(kCtlOn0 + i) ? 2 - getInt(kCtl0 + i) : -1; }   // -1 none, 0 rest, 1 skip, 2 reset
    int line(int i) const { return 2 - getInt(kBus0 + i); }                              // 0 bus 1, 1 bus 2, 2 stage bus
    int playMode(int i) const { return 2 - getInt(kPlay0 + i); }                         // 0 play, 1 accent, 2 tie
    bool stageRnd(int s) const { return getBool(kStageRnd1 + s); }
    int busOf(int i) const { int l = line(i); return l == 0 ? 1 : l == 1 ? 2 : getInt(kStageBus1 + i / 8) + 1; }
    int base() const { const int f = followBase_.load(std::memory_order_relaxed); return f >= 0 ? f : getInt(kBase) + 24; }
    int noteForValue(float v, int b) const
    {
        const int semis = getInt(kQuant) == 0 ? 60 : getInt(kQuant) == 1 ? 12 : 24;
        int note = b + (int)std::lround(v * (float)semis);
        return note < 0 ? 0 : (note > 127 ? 127 : note);
    }
    // Step order lives in step_order.h (rules + tests/engine_test.cpp); here it only gets the live settings.
    void syncOrder()
    {
        for (int i = 0; i < kSteps; ++i) order_.ctl[i] = ctl(i);
        order_.dir = getInt(kOrder);   // FW / BW / RND / OSC = sixteen01::Dir
        order_.stageRnd[0] = stageRnd(0); order_.stageRnd[1] = stageRnd(1);
    }
    // Will the coming step TIE the current note? Only when no randomness decides it; then the note is held
    // past its gate so the tie is legato.
    bool tieNext()
    {
        if (noteOn_ < 0) return false;
        syncOrder();
        if (!order_.nextIsPredictable()) return false;
        const int nx = order_.peekCursor();
        return nx >= 0 && playMode(nx) == 2 && ctl(nx) != 0;
    }
    uint32_t rnd() { rng_ ^= rng_ << 13; rng_ ^= rng_ >> 17; rng_ ^= rng_ << 5; return rng_; }
    int humanized(int vel)
    {
        const float h = get(kHumanize) / 100.0f;
        if (h <= 0.0f) return vel;
        const float r = (float)(rnd() & 0xFFFF) / 65535.0f * 2.0f - 1.0f;      // -1..1
        const int v = (int)std::lround((float)vel + r * h * 63.0f);           // 100 % = +-63
        return v < 1 ? 1 : (v > 127 ? 127 : v);
    }

    void doStep()
    {
        dSteps_.fetch_add(1);
        syncOrder();
        pos_ = order_.next();
        publish(pos_ + 1);
        if (pos_ < 0) { allOff(); return; }                    // nothing playable (all SKIP, or RESET first)
        if (getInt(kFollow) == 2 && heldCount_ == 0) { allOff(); return; }   // Gate: no key held, no note
        const int c = ctl(pos_);
        const int pm = playMode(pos_);
        if (c == 0) { allOff(); return; }                     // REST: silent step
        if (pm == 2 && noteOn_ >= 0) return;                   // TIE: the previous note carries on
        allOff();
        const int note = noteForValue(get(kPitch0 + pos_), base());
        const int vel = humanized(pm == 1 ? getInt(kAccent) : getInt(kVelocity));
        const int chan = busOf(pos_) - 1;
        if (getBool(kPort)) { port_.note(true, chan, note, vel); rememberSent(note, vel); }
        noteOn_ = note; noteChan_ = chan;
        const int vb = busOf(pos_) - 1;
        if (getBool(kVoice) && vset(vb, kIdxBusVoice) >= 0.5f) { voiceOn(vb, note, vel, pm == 1); seqVoice_ = vb; }
    }
    // If the plugin's track listens to all MIDI inputs it also hears "Sixteen01 Out". A note-on with the
    // pitch AND velocity of a note we sent in the last 600 ms is that echo: ignore it (else Follow climbs
    // octaves and the echo's note-off cuts the voice). Each sent note excuses ONE echo, so a pad pressed on
    // a note the pattern also plays still counts (2026-12-04: Follow ignored the 5th, which the pattern
    // plays). The MPC hands every note to the plugin on channel 1, so channel can't tell them apart.
    void rememberSent(int note, int vel) { sent_[sentHead_ & 31] = { note, vel, frames_ }; ++sentHead_; }
    bool isEcho(int note, int vel)
    {
        // Long window only while echoes are actually arriving (track input = All); with the input on pads
        // only, nothing comes back, and a pad on the same note/velocity just after a step must still count.
        const bool echoing = lastEcho_ >= 0 && frames_ - lastEcho_ < (long long)(2.0f * sr_);
        const long long window = (long long)((echoing ? 0.6f : 0.03f) * sr_);   // loop-back delay grows when the MPC is busy
        for (Sent& x : sent_)
            if (x.note == note && x.vel == vel && x.at >= 0 && frames_ - x.at <= window)
            {
                x.at = -1;                                   // used up
                lastEcho_ = frames_;
                if (echoOffs_[note & 127] < 8) ++echoOffs_[note & 127];   // its note-off is an echo too
                return true;
            }
        return false;
    }

    void allOff()
    {
        if (noteOn_ >= 0) port_.note(false, noteChan_, noteOn_, 0);
        noteOn_ = -1;
        if (seqVoice_ >= 0) voices_[seqVoice_].env.noteOff();
        seqVoice_ = -1;
    }

    // --- built-in voices: one per bus ---------------------------------------------
    struct Voice
    {
        mpc::dsp::ADSR env; mpc::dsp::PolyBlepOsc osc; mpc::dsp::SVF filt; mpc::dsp::WhiteNoise noise;
        float cur = 60.0f, target = 60.0f, vel = 0.8f;
        bool accent = false;
        mpc::dsp::Biquad eqLo, eqHi;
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
        v.env.noteOn();
    }
    void renderVoice(mpc::ProcessContext& ctx)
    {
        static const mpc::dsp::Wave kWaves[5] = { mpc::dsp::Wave::Sine, mpc::dsp::Wave::Triangle, mpc::dsp::Wave::Saw,
                                                  mpc::dsp::Wave::Square, mpc::dsp::Wave::Square };   // 4 = Pulse: Square at 25 %
        const int n = ctx.numFrames;
        // output channel c, or nullptr if the host gave none (unconnected pins may be missing)
        auto out = [&](int c) -> float* { return c < ctx.numOutputs ? ctx.outputs[c] : nullptr; };
        for (int c = 0; c < ctx.numOutputs; ++c) if (float* o = ctx.outputs[c]) for (int i = 0; i < n; ++i) o[i] = 0.0f;
        const float vol = get(kVolume);
        const bool separate = getInt(kOutMode) == 1;
        for (int b = 0; b < kBuses; ++b)
        {
            Voice& v = voices_[b];
            if (!v.env.isActive()) continue;                      // silent voices cost nothing
            float p[kVP]; for (int k = 0; k < kVP; ++k) p[k] = vset(b, k);
            v.env.set(p[kIdxAttack], p[kIdxDecay], p[kIdxSustain] / 100.0f, p[kIdxRelease]);
            const int wave = (int)std::lround(p[kIdxWave]);
            const bool noise = wave == 5;
            if (!noise) { v.osc.setWave(kWaves[wave < 0 ? 0 : (wave > 4 ? 4 : wave)]); v.osc.setPulseWidth(wave == 4 ? 0.25f : 0.5f); }
            const float glideK = p[kIdxGlide] <= 0.0f ? 1.0f : 1.0f - std::exp(-1.0f / (p[kIdxGlide] * 0.001f * sr_));
            const float cutoff = cutoffHz(p[kIdxCutoff]), res = p[kIdxRes] / 100.0f, envAmt = p[kIdxEnvAmt] / 100.0f;
            const float keyTrack = p[kIdxKeyTrk] / 100.0f, velFilt = p[kIdxVelFilt] / 100.0f;
            // ACCENT (303-style): louder, and the envelope opens the filter further (a sweep on every accent)
            const float acc = v.accent ? p[kIdxAccent] / 100.0f : 0.0f;
            const float gain = (0.25f + 0.75f * std::pow(v.vel, 1.3f)) * (1.0f + 0.9f * acc) * (p[kIdxLevel] / 100.0f) * vol * 0.5f;
            const int mode = (int)std::lround(p[kIdxMode]);
            const mpc::dsp::SVF::Mode fmode = mode == 1 ? mpc::dsp::SVF::Mode::Bandpass : mode == 2 ? mpc::dsp::SVF::Mode::Highpass
                                                                                         : mpc::dsp::SVF::Mode::Lowpass;
            v.filt.setDrive(1.0f + 9.0f * p[kIdxDrive] / 100.0f);
            const bool eq = std::fabs(p[kIdxEqLow]) > 0.05f || std::fabs(p[kIdxEqHigh]) > 0.05f;
            if (eq)
            {
                v.eqLo.setCoeffs(mpc::dsp::BiquadCoeffs::lowShelf(sr_, 200.0f, 0.7071f, p[kIdxEqLow]));
                v.eqHi.setCoeffs(mpc::dsp::BiquadCoeffs::highShelf(sr_, 4000.0f, 0.7071f, p[kIdxEqHigh]));
            }
            const int pair = separate ? b : 0;                    // its dry output pair
            float* dL = out(2 * pair); float* dR = out(2 * pair + 1);
            float* sL[4]; float* sR[4]; float sAmt[4];
            for (int q = 0; q < 4; ++q) { sL[q] = out(2 * (8 + q)); sR[q] = out(2 * (8 + q) + 1); sAmt[q] = p[kIdxSend1 + q] / 100.0f; }
            for (int i = 0; i < n; ++i)
            {
                v.cur += (v.target - v.cur) * glideK;
                const float e = v.env.process();
                if ((i & 15) == 0)                                // pitch and cutoff every 16 samples
                {
                    v.osc.setFrequency(mpc::noteToHz(v.cur));
                    const float oct = (envAmt * 5.0f + acc * 2.5f) * e + keyTrack * (v.cur - 60.0f) / 12.0f + velFilt * 2.0f * (v.vel - 0.6f);
                    float fc = cutoff * std::exp2(oct);
                    fc = fc < 20.0f ? 20.0f : (fc > 18000.0f ? 18000.0f : fc);
                    v.filt.set(fc, res);
                }
                const float src = noise ? v.noise.process() : v.osc.process();
                float x = v.filt.process(src, fmode);
                if (eq) x = v.eqHi.process(v.eqLo.process(x));
                x *= e * gain;
                if (dL) dL[i] += x;
                if (dR) dR[i] += x;
                for (int q = 0; q < 4; ++q)
                    if (sAmt[q] > 0.0f) { const float y = x * sAmt[q]; if (sL[q]) sL[q][i] += y; if (sR[q]) sR[q][i] += y; }
            }
        }
    }

    // --- playhead LED --------------------------------------------------------
    // The audio thread only stores the step; a worker reports it to the MPC (never host calls from process()).
    void publish(int step) { phOut_.store(step, std::memory_order_relaxed); }
    void workerLoop()
    {
        using clock = std::chrono::steady_clock;
        int shown = -1, lastQuant = -1, lastBase = -1;
        float seen[kSteps]; clock::time_point since[kSteps];
        for (int i = 0; i < kSteps; ++i) { seen[i] = -1.0f; since[i] = clock::now(); }
        const std::string logPath = mpc::pluginFolder().empty() ? std::string() : mpc::pluginFolder() + "/sixteen01-log.txt";
        std::vector<std::string> history;
        auto lastDiag = clock::now();
        while (!quit_.load())
        {
            // 1. playhead LED
            const int ph = phOut_.load(std::memory_order_relaxed);
            if (ph != shown) { shown = ph; set(kPlayhead, (float)ph); notifyHostParameterChanged(kPlayhead); }

            // 2. a fader let go off the semitone grid settles onto the nearest tick (after 300 ms without change)
            const int q = getInt(kQuant);
            const int semis = q == 1 ? 12 : (q == 2 ? 24 : 0);
            for (int i = 0; semis && i < kSteps; ++i)
            {
                const float v = get(kPitch0 + i);
                if (v != seen[i]) { seen[i] = v; since[i] = clock::now(); continue; }
                const float snapped = std::round(v * (float)semis) / (float)semis;
                if (std::fabs(v - snapped) > 1e-4f && clock::now() - since[i] > std::chrono::milliseconds(300))
                {
                    set(kPitch0 + i, snapped); notifyHostParameterChanged(kPitch0 + i); seen[i] = snapped;
                }
            }
            // 3. note names under the faders follow Quantize / Base Note
            if (q != lastQuant || base() != lastBase) { lastQuant = q; lastBase = base(); requestDisplayUpdate(); }

            // 4. diagnostics: SET page text + a log file in the plugin folder (read it back with mpc_remote.py export)
            if (clock::now() - lastDiag > std::chrono::milliseconds(500))
            {
                lastDiag = clock::now();
                char x[160], st[200];
                std::snprintf(x, sizeof x, "%s%s%s ppq %.2f %.1fbpm", dValid_.load() ? "" : "NOINFO ", dPlaying_.load() ? "PLAY" : "stop",
                              dPpqValid_.load() ? "" : " noppq", dHostPpq_.load(), dBpm_.load());
                const int wmin = wGapMin_.exchange(1 << 30), wmax = wGapMax_.exchange(0), cmax = wCallMaxUs_.exchange(0);
                std::snprintf(st, sizeof st, "steps %u loops %u gap %d-%dms real %d-%dms call max %.1f/%.1fms echo %u pad %u cut %u ph %d",
                              dSteps_.load(), dLoops_.load(), dGapMin_.load(), dGapMax_.load(), wmin == (1 << 30) ? 0 : wmin, wmax,
                              cmax / 1000.0, dBlockUs_.load() / 1000.0, dEchoes_.load(), dPadIn_.load(), dCuts_.load(), ph);
                // Not requestDisplayUpdate(): the MPC answers it by rebuilding an open preset list, which closed and
                // reopened every 500 ms (Eugene 2026-12-05). Instead flip the two diagnostic params, only when their
                // text changed, so just those labels re-read their text.
                bool changed;
                { std::lock_guard<std::mutex> lk(diagMu_); changed = diagXport_ != x || diagSteps_ != st; diagXport_ = x; diagSteps_ = st; }
                if (changed)
                    for (int d : { (int)kDiagXport, (int)kDiagSteps }) { set(d, getInt(d) ? 0.0f : 1.0f); notifyHostParameterChanged(d); }
                if (!logPath.empty())
                {
                    history.push_back(std::string(x) + " | " + st);
                    if (history.size() > 240) history.erase(history.begin());
                    if (FILE* f = std::fopen(logPath.c_str(), "w"))
                    {
                        std::fprintf(f, "port: %s\n", port_.status().c_str());
                        for (const std::string& h : history) std::fprintf(f, "%s\n", h.c_str());
                        std::fclose(f);
                    }
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(8));
        }
    }

    alsa::OutPort port_;
    std::thread worker_;
    std::atomic<bool> quit_{ false }, stepReq_{ false }, resetReq_{ false };
    std::atomic<int> phOut_{ 0 };

    float sr_ = 44100.0f;
    int pos_ = -1, noteOn_ = -1, noteChan_ = 0;
    sixteen01::StepOrder order_;
    std::atomic<int> followBase_{ -1 };   // written by the audio thread, read by the label worker
    double offPpq_ = 0.0, ppq_ = 0.0, lastHostPpq_ = 0.0, lastBlk_ = 0.0, sentTo_ = 0.0;
    int frozen_ = 0;
    std::atomic<unsigned> dLoops_{ 0 };
    int padNote_ = -1;
    bool held_[128] = {};
    int heldCount_ = 0;
    struct Sent { int note = -1; int vel = -1; long long at = -1; };
    unsigned char echoOffs_[128] = {};
    long long lastEcho_ = -1;
    Sent sent_[32];
    long long lastStepFrame_ = -1;
    std::atomic<int> dGapMin_{ 0 }, dGapMax_{ 0 };
    std::atomic<int> wGapMin_{ 1 << 30 }, wGapMax_{ 0 }, wCallMaxUs_{ 0 }, dBlockUs_{ 0 };
    long long lastCallUs_ = 0, lastStepUs_ = 0;
    unsigned sentHead_ = 0;
    long long frames_ = 0;
    std::atomic<unsigned> dEchoes_{ 0 }, dPadIn_{ 0 }, dCuts_{ 0 };
    std::atomic<bool> dValid_{ false }, dPlaying_{ false }, dPpqValid_{ false };
    std::atomic<double> dHostPpq_{ 0.0 }, dBpm_{ 0.0 }, dOwnPpq_{ 0.0 };
    std::atomic<unsigned> dSteps_{ 0 }, dHostMoves_{ 0 };
    std::mutex diagMu_;
    std::string diagXport_ = "-", diagSteps_ = "-";
    bool wasPlaying_ = false;
    uint32_t rng_ = 0x9E3779B9u;

    Voice voices_[kBuses];

    int seqVoice_ = -1, padVoice_ = 0;                       // which voice the sequencer / a pad is playing

};

MPC_PLUGIN_ENTRY(Sixteen01)
