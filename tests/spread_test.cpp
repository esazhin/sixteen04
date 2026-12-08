// spread_test.cpp - STACK stereo SPREAD: the pairing / pan law (Eugene's 5-voice example) and the rendered stereo.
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
static bool near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

// render bus 1 with the given stack, return rms of L and R and the L/R correlation
static void render(int nv, float interval, float spread, double& rl, double& rr, double& corr)
{
    P p; p.set(P::kPort, 0.0f); p.prepare(44100.0, 512);
    p.set(P::kStack0 + kStVoices, (float)nv); p.set(P::kStack0 + kStDetune, 0.0f); p.set(P::kStack0 + kStInterval, interval);
    p.set(P::kSpread0, spread);
    for (int q = 0; q < 4; ++q) p.set(P::kBusVoice0 + kIdxSend1 + q, 0.0f);
    p.set(P::kBusVoice0 + kIdxWave, 0.0f);                 // sine
    p.set(P::kBusVoice0 + kIdxCutoff, 100.0f);             // wide open (0-100 %)
    std::vector<std::vector<float>> buf(24, std::vector<float>(512)); std::vector<float*> o(24); for (int c = 0; c < 24; ++c) o[c] = buf[c].data();
    p.voiceOn(0, 57, 100);
    double sl = 0, sr = 0, slr = 0;
    for (int b = 0; b < 40; ++b)
    {
        mpc::ProcessContext c; c.outputs = o.data(); c.numOutputs = 24; c.numFrames = 512; c.sampleRate = 44100.0;
        p.renderVoice(c, false);
        if (b < 10) continue;
        for (int i = 0; i < 512; ++i) { sl += buf[0][i] * buf[0][i]; sr += buf[1][i] * buf[1][i]; slr += buf[0][i] * buf[1][i]; }
    }
    rl = std::sqrt(sl); rr = std::sqrt(sr); corr = slr / std::sqrt(sl * sr + 1e-30);
}

int main()
{
    // Eugene's example, 5 voices: 1 centre, 2 & 4 left, 3 & 5 right; 2/3 at SPREAD, 4/5 at half until 2/3 hit 100 %
    CHECK(stackPan(0, 5, 1.5f) == 0.0f, "voice 1 of 5 stays centred");
    CHECK(near(stackPan(1, 5, 0.2f), -0.2f) && near(stackPan(2, 5, 0.2f), 0.2f), "20 %%: 2 / 3 at 20 %%");
    CHECK(near(stackPan(3, 5, 0.2f), -0.1f) && near(stackPan(4, 5, 0.2f), 0.1f), "20 %%: 4 / 5 at 10 %%");
    CHECK(near(stackPan(1, 5, 0.5f), -0.5f) && near(stackPan(4, 5, 0.5f), 0.25f), "50 %%: 2 at 50 %%, 5 at 25 %%");
    CHECK(near(stackPan(2, 5, 1.4f), 1.0f) && near(stackPan(4, 5, 1.4f), 0.7f), "140 %%: 3 stopped at 100 %%, 5 still opening (70 %%)");
    CHECK(near(stackPan(3, 5, 2.0f), -1.0f) && near(stackPan(4, 5, 2.0f), 1.0f), "200 %%: all out at 100 %%");
    // even counts: no centre
    CHECK(near(stackPan(0, 2, 1.0f), -1.0f) && near(stackPan(1, 2, 1.0f), 1.0f), "2 voices at 100 %%: hard left / right");
    for (int nv = 2; nv <= 8; nv += 2) for (int k = 0; k < nv; ++k) CHECK(stackPan(k, nv, 1.0f) != 0.0f, "even %d: voice %d off centre", nv, k + 1);
    // every count: monotone in SPREAD, within -1..1, pairs mirror, first pair furthest out
    for (int nv = 1; nv <= 8; ++nv)
        for (int k = 0; k < nv; ++k)
        {
            float last = 0.0f;
            for (int s = 0; s <= 200; ++s)
            {
                const float a = std::fabs(stackPan(k, nv, s / 100.0f));
                CHECK(a >= last - 1e-6f && a <= 1.0f, "nv %d voice %d not monotone at %d %%", nv, k + 1, s);
                last = a;
            }
            CHECK(near(std::fabs(stackPan(k, nv, 2.0f)), nv % 2 && k == 0 ? 0.0f : 1.0f), "nv %d voice %d at 200 %%", nv, k + 1);
        }
    // rendered: SPREAD 0 = mono as before; 2 voices an octave apart at 100 % = each side has one voice only
    double l, r, c;
    render(2, 12.0f, 0.0f, l, r, c);
    CHECK(near((float)(l / r), 1.0f) && c > 0.999, "SPREAD 0 is mono (corr %.4f)", c);
    const double mono = l;
    render(2, 12.0f, 100.0f, l, r, c);
    CHECK(std::fabs(c) < 0.05, "2 voices an octave apart, 100 %%: L and R independent (corr %.3f)", c);
    CHECK(l > 0.6 * mono && r > 0.6 * mono, "both sides sound (%.1f %.1f vs mono %.1f)", l, r, mono);
    render(3, 12.0f, 100.0f, l, r, c);
    CHECK(near((float)(l / r), 1.0f) || std::fabs(l / r - 1.0) < 0.05, "3 voices: balanced L/R (%.2f)", l / r);
    std::printf(fails ? "FAIL\n" : "PASS\n");
    return fails ? 1 : 0;
}
