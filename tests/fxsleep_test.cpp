// The send effects sleep on silence (CPU review 2026-12-08): after the music stops, each effect with its return up keeps
// running until its tail is below -120 dB for 8 s, then stops; the output is then exactly silent, and the next sound wakes it.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#include <dlfcn.h>
#define private public
#define protected public
#include "Sixteen04.cpp"
using P = Sixteen04;

int main()
{
    int fails = 0;
    for (const char* name : { "Dream Wings", "CPU Test 2 Full ECO", "CPU Test 3 Full HQ" })
    {
        auto p = std::make_unique<P>(); p->set(P::kPort, 0.0f); p->prepare(44100.0, 128);
        for (int q = 0; q < p->numPrograms(); ++q) if (std::string(p->programName(q)) == name) p->setProgram(q);
        std::vector<std::vector<float>> buf(24, std::vector<float>(128)); std::vector<float*> o(24); for (int c = 0; c < 24; ++c) o[c] = buf[c].data();
        double ppq = 0.0;
        auto block = [&](bool playing) {
            mpc::ProcessContext c; c.outputs = o.data(); c.numOutputs = 24; c.numFrames = 128; c.sampleRate = 44100.0;
            c.transport.valid = c.transport.ppqValid = c.transport.tempoValid = true; c.transport.playing = playing;
            c.transport.bpm = 120.0; c.transport.ppqPos = ppq; if (playing) ppq += 128 * 2.0 / 44100.0;
            p->process(c);
            float pk = 0.0f; for (int i = 0; i < 128; ++i) pk = std::max(pk, std::max(std::fabs(o[0][i]), std::fabs(o[1][i])));
            return pk;
        };
        float loud = 0.0f; for (int b = 0; b < 3 * 345; ++b) loud = std::max(loud, block(true));   // 3 s of the song
        // stopped: find when the output last exceeded -120 dB, and whether every effect with its return up went to sleep
        int lastSound = 0; const int stopBlocks = 40 * 345;
        for (int b = 0; b < stopBlocks; ++b) if (block(false) > 1e-6f) lastSound = b;
        const float ret[4] = { p->get(P::kDrvRet), p->get(P::kChRet), p->get(P::kDlRet), p->get(P::kRvRet) };
        bool asleep = true; for (int q = 0; q < 4; ++q) if (ret[q] > 0.0f && p->fxQuiet_[q] < (int)(8.0f * 44100.0f)) asleep = false;
        float tail = 0.0f; for (int b = 0; b < 345; ++b) tail = std::max(tail, block(false));
        float wake = 0.0f; for (int b = 0; b < 2 * 345; ++b) wake = std::max(wake, block(true));
        const bool ok = loud > 0.01f && asleep && tail == 0.0f && wake > 0.01f;
        std::printf("%-22s song peak %.3f, last sound %.1f s after stop, effects asleep %s, silence %s, wakes %s  %s\n", name, loud,
                    lastSound * 128 / 44100.0, asleep ? "yes" : "NO", tail == 0.0f ? "exact" : "NOT EXACT", wake > 0.01f ? "yes" : "NO", ok ? "ok" : "FAIL");
        if (!ok) ++fails;
        p->quit_.store(true);
    }
    std::printf(fails ? "FAILED\n" : "all ok\n");
    return fails ? 1 : 0;
}
