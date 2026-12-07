// outputs_test.cpp - Sixteen01 audio routing: Mix / Separate pairs and the four send pairs.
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

// energy per output channel for one bus-2 note (bus 2 = index 1)
static std::vector<double> render(bool separate, float send[4], bool nullSends = false)
{
    Sixteen01 p; p.set(Sixteen01::kPort, 0.0f); p.prepare(44100.0, 256);
    p.set(Sixteen01::kOutMode, separate ? 1.0f : 0.0f);
    for (int q = 0; q < 4; ++q) p.set(Sixteen01::kBusVoice0 + 1 * kVP + kIdxSend1 + q, send[q]);
    std::vector<std::vector<float>> buf(24, std::vector<float>(256));
    std::vector<float*> outs(24); for (int c = 0; c < 24; ++c) outs[c] = (nullSends && c >= 16) ? nullptr : buf[c].data();
    std::vector<double> e(24, 0.0);
    p.voiceOn(1, 60, 100);
    for (int blk = 0; blk < 40; ++blk)
    {
        mpc::ProcessContext c; c.outputs = outs.data(); c.numOutputs = 24; c.numFrames = 256; c.sampleRate = 44100.0;
        p.renderVoice(c, false);
        for (int ch = 0; ch < 24; ++ch) if (outs[ch]) for (float x : buf[ch]) e[ch] += (double)x * x;
    }
    return e;
}

int main()
{
    float sends[4] = { 100.0f, 50.0f, 0.0f, 25.0f };
    auto mix = render(false, sends);
    CHECK(mix[0] > 1.0 && mix[1] > 1.0, "MIX: bus 2 should be on pair 1 (%.2f %.2f)", mix[0], mix[1]);
    CHECK(mix[2] == 0.0 && mix[3] == 0.0, "MIX: pair 2 should be silent");
    auto sep = render(true, sends);
    CHECK(sep[0] == 0.0 && sep[1] == 0.0, "SEPARATE: pair 1 should be silent for a bus-2 note");
    CHECK(std::fabs(sep[2] - mix[0]) < 1e-6 * mix[0] + 1e-9, "SEPARATE: pair 2 should carry what MIX put on pair 1 (%.4f vs %.4f)", sep[2], mix[0]);
    // sends: pair 9 = channels 16/17 ... amplitude scales with the send, energy with its square
    const double dry = mix[0];
    CHECK(std::fabs(mix[16] / dry - 1.0) < 1e-4, "SEND 1 at 100%% should equal the dry level (%.4f)", mix[16] / dry);
    CHECK(std::fabs(mix[18] / dry - 0.25) < 1e-4, "SEND 2 at 50%% should be a quarter of the energy (%.4f)", mix[18] / dry);
    CHECK(mix[20] == 0.0, "SEND 3 at 0%% should be silent");
    CHECK(std::fabs(mix[22] / dry - 0.0625) < 1e-4, "SEND 4 at 25%% should be 1/16 of the energy (%.4f)", mix[22] / dry);
    for (int ch : { 4, 5, 14, 15 }) CHECK(sep[ch] == 0.0, "SEPARATE: channel %d (another bus) should be silent", ch);
    auto nul = render(false, sends, true);                    // unconnected send pins must not crash
    CHECK(std::fabs(nul[0] - mix[0]) < 1e-9 + 1e-6 * mix[0], "missing send outputs changed the dry signal");
    std::printf(fails ? "FAIL\n" : "PASS\n");
    return fails ? 1 : 0;
}
