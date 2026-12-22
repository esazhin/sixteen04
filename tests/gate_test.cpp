// gate_test.cpp - Follow = Gate never free-runs on after the key is released, released at any moment; MPC stop, RESET
// and all-notes-off clear it. MIDI OUT on, track input = pads (0.4.0: no echo filter; the PORT NOTICE asks for this
// routing): the port's notes are watched but never fed back. `lag` is kept as a spread of release timings.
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

// The port is closed in tests: noteTap_ sees what doStep "sent". With `loop` (track input = All) it is fed back after
// `lag` blocks - only used to show that MIDI OUT off sends nothing to loop.
struct Rig
{
    P p; int block = 256; std::vector<std::vector<float>> buf; std::vector<float*> o;
    std::deque<std::pair<int, mpc::MidiEvent>> echo;   // (block due, event)
    long blk = 0; bool playing = false; double ppq = 0;
    Rig() : buf(24, std::vector<float>(256)), o(24) { for (int c = 0; c < 24; ++c) o[c] = buf[c].data();
                p.set(P::kFollow, 2.0f); p.set(P::kPort, 1.0f); p.prepare(44100.0, 256);
                p.noteTap_ = [this](bool on, int n, int v) {   // track input = All: the MPC plays every port note back
                    if (loop) echo.push_back({ blk + lagNow, on ? mpc::MidiEvent::noteOn(0, n, v) : mpc::MidiEvent::noteOff(0, n) }); }; }
    int lagNow = 0; bool loop = false;
    void run(std::vector<mpc::MidiEvent> in, int lag)
    {
        lagNow = lag;
        while (!echo.empty() && echo.front().first <= blk) { in.push_back(echo.front().second); echo.pop_front(); }
        mpc::ProcessContext c; c.outputs = o.data(); c.numOutputs = 24; c.numFrames = block; c.sampleRate = 44100.0;
        c.midi = in.data(); c.numMidiEvents = (int)in.size();
        c.transport.valid = true; c.transport.playing = playing; c.transport.ppqValid = true; c.transport.bpm = 128; c.transport.ppqPos = ppq;
        p.process(c);
        if (playing) ppq += block * 128 / 60.0 / 44100.0;
        ++blk;
    }
};

int main()
{
    // release the key at every block offset across 3 steps, echo lags 0..6 blocks
    for (int lag : { 0, 1, 2, 3, 4, 5, 6, 10, 20, 40, 60, 80 })   // echo delay in 256-frame blocks: up to ~0.46 s
        for (int rel = 0; rel < 40; ++rel)
        {
            ++cases;
            Rig r;
            const int key = 60;                                  // C3 = the base: step offset 0 sounds the key itself
            r.run({ mpc::MidiEvent::noteOn(0, key, 100) }, lag);
            for (int b = 0; b < 60 + rel; ++b) r.run({}, lag);    // free-running on the plugin's clock
            const unsigned before = r.p.lines_[0].steps;
            r.run({ mpc::MidiEvent::noteOff(0, key) }, lag);
            for (int b = 0; b < 200; ++b) r.run({}, lag);         // ~1.2 s later
            const unsigned after = r.p.lines_[0].steps;
            for (int b = 0; b < 200; ++b) r.run({}, lag);
            CHECK(before > 2, "lag %d rel %d: never free-ran", lag, rel);
            CHECK(r.p.lines_[0].steps == after, "lag %d rel %d: still stepping %.1f s after the key was released (held %d)",
                  lag, rel, 200 * 256 / 44100.0, r.p.heldCount_.load());
            CHECK(r.p.heldCount_ == 0, "lag %d rel %d: %d keys still held", lag, rel, r.p.heldCount_.load());
        }
    // MPC PLAYING: after the key is released, Gate must go silent (no new notes), whatever the echo delay / pad velocity
    for (int lag : { 0, 2, 6, 20, 60 })
        for (int vel : { 100, 127, 64 })
            for (int rel = 0; rel < 24; ++rel)
            {
                ++cases; Rig r; r.playing = true;
                int notesAfter = 0; bool released = false;
                auto prev = r.p.noteTap_;
                r.p.noteTap_ = [&, prev](bool on, int n, int v) { prev(on, n, v); if (on && released) ++notesAfter; };
                for (int b = 0; b < 30; ++b) r.run({}, lag);                       // playing, nothing held: silent
                r.run({ mpc::MidiEvent::noteOn(0, 60, vel) }, lag);
                for (int b = 0; b < 80 + rel; ++b) r.run({}, lag);
                r.run({ mpc::MidiEvent::noteOff(0, 60) }, lag);
                for (int b = 0; b < 20; ++b) r.run({}, lag);                       // let the last echoes land
                released = true;
                for (int b = 0; b < 300; ++b) r.run({}, lag);
                CHECK(notesAfter == 0, "PLAYING lag %d vel %d rel %d: %d notes after release (held %d, C3 count %d)",
                      lag, vel, rel, notesAfter, r.p.heldCount_.load(), r.p.held_[60]);
            }
    {   // MIDI OUT off with track input = All: nothing goes out, so nothing comes back; Gate starts and stops
        ++cases; Rig r; r.loop = true; r.p.set(P::kPort, 0.0f);
        r.run({ mpc::MidiEvent::noteOn(0, 64, 100) }, 0);
        for (int b = 0; b < 60; ++b) r.run({}, 0);
        CHECK(r.p.lines_[0].steps > 2, "MIDI OUT off: Gate never started");
        CHECK(r.echo.empty(), "MIDI OUT off: notes went out");
        r.run({ mpc::MidiEvent::noteOff(0, 64) }, 0);
        const unsigned s0 = r.p.lines_[0].steps; for (int b = 0; b < 200; ++b) r.run({}, 0);
        CHECK(r.p.lines_[0].steps == s0, "MIDI OUT off: Gate did not stop on release");
    }
    {   // MPC play then stop with a key "stuck": the stop clears it
        ++cases; Rig r; r.playing = true;
        r.run({ mpc::MidiEvent::noteOn(0, 64, 100) }, 2);
        for (int b = 0; b < 100; ++b) r.run({}, 2);
        r.p.held_[70] = 1; ++r.p.heldCount_;                  // a key whose note-off got lost
        r.playing = false;
        for (int b = 0; b < 10; ++b) r.run({}, 2);
        const unsigned s0 = r.p.lines_[0].steps; for (int b = 0; b < 200; ++b) r.run({}, 2);
        CHECK(r.p.lines_[0].steps == s0, "after MPC stop it still steps");
    }
    {   // all-notes-off and RESET while stopped end a free-run
        for (int how = 0; how < 2; ++how)
        {
            ++cases; Rig r;
            r.run({ mpc::MidiEvent::noteOn(0, 62, 100) }, 2);
            for (int b = 0; b < 60; ++b) r.run({}, 2);
            if (how == 0) { mpc::MidiEvent e; e.size = 3; e.data[0] = 0xB0; e.data[1] = 123; e.data[2] = 0; r.run({ e }, 2); }
            else { r.p.parameterChanged(P::kResetBtn, 1.0f); r.run({}, 2); }
            const unsigned s0 = r.p.lines_[0].steps; for (int b = 0; b < 200; ++b) r.run({}, 2);
            CHECK(r.p.lines_[0].steps == s0, "%s did not stop the free-run", how ? "RESET" : "all-notes-off");
        }
    }
    std::printf("%d cases, %d failed\n", cases, fails);
    return fails ? 1 : 0;
}
