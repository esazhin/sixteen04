// patch_test.cpp - the PATCH page (Eugene 2026-12-05): normals, one cable per jack, tap OUT/IN in either order,
// cancel on a second jack of the same kind, colours, unpatch, side-panel proxies, and what the cables do to the sound.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <dlfcn.h>
#define private public
#define protected public
#include "Sixteen04.cpp"
using P = Sixteen04;
static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { ++fails; std::printf("FAIL: "); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)
static void tapOut(P& p, int k) { p.set(P::kJackTap, (float)(k + 1)); }
static void tapIn(P& p, int k) { p.set(P::kJackTap, (float)(kJacks + k + 1)); }

// render bus 1 for `blocks` x 512 frames; returns rms of the left output and its zero-crossing count
static double g_mean = 0, g_pos = 0;
static void render(P& p, int blocks, double& rms, int& zc)
{
    double sum = 0;
    std::vector<std::vector<float>> buf(24, std::vector<float>(512)); std::vector<float*> o(24); for (int c = 0; c < 24; ++c) o[c] = buf[c].data();
    double s = 0; zc = 0; float last = 0; long cnt = 0, pos = 0;
    for (int b = 0; b < blocks; ++b)
    {
        mpc::ProcessContext c; c.outputs = o.data(); c.numOutputs = 24; c.numFrames = 512; c.sampleRate = 44100.0;
        p.renderVoice(c, false);
        for (int i = 0; i < 512; ++i) { const float x = buf[0][i]; s += x * x; sum += x; ++cnt; if (x > 0) ++pos; if ((x >= 0) != (last >= 0)) ++zc; last = x; }
    }
    rms = std::sqrt(s / (double)cnt); g_mean = sum / (double)cnt; g_pos = (double)pos / (double)cnt;
}
static void quietSine(P& p)
{
    p.set(P::kPort, 0.0f); p.prepare(44100.0, 512);
    for (int b = 0; b < kBuses; ++b) for (int q = 0; q < 4; ++q) p.set(P::kBusVoice0 + b * kVP + kIdxSend1 + q, 0.0f);
    p.set(P::kBusVoice0 + kIdxWave, 0.0f); p.set(P::kBusVoice0 + kIdxCutoff, 100.0f); p.set(P::kBusVoice0 + kIdxSustain, 100.0f);
}

