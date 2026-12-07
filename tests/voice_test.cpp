// voice_test.cpp - the built-in voice: accent is clearly louder and brighter; filter modes, EQ and every wave
// stay finite; the cutoff readout follows the log scale.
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
#include "Sixteen01.cpp"

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { ++fails; std::printf("FAIL: "); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

struct Stats { double rms = 0, bright = 0; bool finite = true; };
static Stats play(bool accent, int vel, std::initializer_list<std::pair<int, float>> set = {})
{
    Sixteen01 p; p.set(Sixteen01::kPort, 0.0f); p.prepare(44100.0, 256);
    for (auto& kv : set) p.set(Sixteen01::kBusVoice0 + kv.first, kv.second);
    std::vector<std::vector<float>> buf(24, std::vector<float>(256)); std::vector<float*> o(24); for (int c = 0; c < 24; ++c) o[c] = buf[c].data();
    p.voiceOn(0, 48, vel, accent);
    Stats s; double e = 0, d = 0; float prev = 0; int n = 0;
    for (int b = 0; b < 30; ++b)                                   // first ~170 ms: the accent sweep lives here
    {
        mpc::ProcessContext c; c.outputs = o.data(); c.numOutputs = 24; c.numFrames = 256; c.sampleRate = 44100.0;
        p.renderVoice(c, false);
        for (float x : buf[0]) { e += (double)x * x; d += (double)(x - prev) * (x - prev); prev = x; s.finite &= std::isfinite(x); ++n; }
    }
    s.rms = std::sqrt(e / n); s.bright = std::sqrt(d / n) / (s.rms + 1e-12);   // derivative / level ~ brightness
    return s;
}

int main()
{
    const Stats plain = play(false, 100), acc = play(true, 127);
    const double db = 20 * std::log10(acc.rms / plain.rms);
    std::printf("accent vs plain: %+.1f dB, brightness x%.2f\n", db, acc.bright / plain.bright);
    CHECK(db > 4.0, "accent should be clearly louder (got %+.1f dB)", db);
    CHECK(acc.bright > 1.3 * plain.bright, "accent should be clearly brighter");
    const Stats noAcc = play(true, 127, { { kIdxAccent, 0.0f } }), velOnly = play(false, 127);
    CHECK(std::fabs(noAcc.rms - velOnly.rms) < 1e-9, "ACCENT at 0 %% should act like plain velocity 127");
    for (int mode = 0; mode < 3; ++mode)
        for (int wave = 0; wave < 6; ++wave)
        {
            Stats s = play(true, 110, { { kIdxMode, (float)mode }, { kIdxWave, (float)wave }, { kIdxDrive, 80.0f }, { kIdxRes, 95.0f },
                                        { kIdxEqLow, 12.0f }, { kIdxEqHigh, -12.0f } });
            CHECK(s.finite && s.rms > 1e-4 && s.rms < 2.0, "mode %d wave %d: rms %.4f finite %d", mode, wave, s.rms, (int)s.finite);
        }
    Stats lp = play(false, 100, { { kIdxMode, 0.0f } }), hp = play(false, 100, { { kIdxMode, 2.0f } });
    CHECK(hp.bright > lp.bright, "HP should be brighter than LP");
    Sixteen01 p; std::string t;
    p.formatValue(Sixteen01::kBusVoice0 + kIdxCutoff, 0.0f, t);   CHECK(t == "30 Hz", "cutoff 0 %% -> %s", t.c_str());
    p.formatValue(Sixteen01::kBusVoice0 + kIdxCutoff, 100.0f, t); CHECK(t == "16.0 kHz", "cutoff 100 %% -> %s", t.c_str());
    p.formatValue(Sixteen01::kBusVoice0 + kIdxCutoff, 54.0f, t);  std::printf("cutoff 54 %% -> %s\n", t.c_str());
    std::printf(fails ? "FAIL\n" : "PASS\n");
    return fails ? 1 : 0;
}
