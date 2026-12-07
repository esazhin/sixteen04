// fenv_test.cpp - the FILTER envelope (Eugene 2026-12-05): its own ADSR per bus drives ENV AMT; the amp envelope only
// shapes the level. Defaults mirror the amp envelope, and presets that set the amp envelope set both.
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

// brightness of bus 1 over blocks [from, to): rms of the first difference (high-frequency energy) / rms
static double brightness(float fAtk, float fSus, int from, int to, float fDec = 400.0f)
{
    P p; p.set(P::kPort, 0.0f); p.prepare(44100.0, 512);
    for (int q = 0; q < 4; ++q) p.set(P::kBusVoice0 + kIdxSend1 + q, 0.0f);
    p.set(P::kBusVoice0 + kIdxWave, 2.0f);                // saw
    p.set(P::kBusVoice0 + kIdxCutoff, 20.0f); p.set(P::kBusVoice0 + kIdxEnvAmt, 100.0f);
    p.set(P::kBusVoice0 + kIdxKeyTrk, 0.0f); p.set(P::kBusVoice0 + kIdxVelFilt, 0.0f); p.set(P::kBusVoice0 + kIdxRes, 0.0f);
    p.set(P::kBusVoice0 + kIdxAttack, 1.0f); p.set(P::kBusVoice0 + kIdxSustain, 100.0f);   // amp: flat on
    p.set(P::kFEnv0 + kFeAtk, fAtk); p.set(P::kFEnv0 + kFeDec, sixteen04::msFader(fDec)); p.set(P::kFEnv0 + kFeSus, fSus);
    std::vector<std::vector<float>> buf(24, std::vector<float>(512)); std::vector<float*> o(24); for (int c = 0; c < 24; ++c) o[c] = buf[c].data();
    p.voiceOn(0, 48, 100);
    double d2 = 0, x2 = 0; float last = 0;
    for (int b = 0; b < to; ++b)
    {
        mpc::ProcessContext c; c.outputs = o.data(); c.numOutputs = 24; c.numFrames = 512; c.sampleRate = 44100.0;
        p.renderVoice(c, false);
        for (int i = 0; i < 512; ++i) { const float x = buf[0][i]; if (b >= from) { d2 += (x - last) * (x - last); x2 += x * x; } last = x; }
    }
    return std::sqrt(d2 / (x2 + 1e-30));
}

int main()
{
    P p;
    // defaults mirror the amp envelope, bus by bus
    for (int b = 0; b < kBuses; ++b)
        for (int k = 0; k < 4; ++k)
        {   // 2026-12-06: times in honest units (both envelopes alike); filter SUSTAIN stays linear (it moves octaves)
            const float raw = kBusPresets[b][kIdxAttack + k];
            const float want = k == kFeDec || k == kFeRel ? sixteen04::oldMsFader(raw) : raw;
            CHECK(p.param(P::kFEnv0 + b * kFEP + k).def == want, "bus %d filter env %d default = amp's (%g vs %g)", b + 1, k, p.param(P::kFEnv0 + b * kFEP + k).def, want);
            if (k != kFeSus) CHECK(p.param(P::kBusVoice0 + b * kVP + kIdxAttack + k).def == want, "bus %d amp env %d default", b + 1, k);
            else CHECK(p.param(P::kBusVoice0 + b * kVP + kIdxSustain).def == sixteen04::sustainFader(raw), "bus %d amp sustain fader", b + 1);
        }
    // a filter envelope that decays to 0 sustain: bright at first, dark later, while the amp stays full
    const double early = brightness(1.0f, 0.0f, 0, 2), late = brightness(1.0f, 0.0f, 120, 130);   // 400 ms decay; late = ~1.4 s
    CHECK(early > 2.0 * late, "decaying filter env: early %.4f > late %.4f", early, late);
    // full sustain: stays bright
    const double held = brightness(1.0f, 100.0f, 120, 130);
    CHECK(held > 2.0 * late, "sustained filter env bright (%.4f) vs closed (%.4f)", held, late);
    // slow filter attack: dark at first
    const double slowEarly = brightness(2000.0f, 100.0f, 0, 2);
    CHECK(slowEarly < 0.6 * brightness(1.0f, 100.0f, 0, 2), "slow filter attack starts dark (%.4f)", slowEarly);
    // presets: Mountain King's pad (bus 5) filter env = its amp env
    for (int i = 0; i < p.numPrograms(); ++i)
    {
        p.setProgram(i);
        for (int b = 0; b < kBuses; ++b)
            for (int k = 0; k < 4; ++k)
                if (k == kFeSus)   // amp fader = sqrt of the filter's linear level: the same sustain as before
                    CHECK(std::fabs(sixteen04::sustainFader(p.get(P::kFEnv0 + b * kFEP + k)) - p.get(P::kBusVoice0 + b * kVP + kIdxSustain)) < 0.01f, "program %d bus %d: sustain", i, b + 1);
                else CHECK(p.get(P::kFEnv0 + b * kFEP + k) == p.get(P::kBusVoice0 + b * kVP + kIdxAttack + k), "program %d bus %d: filter env %d = amp", i, b + 1, k);
    }
    // FX defaults (Eugene 2026-12-05): every send 0 %, every return 50 %; the classics keep the old wet mix
    {
        P q;
        for (int b = 0; b < kBuses; ++b) for (int k = 0; k < 4; ++k) CHECK(q.param(P::kBusVoice0 + b * kVP + kIdxSend1 + k).def == 0.0f, "bus %d send %d default 0", b + 1, k + 1);
        for (int r : { P::kDrvRet, P::kChRet, P::kDlRet, P::kRvRet }) CHECK(q.param(r).def == 50.0f, "return %d default 50", r);
        for (int i = 0; i < q.numPrograms(); ++i)
        {
            q.setProgram(i);
            const std::string nm = q.programs_[(size_t)i].name;
            if (nm != "Prelude" && nm != "Mission" && nm != "Canon" && nm != "Elise") continue;
            for (int b = 0; b < kBuses; ++b)
            {
                auto wet = [&](int k, int r) { return q.get(P::kBusVoice0 + b * kVP + kIdxSend1 + k) * q.get(r) / 100.0f; };
                CHECK(wet(0, P::kDrvRet) == 0.0f && wet(1, P::kChRet) == 0.0f, "%s bus %d: no drive / chorus", nm.c_str(), b + 1);
                CHECK(std::fabs(wet(2, P::kDlRet) - 35.0f) < 1e-3f && std::fabs(wet(3, P::kRvRet) - 30.0f) < 1e-3f, "%s bus %d: old delay 35 / reverb 30", nm.c_str(), b + 1);
            }
        }
    }
    std::printf("%s (%d failures)\n", fails ? "FAILED" : "fenv_test OK", fails);
    return fails ? 1 : 0;
}
