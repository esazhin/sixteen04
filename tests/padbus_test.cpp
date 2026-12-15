// padbus_test.cpp - Pad Bus EDIT: pads play the bus whose VOICE / STACK control moved last; a preset load (all buses
// at once) does not move it; a fixed Pad Bus ignores edits.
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

static int padBusAfter(P& p, std::function<void()> touch)
{
    std::vector<std::vector<float>> buf(24, std::vector<float>(256)); std::vector<float*> o(24); for (int c = 0; c < 24; ++c) o[c] = buf[c].data();
    auto block = [&](std::vector<mpc::MidiEvent> ev) {
        mpc::ProcessContext c; c.outputs = o.data(); c.numOutputs = 24; c.numFrames = 256; c.sampleRate = 44100.0;
        c.midi = ev.data(); c.numMidiEvents = (int)ev.size(); p.process(c); };
    touch(); block({});
    block({ mpc::MidiEvent::noteOn(0, 60, 100) }); const int v = p.padVoice_;
    block({ mpc::MidiEvent::noteOff(0, 60) });
    for (int k = 0; k < 400; ++k) block({});            // well past the echo window
    return v;
}

int main()
{
    P p; p.set(P::kPort, 0.0f); p.set(P::kFollow, 0.0f); p.prepare(44100.0, 256);   // pads play voices only with Follow Off
    CHECK(p.getInt(P::kPadBus) == 8, "default Pad Bus = Edit");
    CHECK(padBusAfter(p, [] {}) == 0, "nothing touched: bus 1");
    CHECK(padBusAfter(p, [&] { p.set(P::kBusVoice0 + 4 * kVP + 3, 0.3f); }) == 4, "touched bus 5 VOICE -> pads on bus 5");
    CHECK(padBusAfter(p, [&] { p.set(P::kStack0 + 2 * 5 + 0, 3.0f); }) == 2, "touched bus 3 STACK -> pads on bus 3");
    CHECK(padBusAfter(p, [&] { p.setProgram(1); }) == 2, "preset load must not move the edit bus (got %d)", p.padVoice_);
    CHECK(padBusAfter(p, [&] { p.set(P::kVolume, 0.5f); p.set(P::kPitch0 + 3, 0.5f); }) == 2, "non-voice params don't move it");
    p.set(P::kPadBus, 6.0f);
    CHECK(padBusAfter(p, [&] { p.set(P::kBusVoice0 + 1 * kVP, 1.0f); }) == 6, "fixed Pad Bus 7 ignores edits");
    {   // review 2026-12-14: a second pad on another bus while the first is held must not orphan the first bus's voice
        std::vector<std::vector<float>> buf(24, std::vector<float>(256)); std::vector<float*> o(24); for (int c = 0; c < 24; ++c) o[c] = buf[c].data();
        auto block = [&](std::vector<mpc::MidiEvent> ev) {
            mpc::ProcessContext c; c.outputs = o.data(); c.numOutputs = 24; c.numFrames = 256; c.sampleRate = 44100.0;
            c.midi = ev.data(); c.numMidiEvents = (int)ev.size(); p.process(c); };
        p.set(P::kPadBus, 0.0f); block({ mpc::MidiEvent::noteOn(0, 60, 100) });
        CHECK(p.voiceOwner_[0] == P::kPadOwner, "pad A owns bus 1");
        p.set(P::kPadBus, 3.0f); block({ mpc::MidiEvent::noteOn(0, 64, 100) });
        CHECK(p.voiceOwner_[0] != P::kPadOwner, "pad B on bus 4 releases bus 1 (owner %d)", p.voiceOwner_[0]);
        CHECK(p.voiceOwner_[3] == P::kPadOwner, "pad B owns bus 4");
        block({ mpc::MidiEvent::cc(0, 123, 0) });
        int owned = 0; for (int b = 0; b < kBuses; ++b) owned += p.voiceOwner_[b] == P::kPadOwner;
        CHECK(owned == 0, "all-notes-off releases every pad voice (%d left)", owned);
    }
    std::printf(fails ? "FAIL\n" : "PASS\n");
    return fails ? 1 : 0;
}
