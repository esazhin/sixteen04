// mute_test.cpp - page / stage MUTE: steps keep running (same positions, same timing), only silent; unmute = back at once.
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

struct Run { std::vector<int> pos; std::vector<int> sounding; };   // per step fired: position, and whether a note started
static Run play(std::function<void(P&, int)> edit, int blocks = 3000)
{
    P p; p.set(P::kPort, 1.0f); p.prepare(44100.0, 256);    // notes are watched at the MIDI port
    std::vector<std::vector<float>> buf(24, std::vector<float>(256)); std::vector<float*> o(24); for (int c = 0; c < 24; ++c) o[c] = buf[c].data();
    Run r; int lastOn = 0;
    p.noteTap_ = [&](bool on, int, int) { if (on) ++lastOn; };
    unsigned last = 0;
    for (int b = 0; b < blocks; ++b)
    {
        edit(p, b);
        const int before = lastOn;
        mpc::ProcessContext c; c.outputs = o.data(); c.numOutputs = 24; c.numFrames = 256; c.sampleRate = 44100.0;
        c.transport.valid = c.transport.playing = c.transport.ppqValid = c.transport.tempoValid = true;
        c.transport.bpm = 120; c.transport.ppqPos = b * 256 * 120 / 60.0 / 44100.0;
        p.process(c);
        if (p.lines_[0].steps != last) { last = p.lines_[0].steps; r.pos.push_back(p.lines_[0].pos); r.sounding.push_back(lastOn > before); }
    }
    return r;
}

int main()
{
    const Run base = play([](P&, int) {});
    const Run st1 = play([](P& p, int) { p.set(P::kStageMute0 + 0, 1.0f); });
    const Run page = play([](P& p, int) { p.set(P::kPageMute0 + 0, 1.0f); });
    CHECK(base.pos == st1.pos && base.pos == page.pos, "muting must not change which steps play when");
    int s1 = 0, s9 = 0, pg = 0;
    for (size_t k = 0; k < st1.pos.size(); ++k)
    {
        if (st1.pos[k] < 8) s1 += st1.sounding[k]; else s9 += st1.sounding[k];
        pg += page.sounding[k];
        CHECK(base.sounding[k], "unmuted step %d should sound", base.pos[k] + 1);
    }
    CHECK(s1 == 0, "stage 1 muted: steps 1-8 still sounded %d times", s1);
    CHECK(s9 > 10, "stage 1 muted: steps 9-16 should still sound");
    CHECK(pg == 0, "page 1 muted: %d notes sounded", pg);
    // unmute mid-run: notes come back on the very next step
    const Run back = play([](P& p, int b) { p.set(P::kPageMute0 + 0, b < 1500 ? 1.0f : 0.0f); });
    bool after = false; size_t firstAfter = 0;
    for (size_t k = 0; k < back.pos.size(); ++k) if (k > 0 && back.sounding[k] && !after) { after = true; firstAfter = k; }
    CHECK(after && back.pos == base.pos, "unmute: same positions, sound returns (first at step #%zu)", firstAfter);
    // an ALONE stage muted on its own line
    const Run al = play([](P& p, int) { p.set(P::kStandalone0 + 1, 1.0f); p.set(P::kStageMute0 + 1, 1.0f); });
    int alSound = 0; for (size_t k = 0; k < al.pos.size(); ++k) alSound += al.sounding[k];
    CHECK(alSound > 10, "muting standalone stage 2 must leave the main line (stage 1) sounding");
    std::printf(fails ? "FAIL\n" : "PASS\n");
    return fails ? 1 : 0;
}
