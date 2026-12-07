// stack_test.cpp - the per-bus voice stack: VOICES / DETUNE / INTERVAL (climb) / BLEND WAVE / BLEND.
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
        p.renderVoice(c, false);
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
static bool finite(const std::vector<float>& x) { for (float v : x) if (!std::isfinite(v)) return false; return true; }

int main()
{
    const int S = P::kStack0, W = P::kBusVoice0 + kIdxWave;
    auto sine1 = render({ { W, 0 } });
    std::printf("1 sine: rms %.3f  220Hz %.4f  440Hz %.4f\n", rms(sine1), mag(sine1, 220), mag(sine1, 440));
    // INTERVAL climb: 3 sine voices at +12 -> 220, 440, 880 Hz all present
    auto oct = render({ { W, 0 }, { S + kStVoices, 3 }, { S + kStInterval, 12 }, { S + kStDetune, 0 } });
    std::printf("3 sines +12: 220 %.4f 440 %.4f 880 %.4f 1760 %.4f\n", mag(oct, 220), mag(oct, 440), mag(oct, 880), mag(oct, 1760));
    CHECK(mag(oct, 440) > 0.3 * mag(oct, 220) && mag(oct, 880) > 0.3 * mag(oct, 220), "+12 climb should stack octaves");
    CHECK(mag(oct, 1760) < 0.1 * mag(oct, 220), "only 3 voices: no 4th octave");
    auto fifth = render({ { W, 0 }, { S + kStVoices, 2 }, { S + kStInterval, 7 }, { S + kStDetune, 0 } });
    const double e5 = 220 * std::pow(2.0, 7 / 12.0);
    CHECK(mag(fifth, e5) > 0.3 * mag(fifth, 220), "+7 with 2 voices should add the fifth (%.4f vs %.4f)", mag(fifth, e5), mag(fifth, 220));
    // DETUNE: 2 sines detuned by 100 cents total -> energy around 220*2^(+-0.5/12), little exactly at 220
    auto det = render({ { W, 0 }, { S + kStVoices, 2 }, { S + kStDetune, 100 } });
    const double lo = 220 * std::pow(2.0, -0.5 / 12), hi = 220 * std::pow(2.0, 0.5 / 12);
    CHECK(mag(det, lo) > 3 * mag(det, 220) && mag(det, hi) > 3 * mag(det, 220), "DETUNE 100 should split the pitch to +-50 cents");
    // level: 8 voices unison is not 8x louder (phase-spread, 1/sqrt(n))
    auto eight = render({ { W, 2 }, { S + kStVoices, 8 }, { S + kStDetune, 20 } }), one = render({ { W, 2 } });
    std::printf("saw 1 voice rms %.3f, 8 voices rms %.3f\n", rms(one), rms(eight));
    CHECK(rms(eight) < 2.0 * rms(one) && rms(eight) > 0.5 * rms(one), "8 voices should stay near one voice's level");
    // BLEND: 100 % blend to square == square as the main wave; 0 % == the main wave
    auto sq = render({ { W, 3 } }), b100 = render({ { W, 0 }, { S + kStBlendWave, 3 }, { S + kStBlend, 100 } });
    auto b0 = render({ { W, 0 }, { S + kStBlendWave, 3 }, { S + kStBlend, 0 } });
    CHECK(std::fabs(rms(b100) - rms(sq)) < 0.05 * rms(sq), "BLEND 100 to square should sound like square (%.3f vs %.3f)", rms(b100), rms(sq));
    CHECK(std::fabs(rms(b0) - rms(sine1)) < 1e-6, "BLEND 0 should be the main wave only");
    auto b50 = render({ { W, 0 }, { S + kStBlendWave, 3 }, { S + kStBlend, 50 } });
    CHECK(mag(b50, 660) > 0.2 * mag(sq, 660), "BLEND 50 should carry the square's 3rd harmonic");
    // noise in a stack is counted once
    auto n1 = render({ { W, 5 } }), n8 = render({ { W, 5 }, { S + kStVoices, 8 } });
    CHECK(std::fabs(rms(n8) - rms(n1)) < 0.15 * rms(n1), "noise: 8 voices should not be louder (%.3f vs %.3f)", rms(n8), rms(n1));
    // every combination stays finite
    for (int w = 0; w < 6; ++w) for (int wb = 0; wb < 6; ++wb)
    {
        auto x = render({ { W, (float)w }, { S + kStVoices, 8 }, { S + kStInterval, 12 }, { S + kStDetune, 100 }, { S + kStBlendWave, (float)wb }, { S + kStBlend, 50 } }, 8192);
        CHECK(finite(x) && rms(x) > 1e-4 && rms(x) < 2.0, "wave %d blend %d: rms %.4f", w, wb, rms(x));
    }
    std::printf(fails ? "FAIL\n" : "PASS\n");
    return fails ? 1 : 0;
}
