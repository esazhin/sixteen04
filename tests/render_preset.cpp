// render_preset.cpp - render a Sixteen04 preset to a stereo 16-bit WAV (main pair, built-in FX on) for listening.
//   render_preset "<preset>" out.wav seconds bpm [pad note at the start, 0 = none]
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <dlfcn.h>
#define private public
#define protected public
#include "Sixteen04.cpp"
using P = Sixteen04;
int main(int argc, char** argv)
{
    if (argc < 5) return 2;
    const double secs = atof(argv[3]), bpm = atof(argv[4]); const int pad = argc > 5 ? atoi(argv[5]) : 0;
    P p; int prog = -1; for (int i = 0; i < p.numPrograms(); ++i) if (std::string(p.programName(i)) == argv[1]) prog = i;
    if (prog < 0) { std::printf("no preset %s\n", argv[1]); return 1; }
    p.setProgram(prog); p.set(P::kPort, 0.0f); p.prepare(44100.0, 256);
    std::vector<std::vector<float>> buf(24, std::vector<float>(256)); std::vector<float*> o(24); for (int c = 0; c < 24; ++c) o[c] = buf[c].data();
    std::vector<int16_t> pcm; float peak = 0;
    const int blocks = (int)(secs * 44100 / 256);
    for (int b = 0; b < blocks; ++b)
    {
        std::vector<mpc::MidiEvent> ev; if (b == 0 && pad) ev.push_back(mpc::MidiEvent::noteOn(0, pad, 100));
        mpc::ProcessContext c; c.outputs = o.data(); c.numOutputs = 24; c.numFrames = 256; c.sampleRate = 44100.0;
        c.midi = ev.data(); c.numMidiEvents = (int)ev.size();
        c.transport.valid = c.transport.playing = c.transport.ppqValid = c.transport.tempoValid = true;
        c.transport.bpm = bpm; c.transport.ppqPos = b * 256 * bpm / 60.0 / 44100.0;
        p.process(c);
        for (int i = 0; i < 256; ++i) for (int ch = 0; ch < 2; ++ch)
        { const float x = buf[ch][i]; peak = std::max(peak, std::fabs(x)); pcm.push_back((int16_t)std::lround(std::max(-1.0f, std::min(1.0f, x)) * 32767)); }
    }
    FILE* f = std::fopen(argv[2], "wb"); const uint32_t data = (uint32_t)(pcm.size() * 2), rate = 44100, br = rate * 4; const uint16_t fmt = 1, ch = 2, ba = 4, bits = 16; const uint32_t sz = 36 + data, f16 = 16;
    std::fwrite("RIFF", 1, 4, f); std::fwrite(&sz, 4, 1, f); std::fwrite("WAVEfmt ", 1, 8, f); std::fwrite(&f16, 4, 1, f);
    std::fwrite(&fmt, 2, 1, f); std::fwrite(&ch, 2, 1, f); std::fwrite(&rate, 4, 1, f); std::fwrite(&br, 4, 1, f); std::fwrite(&ba, 2, 1, f); std::fwrite(&bits, 2, 1, f);
    std::fwrite("data", 1, 4, f); std::fwrite(&data, 4, 1, f); std::fwrite(pcm.data(), 2, pcm.size(), f); std::fclose(f);
    std::printf("%s: %.0f s at %.0f BPM, peak %.2f%s\n", argv[1], secs, bpm, peak, peak > 1.0f ? " (CLIPPED)" : "");
}
