// phase_test.cpp - no cancellations (Eugene 2026-12-06): blending two waves, or stacking voices on one pitch, must never lose the fundamental.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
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

// render bus 1 holding A3 (57, 220 Hz) with an open filter; returns the mono signal of pair 1
static std::vector<float> render(std::initializer_list<std::pair<int, float>> set, int frames = 44100)
{
    P p; p.set(P::kPort, 0.0f); p.prepare(44100.0, 512);
    for (int r : { P::kDrvRet, P::kChRet, P::kDlRet, P::kRvRet }) p.set(r, 0.0f);
    p.set(P::kBusVoice0 + kIdxCutoff, 100.0f); p.set(P::kBusVoice0 + kIdxEnvAmt, 0.0f); p.set(P::kBusVoice0 + kIdxKeyTrk, 0.0f);
    p.set(P::kBusVoice0 + kIdxSustain, 100.0f); p.set(P::kBusVoice0 + kIdxRes, 0.0f);
    for (auto& kv : set) p.set(kv.first, kv.second);
    std::vector<std::vector<float>> buf(24, std::vector<float>(512)); std::vector<float*> o(24); for (int c = 0; c < 24; ++c) o[c] = buf[c].data();
    p.voiceOn(0, 57, 100);
    std::vector<float> out;
    for (int done = 0; done < frames; done += 512)
    {
        mpc::ProcessContext c; c.outputs = o.data(); c.numOutputs = 24; c.numFrames = 512; c.sampleRate = 44100.0;
        p.renderVoice(c);
        out.insert(out.end(), buf[0].begin(), buf[0].end());
    }
    out.erase(out.begin(), out.begin() + 4410);                  // skip the attack
    return out;
}
static double rms(const std::vector<float>& x) { double e = 0; for (float v : x) e += (double)v * v; return std::sqrt(e / x.size()); }
static double mag(const std::vector<float>& x, double hz)       // Goertzel magnitude, normalised
{
    const double w = 2 * M_PI * hz / 44100.0, c = 2 * std::cos(w); double s1 = 0, s2 = 0;
    for (float v : x) { const double s0 = v + c * s1 - s2; s2 = s1; s1 = s0; }
    return std::sqrt(s1 * s1 + s2 * s2 - c * s1 * s2) / x.size();
}

static const char* kWave[6] = { "SINE", "TRI", "SAW", "SQUARE", "PULSE", "NOISE" };
int main()
{
    const int S = P::kStack0, W = P::kBusVoice0 + kIdxWave;
    double one[5];
    for (int w = 0; w < 5; ++w) one[w] = mag(render({ { W, (float)w } }), 220);
    // BLEND 50 %: the fundamental of A + B must be close to the average of the two (a crossfade, not a comb)
    for (int a = 0; a < 5; ++a)
        for (int b = 0; b < 5; ++b)
        {
            auto x = render({ { W, (float)a }, { S + kStBlendWave, (float)b }, { S + kStBlend, 50.0f } }, 22050);
            const double got = mag(x, 220), want = 0.5 * (one[a] + one[b]);
            CHECK(got > 0.9 * want, "blend %s + %s: fundamental %.1f dB below a crossfade", kWave[a], kWave[b], 20 * std::log10(got / want));
        }
    // VOICES on one pitch (DETUNE 0, INTERVAL 0): the same as one voice, never thinner
    for (int w = 0; w < 5; ++w)
        for (int n = 2; n <= 7; ++n)
        {
            auto x = render({ { W, (float)w }, { S + kStVoices, (float)n }, { S + kStDetune, 0.0f }, { S + kStInterval, 0.0f } }, 22050);
            const double got = mag(x, 220);
            CHECK(got > 0.9 * one[w], "%s x %d voices, no detune: fundamental %.1f dB vs one voice", kWave[w], n, 20 * std::log10(got / one[w]));
        }
    // octave / fifth stacks: every voice's fundamental present at full strength (phases aligned)
    for (int w = 0; w < 5; ++w)
    {
        auto x = render({ { W, (float)w }, { S + kStVoices, 2 }, { S + kStInterval, 12 }, { S + kStDetune, 0.0f } }, 22050);
        CHECK(mag(x, 440) > 0.55 * one[w] && mag(x, 220) > 0.55 * one[w], "%s +12: 220 %.3f 440 %.3f (one %.3f)", kWave[w], mag(x, 220), mag(x, 440), one[w]);
    }
    std::printf(fails ? "phase_test FAILED (%d failures)\n" : "phase_test OK (0 failures)\n", fails);
    return fails ? 1 : 0;
}
