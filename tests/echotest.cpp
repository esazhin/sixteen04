#define main main_all
#include "looptest.cpp"
#undef main
// Two set-ups: track input = All (every sent note echoes back a few ms later) and input = pads only (no echoes).
int scenario(bool inputAll)
{
    Sixteen01 p; p.set(Sixteen01::kPort, 1.0f); p.set(Sixteen01::kFollow, 1.0f); p.prepare(44100.0, 128);
    std::vector<float> l(128), r(128); float* outs[2] = { l.data(), r.data() };
    double ppq = 0; unsigned sentSeen = 0; std::vector<mpc::MidiEvent> pending;
    auto on = [](int n, int v){ mpc::MidiEvent e{}; e.data[0]=0x90; e.data[1]=(unsigned char)n; e.data[2]=(unsigned char)v; return e; };
    auto off = [](int n){ mpc::MidiEvent e{}; e.data[0]=0x80; e.data[1]=(unsigned char)n; e.data[2]=0; return e; };
    int lastSent = -1;
    auto block = [&](std::vector<mpc::MidiEvent> ev) {
        for (auto& e : pending) ev.insert(ev.begin(), e);       // echoes from the previous block arrive first
        pending.clear();
        mpc::ProcessContext c; c.outputs = outs; c.numOutputs = 2; c.numFrames = 128; c.sampleRate = 44100.0;
        c.midi = ev.data(); c.numMidiEvents = (int)ev.size();
        c.transport.valid = c.transport.playing = c.transport.ppqValid = c.transport.tempoValid = true; c.transport.bpm = 120; c.transport.ppqPos = ppq;
        const int before = p.noteOn_;
        p.process(c); ppq += 128 * 2.0 / 44100.0;
        if (p.noteOn_ != before) {                              // the plugin sent note-off(before) / note-on(noteOn_)
            if (inputAll && before >= 0) pending.push_back(off(before));
            if (inputAll && p.noteOn_ >= 0) pending.push_back(on(p.noteOn_, 100));
            if (p.noteOn_ >= 0) lastSent = p.noteOn_;
        } };
    int fails = 0;
    const char* name = inputAll ? "input All " : "pads only ";
    for (int i = 0; i < 2000; ++i) block({});                   // run a while: echoes (if any) flow
    printf("%s base after 2000 blocks of echoes: %d (want -1)\n", name, p.followBase_.load()); fails += p.followBase_.load() != -1;
    while (!(p.noteOn_ == 67)) block({});                       // the pattern is on G
    for (int i = 0; i < 14; ++i) block({});                     // 40 ms later the user hits G on a pad at velocity 100
    block({ on(67, 100) });
    printf("%s pad G vel 100 40 ms after the pattern played G: base %d (want 67)\n", name, p.followBase_.load()); fails += p.followBase_.load() != 67;
    p.set(Sixteen01::kFollow, 2.0f);                            // Gate: hold the pad, echoes must not release it
    for (int i = 0; i < 400; ++i) block({});
    printf("%s held keys after 400 blocks of echoes: %d (want 1)\n", name, p.heldCount_); fails += p.heldCount_ != 1;
    block({ off(67) });
    printf("%s held keys after releasing the pad: %d (want 0)\n", name, p.heldCount_); fails += p.heldCount_ != 0;
    return fails;
}
int main(){ int f = scenario(true) + scenario(false); printf(f ? "FAIL\n" : "PASS\n"); return f; }
