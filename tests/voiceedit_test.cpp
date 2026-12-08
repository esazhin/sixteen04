// voiceedit_test.cpp - the single VOICE page (0.3.0): stand-in params mirror the EDIT BUS's own params.
#include <functional>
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

int main()
{
    P p; p.set(P::kPort, 0.0f);
    const int iCut = kIdxCutoff, iRes = kIdxRes;
    // every stand-in maps to a distinct param of the bus, and the same kind of param (range) as on bus 0
    for (int b = 0; b < kBuses; ++b)
        for (int i = 0; i < P::kNProxy; ++i)
        {
            const int s = p.busParam(b, i);
            CHECK(s >= 0 && s < P::kVProxy0, "stand-in %d bus %d -> %d", i, b, s);
            CHECK(p.param(s).min == p.param(P::kVProxy0 + i).min && p.param(s).max == p.param(P::kVProxy0 + i).max, "range of stand-in %d", i);
            for (int j = 0; j < i; ++j) CHECK(p.busParam(b, j) != s, "stand-ins %d and %d share param %d", i, j, s);
        }
    // write through: EDIT BUS 3, CUTOFF stand-in -> bus 3's cutoff only
    const float c1 = p.get(P::kBusVoice0 + 0 * kVP + iCut);
    p.set(P::kEditBus, 2); p.set(P::kVProxy0 + iCut, 81.0f);
    CHECK(std::fabs(p.get(P::kBusVoice0 + 2 * kVP + iCut) - 81.0f) < 0.01f, "bus 3 cutoff %g", p.get(P::kBusVoice0 + 2 * kVP + iCut));
    CHECK(p.get(P::kBusVoice0 + 0 * kVP + iCut) == c1, "bus 1 cutoff moved");
    // follow back: automation on bus 3's resonance -> the stand-in shows it; on bus 1 -> it does not
    p.set(P::kBusVoice0 + 2 * kVP + iRes, 42.0f);
    CHECK(std::fabs(p.get(P::kVProxy0 + iRes) - 42.0f) < 0.01f, "stand-in follows bus 3 res (%g)", p.get(P::kVProxy0 + iRes));
    p.set(P::kBusVoice0 + 0 * kVP + iRes, 7.0f);
    CHECK(std::fabs(p.get(P::kVProxy0 + iRes) - 42.0f) < 0.01f, "stand-in took bus 1's res");
    // switch: EDIT BUS 1 -> every stand-in shows bus 1
    p.set(P::kEditBus, 0);
    for (int i = 0; i < P::kNProxy; ++i) CHECK(p.get(P::kVProxy0 + i) == p.get(p.busParam(0, i)), "after switch, stand-in %d", i);
    // presets: loading leaves every bus as the preset wrote it, stand-ins = the edit bus
    for (int pr = 0; pr < p.numPrograms(); ++pr)
    {
        P q; q.set(P::kPort, 0.0f); q.setProgram(pr);
        const std::vector<float>& v = q.programs_[(size_t)pr].plainValues;
        int bad = 0;
        for (int b = 0; b < kBuses; ++b) for (int i = 0; i < P::kNProxy; ++i)
        { const int s = q.busParam(b, i); if (std::fabs(q.get(s) - q.param(s).toPlain(q.param(s).toNormalised(v[(size_t)s]))) > 1e-3f) ++bad; }
        CHECK(bad == 0, "preset %s: %d bus params changed by loading", q.programName(pr), bad);
        for (int i = 0; i < P::kNProxy; ++i) CHECK(q.get(P::kVProxy0 + i) == q.get(q.busParam(q.editBus(), i)), "preset %s stand-in %d", q.programName(pr), i);
    }
    // state round trip with EDIT BUS 5 and an edited voice
    {
        P a; a.set(P::kPort, 0.0f); a.set(P::kEditBus, 4); a.set(P::kVProxy0 + iCut, 33.0f); a.set(P::kBusVoice0 + 1 * kVP + iCut, 66.0f);
        const std::vector<uint8_t> st = a.internalSaveState();   // (a copy)
        P b; b.set(P::kPort, 0.0f); b.internalLoadState(st.data(), st.size());
        CHECK(b.editBus() == 4, "edit bus after load %d", b.editBus());
        CHECK(std::fabs(b.get(P::kBusVoice0 + 4 * kVP + iCut) - 33.0f) < 0.01f && std::fabs(b.get(P::kBusVoice0 + 1 * kVP + iCut) - 66.0f) < 0.01f, "cutoffs after load");
        for (int i = 0; i < P::kNProxy; ++i) CHECK(b.get(P::kVProxy0 + i) == b.get(b.busParam(4, i)), "loaded stand-in %d", i);
    }
    std::printf(fails ? "FAIL\n" : "PASS\n");
    return fails ? 1 : 0;
}
