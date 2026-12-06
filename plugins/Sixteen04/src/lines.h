// lines.h - Sixteen04: which line (independent sequence) every step belongs to. Pure, tested by tests/lines_test.cpp.
//
// Rules (Eugene, 2026-12-05):
//   4 pages x 16 steps = 64 steps; 2 stages of 8 per page = 8 stages. PAGES IN USE = four independent switches
//   (Eugene 2026-12-05: "1 and 2 and 3 and 4, or 2 and 4, or 1 and 3 and 4"): the main CHAIN plays the switched-on
//   CHAIN pages in page order; a chained page that is off is silent. LANE pages and STANDALONE stages always play,
//   on any page ("standalone should just play separately").
//   Each page is CHAIN or LANE:
//     CHAIN pages, in page order, form the MAIN line (up to 64 steps; global ORDER and STEP LENGTH).
//     A LANE page is its own 16-step line (its own ORDER and LENGTH).
//   Each stage can be STANDALONE: its 8 steps leave the page's line and loop as their own line, at the stage's
//   own LENGTH (a bass line at 1/8 under a 1/16 melody). It keeps the order of the line it left.
//   Line ids are fixed so their state survives edits: 0 = main, 1..4 = LANE page 1..4, 5..12 = standalone stage 1..8.
#pragma once

namespace sixteen04 {

constexpr int kPages = 4, kPageLen = 16, kStageLen = 8, kStages = kPages * kPageLen / kStageLen, kMaxSteps = 64;
constexpr int kLines = 1 + kPages + kStages;          // 13
constexpr int kMainLine = 0;
inline int laneLine(int page) { return 1 + page; }
inline int standaloneLine(int stage) { return 1 + kPages + stage; }

struct LinePlan
{
    int lineOf[kMaxSteps];   // the line each step plays on, -1 = none (a chained page that is not in use)
    bool active[kLines];     // a line with at least one step
    int parentOf[kLines];    // a standalone stage's former line (for its ORDER); others: themselves
};

inline LinePlan planLines(const bool inUse[kPages], const bool pageLane[kPages], const bool standalone[kStages])
{
    LinePlan p;
    for (int l = 0; l < kLines; ++l) { p.active[l] = false; p.parentOf[l] = l; }
    for (int i = 0; i < kMaxSteps; ++i)
    {
        const int page = i / kPageLen, stage = i / kStageLen;
        const int pageLine = pageLane[page] ? laneLine(page) : kMainLine;
        int line;
        if (standalone[stage]) { line = standaloneLine(stage); p.parentOf[line] = pageLine; }
        else if (pageLane[page]) line = pageLine;
        else line = inUse[page] ? kMainLine : -1;             // chained page not in use: silent
        p.lineOf[i] = line;
        if (line >= 0) p.active[line] = true;
    }
    return p;
}

// The first `pages` pages in use (tests; and the old 1-4 count).
inline LinePlan planLines(int pages, const bool pageLane[kPages], const bool standalone[kStages])
{
    bool use[kPages];
    for (int k = 0; k < kPages; ++k) use[k] = k < (pages < 1 ? 1 : pages);
    return planLines(use, pageLane, standalone);
}

} // namespace sixteen04
