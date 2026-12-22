// retrigger_test.cpp - Follow = Gate in a CLAP host (Bitwig 2026-12-18): a clip duplicated in the arranger ends its
// key and presses the same key again at the same moment. The new press has the pitch and velocity of notes the
// sequence just sent; the echo filter (gone in 0.4.0) took it for our own note coming back and Gate went silent. Both
// builds, MIDI OUT on: every press is a press.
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
#define CHECK(c, ...) do { if (!(c)) { ++fails; if (fails < 20) { std::printf("FAIL: "); std::printf(__VA_ARGS__); std::printf("\n"); } } } while (0)

int main()
{
    // order 0: off then on (same block); 1: on then off; 2: off one block, on the next; vel: the clip note's velocity
    for (int order = 0; order < 3; ++order)
        for (int vel : { 100, 64 })
            for (int len : { 40, 57, 80, 113 })          // first clip's length in 256-frame blocks
            {
                ++cases;
                P p; p.set(P::kFollow, 2.0f); p.set(P::kPort, 1.0f); p.prepare(44100.0, 256);
                int notes = 0; p.noteTap_ = [&](bool on, int, int) { if (on) ++notes; };
                std::vector<std::vector<float>> buf(24, std::vector<float>(256)); std::vector<float*> o(24);
                for (int c = 0; c < 24; ++c) o[c] = buf[c].data();
                double ppq = 0;
                auto run = [&](std::vector<mpc::MidiEvent> in) {
                    mpc::ProcessContext c; c.outputs = o.data(); c.numOutputs = 24; c.numFrames = 256; c.sampleRate = 44100.0;
                    c.midi = in.data(); c.numMidiEvents = (int)in.size();
                    c.transport.valid = true; c.transport.playing = true; c.transport.ppqValid = true; c.transport.bpm = 128;
                    c.transport.ppqPos = ppq; p.process(c); ppq += 256 * 128 / 60.0 / 44100.0; };
                run({ mpc::MidiEvent::noteOn(0, 60, vel) });
                for (int b = 0; b < len; ++b) run({});
                const auto off = mpc::MidiEvent::noteOff(0, 60), on = mpc::MidiEvent::noteOn(0, 60, vel);
                if (order == 0) run({ off, on });
                else if (order == 1) run({ on, off });
                else { run({ off }); run({ on }); }
                const int before = notes;
                for (int b = 0; b < 150; ++b) run({});           // ~0.9 s into the second clip
                CHECK(p.heldCount_ == 1, "order %d vel %d len %d: %d keys held after the retrigger (want 1)", order, vel, len, p.heldCount_.load());
                CHECK(notes - before >= 4, "order %d vel %d len %d: only %d notes in the second clip", order, vel, len, notes - before);
                run({ mpc::MidiEvent::noteOff(0, 60) });         // and the second clip's key-up still closes the gate
                CHECK(p.heldCount_ == 0, "order %d vel %d len %d: key still held after the second clip's note-off", order, vel, len);
            }
    std::printf("%d cases, %d failed\n", cases, fails);
    return fails ? 1 : 0;
}
