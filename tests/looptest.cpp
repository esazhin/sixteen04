// Drives the real Sixteen01 engine through an MPC-style looping transport and checks every step.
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
#include "Sixteen01.cpp"

int run(double bpm, int block, double loopBeats, double startOffset, bool verbose, bool restart = true)
{
    Sixteen01 p;
    p.set(Sixteen01::kPort, 0.0f);
    p.set(Sixteen01::kLoopSync, restart ? 1.0f : 0.0f);
    p.prepare(44100.0, block);
    std::vector<float> l(block), r(block);
    float* outs[2] = { l.data(), r.data() };
    const double stepLen = 0.25;
    const int stepsPerLoop = (int)std::lround(loopBeats / stepLen);
    long long frames = 0; unsigned lastSteps = 0; int errors = 0, fired = 0;
    double lastOn = -1;
    for (int b = 0; b < 20000; ++b)
    {
        mpc::ProcessContext c;
        c.outputs = outs; c.numOutputs = 2; c.numFrames = block; c.sampleRate = 44100.0;
        const double beats = startOffset + frames * bpm / 60.0 / 44100.0;
        c.transport.valid = c.transport.playing = c.transport.ppqValid = c.transport.tempoValid = true;
        c.transport.bpm = bpm; c.transport.ppqPos = std::fmod(beats, loopBeats);
        p.process(c);
        const double blkBeats = block * bpm / 60.0 / 44100.0;
        if (p.dSteps_.load() != lastSteps)
        {
            lastSteps = p.dSteps_.load();
            // which boundary was due inside this block (absolute timeline)?
            const double kAbs = std::floor(beats / stepLen + 1e-9);   // the boundary just reached
            const int inLoop = (int)std::lround(std::fmod(kAbs, (double)stepsPerLoop));
            const int expectPos = restart ? inLoop % 16 : (fired % 16);   // Free: the pattern runs through the loop
            if (kAbs * stepLen <= beats - blkBeats - 1e-9) { if (verbose) printf("fired with no boundary in block at %.4f\n", beats); ++errors; }
            if ((restart ? p.dLoops_.load() > 0 : true) && p.pos_ != expectPos) { if (verbose) printf("beat %.3f: pos %d expected %d\n", kAbs * stepLen, p.pos_, expectPos); ++errors; }
            ++fired;
        }
        // a note must not sound longer than one step
        if (p.noteOn_ >= 0) { if (lastOn < 0) lastOn = beats; else if (beats - lastOn > stepLen + blkBeats) { if (verbose) printf("note held too long at %.3f\n", beats); ++errors; lastOn = beats; } }
        else lastOn = -1;
        frames += block;
    }
    const double totalBeats = frames * bpm / 60.0 / 44100.0;
    const int expected = (int)std::floor((startOffset + totalBeats - 1e-9) / stepLen) - (int)std::ceil(startOffset / stepLen - 1e-9) + 1;
    if (std::abs(fired - expected) > 1) { printf("  fired %d expected ~%d\n", fired, expected); ++errors; }
    return errors;
}

int main()
{
    int bad = 0, cases = 0;
    for (double bpm : { 90.0, 100.0, 128.0, 140.0, 174.0 })
        for (int block : { 64, 128, 256, 441, 512 })
            for (double loop : { 8.0, 4.0, 7.0, 16.0 })
                for (double off : { 0.0, 0.003 })
                {
                    ++cases;
                    for (bool restart : { true, false })
                    {
                        const int e = run(bpm, block, loop, off, false, restart);
                        if (e) { ++bad; printf("FAIL %s bpm %.0f block %d loop %.0f offset %.3f: %d errors\n", restart ? "restart" : "free", bpm, block, loop, off, e); run(bpm, block, loop, off, true, restart); }
                        ++cases;
                    }
                    --cases;
                }
    printf("%d/%d cases clean\n", cases - bad, cases);
    return bad ? 1 : 0;
}
