// CPU benchmark + sound regression for the DSP clean-up (2026-12-08).
//   bench_render <outdir> [seconds] [name filter]   renders presets with the transport running, prints us per 128-frame block
//                                     (median of 5 runs) and writes each preset's main pair to <outdir>/<n>.f32
//   bench_render --compare <dirA> <dirB>   max abs difference and difference energy (dB below the signal) per preset
// Build like the MPC: -O2 -fno-math-errno -fno-trapping-math, with -DSIXTEEN04_HQ=1 (tests/run_bench.sh).
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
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

static const char* kPresets[] = { "Init", "Dream Wings", "Dream Wings Analog", "Acid Wings", "Mountain King Analog", "Patchbay Madness",
                                  "CPU Test 1 Light", "CPU Test 2 Full ECO", "CPU Test 3 Full HQ", "CPU Test 4 HQ Ladder" };

static std::vector<float> readF32(const std::string& f)
{
    std::ifstream in(f, std::ios::binary); std::vector<float> v;
    if (!in) return v;
    in.seekg(0, std::ios::end); v.resize((size_t)in.tellg() / 4); in.seekg(0); in.read((char*)v.data(), (std::streamsize)v.size() * 4);
    return v;
}

int main(int argc, char** argv)
{
    if (argc >= 4 && std::string(argv[1]) == "--compare")
    {
        int bad = 0;
        for (int k = 0; k < (int)(sizeof kPresets / sizeof *kPresets); ++k)
        {
            const auto a = readF32(std::string(argv[2]) + "/" + std::to_string(k) + ".f32"), b = readF32(std::string(argv[3]) + "/" + std::to_string(k) + ".f32");
            if (a.empty() || a.size() != b.size()) { std::printf("%-22s  missing / size differs\n", kPresets[k]); ++bad; continue; }
            double sig = 0, diff = 0, mx = 0;
            for (size_t i = 0; i < a.size(); ++i) { const double d = (double)a[i] - b[i]; sig += (double)a[i] * a[i]; diff += d * d; mx = std::max(mx, std::fabs(d)); }
            const double db = diff > 0 ? 10.0 * std::log10(diff / std::max(1e-30, sig)) : -999.0;
            std::printf("%-22s  max diff %.2e   difference %7.1f dB below the signal%s\n", kPresets[k], mx, db, mx == 0 ? "   (identical)" : "");
        }
        return bad ? 1 : 0;
    }
    const std::string outdir = argc > 1 ? argv[1] : ".";
    const double secs = argc > 2 ? std::atof(argv[2]) : 8.0;
    const int N = 128, blocks = (int)(secs * 44100.0 / N);
    const std::string only = argc > 3 ? argv[3] : "";        // optional: only presets whose name contains this
    for (int k = 0; k < (int)(sizeof kPresets / sizeof *kPresets); ++k)
    {
        if (!only.empty() && std::string(kPresets[k]).find(only) == std::string::npos) continue;
        std::vector<double> runs;
        std::vector<float> keep;
        for (int run = 0; run < 5; ++run)
        {
            auto p = std::make_unique<P>(); p->set(P::kPort, 0.0f); p->prepare(44100.0, N);
            int prog = -1; for (int q = 0; q < p->numPrograms(); ++q) if (std::string(p->programName(q)) == kPresets[k]) prog = q;
            if (prog < 0) { std::printf("%-22s  (no such preset)\n", kPresets[k]); break; }
            p->setProgram(prog);
            std::vector<std::vector<float>> buf(24, std::vector<float>(N)); std::vector<float*> o(24); for (int c = 0; c < 24; ++c) o[c] = buf[c].data();
            std::vector<mpc::MidiEvent> ev; ev.reserve(4);
            double ppq = 0.0, us = 0.0;
            if (run == 0) keep.reserve((size_t)blocks * N * 2);
            for (int bl = 0; bl < blocks; ++bl)
            {
                ev.clear();
                if (bl % 690 == 5) ev.push_back(mpc::MidiEvent::noteOn(0, 48 + (bl / 690) % 12, 100));   // FOLLOW keys now and then
                if (bl % 690 == 400) ev.push_back(mpc::MidiEvent::noteOff(0, 48 + (bl / 690) % 12));
                mpc::ProcessContext c; c.outputs = o.data(); c.numOutputs = 24; c.numFrames = N; c.sampleRate = 44100.0;
                c.midi = ev.data(); c.numMidiEvents = (int)ev.size();
                c.transport.valid = c.transport.playing = c.transport.ppqValid = c.transport.tempoValid = true;
                c.transport.bpm = 120.0; c.transport.ppqPos = ppq; ppq += N * 2.0 / 44100.0;
                const auto t0 = std::chrono::steady_clock::now();
                p->process(c);
                us += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
                if (run == 0) for (int i = 0; i < N; ++i) { keep.push_back(o[0][i]); keep.push_back(o[1][i]); }
            }
            runs.push_back(us / blocks);
            p->quit_.store(true);
        }
        if (runs.empty()) continue;
        std::sort(runs.begin(), runs.end());
        std::printf("%-22s  %7.2f us / block  (%5.2f %% of 2902 us)\n", kPresets[k], runs[2], runs[2] / 2902.5 * 100.0);
        std::ofstream f(outdir + "/" + std::to_string(k) + ".f32", std::ios::binary); f.write((const char*)keep.data(), (std::streamsize)keep.size() * 4);
    }
    return 0;
}
