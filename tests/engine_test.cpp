// engine_test.cpp - step-order rules of Sixteen01 (src/step_order.h).
// Build: g++ -std=c++17 -O1 -I ../plugins/Sixteen01/src engine_test.cpp -o engine_test && ./engine_test
#include "step_order.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace sixteen01;
static int fails = 0, checks = 0;
#define CHECK(cond, ...) do { ++checks; if (!(cond)) { ++fails; std::printf("FAIL %s:%d: ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

// Independent model: walk the switches one at a time like the hardware (no "pass" list).
static int walkNext(const int* ctl, int pos)
{
    auto firstPlayable = [&]() { for (int i = 0; i < 16; ++i) { if (ctl[i] == kReset) return -1; if (ctl[i] != kSkip) return i; } return -1; };
    for (int guard = 0; guard < 17; ++guard)
    {
        pos = (pos + 1) % 16;
        if (pos == 0 && guard > 0 && false) {}
        if (ctl[pos] == kSkip) continue;
        if (ctl[pos] == kReset) return firstPlayable();
        return pos;
    }
    return -1;
}
static std::vector<int> walkSeq(const int* ctl, int n)
{
    std::vector<int> v; int pos = -1;
    // starting position: the first slot plays the first playable step (pos -1 -> 0 ... with SKIP/RESET rules)
    for (int i = 0; i < n; ++i) { int nx = walkNext(ctl, pos < 0 ? 15 : pos); if (nx < 0) { v.push_back(-1); pos = -1; continue; } v.push_back(nx); pos = nx; }
    return v;
}
static std::vector<int> run(StepOrder& o, int n) { std::vector<int> v; for (int i = 0; i < n; ++i) v.push_back(o.next()); return v; }
static std::string str(const std::vector<int>& v, int n = 40) { std::string s; for (int i = 0; i < (int)v.size() && i < n; ++i) s += std::to_string(v[i] + 1) + " "; return s; }
static void setCtl(StepOrder& o, std::initializer_list<std::pair<int, int>> l) { for (int& c : o.ctl) c = kNone; for (auto& p : l) o.ctl[p.first - 1] = p.second; }   // 1-based steps

static uint32_t rs = 12345;
static uint32_t rr() { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }

