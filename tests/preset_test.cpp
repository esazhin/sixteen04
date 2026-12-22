// preset_test.cpp - the presets: Init is plain; Prelude spans 64 steps; Mountain King plays its four parts, each on its
// own bus and in its own register, and a pad (Follow HOLD + LOCK) transposes all of them together.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <set>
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

struct Hit { int note, bus; };
static std::vector<Hit> play(P& p, int blocks, int padAt = -1, int pad = 0, double bpm = 120)
{
    std::vector<std::vector<float>> buf(24, std::vector<float>(256)); std::vector<float*> o(24); for (int c = 0; c < 24; ++c) o[c] = buf[c].data();
    std::vector<Hit> hits;
    p.set(P::kPort, 1.0f);                               // notes are watched at the MIDI port (off by default on the MPC)
    p.noteTap_ = [&](bool on, int n, int) { if (on) hits.push_back({ n, -1 }); };
    for (int b = 0; b < blocks; ++b)
    {
        std::vector<mpc::MidiEvent> ev; if (b == padAt) ev.push_back(mpc::MidiEvent::noteOn(0, pad, 100));
        mpc::ProcessContext c; c.outputs = o.data(); c.numOutputs = 24; c.numFrames = 256; c.sampleRate = 44100.0;
        c.midi = ev.data(); c.numMidiEvents = (int)ev.size();
        c.transport.valid = c.transport.playing = c.transport.ppqValid = c.transport.tempoValid = true;
        c.transport.bpm = bpm; c.transport.ppqPos = b * 256 * bpm / 60.0 / 44100.0;
        p.process(c);
        for (float x : buf[0]) CHECK(std::isfinite(x) && std::fabs(x) < 4.0f, "output sane");
    }
    return hits;
}
static int prog(P& p, const char* name) { for (int i = 0; i < p.numPrograms(); ++i) if (std::string(p.programName(i)) == name) return i; return -1; }

