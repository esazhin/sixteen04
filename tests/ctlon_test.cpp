// ctlon_test.cpp - moving a step's CONTROL switch turns its control on (2026-12-20: switches set to SKIP / RESET did
// nothing while the step number was not red, and all 16 steps kept playing). A preset or project load, which moves
// many switches at once, must not turn any on. Both builds.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <dlfcn.h>
#define private public
#define protected public
#include "Sixteen04.cpp"
using P = Sixteen04;
static int fails = 0, cases = 0;
#define CHECK(c, ...) do { ++cases; if (!(c)) { ++fails; std::printf("FAIL: "); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)
static void hostSet(P& p, int i, float v) { p.set(i, v); p.parameterChanged(i, v); }
static void wait(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

int main()
{
    {   // one switch to RESET on step 5: its control comes on, the line loops 1-4
        P p; p.prepare(44100.0, 256); p.setProgram(0); wait(60);
        CHECK(!p.getBool(P::kCtlOn0 + 4), "Init: step 5 control should start off");
        hostSet(p, P::kCtl0 + 4, 0.0f); wait(60);                                  // 0 = Reset
        CHECK(p.getBool(P::kCtlOn0 + 4), "moving step 5's switch did not turn its control on");
        std::vector<std::vector<float>> buf(24, std::vector<float>(256)); std::vector<float*> o(24);
        for (int c = 0; c < 24; ++c) o[c] = buf[c].data();
        double ppq = 0; unsigned ls = 0; int maxPos = -1;
        for (int b = 0; b < 600; ++b)
        {
            mpc::ProcessContext c; c.outputs = o.data(); c.numOutputs = 24; c.numFrames = 256; c.sampleRate = 44100.0;
            c.transport.valid = true; c.transport.playing = true; c.transport.ppqValid = true; c.transport.bpm = 120;
            c.transport.ppqPos = ppq; p.process(c); ppq += 256 * 120 / 60.0 / 44100.0;
            if (p.lines_[0].steps != ls) { ls = p.lines_[0].steps; maxPos = std::max(maxPos, p.lines_[0].pos); }
        }
        CHECK(ls > 8 && maxPos == 3, "RESET on step 5: played up to step %d over %u steps (want 4)", maxPos + 1, ls);
        hostSet(p, P::kCtlOn0 + 4, 0.0f); wait(60);                                // the pill still switches it off
        CHECK(!p.getBool(P::kCtlOn0 + 4), "tapping the step number off was undone");
        hostSet(p, P::kCtl0 + 6, 2.0f); hostSet(p, P::kCtl0 + 6, 1.0f); hostSet(p, P::kCtl0 + 6, 0.0f); wait(60);   // a drag
        CHECK(p.getBool(P::kCtlOn0 + 6), "dragging step 7's switch did not turn its control on");
    }
    {   // several switches at once (a load): none comes on
        P p; p.prepare(44100.0, 256); p.setProgram(0); wait(60);
        for (int i = 0; i < P::kSteps; ++i) hostSet(p, P::kCtl0 + i, 0.0f);
        wait(60);
        int on = 0; for (int i = 0; i < P::kSteps; ++i) on += p.getBool(P::kCtlOn0 + i);
        CHECK(on == 0, "moving all 64 switches at once turned %d controls on", on);
    }
    {   // every preset: loading it leaves CONTROL on/off as the preset has it
        P p; p.prepare(44100.0, 256);
        for (int g = 0; g < p.numPrograms(); ++g)
        {
            p.setProgram(g);
            for (int i = 0; i < p.numParams(); ++i) p.parameterChanged(i, p.get(i));   // the host replays the values
            std::vector<int> want(P::kSteps); for (int i = 0; i < P::kSteps; ++i) want[i] = p.getBool(P::kCtlOn0 + i);
            wait(40);
            int diff = 0; for (int i = 0; i < P::kSteps; ++i) diff += p.getBool(P::kCtlOn0 + i) != want[i];
            CHECK(diff == 0, "preset %s: %d CONTROL on/off changed after loading", p.programName(g), diff);
        }
    }
    std::printf("%d cases, %d failed\n", cases, fails);
    return fails ? 1 : 0;
}
