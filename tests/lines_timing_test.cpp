// lines_timing_test.cpp - the real Sixteen04 engine with several lines at once: every line fires on its own grid,
// never early, never twice, in the right order; MPC loops (Free / Restart); lines switched on and off mid-play.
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
static int fails = 0, checks = 0;
#define CHECK(c, ...) do { ++checks; if (!(c)) { ++fails; if (fails < 25) { std::printf("FAIL: "); std::printf(__VA_ARGS__); std::printf("\n"); } } } while (0)

struct Expect { int line; double len; std::vector<int> cycle; };   // steps (0-based) in playing order

// Runs `blocks` blocks of a transport looping every loopBeats (0 = no loop). Checks each expected line.
static void runCase(const char* name, P& p, double bpm, int block, double loopBeats, const std::vector<Expect>& ex,
                    int blocks = 6000, bool restart = false, std::function<void(int)> atBlock = nullptr)
{
    p.set(P::kLoopSync, restart ? 1.0f : 0.0f);
    p.prepare(44100.0, block);
    std::vector<std::vector<float>> buf(24, std::vector<float>(block)); std::vector<float*> o(24); for (int c = 0; c < 24; ++c) o[c] = buf[c].data();
    std::vector<unsigned> last(ex.size(), 0); std::vector<int> fired(ex.size(), 0);
    long long frames = 0; double prevPpq = -1;
    const double blk = block * bpm / 60.0 / 44100.0;
    for (int b = 0; b < blocks; ++b)
    {
        if (atBlock) atBlock(b);
        mpc::ProcessContext c; c.outputs = o.data(); c.numOutputs = 24; c.numFrames = block; c.sampleRate = 44100.0;
        const double beats = frames * bpm / 60.0 / 44100.0;
        const double ppq = loopBeats > 0 ? std::fmod(beats, loopBeats) : beats;
        c.transport.valid = c.transport.playing = c.transport.ppqValid = c.transport.tempoValid = true;
        c.transport.bpm = bpm; c.transport.ppqPos = ppq;
        p.process(c);
        const bool looped = prevPpq >= 0 && ppq < prevPpq;
        for (size_t e = 0; e < ex.size(); ++e)
        {
            const P::Line& L = p.lines_[ex[e].line];
            const unsigned got = L.steps - last[e];
            if (!got) continue;
            last[e] = L.steps;
            CHECK(got == 1, "%s line %d: %u steps in one block at %.3f", name, ex[e].line, got, ppq);
            // 0.3.0: steps are sample-accurate. The boundary played lies inside this block [ppq, ppq + blk), or, at the
            // block start, up to one block late; a bar line (a loop end) is never played mid-block, only at a block start.
            const double k = L.lastBound;
            const double r = std::fabs(k / ex[e].len - std::round(k / ex[e].len));
            CHECK(r < 1e-6, "%s line %d: played %.5f, not on its grid", name, ex[e].line, k);
            CHECK(k > ppq - blk - 1e-9 && k < ppq + blk, "%s line %d: block at %.4f played boundary %.4f (late/early)", name, ex[e].line, ppq, k);
            if (k > ppq + 1e-6) CHECK(std::fmod(k + 1e-7, 4.0) > 2e-7, "%s line %d: bar line %.4f played mid-block", name, ex[e].line, k);
            // order: Restart = position within the loop; Free / no loop = the cycle runs on
            const int idx = (restart && loopBeats > 0) || loopBeats == 0 ? (int)std::lround(k / ex[e].len) : fired[e];   // no loop: step n on boundary n
            const int want = ex[e].cycle[idx % ex[e].cycle.size()];
            CHECK(L.pos == want, "%s line %d: pos %d want %d (fire #%d at %.3f)", name, ex[e].line, L.pos + 1, want + 1, fired[e], ppq);
            ++fired[e];
        }
        (void)looped;
        prevPpq = ppq; frames += block;
    }
    const double total = frames * bpm / 60.0 / 44100.0;
    for (size_t e = 0; e < ex.size(); ++e)
    {
        const int expect = loopBeats > 0 ? -1 : (int)std::floor((total - 1e-9) / ex[e].len) + 1;
        if (expect > 0) CHECK(std::abs(fired[e] - expect) <= 1, "%s line %d: fired %d expected ~%d", name, ex[e].line, fired[e], expect);
        CHECK(fired[e] > 10, "%s line %d: only %d steps", name, ex[e].line, fired[e]);
    }
}
static std::vector<int> rng(int a, int b) { std::vector<int> v; for (int i = a; i <= b; ++i) v.push_back(i - 1); return v; }
static P* fresh() { P* p = new P; p->set(P::kPort, 0.0f); return p; }
// the first n+1 pages in the chain (the old PAGES count, 0-based)
static void usePages(P* p, int n) { for (int k = 0; k < 4; ++k) p->set(P::kPageUse0 + k, k <= n ? 1.0f : 0.0f); }

