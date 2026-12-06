// step_order.h - which step plays next (Sixteen04: up to 64 steps = 4 pages, 8 stages). Pure: no plugin, host or audio code, so it can be tested on its own
// (tests/engine_test.cpp) and reused when the engine grows to pages and lanes.
//
// Rules (Sixteen01, 2026-12-04):
//   SKIP   never played, takes no time.
//   REST   takes its slot, silent (the caller decides; here it is an ordinary playable step).
//   RESET  marks the pattern end: reaching it starts again at the first playable step. The RESET step never
//          sounds, and steps after the first RESET are unreachable, in every order mode.
//   The "pass" = the playable steps (not SKIP, not RESET) before the first RESET, in order.
//   FW         plays the pass first to last, over and over.
//   BW         plays the pass last to first, over and over.
//   OSC        pendulum: first to last, then back; the end steps are not repeated (1 2 3 4 3 2 1 2 ...).
//   RND        every slot is a random pick among the pass.
//   Stage RND  (FW / BW / OSC) a cursor still walks the pass in that direction; while it is inside a stage
//              whose RND is on, the step that sounds is a random pick among that stage's steps in the pass.
//              So the stage keeps its length and only which of its steps sound is shuffled.
//   A line uses the first n steps (n <= 64); steps of other lines are given as SKIP by the caller.
//   Nothing playable (everything skipped, or RESET first): next() returns -1, a silent slot.
#pragma once
#include <cstdint>

namespace sixteen01 {

enum Ctl { kNone = -1, kRest = 0, kSkip = 1, kReset = 2 };
enum Dir { kFw = 0, kBw = 1, kRnd = 2, kOsc = 3 };   // the Order parameter's choices, in this order

class StepOrder
{
public:
    static constexpr int kSteps = 64, kStageLen = 8, kStages = kSteps / kStageLen;
    int  n = 16;                                         // steps in use (16 per page)

    // Configuration: set before each next(); it may change live between steps.
    int  ctl[kSteps];
    int  dir = kFw;
    bool stageRnd[kStages] = {};

    StepOrder() { for (int& c : ctl) c = kNone; }

    void restart() { cursor_ = -1; up_ = true; }
    int  cursor() const { return cursor_; }
    void seed(uint32_t s) { rng_ = s ? s : 0x9E3779B9u; }

    // The pass: playable steps before the first RESET. Returns their count.
    int pass(int* out) const
    {
        int m = 0;
        for (int i = 0; i < n; ++i)
        {
            if (ctl[i] == kReset) break;
            if (ctl[i] == kSkip) continue;
            out[m++] = i;
        }
        return m;
    }

    // Slots until the order repeats from restart(): FW / BW / RND the pass, OSC there and back (ends once).
    int period() const
    {
        int p[kSteps]; const int m = pass(p);
        return m <= 1 ? 1 : (dir == kOsc ? 2 * m - 2 : m);
    }

    // Where the cursor goes next (no randomness, does not move it). upOut: the pendulum's direction after it.
    int peekCursor(bool* upOut = nullptr) const
    {
        int p[kSteps]; const int m = pass(p);
        bool up = dir == kBw ? false : (dir == kOsc ? up_ : true);
        if (upOut) *upOut = up;
        if (m == 0) return -1;
        if (cursor_ < 0) { if (upOut) *upOut = dir != kBw; return dir == kBw ? p[m - 1] : p[0]; }
        auto after  = [&]() { for (int k = 0; k < m; ++k) if (p[k] > cursor_) return p[k]; return -1; };
        auto before = [&]() { for (int k = m - 1; k >= 0; --k) if (p[k] < cursor_) return p[k]; return -1; };
        if (dir != kOsc) { const int nx = up ? after() : before(); return nx >= 0 ? nx : (up ? p[0] : p[m - 1]); }
        int nx = up ? after() : before();                 // pendulum: turn round at either end
        if (nx < 0) { up = !up; nx = up ? after() : before(); }
        if (nx < 0) nx = p[0];                            // a single playable step
        if (upOut) *upOut = up;
        return nx;
    }

    // Is the step after the current one predictable (no randomness involved)? Used for legato TIEs.
    bool nextIsPredictable() const
    {
        if (dir == kRnd) return false;
        const int nx = peekCursor();
        return nx >= 0 && !stageRnd[nx / kStageLen];
    }

    // Advance one slot; returns the step that sounds, or -1 for a silent slot.
    int next()
    {
        int p[kSteps]; const int m = pass(p);
        bool up = true;
        cursor_ = peekCursor(&up);
        up_ = up;
        if (cursor_ < 0) return -1;
        if (dir == kRnd) return p[rnd() % (uint32_t)m];
        const int st = cursor_ / kStageLen;
        if (!stageRnd[st]) return cursor_;
        int c[kStageLen], n = 0;
        for (int k = 0; k < m; ++k) if (p[k] / kStageLen == st) c[n++] = p[k];
        return c[rnd() % (uint32_t)n];                 // n >= 1: the cursor itself is one of them
    }

private:
    uint32_t rnd() { rng_ ^= rng_ << 13; rng_ ^= rng_ >> 17; rng_ ^= rng_ << 5; return rng_; }
    int cursor_ = -1;
    bool up_ = true;                                      // pendulum direction
    uint32_t rng_ = 0x1601u;
};

} // namespace sixteen01
