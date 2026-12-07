// edit_test.cpp - NOTE ENTRY (16 notes played set a page's faders, then it switches off; FOLLOW does not move) and
// stage COPY / PASTE (COPY lights, PASTE shows on the others, PASTE copies the 8 steps and the stage's settings).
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
static void wait() { std::this_thread::sleep_for(std::chrono::milliseconds(60)); }   // the worker runs every 8 ms

int main()
{
    P p; p.set(P::kPort, 0.0f); p.prepare(44100.0, 256);
    std::vector<std::vector<float>> buf(24, std::vector<float>(256)); std::vector<float*> o(24); for (int c = 0; c < 24; ++c) o[c] = buf[c].data();
    auto block = [&](std::vector<mpc::MidiEvent> ev) {
        mpc::ProcessContext c; c.outputs = o.data(); c.numOutputs = 24; c.numFrames = 256; c.sampleRate = 44100.0;
        c.midi = ev.data(); c.numMidiEvents = (int)ev.size(); p.process(c); };
    // ---- NOTE ENTRY on page 2 (2 OCT, base A2 = 45): notes in range, below (folded up), above (folded down)
    p.set(P::kQuant, 2.0f); p.set(P::kFollow, 1.0f);
    p.set(P::kPageBase0 + 1, (float)(45 - kPageBaseLo));
    p.set(P::kNoteIn0 + 1, 1.0f); wait();
    CHECK(p.getInt(P::kNoteStep) == 1, "entry on: next step 1 (got %d)", p.getInt(P::kNoteStep));
    const int notes[16] = { 45, 47, 48, 52, 57, 69, 33, 81, 50, 55, 60, 64, 62, 59, 57, 45 };
    for (int k = 0; k < 16; ++k)
    {
        block({ mpc::MidiEvent::noteOn(0, notes[k], 100) }); block({ mpc::MidiEvent::noteOff(0, notes[k]) });
        for (int z = 0; z < 30; ++z) block({});
        wait();
        if (k == 7) CHECK(p.getInt(P::kNoteStep) == 9, "after 8 notes: next step 9 (got %d)", p.getInt(P::kNoteStep));
    }
    for (int k = 0; k < 16; ++k)
    {
        int d = notes[k] - 45; while (d < 0) d += 12; while (d > 24) d -= 12;
        const float want = (float)d / 24.0f, got = p.get(P::kPitch0 + 16 + k);
        CHECK(std::fabs(got - want) < 1e-4f, "step %d: note %d -> fader %.3f (got %.3f)", 17 + k, notes[k], want, got);
    }
    CHECK(!p.getBool(P::kNoteIn0 + 1) && p.getInt(P::kNoteStep) == 0, "after 16 notes entry switches itself off");
    CHECK(p.followBase_.load() < 0, "FOLLOW did not move while entering (base %d)", p.followBase_.load());
    // one page at a time
    p.set(P::kNoteIn0 + 0, 1.0f); wait(); p.set(P::kNoteIn0 + 2, 1.0f); wait();
    CHECK(!p.getBool(P::kNoteIn0 + 0) && p.getBool(P::kNoteIn0 + 2), "a second page's entry takes over");
    p.set(P::kNoteIn0 + 2, 0.0f); wait();
    CHECK(p.noteInPage_.load() < 0 && p.getInt(P::kNoteStep) == 0, "entry off");
    // ---- COPY stage 3 -> PASTE onto stages 6
    for (int i = 0; i < 8; ++i) { p.set(P::kPitch0 + 16 + i, i / 24.0f); p.set(P::kPlay0 + 16 + i, (float)(i % 3)); p.set(P::kBus0 + 16 + i, (float)(i % 3)); }
    p.set(P::kStageBus0 + 2, 6.0f); p.set(P::kStageRnd0 + 2, 1.0f);
    p.set(P::kCopy0 + 2, 1.0f); wait();
    CHECK(p.getInt(P::kCopyState0 + 2) == 1 && p.getInt(P::kCopyState0 + 5) == 2 && p.getInt(P::kCopyState0 + 0) == 2, "COPY lit, PASTE on the others");
    CHECK(!p.getBool(P::kCopy0 + 2), "COPY button pops back");
    p.set(P::kPaste0 + 5, 1.0f); wait();
    bool same = true;
    for (int i = 0; i < 8; ++i)
        for (int b : { (int)P::kPitch0, (int)P::kPlay0, (int)P::kBus0, (int)P::kCtl0, (int)P::kCtlOn0 })
            same &= p.get(b + 40 + i) == p.get(b + 16 + i);
    CHECK(same, "stage 6's steps = stage 3's");
    CHECK(p.getInt(P::kStageBus0 + 5) == 6 && p.getBool(P::kStageRnd0 + 5), "stage settings copied (bus %d)", p.getInt(P::kStageBus0 + 5) + 1);
    bool clear = true; for (int s = 0; s < 8; ++s) clear &= p.getInt(P::kCopyState0 + s) == 0;
    CHECK(clear && !p.getBool(P::kPaste0 + 5), "after PASTE every stage shows COPY again");
    p.set(P::kCopy0 + 1, 1.0f); wait(); p.set(P::kCopy0 + 1, 1.0f); wait();
    CHECK(p.getInt(P::kCopyState0 + 1) == 0 && p.getInt(P::kCopyState0 + 4) == 0, "COPY again on the copied stage cancels");
    std::printf(fails ? "FAIL\n" : "PASS\n");
    return fails ? 1 : 0;
}
