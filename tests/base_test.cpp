// base_test.cpp - per-page BASE NOTE: each page's notes start at its own base; Follow transposes all pages together;
// the RANGE readout follows base and Quantize.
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

int main()
{
    P p;
    for (int k = 0; k < 4; ++k) p.set(P::kPageUse0 + k, 1.0f);
    p.set(P::kPageBase0 + 1, 36 - kPageBaseLo);                     // page 2 at C1, page 1 at C3 (default)
    p.set(P::kPageBase0 + 2, 72 - kPageBaseLo);                     // page 3 at C4
    // step 1 (page 1) and step 17 (page 2) and 33 (page 3) have the same fader (default pattern): 0 -> the bases
    CHECK(p.noteForValue(p.get(P::kPitch0 + 0), p.base(0)) == 60, "page 1 step 1 = C3");
    CHECK(p.noteForValue(p.get(P::kPitch0 + 16), p.base(1)) == 36, "page 2 step 17 = C1");
    CHECK(p.noteForValue(p.get(P::kPitch0 + 32), p.base(2)) == 72, "page 3 step 33 = C4");
    std::string t;
    p.formatValue(P::kPitch0 + 16, p.get(P::kPitch0 + 16), t); CHECK(t == "C1", "page 2 note label %s", t.c_str());
    p.formatValue(P::kPageRange0 + 1, 0, t); CHECK(t == "C1-C3", "page 2 range %s", t.c_str());
    p.set(P::kQuant, 1); p.formatValue(P::kPageRange0 + 1, 0, t); CHECK(t == "C1-C2", "1 OCT range %s", t.c_str());
    p.set(P::kQuant, 2);
    // Follow: E3 (64) pressed -> every UNLOCKED page starts on E3, whatever its own base (Eugene 2026-12-05)
    p.followBase_ = 64;
    CHECK(p.base(0) == 64 && p.base(1) == 64 && p.base(2) == 64, "unlocked pages start on the key E3 (%d %d %d)", p.base(0), p.base(1), p.base(2));
    p.followBase_ = -1;
    // LOCK: Eugene's example. Bass based A0 (21), a part based A2 (45), high based A3 (57); C2 (36) / C3 (48) pressed
    {
        P L; for (int k = 0; k < 3; ++k) L.set(P::kPageLock0 + k, 1.0f);
        L.set(P::kBase, 45 - 24);                                     // FOLLOW KEY A2: the song is in A
        L.set(P::kPageBase0 + 0, 21 - kPageBaseLo); L.set(P::kPageBase0 + 1, 45 - kPageBaseLo); L.set(P::kPageBase0 + 2, 57 - kPageBaseLo);
        L.set(P::kPageBase0 + 3, 60 - kPageBaseLo);                  // page 4 not locked: follows the key as before
        L.followBase_ = 36;
        CHECK(L.base(0) == 24, "bass A0, C2 pressed -> C1 (got %d)", L.base(0));
        CHECK(L.base(1) == 48, "A2 part, C2 pressed -> C3 (got %d)", L.base(1));
        CHECK(L.base(2) == 60, "high A3, C2 pressed -> C4 (got %d)", L.base(2));
        CHECK(L.base(3) == 36, "unlocked C3 page, C2 pressed -> C2 (got %d)", L.base(3));
        L.followBase_ = 48;
        CHECK(L.base(1) == 48, "A2 part, C3 pressed -> C3 (got %d)", L.base(1));
        L.followBase_ = 45;
        CHECK(L.base(0) == 21 && L.base(1) == 45 && L.base(2) == 57, "the FOLLOW KEY itself: no transposition");
        for (int key = 0; key < 128; ++key)
        {
            L.followBase_ = key;
            for (int pg = 0; pg < 3; ++pg)
            {
                const int own = L.getInt(P::kPageBase0 + pg) + kPageBaseLo, b = L.base(pg);
                CHECK(b >= own && b < own + 12 && ((b - own) - (key - 45)) % 12 == 0, "lock: key %d page %d -> %d", key, pg + 1, b);
            }
        }
        L.followBase_ = -1;
        CHECK(L.base(0) == 21, "Follow off / no key: the page's own base");
    }
    {   // Dream Wings (2026-12-06, "instead of transposing it is just getting messy"): FOLLOW KEY D, every page locked;
        // a pad on E (any octave) moves every page up 2 - lead A3 -> B3, arpeggio D4 -> E4, bass + pad Bb1 -> C2
        P d; int prog = -1; for (int i = 0; i < d.numPrograms(); ++i) if (std::string(d.programName(i)) == "Dream Wings") prog = i;
        CHECK(prog >= 0, "Dream Wings missing");
        if (prog >= 0)
        {
            d.setProgram(prog); d.set(P::kFollow, 1.0f);
            int own[4]; for (int pg = 0; pg < 4; ++pg) own[pg] = d.base(pg);
            for (int key : { 40, 52, 64, 76 })                       // E1, E2, E3, E4: the same move
            {
                d.followBase_ = key;
                for (int pg = 0; pg < 4; ++pg) CHECK(d.base(pg) == own[pg] + 2, "Dream Wings, E pressed (%d): page %d %d -> %d, want +2", key, pg + 1, own[pg], d.base(pg));
            }
            d.followBase_ = 62;
            for (int pg = 0; pg < 4; ++pg) CHECK(d.base(pg) == own[pg], "Dream Wings, D pressed: page %d moved", pg + 1);
        }
    }
    // played notes through the engine: 4 chained pages, record what each page's first step sends
    P q; for (int k = 0; k < 4; ++k) q.set(P::kPageUse0 + k, 1.0f);
    q.set(P::kPageBase0 + 1, 36 - kPageBaseLo); q.set(P::kFollow, 0.0f);
    q.set(P::kPitch0 + 17, 4.0f / 24.0f);                   // step 18: +4 (Init has every step on the base)
    q.set(P::kPort, 1.0f);                                  // notes are watched at the MIDI port
    q.prepare(44100.0, 256);
    std::vector<int> sent; q.noteTap_ = [&](bool on, int n, int) { if (on) sent.push_back(n); };
    std::vector<std::vector<float>> buf(24, std::vector<float>(256)); std::vector<float*> o(24); for (int c = 0; c < 24; ++c) o[c] = buf[c].data();
    for (int b = 0; b < 2000; ++b)
    {
        mpc::ProcessContext c; c.outputs = o.data(); c.numOutputs = 24; c.numFrames = 256; c.sampleRate = 44100.0;
        c.transport.valid = c.transport.playing = c.transport.ppqValid = c.transport.tempoValid = true;
        c.transport.bpm = 120; c.transport.ppqPos = b * 256 * 120 / 60.0 / 44100.0;
        q.process(c);
    }
    CHECK(sent.size() > 32 && sent[0] == 60 && sent[16] == 36 && sent[17] == 40 && sent[32] == 60,
          "chained pages should play page 2 two octaves down (%d notes: %d %d %d %d)", (int)sent.size(),
          sent.size() > 0 ? sent[0] : -1, sent.size() > 16 ? sent[16] : -1, sent.size() > 17 ? sent[17] : -1, sent.size() > 32 ? sent[32] : -1);
    {   // 0.3.0 FOLLOW FEEDBACK: each note played becomes the next FOLLOW key -> a rising pattern climbs, stays in C1..C7,
        // and NORMAL (or Follow Off) leaves the base alone.
        for (int fb : { 0, 1 })
        {
            P q; q.set(P::kPort, 0.0f); q.set(P::kFollow, 1); q.set(P::kFollowFb, (float)fb);
            for (int i = 0; i < 16; ++i) q.set(P::kPitch0 + i, i % 2 ? 4.0f / 24.0f : 0.0f);   // 0, +4, 0, +4 ... (2 OCT)
            q.prepare(44100.0, 256);
            std::vector<std::vector<float>> buf(24, std::vector<float>(256)); std::vector<float*> o(24); for (int c = 0; c < 24; ++c) o[c] = buf[c].data();
            std::vector<int> notes; unsigned last = 0;
            for (int b = 0; b < 3000; ++b)
            {
                mpc::ProcessContext c; c.outputs = o.data(); c.numOutputs = 24; c.numFrames = 256; c.sampleRate = 44100.0;
                c.transport.valid = c.transport.playing = c.transport.ppqValid = c.transport.tempoValid = true; c.transport.bpm = 120; c.transport.ppqPos = b * 256 * 2.0 / 44100.0;
                q.process(c);
                if (q.lines_[0].steps != last) { last = q.lines_[0].steps; notes.push_back(q.lines_[0].note); }
            }
            int lo = 999, hi = -1, ups = 0;
            for (size_t i = 0; i < notes.size(); ++i) { lo = std::min(lo, notes[i]); hi = std::max(hi, notes[i]); if (i && notes[i] > notes[i - 1]) ++ups; }
            if (fb) CHECK(hi - lo >= 24 && lo >= 24 && hi <= 96 + 24, "FEEDBACK: climbs and wraps (%d..%d, %zu notes)", lo, hi, notes.size());
            else    CHECK(hi - lo == 4, "NORMAL: the pattern stays put (%d..%d)", lo, hi);
        }
    }
    std::printf(fails ? "FAIL\n" : "PASS\n");
    return fails ? 1 : 0;
}