int main()
{
    const double bpms[] = { 90, 120, 174 }; const int blocks[] = { 64, 256, 441 };
    for (double bpm : bpms) for (int blk : blocks)
    {
        char nm[64];
        { std::snprintf(nm, sizeof nm, "default %g/%d", bpm, blk); P* p = fresh();
          runCase(nm, *p, bpm, blk, 0, { { 0, 0.25, rng(1, 16) } }); delete p; }
        { std::snprintf(nm, sizeof nm, "stage1 alone 1/8 %g/%d", bpm, blk); P* p = fresh();
          p->set(P::kStandalone0 + 0, 1.0f);                                 // stage 1 at 1/8 (default), main keeps 9..16 at 1/16
          runCase(nm, *p, bpm, blk, 0, { { 0, 0.25, rng(9, 16) }, { sixteen04::standaloneLine(0), 0.5, rng(1, 8) } }); delete p; }
        { std::snprintf(nm, sizeof nm, "page2 lane 1/8T %g/%d", bpm, blk); P* p = fresh();
          usePages(p, 1); p->set(P::kPageLane0 + 1, 1.0f); p->set(P::kPageDiv0 + 1, 4.0f);   // 2 pages, page 2 a lane at 1/8T
          runCase(nm, *p, bpm, blk, 0, { { 0, 0.25, rng(1, 16) }, { sixteen04::laneLine(1), 1.0 / 3.0, rng(17, 32) } }); delete p; }
        { std::snprintf(nm, sizeof nm, "4 pages chained %g/%d", bpm, blk); P* p = fresh();
          usePages(p, 3);
          runCase(nm, *p, bpm, blk, 0, { { 0, 0.25, rng(1, 64) } }, 9000); delete p; }
        { std::snprintf(nm, sizeof nm, "8 standalone + BW %g/%d", bpm, blk); P* p = fresh();
          usePages(p, 3);
          for (int s = 0; s < 8; ++s) { p->set(P::kStandalone0 + s, 1.0f); p->set(P::kStageDiv0 + s, (float)(s % 4 + 2)); }   // 1/4 1/8 1/8T 1/16 ...
          p->set(P::kOrder, 1.0f);                                           // main BW -> standalone stages inherit BW
          std::vector<Expect> ex;
          const double lens[4] = { 1.0, 0.5, 1.0 / 3.0, 0.25 };
          for (int s = 0; s < 8; ++s) { auto c = rng(8 * s + 1, 8 * s + 8); std::reverse(c.begin(), c.end()); ex.push_back({ sixteen04::standaloneLine(s), lens[s % 4], c }); }
          runCase(nm, *p, bpm, blk, 0, ex, 9000); delete p; }
        { std::snprintf(nm, sizeof nm, "loop restart %g/%d", bpm, blk); P* p = fresh();
          p->set(P::kStandalone0 + 1, 1.0f);                                 // stage 2 alone at 1/8, main 1..8 at 1/16; 14-beat loop
          runCase(nm, *p, bpm, blk, 14.0, { { 0, 0.25, rng(1, 8) }, { sixteen04::standaloneLine(1), 0.5, rng(9, 16) } }, 9000, true); delete p; }
        { std::snprintf(nm, sizeof nm, "loop free %g/%d", bpm, blk); P* p = fresh();
          p->set(P::kStandalone0 + 1, 1.0f);
          runCase(nm, *p, bpm, blk, 14.0, { { 0, 0.25, rng(1, 8) }, { sixteen04::standaloneLine(1), 0.5, rng(9, 16) } }, 9000, false); delete p; }
    }
    {   // switching lines on/off while playing: never two steps in a block, notes all end, voice owners sane
        P* p = fresh(); usePages(p, 3);
        p->prepare(44100.0, 256);
        std::vector<std::vector<float>> buf(24, std::vector<float>(256)); std::vector<float*> o(24); for (int c = 0; c < 24; ++c) o[c] = buf[c].data();
        unsigned seed = 7; auto r = [&]() { seed = seed * 1103515245u + 12345u; return (seed >> 16) & 0x7fff; };
        unsigned last[sixteen04::kLines] = {};
        long long frames = 0;
        for (int b = 0; b < 20000; ++b)
        {
            if (b % 37 == 0)
            {
                const int what = r() % 4;
                if (what == 0) p->set(P::kStandalone0 + r() % 8, (float)(r() % 2));
                if (what == 1) p->set(P::kPageLane0 + r() % 4, (float)(r() % 2));
                if (what == 2) p->set(P::kPageUse0 + r() % 4, (float)(r() % 2));   // any set of pages
                if (what == 3) p->set(P::kStageDiv0 + r() % 8, (float)(r() % 8));
            }
            mpc::ProcessContext c; c.outputs = o.data(); c.numOutputs = 24; c.numFrames = 256; c.sampleRate = 44100.0;
            c.transport.valid = c.transport.playing = c.transport.ppqValid = c.transport.tempoValid = true;
            c.transport.bpm = 128; c.transport.ppqPos = frames * 128 / 60.0 / 44100.0;
            p->process(c);
            for (int l = 0; l < sixteen04::kLines; ++l)
            {
                CHECK(p->lines_[l].steps - last[l] <= 1, "switching: line %d two steps in a block", l);
                last[l] = p->lines_[l].steps;
                if (!p->plan_.active[l]) CHECK(p->lines_[l].note < 0, "switching: idle line %d still holds a note", l);
                if (p->lines_[l].pos >= 0) CHECK(p->plan_.lineOf[p->lines_[l].pos] == l || !p->plan_.active[l], "switching: line %d sounds step %d of another line", l, p->lines_[l].pos + 1);
            }
            for (int st = 0; st < 8; ++st)
            {
                int want = 0;
                for (int l = 0; l < sixteen04::kLines; ++l) if (p->lines_[l].pos >= 0 && p->lines_[l].pos / 8 == st) want = p->lines_[l].pos % 8 + 1;
                CHECK(p->phOut_[st].load() == want, "switching: stage %d LED %d, sounding %d", st + 1, p->phOut_[st].load(), want);
            }
            for (int v = 0; v < 8; ++v) { const int ow = p->voiceOwner_[v]; CHECK(ow == P::kNoOwner || ow == P::kPadOwner || (ow >= 0 && ow < sixteen04::kLines), "voice %d owner %d", v, ow); }
            frames += 256;
        }
        // stop: everything off, playheads cleared
        mpc::ProcessContext c; c.outputs = o.data(); c.numOutputs = 24; c.numFrames = 256; c.sampleRate = 44100.0;
        c.transport.valid = true; c.transport.playing = false; p->process(c);
        for (int l = 0; l < sixteen04::kLines; ++l) CHECK(p->lines_[l].note < 0, "stop: line %d still holds a note", l);
        for (int s = 0; s < 8; ++s) CHECK(p->phOut_[s].load() == 0, "stop: playhead %d still lit", s + 1);
        delete p;
    }
    {   // PLAY from anywhere (2026-12-06, Dream Wings: "page 4 starting late"): a start a hair after the downbeat made
        // every line miss beat 1 (the 1/2 bass two beats after the 1/8 lead, a step out for good). Each line now
        // takes its place from the song position: the step it would be on had the song played from the top.
        auto run = [&](double start, int nBlocks, std::vector<std::vector<std::pair<long long, int>>>& fires, std::vector<int>& firstBlock) {
            P* p = fresh();
            int prog = -1; for (int i = 0; i < p->numPrograms(); ++i) if (std::string(p->programName(i)) == "Dream Wings") prog = i;
            p->setProgram(prog); p->set(P::kPort, 0.0f); p->prepare(44100.0, 256);
            std::vector<std::vector<float>> buf(24, std::vector<float>(256)); std::vector<float*> o(24); for (int c = 0; c < 24; ++c) o[c] = buf[c].data();
            fires.assign(sixteen04::kLines, {}); firstBlock.assign(sixteen04::kLines, -1);
            std::vector<unsigned> last(sixteen04::kLines, 0);
            for (int b = 0; b < nBlocks; ++b)
            {
                mpc::ProcessContext c; c.outputs = o.data(); c.numOutputs = 24; c.numFrames = 256; c.sampleRate = 44100.0;
                const double ppq = start + b * 256 * 138.0 / 60.0 / 44100.0;
                c.transport.valid = c.transport.playing = c.transport.ppqValid = c.transport.tempoValid = true; c.transport.bpm = 138; c.transport.ppqPos = ppq;
                p->process(c);
                for (int l = 0; l < sixteen04::kLines; ++l)
                    if (p->lines_[l].steps != last[l])
                    {
                        last[l] = p->lines_[l].steps;
                        if (firstBlock[l] < 0) firstBlock[l] = b;
                        const double len = p->lineLen(l);
                        fires[l].push_back({ std::llround(p->lines_[l].lastBound / len), p->lines_[l].pos });   // the grid point played (0.3.0: may be mid-block)
                    }
            }
            delete p;
        };
        std::vector<std::vector<std::pair<long long, int>>> ref, got; std::vector<int> fb0, fb;
        run(0.0, 3000, ref, fb0);                                                   // ~40 beats from the top
        int active = 0; for (auto& f : ref) active += !f.empty();
        CHECK(active >= 4, "Dream Wings: %d lines played (lead, arpeggio, bass, pad expected)", active);
        for (double start : { 0.00001, 0.01, 1.5, 34.0 })
        {
            run(start, 300, got, fb);
            for (int l = 0; l < sixteen04::kLines; ++l)
            {
                if (ref[l].empty()) continue;
                CHECK(!got[l].empty(), "start %.5f: line %d never played", start, l);
                if (got[l].empty()) continue;
                if (start < 0.02) CHECK(fb[l] == 0, "start %.5f: line %d first played in block %d, not with the downbeat", start, l, fb[l]);
                for (auto& [k, pos] : got[l])
                    for (auto& [kr, pr] : ref[l])
                        if (kr == k) CHECK(pos == pr, "start %.5f: line %d boundary %lld plays step %d, from the top it is step %d", start, l, k, pos + 1, pr + 1);
            }
        }
    }
    {   // 0.3.0: step lengths down to 1/128, sample-accurate inside the block. Every grid point plays once, in order,
        // at the right frame (within 1 sample), with no loop; with a 2-bar loop no step plays twice at the loop point.
        for (double bpm : { 90.0, 140.0, 174.0 }) for (int block : { 64, 256, 441, 512 }) for (int div : { 7, 9, 11 }) for (double loop : { 0.0, 8.0 })
        {
            P* p = fresh(); usePages(p, 0); p->set(P::kDiv, (float)div); p->prepare(44100.0, block);
            std::vector<std::vector<float>> buf(24, std::vector<float>(block)); std::vector<float*> o(24); for (int c = 0; c < 24; ++c) o[c] = buf[c].data();
            const double len = kDivBeats[div], spb = 60.0 / bpm * 44100.0;   // samples per beat
            long long frames = 0; unsigned last = 0; double prevB = -1.0; int played = 0, dup = 0;
            for (int b = 0; b < 3000; ++b)
            {
                const double beats = frames / spb, ppq = loop > 0 ? std::fmod(beats, loop) : beats;
                mpc::ProcessContext c; c.outputs = o.data(); c.numOutputs = 24; c.numFrames = block; c.sampleRate = 44100.0;
                c.transport.valid = c.transport.playing = c.transport.ppqValid = c.transport.tempoValid = true; c.transport.bpm = bpm; c.transport.ppqPos = ppq;
                p->process(c);
                const unsigned got = p->lines_[0].steps - last; last = p->lines_[0].steps;
                if (got)
                {
                    const double kb = p->lines_[0].lastBound;
                    if (prevB >= 0.0 && loop == 0.0)
                        CHECK(std::fabs(kb - prevB - len * got) < 1e-6 || (block / spb > len), "1/128 %g bpm block %d div %d: boundary %.5f after %.5f, %u steps", bpm, block, div, kb, prevB, got);
                    if (prevB >= 0.0 && std::fabs(kb - prevB) < 1e-9) ++dup;
                    prevB = kb; played += (int)got;
                }
                frames += block;
            }
            const double total = frames / spb;
            if (loop == 0.0 && block / spb <= len)
                CHECK(std::abs(played - (int)std::floor(total / len)) <= 1, "1/128 %g bpm block %d div %d: %d steps, expected %d", bpm, block, div, played, (int)std::floor(total / len));
            CHECK(dup == 0, "1/128 %g bpm block %d div %d loop %g: a boundary played twice (%d)", bpm, block, div, loop, dup);
            delete p;
        }
    }
    std::printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