int main()
{
    {   // INIT (Eugene's studio layout): one unit per column, every switch T; blocks of four per bus; stages shifted by one
        P p; int e[kJacks]; p.route(e);
        for (int k = 0; k < kJacks; ++k) CHECK(e[k] == -1 && p.getInt(P::kColMode0 + k) == kModeT, "INIT: column %d on T, nothing routed", k);
        CHECK(p.colName(true, 0) == "AMP 1" && p.colName(false, 0) == "VCA 1" && p.colName(true, 1) == "FENV 1" && p.colName(false, 1) == "CUT 1", "bus 1 block: AMP/VCA, FENV/CUT");
        CHECK(p.colName(true, 2) == "LFO 1" && p.colName(false, 2) == "SHAPE 1", "bus 1 block: LFO/SHAPE");
        CHECK(p.colName(true, 12) == "AMP 5" && p.colName(false, 23) == "SHAPE 8", "row 2 = buses 5-8");
        CHECK(p.colName(true, 24) == "P1 CLK" && p.colName(false, 24) == "P1 STEP" && p.colName(false, 35) == "P4 TRANSP", "row 3 pages");
        CHECK(p.colName(true, 36) == "S1 GATE" && p.colName(false, 36) == "S2 STEP" && p.colName(true, 43) == "S8 GATE" && p.colName(false, 43) == "S1 STEP", "stages shifted by one, S8 over S1");
        CHECK(p.colName(true, 44) == "PAD NOTE" && p.colName(false, 44) == "TRANSP" && p.colName(true, 47) == "BEAT" && p.colName(false, 47) == "REV SIZE", "live / FX");
        p.set(P::kColMode0 + 36, (float)kModeH); p.route(e); CHECK(e[36] == 36, "switch S1 GATE / S2 STEP to H: the chain link is live");
        CHECK(jackName(true, 0) == "AMP 1" && jackName(false, 9) == "CUT 5" && jackName(true, 16) == "LFO 1" && jackName(false, 31) == "VOLUME", "names");
    }
    {   // tapping: OUT then IN, IN then OUT, cancel, move, replace, colours, unpatch
        P p;
        tapOut(p, 0); CHECK(p.armed_ == 0, "OUT picked");
        CHECK(p.patchMsg_.find("tap an IN") != std::string::npos, "help: select an IN (%s)", p.patchMsg_.c_str());
        CHECK(p.getInt(P::kJackTap) == 0, "tap resets");
        tapIn(p, 9);
        CHECK(p.cableOf(9) == 0 && p.armed_ == -1, "AMP 1 -> CUT 5");
        CHECK(p.getInt(P::kCableCol0 + 9) == 0, "first cable: colour 0");
        int e[kJacks]; p.route(e);
        CHECK(e[9] == 0, "IN 9 fed by AMP 1"); CHECK(e[0] == -1, "T: VCA 1 gets nothing from the bay");
        p.set(P::kColMode0 + 0, (float)kModeH); p.route(e); CHECK(e[0] == 0, "H: VCA 1 still fed by AMP 1");
        p.set(P::kColMode0 + 0, (float)kModeN); p.route(e); CHECK(e[0] == -1, "N: the cable from AMP 1 breaks VCA 1's normal");
        p.set(P::kColMode0 + 0, (float)kModeH);
        tapIn(p, 3); CHECK(p.patchMsg_.find("tap an OUT") != std::string::npos, "IN first: select an OUT");
        tapIn(p, 4); CHECK(p.armed_ == -1 && p.cableOf(3) < 0 && p.cableOf(4) < 0, "second IN cancels");
        tapOut(p, 5); tapOut(p, 5); CHECK(p.armed_ == -1, "same OUT twice cancels");
        tapIn(p, 13); tapOut(p, 0);
        CHECK(p.cableOf(13) == 0 && p.cableOf(9) == -1, "one cable per OUT: it moved from CUT 5 to CUT 7");
        CHECK(p.getInt(P::kCableCol0 + 13) == 0, "a moved cable keeps its colour");
        tapOut(p, 5); tapIn(p, 15); CHECK(p.getInt(P::kCableCol0 + 15) == 1, "second cable: next colour");
        tapOut(p, 7); tapIn(p, 15); CHECK(p.cableOf(15) == 7, "one cable per IN: FENV 4 replaced FENV 3");
        CHECK(p.patchMsg_.find("replaced") != std::string::npos, "says what came out (%s)", p.patchMsg_.c_str());
        // 16 distinct colours before any repeat
        P q; for (int k = 0; k < 16; ++k) { tapOut(q, k); tapIn(q, k == 0 ? 1 : (k == 1 ? 0 : k)); }
        bool seen[16] = {}; int distinct = 0;
        for (int k = 0; k < 16; ++k) if (q.cableOf(k) >= 0) { int c = q.getInt(P::kCableCol0 + k); if (!seen[c]) { seen[c] = true; ++distinct; } }
        CHECK(distinct == 16, "16 cables, 16 colours (%d)", distinct);
        // side panel: selecting an IN, proxies write through, colour, unpatch
        tapIn(p, 13); tapIn(p, 13);                       // select CUT 7 (and cancel)
        CHECK(p.getInt(P::kPatchSel) == kJacks + 13 && p.selIn() == 13, "IN selected");
        p.set(P::kSelDepth, -40.0f); CHECK(std::fabs(p.get(P::kDepth0 + 13) + 40.0f) < 0.01f, "DEPTH proxy -> CUT 7 depth");
        p.set(P::kSelColour, 9.0f); CHECK(p.getInt(P::kCableCol0 + 13) == 9, "COLOUR proxy recolours the cable");
        p.set(P::kSelMode, (float)kModeT); CHECK(p.getInt(P::kColMode0 + 13) == kModeT, "SWITCH proxy");
        tapOut(p, 0); tapOut(p, 0);                       // select OUT AMP 1: its cable goes to CUT 7
        CHECK(p.selIn() == 13 && std::fabs(p.get(P::kSelDepth) + 40.0f) < 0.01f, "OUT selected: the panel shows its cable's IN");
        p.set(P::kUnpatch, 1.0f); CHECK(p.cableOf(13) == -1 && p.getInt(P::kUnpatch) == 0, "UNPATCH");
        // a preset load clears the cables and keeps the proxies consistent
        tapOut(p, 2); tapIn(p, 20); p.setProgram(0);
        CHECK(p.cableOf(20) == -1, "Init: no cables");
        for (int k = 0; k < kJacks; ++k) CHECK(std::fabs(p.get(P::kDepth0 + k) - defDepth(k)) < 0.01f, "Init: depth %d back to default", k);
    }
    {   // the worker's pictures: plug colours on both ends, picked ring, normal line
        P p; int lo[kJacks], li[kJacks], lv[kJacks], ls[kJacks], ln[1] = { -1 }; unsigned seq = ~0u; std::string info;
        for (int k = 0; k < kJacks; ++k) { lo[k] = li[k] = lv[k] = -1; ls[k] = -2; }
        tapOut(p, 1); tapIn(p, 4);                         // FENV 1 -> VCA 3
        tapOut(p, 6);                                      // AMP 4 picked
        p.patchWorker(lo, li, lv, ls, ln, seq, info);
        CHECK(p.getInt(P::kOutJack0 + 1) == 1 && p.getInt(P::kInJack0 + 4) == 1, "both ends show colour 1");
        CHECK(p.getInt(P::kOutJack0 + 6) == kColours + 1, "picked OUT: ring frame");
        CHECK(p.getInt(P::kPatchArmed) == 1, "help bar lit");
        CHECK(p.getInt(P::kColView0 + 4) == 0, "front view: no switch drawn");
        p.set(P::kShowSwitches, 1.0f); p.patchWorker(lo, li, lv, ls, ln, seq, info);
        CHECK(p.getInt(P::kColView0 + 6) == 1 + 2 * kModeT + 6, "back view: column 6 (selected: AMP 4 was picked) shows T, highlighted (%d)", p.getInt(P::kColView0 + 6));
        CHECK(p.getInt(P::kColView0 + 5) == 1 + 2 * kModeT, "back view: column 5 shows T");
        tapOut(p, 5); CHECK(p.getInt(P::kColMode0 + 5) == kModeT && p.getInt(P::kPatchSel) % kJacks == 5 && p.armed_ == -1, "back view: first tap selects, no cable");
        tapIn(p, 5); CHECK(p.getInt(P::kColMode0 + 5) == kModeN, "back view: tap again -> N");
        tapOut(p, 5); CHECK(p.getInt(P::kColMode0 + 5) == kModeH, "... -> H");
        p.set(P::kShowSwitches, 0.0f);
        std::string t; p.formatValue(P::kInJack0 + 4, p.get(P::kInJack0 + 4), t); CHECK(t == "<FENV 1", "IN label (%s)", t.c_str());
    }
    {   // sound: LFO -> VCA drones without a note; nothing into a VCA = silent
        P p; quietSine(p); double r; int z;
        render(p, 20, r, z); CHECK(r < 1e-6, "no note, default patch: silent");
        p.set(P::kLfo0 + kLfoShape, 4.0f); p.set(P::kLfo0 + kLfoRate, 4.0f);
        tapOut(p, 2); tapIn(p, 0); p.set(P::kDepth0 + 0, 100.0f);          // LFO 1 -> VCA 1
        p.voices_[0].cur = p.voices_[0].target = 57.0f;
        render(p, 40, r, z); CHECK(r > 0.01, "LFO 1 -> VCA 1: a gated drone (%.4f)", r);
        p.set(P::kColMode0 + 0, (float)kModeT); p.set(P::kCable0 + 0, -1.0f);
        render(p, 20, r, z); CHECK(r < 1e-6, "VCA 1 with nothing in: silent (%.6f)", r);
    }
    {   // PITCH: PAD NOTE -> PITCH 1 at 100 % = 1 V/oct: an octave up doubles the zero crossings
        P a; quietSine(a); a.voiceOn(0, 57, 100); double r; int z0, z1;
        render(a, 60, r, z0);
        P b; quietSine(b); b.set(P::kInRole0 + 2, (float)kDPitch); tapOut(b, 44); tapIn(b, 2); b.set(P::kDepth0 + 2, 100.0f); b.padCv_ = 1.0f; b.voiceOn(0, 57, 100);   // PAD NOTE -> PITCH 1
        render(b, 60, r, z1);
        CHECK(std::abs(z1 - 2 * z0) <= 4, "PAD NOTE +1 -> PITCH: an octave (%d vs %d crossings)", z1, z0);
        // default LFO -> PITCH at depth 0: no change
        P c; quietSine(c); c.set(P::kLfo0 + kLfoRate, 6.0f); c.voiceOn(0, 57, 100); int zc; render(c, 60, r, zc);
        CHECK(zc == z0, "LFO at depth 0 leaves the pitch alone (%d vs %d)", zc, z0);
    }
    {   // note-time jacks: TRANSPOSE follows PAD NOTE 1:1 at 100 %
        P p; tapOut(p, 44); tapIn(p, 44);                 // PAD NOTE -> TRANSP (one column)
        p.srcNow_[kOutPadNote] = 7.0f / 12.0f;
        CHECK(std::lround(p.noteMod(kDTransp) * 12.0f) == 7, "TRANSPOSE: +7 semitones");
        p.set(P::kInRole0 + 46, (float)kDGate); tapOut(p, 47); tapIn(p, 46); p.set(P::kGate, 50.0f); p.set(P::kDepth0 + 46, 30.0f); p.srcNow_[kOutBeat] = 1.0f;   // BEAT -> GATE
        CHECK(std::fabs(p.gatePct() - 80.0f) < 1e-3f, "GATE: 50 + 30 (%.2f)", p.gatePct());
    }
    {   // roles: TYPE / ITEM on the selected jack
        P p;
        CHECK(p.colName(false, 2) == "SHAPE 1" && p.colName(true, 2) == "LFO 1", "bus 1 block");
        tapOut(p, 16); tapOut(p, 16);                     // select OUT 16
        p.set(P::kSelType, 3.0f);                         // CLOCK
        CHECK(p.getInt(P::kOutRole0 + 16) == 27 && p.colName(true, 16) == "RANDOM", "OUT 16 -> RANDOM (%s)", p.colName(true, 16).c_str());
        p.set(P::kSelItem, 1.0f); CHECK(p.colName(true, 16) == "NOISE", "item 1 -> NOISE");
        p.set(P::kSelItem, 9.0f); CHECK(p.colName(true, 16) == "PLAYING", "item clamps to the group (%s)", p.colName(true, 16).c_str());
        tapIn(p, 3); tapIn(p, 3);                         // select IN 3 (VCA 2)
        CHECK(p.getInt(P::kSelType) == 0 && p.getInt(P::kSelItem) == 1, "VCA 2 = type VCA, item 1");
        p.set(P::kSelType, 2.0f); p.set(P::kSelItem, 4.0f);
        CHECK(p.colName(false, 3) == "PITCH 5", "IN 3 -> PITCH 5 (%s)", p.colName(false, 3).c_str());
        std::string t; p.formatValue(P::kSelType, p.get(P::kSelType), t); CHECK(t == "PITCH", "TYPE text (%s)", t.c_str());
        p.formatValue(P::kSelItem, p.get(P::kSelItem), t); CHECK(t == "PITCH 5", "ITEM text (%s)", t.c_str());
        p.set(P::kInRole0 + 3, (float)(kDReso + 0));       // changed elsewhere (the list): the worker follows
        int lo[kJacks], li[kJacks], lv[kJacks], ls[kJacks], ln[1] = { -1 }; unsigned seq = ~0u; std::string info;
        for (int k = 0; k < kJacks; ++k) { lo[k] = li[k] = lv[k] = -1; ls[k] = -2; }
        p.patchWorker(lo, li, lv, ls, ln, seq, info);
        CHECK(p.getInt(P::kSelType) == 4 && p.getInt(P::kSelItem) == 0, "TYPE / ITEM follow a role set elsewhere");
    }
    {   // the role picker: a name tap opens it on the jack's group; a group shows its roles; a role is set and it shuts
        P p;
        p.set(P::kRolePick, (float)(kJacks + 3 + 1));     // IN 3's name (VCA 2)
        CHECK(p.getInt(P::kRolePick) == 0 && p.getInt(P::kPickOpen) == 2, "IN name: the IN picker opens");
        CHECK(p.getInt(P::kPatchSel) == kJacks + 3 && p.getInt(P::kPickGroup) == 0 && p.getInt(P::kPickMark) == 2, "on VCA, VCA 2 lit");
        CHECK(p.patchMsg_ == "VCA 2: pick a new role", "picker help (%s)", p.patchMsg_.c_str());
        p.set(P::kPickGroup, 2.0f);                       // PITCH: browsing only
        CHECK(p.colName(false, 3) == "VCA 2" && p.getInt(P::kPickMark) == 0, "a group tap changes nothing");
        p.set(P::kPickItem, 9.0f);                        // PITCH has 8: an empty square
        CHECK(p.colName(false, 3) == "VCA 2" && p.getInt(P::kPickOpen) == 2, "an empty square does nothing");
        p.set(P::kPickItem, 5.0f);
        CHECK(p.colName(false, 3) == "PITCH 5" && p.getInt(P::kPickOpen) == 0 && p.getInt(P::kPickItem) == 0, "PITCH 5 set, picker shut (%s)", p.colName(false, 3).c_str());
        CHECK(p.getInt(P::kSelType) == 2 && p.getInt(P::kSelItem) == 4, "TYPE / ITEM follow the picker");
        p.set(P::kRolePick, 17.0f);                       // OUT 16's name
        CHECK(p.getInt(P::kPickOpen) == 1, "OUT name: the OUT picker opens");
        p.set(P::kPickGroup, 11.0f);                      // OUT has 8 groups: clamps
        CHECK(p.getInt(P::kPickGroup) == 7, "OUT group clamps (%d)", p.getInt(P::kPickGroup));
        p.set(P::kPickOpen, 0.0f); CHECK(p.patchMsg_ == "Tap an OUT or an IN to patch.", "CLOSE: the hint");
        p.set(P::kRolePick, 1.0f); tapIn(p, 5);
        CHECK(p.getInt(P::kPickOpen) == 0, "a jack tap shuts the picker");
    }
    {   // a bus with no VCA jack on the bay keeps its own envelope; with a VCA jack fed nothing it is silent
        P p; quietSine(p); p.set(P::kInRole0 + 0, (float)(kDPitch + 0)); p.voiceOn(0, 57, 100); double r; int z;
        render(p, 20, r, z); CHECK(r > 0.01, "no VCA 1 jack: bus 1 plays on its AMP ENV (%.4f)", r);
    }
    {   // SHAPE oscillator: 50 % = the plain waves; pulse width; LFO -> SHAPE moves the sound
        sixteen04::ShapeOsc o; o.setSampleRate(44100.0); o.setFrequency(100.0f);
        auto mean = [&](int w, float sh) { o.set(w, sh); o.resetPhase(0.0f); double a = 0; for (int i = 0; i < 44100; ++i) a += o.process(); return a / 44100.0; };
        CHECK(std::fabs(mean(3, 0.5f)) < 0.02, "square 50 %%: no DC");
        CHECK(std::fabs(mean(3, 0.25f) + 0.5) < 0.03, "square at 25 %% width: mean -0.5 (%.3f)", mean(3, 0.25f));
        CHECK(std::fabs(mean(4, 0.5f) + 0.5) < 0.03, "pulse at SHAPE 50 %% = the old 25 %% pulse");
        CHECK(std::fabs(mean(2, 0.5f)) < 0.02, "saw at 50 %%: no DC");
        for (float sh : { 0.0f, 0.1f, 0.9f, 1.0f })            // bent: no DC either (review 2026-12-08: up to +-0.6)
            CHECK(std::fabs(mean(2, sh)) < 0.02, "bent saw at %.0f %%: no DC (%.3f)", sh * 100.0f, mean(2, sh));
        {   // ... but a different shape: the bent wave moves away from the plain ramp
            sixteen04::ShapeOsc a, b; a.setSampleRate(44100.0); b.setSampleRate(44100.0); a.setFrequency(100.0f); b.setFrequency(100.0f);
            a.set(2, 0.5f); b.set(2, 0.9f); a.resetPhase(0.0f); b.resetPhase(0.0f);
            double d = 0; for (int i = 0; i < 441; ++i) { const float x = a.process() - b.process(); d += x * x; }
            CHECK(std::sqrt(d / 441.0) > 0.1, "saw: bent above 50 %% (rms difference %.3f)", std::sqrt(d / 441.0));
        }
        CHECK(std::fabs(mean(1, 0.5f)) < 0.02 && std::fabs(mean(1, 0.1f)) < 0.02, "triangle skew keeps no DC");
        o.set(0, 1.0f); float mx = 0; for (int i = 0; i < 4410; ++i) mx = std::max(mx, std::fabs(o.process()));
        CHECK(mx <= 1.0001f, "folded sine stays within -1..1");
        P a; quietSine(a); a.set(P::kBusVoice0 + kIdxWave, 3.0f); a.voiceOn(0, 45, 100); double ra; int za; render(a, 40, ra, za); const double ma = g_pos;
        P b; quietSine(b); b.set(P::kBusVoice0 + kIdxWave, 3.0f); b.set(P::kShape0, 10.0f); b.voiceOn(0, 45, 100); double rb; int zb; render(b, 40, rb, zb);
        CHECK(std::fabs(g_pos - ma) > 0.1, "SHAPE knob changes a square's width (time above zero %.3f vs %.3f)", g_pos, ma);
        P c; quietSine(c); c.set(P::kBusVoice0 + kIdxWave, 3.0f); c.set(P::kLfo0 + kLfoRate, 3.0f); tapOut(c, 2); tapIn(c, 2); c.set(P::kDepth0 + 2, 40.0f); c.voiceOn(0, 45, 100);
        double rc; int zc; render(c, 40, rc, zc);
        CHECK(std::fabs(g_pos - ma) > 0.01 || zc != za, "LFO 1 -> SHAPE 1 (cable) moves it at depth 40 %% (time above zero %.3f vs %.3f)", g_pos, ma);
    }
    {   // GATE / NOTE sources, and the PATCHBAY MADNESS preset
        P p; quietSine(p); p.voiceOn(2, 64, 100); p.voiceOwner_[2] = 5; double r; int z; render(p, 2, r, z);
        CHECK(p.srcNow_[64 + 2] == 1.0f && std::fabs(p.srcNow_[72 + 2] - 4.0f / 12.0f) < 1e-4f, "GATE 3 high, NOTE 3 = +4 st");
        int found = -1; for (int i = 0; i < p.numPrograms(); ++i) if (p.programs_[(size_t)i].name == "Patchbay Madness") found = i;
        CHECK(found >= 0, "Patchbay Madness exists");
        if (found >= 0)
        {
            p.setProgram(found); int cables = 0; for (int k = 0; k < kJacks; ++k) cables += p.cableOf(k) >= 0;
            CHECK(cables == 5, "Patchbay Madness: 5 cables (%d)", cables);
            CHECK(p.colName(false, 46) == "LEVEL 5" && p.colName(true, p.cableOf(46)) == "GATE 3", "GATE 3 -> LEVEL 5 (%s <- %s)", p.colName(false, 46).c_str(), p.colName(true, std::max(0, p.cableOf(46))).c_str());
            P::Routes rt; p.buildRoutes(rt); CHECK(rt.n[kDShape + 4] == 1 && rt.src[kDShape + 4][0] == 16 + 4, "LFO 5 reaches SHAPE 5");
        }
    }
    std::printf("%s (%d failures)\n", fails ? "FAILED" : "patch_test OK", fails);
    return fails ? 1 : 0;
}