int main()
{
    // ---- fixed cases ------------------------------------------------------------------------------------
    {
        StepOrder o; auto v = run(o, 32);
        bool ok = true; for (int i = 0; i < 32; ++i) ok &= v[i] == i % 16;
        CHECK(ok, "plain SEQ: %s", str(v).c_str());
    }
    {   // the reported case: RESET on step 15 -> a 14-step pattern
        StepOrder o; setCtl(o, { {15, kReset} }); auto v = run(o, 30);
        bool ok = true; for (int i = 0; i < 30; ++i) ok &= v[i] == i % 14;
        CHECK(ok, "RESET on 15: %s", str(v).c_str());
    }
    {   // SKIP never plays
        StepOrder o; setCtl(o, { {2, kSkip}, {9, kSkip}, {16, kSkip} }); auto v = run(o, 26);
        const int want[13] = { 0, 2, 3, 4, 5, 6, 7, 9, 10, 11, 12, 13, 14 };
        bool ok = true; for (int i = 0; i < 26; ++i) ok &= v[i] == want[i % 13];
        CHECK(ok, "SKIP 2,9,16: %s", str(v).c_str());
    }
    {   // step 1 SKIPPED and a RESET: the restart goes to the first PLAYABLE step (old engine played step 1)
        StepOrder o; setCtl(o, { {1, kSkip}, {6, kReset} }); auto v = run(o, 12);
        bool ok = true; for (int i = 0; i < 12; ++i) ok &= v[i] == 1 + i % 4;
        CHECK(ok, "SKIP 1 + RESET 6: %s", str(v).c_str());
    }
    {   // RESET on step 1: nothing playable
        StepOrder o; setCtl(o, { {1, kReset} }); auto v = run(o, 4);
        CHECK(v[0] == -1 && v[3] == -1, "RESET on 1: %s", str(v).c_str());
    }
    {   // everything skipped
        StepOrder o; for (int& c : o.ctl) c = kSkip; auto v = run(o, 4);
        CHECK(v[0] == -1 && v[3] == -1, "all SKIP: %s", str(v).c_str());
    }
    {   // REST still takes its slot
        StepOrder o; setCtl(o, { {3, kRest} }); auto v = run(o, 16);
        CHECK(v[2] == 2, "REST takes its slot: %s", str(v).c_str());
    }
    {   // the reported case with randomization: RESET 15 + stage 1 RND -> per pass 8 random picks from 1-8, then 9-14 in order
        StepOrder o; setCtl(o, { {15, kReset} }); o.stageRnd[0] = true; auto v = run(o, 14 * 50);
        bool ok = true;
        for (int pass = 0; pass < 50; ++pass)
        {
            for (int i = 0; i < 8; ++i) ok &= v[pass * 14 + i] >= 0 && v[pass * 14 + i] <= 7;
            for (int i = 8; i < 14; ++i) ok &= v[pass * 14 + i] == i;
        }
        CHECK(ok, "RESET 15 + stage 1 RND: %s", str(v, 28).c_str());
    }
    {   // stage RND keeps the stage's length when steps are skipped (old engine always played 8)
        StepOrder o; setCtl(o, { {2, kSkip}, {3, kSkip} }); o.stageRnd[0] = true; auto v = run(o, 14 * 40);
        bool ok = true;
        for (int pass = 0; pass < 40; ++pass)
        {
            for (int i = 0; i < 6; ++i) { int s = v[pass * 14 + i]; ok &= s >= 0 && s <= 7 && s != 1 && s != 2; }
            for (int i = 6; i < 14; ++i) ok &= v[pass * 14 + i] == i + 2;
        }
        CHECK(ok, "stage 1 RND with 2 skips = 6 slots: %s", str(v, 28).c_str());
    }
    {   // RND never picks SKIP, RESET or anything after the RESET; roughly uniform
        StepOrder o; setCtl(o, { {4, kSkip}, {12, kReset} }); o.dir = kRnd;
        int hist[16] = {}; auto v = run(o, 20000);
        for (int s : v) if (s >= 0) ++hist[s];
        CHECK(hist[3] == 0 && hist[11] == 0 && hist[12] == 0 && hist[15] == 0, "RND picked an unplayable step");
        bool uniform = true; for (int s : { 0, 1, 2, 4, 5, 6, 7, 8, 9, 10 }) uniform &= hist[s] > 1600 && hist[s] < 2400;
        CHECK(uniform, "RND not uniform over the 10 playable steps");
    }
    {   // live edit: a RESET put in before the cursor sends the next slot back to the start
        StepOrder o; run(o, 10); setCtl(o, { {5, kReset} }); auto v = run(o, 5);
        CHECK(v[0] == 0 && v[1] == 1 && v[4] == 0, "live RESET: %s", str(v).c_str());
    }
    {   // tie prediction is only offered when no randomness decides the next step
        StepOrder o; o.stageRnd[1] = true; run(o, 7);       // cursor on step 7 (index 6) -> next is 8 (stage 1, ordered)
        CHECK(o.nextIsPredictable(), "next step 8 should be predictable");
        run(o, 1);                                          // cursor on 8 -> next is in stage 2 (RND)
        CHECK(!o.nextIsPredictable(), "next step in a RND stage must not be predictable");
    }

    {   // BW: last to first
        StepOrder o; o.dir = kBw; setCtl(o, { {3, kSkip}, {7, kReset} }); auto v = run(o, 10);
        const int want[5] = { 5, 4, 3, 1, 0 };            // pass = 1 2 4 5 6 (0-based 0 1 3 4 5), reversed
        bool ok = true; for (int i = 0; i < 10; ++i) ok &= v[i] == want[i % 5];
        CHECK(ok, "BW with SKIP 3 + RESET 7: %s", str(v).c_str());
    }
    {   // OSC: 1 2 3 4 3 2 1 2 ... (ends not repeated)
        StepOrder o; o.dir = kOsc; setCtl(o, { {5, kReset} }); auto v = run(o, 13);
        const int want[13] = { 0, 1, 2, 3, 2, 1, 0, 1, 2, 3, 2, 1, 0 };
        bool ok = true; for (int i = 0; i < 13; ++i) ok &= v[i] == want[i];
        CHECK(ok, "OSC over 4 steps: %s", str(v).c_str());
    }
    {   // OSC with one playable step, and with two
        StepOrder o; o.dir = kOsc; setCtl(o, { {2, kReset} }); auto v = run(o, 4);
        CHECK(v[0] == 0 && v[3] == 0, "OSC one step: %s", str(v).c_str());
        StepOrder o2; o2.dir = kOsc; setCtl(o2, { {3, kReset} }); auto w = run(o2, 6);
        CHECK(w == std::vector<int>({ 0, 1, 0, 1, 0, 1 }), "OSC two steps: %s", str(w).c_str());
    }
    {   // switching direction live continues from where the cursor is
        StepOrder o; run(o, 6); o.dir = kBw; auto v = run(o, 3);   // FW reached step 6 (index 5)
        CHECK(v == std::vector<int>({ 4, 3, 2 }), "FW -> BW live: %s", str(v).c_str());
        o.dir = kOsc; o.restart(); auto w = run(o, 3);
        CHECK(w == std::vector<int>({ 0, 1, 2 }), "OSC after restart: %s", str(w).c_str());
    }
    {   // BW / OSC: predictable next step (for TIE) except inside a RND stage
        StepOrder o; o.dir = kOsc; run(o, 16); run(o, 1);    // up to 16, turned round: cursor 15 (index 14)
        CHECK(o.nextIsPredictable() && o.peekCursor() == 13, "OSC peek after turning: %d", o.peekCursor());
    }

    // ---- randomized configurations against the independent walk model and the invariants ----------------
    for (int trial = 0; trial < 3000; ++trial)
    {
        StepOrder o; o.seed(rr());
        for (int& c : o.ctl) { uint32_t x = rr() % 10; c = x < 6 ? kNone : x < 7 ? kRest : x < 9 ? kSkip : kReset; }
        const int mode = (int)(rr() % 4);                   // 0 plain, 1 stage 1 RND, 2 stage 2 RND, 3 RND
        const int dir = mode == 3 ? kRnd : (int)(rr() % 3 == 0 ? kFw : rr() % 2 ? kBw : kOsc);
        o.dir = dir; o.stageRnd[0] = mode == 1; o.stageRnd[1] = mode == 2;
        int p[16]; const int m = o.pass(p);
        bool playable[16] = {}; for (int k = 0; k < m; ++k) playable[p[k]] = true;
        auto v = run(o, 200);
        // expected cursor path, built from the independent FW walk model: one cycle, reversed for BW,
        // forward-then-back without repeated ends for OSC
        auto fw = walkSeq(o.ctl, 200);
        std::vector<int> cycle;
        if (m > 0) for (int i = 0; i < m; ++i) cycle.push_back(fw[i]);
        std::vector<int> path;
        if (dir == kBw) path.assign(cycle.rbegin(), cycle.rend());
        else if (dir == kOsc) { path = cycle; for (int i = (int)cycle.size() - 2; i >= 1; --i) path.push_back(cycle[i]); }
        else path = cycle;
        if (mode == 0 && dir != kRnd)
        {
            std::vector<int> want; for (int i = 0; i < 200; ++i) want.push_back(path.empty() ? -1 : path[i % path.size()]);
            CHECK(v == want, "dir %d differs from the walk model (trial %d)\n  engine %s\n  model  %s", dir, trial, str(v).c_str(), str(want).c_str());
        }
        bool ok = true;
        for (int s : v) ok &= (m == 0) ? s == -1 : (s >= 0 && playable[s]);
        CHECK(ok, "played an unplayable step (trial %d, mode %d): %s", trial, mode, str(v).c_str());
        if (mode == 1 || mode == 2)
        {
            // slot i of every pass belongs to the same stage as the pass entry it replaces
            bool st = true;
            for (int i = 0; i < 200 && m > 0; ++i) { const int c = path[i % path.size()]; st &= v[i] / 8 == c / 8 && (c / 8 != mode - 1 ? v[i] == c : true); }
            CHECK(st, "stage RND left its stage or reordered a plain stage (trial %d): %s", trial, str(v).c_str());
        }
    }

    std::printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
