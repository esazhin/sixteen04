// shown_test.cpp - the fader cap you see sits on the note that plays (Eugene 2026-12-06).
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
static void settle() { std::this_thread::sleep_for(std::chrono::milliseconds(60)); }
int main()
{
    P p; p.prepare(44100.0, 512); settle();
    for (int q : { 1, 2, 0 })
    {
        const int semis = q == 1 ? 12 : q == 2 ? 24 : 0;
        p.set(P::kQuant, (float)q);
        for (float v : { 0.0f, 0.04f, 0.37f, 0.52f, 0.96f, 1.0f })
        {
            p.set(P::kPitch0 + 5, v); settle();
            const float shown = p.get(P::kPitchShown0 + 5), pitch = p.get(P::kPitch0 + 5);
            if (semis)
            {
                CHECK(std::fabs(shown * semis - std::round(shown * semis)) < 1e-4f, "quant %d, fader %.2f: cap %.4f on a tick", q, v, shown);
                CHECK(p.noteForValue(shown, 60) == p.noteForValue(pitch, 60), "quant %d, fader %.2f: cap shows the note that plays", q, v);
            }
            else CHECK(std::fabs(shown - pitch) < 1e-5f, "FREE: cap follows the fader (%.4f vs %.4f)", shown, pitch);
        }
    }
    std::printf(fails ? "shown_test FAILED (%d failures)\n" : "shown_test OK (0 failures)\n", fails);
    return fails ? 1 : 0;
}