int main()
{
    P p; p.prepare(44100.0, 256);
    const char* names[] = { "Init", "Prelude", "Mission", "Canon", "Elise", "Mountain King" };
    for (const char* n : names) CHECK(prog(p, n) >= 0, "preset %s exists", n);
    CHECK(prog(p, "Init") == 0, "Init is the first preset");
    // Init: page 1 only, every step = base, Follow Hold
    { P q; q.setProgram(0); q.prepare(44100.0, 256);
      CHECK(q.getInt(P::kFollow) == 1, "Init Follow = Hold");
      int on = 0; for (int k = 0; k < 4; ++k) on += q.getBool(P::kPageUse0 + k); CHECK(on == 1 && q.getBool(P::kPageUse0), "Init: page 1 only");
      std::set<int> ns; for (auto& h : play(q, 400)) ns.insert(h.note); CHECK(ns.size() == 1 && *ns.begin() == 60, "Init plays only C3");
      std::set<int> nk; for (auto& h : play(q, 400, 5, 67)) nk.insert(h.note); CHECK(nk.count(67), "Init: a pad (G3) becomes the note"); }
    // Prelude: 64 distinct steps cycle, notes of Bach's bars
    { P q; q.setProgram(prog(q, "Prelude")); q.prepare(44100.0, 256);
      auto h = play(q, 2600, -1, 0, 120);                     // 64 sixteenths at 120 = 8 s = 1378 blocks; play ~2 cycles
      CHECK(h.size() >= 64, "Prelude plays (%zu notes)", h.size());
      const int want[16] = { 60, 64, 67, 72, 76, 67, 72, 76, 60, 64, 67, 72, 76, 67, 72, 76 };
      bool ok = h.size() >= 64; for (int i = 0; ok && i < 16; ++i) ok = h[i].note == want[i];
      CHECK(ok, "Prelude bar 1 = C E G C E G C E");
      if (h.size() >= 64) CHECK(h[16].note == 60 && h[17].note == 62 && h[18].note == 69 && h[32].note == 59 && h[48].note == 60, "Prelude bars 2-4 (%d %d %d %d %d)", h[16].note, h[17].note, h[18].note, h[32].note, h[48].note); }
    // Mountain King: four parts in their registers, then a pad transposes them all, each staying in its octave band
    { P q; q.setProgram(prog(q, "Mountain King")); q.prepare(44100.0, 256);
      auto h = play(q, 1400, -1, 0, 120);
      std::set<int> ns; for (auto& x : h) ns.insert(x.note);
      for (int n : { 59, 61, 62, 64, 65, 66, 60, 69, 71 }) CHECK(ns.count(n), "theme note %d heard", n);
      for (int n : { 35, 42, 37, 44, 36, 38, 45 }) CHECK(ns.count(n), "bass note %d heard", n);
      // the pad: its own line on bus 5, each root held over its TIE (a full bar for B and D at 1/2 steps)
      CHECK(*ns.begin() == 35 && *ns.rbegin() == 71, "range B0..B3 (%d..%d)", *ns.begin(), *ns.rbegin());
      std::printf("Mountain King: %zu notes in 8 s, %zu distinct pitches\n", h.size(), ns.size());
      P t; t.setProgram(prog(t, "Mountain King")); t.prepare(44100.0, 256);
      auto ht = play(t, 1400, 0, 61, 120);                       // C#3 pressed: everything up a tone, same registers
      std::set<int> nt; for (auto& x : ht) nt.insert(x.note);
      for (int n : { 61, 63, 64, 68, 73 }) CHECK(nt.count(n), "transposed theme %d", n);
      for (int n : { 37, 44 }) CHECK(nt.count(n), "transposed bass %d", n);
      CHECK(*nt.begin() == 37 && *nt.rbegin() == 73, "transposed range C#1..C#4 (%d..%d)", *nt.begin(), *nt.rbegin()); }
    { P q; q.setProgram(prog(q, "Mountain King")); q.prepare(44100.0, 256);
      int sh[8]; q.sharedBuses(sh);
      for (int st = 0; st < 8; ++st) CHECK(sh[st] == 0, "Mountain King: stage %d shares bus %d", st + 1, sh[st]);
      // Eugene's case: stage 4 as an ALONE part, still on the theme's bus 1 -> flagged, both sides
      q.set(P::kStandalone0 + 3, 1.0f); q.sharedBuses(sh);
      CHECK(sh[3] == 1 && sh[0] == 1 && sh[2] == 1, "stage 4 ALONE on bus 1: stages 1/3/4 flagged, mask = bus 1 (%d %d %d)", sh[0], sh[2], sh[3]);
      CHECK(sh[4] == 0 && sh[7] == 0, "other parts not flagged");
      std::string t; q.formatValue(P::kStageShare0 + 3, 1.0f, t); CHECK(t == "SHARED BUS 1", "label '%s'", t.c_str());
      q.formatValue(P::kStageShare0 + 3, 1.0f + 4.0f + 16.0f, t); CHECK(t == "SHARED 1, 3, 5", "label '%s'", t.c_str());
      {   // stage 4 ALONE on three buses (BUS 1, BUS 2, stage bus 5); BUS 2 and 5 also used by other parts
          P z; z.setProgram(prog(z, "Mountain King"));
          z.set(P::kStandalone0 + 3, 1.0f); z.set(P::kStageBus0 + 3, 4.0f);              // stage bus = 5 (the pad's)
          z.set(P::kBus0 + 24, 1.0f); z.set(P::kBus0 + 25, 0.0f); z.set(P::kBus0 + 16, 1.0f);   // 25 on BUS 2, 26 on the stage bus, 17 (theme) on BUS 2
          int m[8]; z.sharedBuses(m);
          CHECK(m[3] == (1 | 2 | 16), "three shared buses 1, 2, 5 (mask %d)", m[3]);
          z.formatValue(P::kStageShare0 + 3, (float)m[3], t); CHECK(t == "SHARED 1, 2, 5", "label '%s'", t.c_str());
          CHECK(m[6] == 16, "the pad's stage sees bus 5 shared (mask %d)", m[6]); }
      // muting the theme pages clears it
      q.set(P::kPageMute0 + 0, 1.0f); q.set(P::kStageMute0 + 2, 1.0f); q.sharedBuses(sh);
      CHECK(sh[3] == 0, "theme muted: stage 4 no longer shares (%d)", sh[3]);
      // pad held: B2 lasts across its TIE
      P r; r.setProgram(prog(r, "Mountain King")); r.prepare(44100.0, 256);
      std::vector<std::vector<float>> buf(24, std::vector<float>(256)); std::vector<float*> o(24); for (int c = 0; c < 24; ++c) o[c] = buf[c].data();
      const int pl = sixteen04::standaloneLine(6); double heldFrom = -1, longest = 0;
      for (int b = 0; b < 1400; ++b)
      {
          mpc::ProcessContext c; c.outputs = o.data(); c.numOutputs = 24; c.numFrames = 256; c.sampleRate = 44100.0;
          c.transport.valid = c.transport.playing = c.transport.ppqValid = c.transport.tempoValid = true;
          c.transport.bpm = 120; c.transport.ppqPos = b * 256 * 2.0 / 44100.0; r.process(c);
          const double ppq = c.transport.ppqPos;
          if (r.lines_[pl].note == 59 && heldFrom < 0) heldFrom = ppq;
          if (r.lines_[pl].note != 59 && heldFrom >= 0) { longest = std::max(longest, ppq - heldFrom); heldFrom = -1; }
          CHECK(r.voiceOwner_[4] == pl || r.voiceOwner_[4] < 0, "only the pad uses bus 5");
      }
      CHECK(longest > 3.0, "pad B2 held over its TIE (%.2f beats)", longest); }
    std::printf(fails ? "FAIL\n" : "PASS\n");
    return fails ? 1 : 0;
}
