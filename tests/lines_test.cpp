// lines_test.cpp - Sixteen04 line plans (pages CHAIN/LANE, standalone stages) and the step order run over them.
#include <cstdio>
#include <vector>
#include "lines.h"
#include "step_order.h"
using namespace sixteen04;
static int fails = 0, checks = 0;
#define CHECK(c, ...) do { ++checks; if (!(c)) { ++fails; std::printf("FAIL: "); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

// the steps (1-based) a line plays in its first `slots` slots, FW
static std::vector<int> walk(const LinePlan& p, int line, int slots, int dir = sixteen01::kFw)
{
    sixteen01::StepOrder o; o.n = kMaxSteps; o.dir = dir;
    for (int i = 0; i < kMaxSteps; ++i) o.ctl[i] = p.lineOf[i] == line ? sixteen01::kNone : sixteen01::kSkip;
    std::vector<int> v; for (int k = 0; k < slots; ++k) { int s = o.next(); v.push_back(s < 0 ? 0 : s + 1); } return v;
}
static std::vector<int> range(int a, int b) { std::vector<int> v; for (int i = a; i <= b; ++i) v.push_back(i); return v; }
static std::vector<int> cat(std::vector<int> a, const std::vector<int>& b) { a.insert(a.end(), b.begin(), b.end()); return a; }

int main()
{
    bool noLane[4] = {}, noSa[8] = {};
    {   // default: 1 page, one 16-step main line
        LinePlan p = planLines(1, noLane, noSa);
        CHECK(walk(p, 0, 32) == cat(range(1, 16), range(1, 16)), "1 page: main = 1..16");
        for (int l = 1; l < kLines; ++l) CHECK(!p.active[l], "1 page: line %d should be idle", l);
        for (int i = 16; i < 64; ++i) CHECK(p.lineOf[i] == -1, "1 page: step %d should be off", i + 1);
    }
    {   // 4 pages chained: 64 steps
        LinePlan p = planLines(4, noLane, noSa);
        CHECK(walk(p, 0, 64) == range(1, 64), "4 chained pages: main = 1..64");
    }
    {   // page 2 a LANE: main = pages 1,3; lane = page 2
        bool lane[4] = { false, true, false, false };
        LinePlan p = planLines(3, lane, noSa);
        CHECK(walk(p, 0, 32) == cat(range(1, 16), range(33, 48)), "main skips the LANE page");
        CHECK(walk(p, laneLine(1), 32) == cat(range(17, 32), range(17, 32)), "LANE page 2 loops 17..32");
        CHECK(p.active[laneLine(1)] && !p.active[laneLine(2)], "lane activity");
    }
    {   // all four pages LANEs: main idle
        bool lane[4] = { true, true, true, true };
        LinePlan p = planLines(4, lane, noSa);
        CHECK(!p.active[0], "all LANE: main idle");
        for (int pg = 0; pg < 4; ++pg) CHECK(walk(p, laneLine(pg), 16) == range(16 * pg + 1, 16 * pg + 16), "lane %d", pg + 1);
    }
    {   // standalone stage 1 leaves the main line and loops 1..8
        bool sa[8] = { true };
        LinePlan p = planLines(1, noLane, sa);
        CHECK(walk(p, 0, 16) == cat(range(9, 16), range(9, 16)), "main without stage 1 = 9..16");
        CHECK(walk(p, standaloneLine(0), 16) == cat(range(1, 8), range(1, 8)), "standalone stage 1 = 1..8");
        CHECK(p.parentOf[standaloneLine(0)] == 0, "stage 1's parent is main");
    }
    {   // standalone stage inside a LANE page: parent is that lane
        bool lane[4] = { false, true }, sa[8] = { false, false, false, true };
        LinePlan p = planLines(2, lane, sa);
        CHECK(p.parentOf[standaloneLine(3)] == laneLine(1), "stage 4's parent is lane 2");
        CHECK(walk(p, laneLine(1), 8) == range(17, 24), "lane 2 keeps only stage 3");
        CHECK(walk(p, standaloneLine(3), 8) == range(25, 32), "stage 4 alone");
    }
    {   // a standalone stage beyond PAGES IN USE still plays (only the chain is limited)
        bool sa[8] = { false, false, false, false, true };
        LinePlan p = planLines(2, noLane, sa);
        CHECK(p.active[standaloneLine(4)], "stage 5 on page 3 plays though PAGES IN USE = 2");
        CHECK(walk(p, standaloneLine(4), 8) == range(33, 40), "stage 5 alone = 33..40");
        CHECK(walk(p, 0, 32) == range(1, 32), "chain = pages 1-2");
        CHECK(p.lineOf[40] == -1, "stage 6 (chained, page 3) silent");
    }
    {   // PAGES IN USE as independent switches: pages 2 + 4 chained, 1 + 3 off
        bool use[4] = { false, true, false, true };
        LinePlan p = planLines(use, noLane, noSa);
        CHECK(walk(p, 0, 32) == cat(range(17, 32), range(49, 64)), "chain = pages 2 + 4");
        CHECK(p.lineOf[0] == -1 && p.lineOf[40] == -1, "pages 1 + 3 silent");
        bool use2[4] = { true, false, true, true };
        LinePlan q = planLines(use2, noLane, noSa);
        CHECK(walk(q, 0, 48) == cat(range(1, 16), cat(range(33, 48), range(49, 64))), "chain = pages 1 + 3 + 4");
        bool none[4] = {}, sa[8] = { false, false, true };
        LinePlan z = planLines(none, noLane, sa);
        CHECK(!z.active[0] && walk(z, standaloneLine(2), 8) == range(17, 24), "no page in use: chain idle, ALONE stage 3 still plays");
    }
    {   // a LANE page beyond PAGES IN USE still plays
        bool lane[4] = { false, false, false, true };
        LinePlan p = planLines(1, lane, noSa);
        CHECK(walk(p, laneLine(3), 16) == range(49, 64), "lane page 4 plays with PAGES IN USE = 1");
    }
    {   // every stage standalone: 8 lines, main idle; BW on one
        bool sa[8] = { true, true, true, true, true, true, true, true };
        LinePlan p = planLines(4, noLane, sa);
        CHECK(!p.active[0], "all standalone: main idle");
        int n = 0; for (int l = 0; l < kLines; ++l) n += p.active[l];
        CHECK(n == 8, "8 lines active (%d)", n);
        CHECK(walk(p, standaloneLine(5), 8, sixteen01::kBw) == std::vector<int>({ 48, 47, 46, 45, 44, 43, 42, 41 }), "stage 6 BW");
    }
    {   // every step belongs to exactly one line, for every combination of 2 pages x lanes x standalone
        for (int pages = 1; pages <= 4; ++pages)
            for (int lm = 0; lm < 16; ++lm)
                for (int sm = 0; sm < 256; ++sm)
                {
                    bool lane[4], sa[8];
                    for (int k = 0; k < 4; ++k) lane[k] = lm >> k & 1;
                    for (int k = 0; k < 8; ++k) sa[k] = sm >> k & 1;
                    LinePlan p = planLines(pages, lane, sa);
                    for (int i = 0; i < 64; ++i)
                    {
                        const int l = p.lineOf[i];
                        const bool inChain = i / 16 < pages;
                        const int want = sa[i / 8] ? standaloneLine(i / 8) : (lane[i / 16] ? laneLine(i / 16) : (inChain ? 0 : -1));
                        if (l != want) CHECK(false, "pages %d lanes %x sa %x: step %d on line %d, want %d", pages, lm, sm, i + 1, l, want);
                    }
                    ++checks;
                }
    }
    std::printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
