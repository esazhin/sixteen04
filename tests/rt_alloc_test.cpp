// Real-time safety: no heap allocation inside process() (review 2026-12-08: a FILTER MODEL / QUALITY change rebuilt the
// Surge filters - new / delete / strings - on the audio thread). Every preset plays with the transport running, notes in,
// and the filter model and quality switched between blocks; operator new counts calls made while process() runs.
// Built in the HQ configuration (tests/run_all.sh) so the Surge filters and effects are covered.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <chrono>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#include <dlfcn.h>

static thread_local bool gInProcess = false;
static std::atomic<long> gRtAllocs{ 0 };
void* operator new(std::size_t n)
{
    if (gInProcess) gRtAllocs.fetch_add(1);
    if (void* p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t n) { return operator new(n); }
void operator delete(void* p) noexcept { if (gInProcess && p) gRtAllocs.fetch_add(1); std::free(p); }
void operator delete[](void* p) noexcept { operator delete(p); }
void operator delete(void* p, std::size_t) noexcept { operator delete(p); }
void operator delete[](void* p, std::size_t) noexcept { operator delete(p); }

#define private public
#define protected public
#include "Sixteen04.cpp"
using P = Sixteen04;

int main()
{
    int fails = 0;
    P p; p.set(P::kPort, 0.0f); p.prepare(44100.0, 256);
    std::vector<std::vector<float>> buf(24, std::vector<float>(256)); std::vector<float*> o(24); for (int c = 0; c < 24; ++c) o[c] = buf[c].data();
    std::vector<mpc::MidiEvent> ev; ev.reserve(8);
    double ppq = 0.0;
    auto block = [&](bool notes) {
        ev.clear();
        if (notes) { ev.push_back(mpc::MidiEvent::noteOn(0, 48, 100)); ev.push_back(mpc::MidiEvent::noteOn(0, 60, 90)); }
        mpc::ProcessContext c; c.outputs = o.data(); c.numOutputs = 24; c.numFrames = 256; c.sampleRate = 44100.0;
        c.midi = ev.data(); c.numMidiEvents = (int)ev.size();
        c.transport.valid = c.transport.playing = c.transport.ppqValid = c.transport.tempoValid = true;
        c.transport.bpm = 120.0; c.transport.ppqPos = ppq; ppq += 256.0 * 2.0 / 44100.0;
        gInProcess = true; p.process(c); gInProcess = false;
    };
    for (int pr = 0; pr < p.numPrograms(); ++pr)
    {
        p.setProgram(pr);
        const long before = gRtAllocs.load();
        for (int k = 0; k < 60; ++k) block(k % 16 == 0);
        for (int m = 0; m < 8; ++m)                       // every filter model, HQ and ECO, while playing
        {
            p.set(P::kQuality, (float)(m & 1));
            for (int b = 0; b < kBuses; ++b) p.set(P::kFModel0 + b, (float)m);
            for (int k = 0; k < 8; ++k) block(k == 0);
        }
        const long n = gRtAllocs.load() - before;
        if (n) { ++fails; std::printf("FAIL %s: %ld allocations inside process()\n", p.programName(pr), n); }
    }
    std::printf(fails ? "FAIL (%d presets allocate in process)\n" : "PASS (no allocation inside process)\n", fails);
    return fails ? 1 : 0;
}
