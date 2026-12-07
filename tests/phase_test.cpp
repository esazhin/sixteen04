// phase_test.cpp - no cancellations (Eugene 2026-12-06): blending two waves, or stacking voices on one pitch, must never lose the fundamental.
#include <algorithm>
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
static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { ++fails; std::printf("FAIL: "); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

// render bus 1 holding A3 (57, 220 Hz) with an open filter; returns the mono signal of pair 1
static std::vector<float> render(std::initializer_list<std::pair<int, float>> set, int frames = 44100)
{
    P p; p.set(P::kPort, 0.0f); p.prepare(44100.0, 512);
    for (int r : { P::kDrvRet, P::kChRet, P::kDlRet, P::kRvRet }) p.set(r, 0.0f);
    p.set(P::kBusVoice0 + kIdxCutoff, 100.0f); p.set(P::kBusVoice0 + kIdxEnvAmt, 0.0f); p.set(P::kBusVoice0 + kIdxKeyTrk, 0.0f);
    p.set(P::kBusVoice0 + kIdxSustain, 100.0f); p.set(P::kBusVoice0 + kIdxRes, 0.0f);
    for (auto& kv : set) p.set(kv.first, kv.second);
    std::vector<std::vector<float>> buf(24, std::vector<float>(512)); std::vector<float*> o(24); for (int c = 0; c < 24; ++c) o[c] = buf[c].data();
    p.voiceOn(0, 57, 100);
    std::vector<float> out;
    for (int done = 0; done < frames; done += 512)
    {
        mpc::ProcessContext c; c.outputs = o.data(); c.numOutputs = 24; c.numFrames = 512; c.sampleRate = 44100.0;
        p.renderVoice(c, false);
        out.insert(out.end(), buf[0].begin(), buf[0].end());
    }
    out.erase(out.begin(), out.begin() + 4410);                  // skip the attack
    return out;
}
static double rms(const std::vector<float>& x) { double e = 0; for (float v : x) e += (double)v * v; return std::sqrt(e / x.size()); }
static double mag(const std::vector<float>& x, double hz)       // Goertzel magnitude, normalised
{
    const double w = 2 * M_PI * hz / 44100.0, c = 2 * std::cos(w); double s1 = 0, s2 = 0;
    for (float v : x) { const double s0 = v + c * s1 - s2; s2 = s1; s1 = s0; }
    return std::sqrt(s1 * s1 + s2 * s2 - c * s1 * s2) / x.size();
}

static const char* kWave[6] = { "SINE", "TRI", "SAW", "SQUARE", "PULSE", "NOISE" };
int main()
{
    const int S = P::kStack0, W = P::kBusVoice0 + kIdxWave;
    double one[5];
    for (int w = 0; w < 5; ++w) one[w] = mag(render({ { W, (float)w } }), 220);
    // BLEND 50 %: the fundamental of A + B must be close to the average of the two (a crossfade, not a comb)
    for (int a = 0; a < 5; ++a)
        for (int b = 0; b < 5; ++b)
        {
            auto x = render({ { W, (float)a }, { S + kStBlendWave, (float)b }, { S + kStBlend, 50.0f } }, 22050);
            const double got = mag(x, 220), want = 0.5 * (one[a] + one[b]);
            CHECK(got > 0.9 * want, "blend %s + %s: fundamental %.1f dB below a crossfade", kWave[a], kWave[b], 20 * std::log10(got / want));
        }
    // VOICES on one pitch (DETUNE 0, INTERVAL 0): the same as one voice, never thinner
    for (int w = 0; w < 5; ++w)
        for (int n = 2; n <= 7; ++n)
        {
            auto x = render({ { W, (float)w }, { S + kStVoices, (float)n }, { S + kStDetune, 0.0f }, { S + kStInterval, 0.0f } }, 22050);
            const double got = mag(x, 220);
            CHECK(got > 0.9 * one[w], "%s x %d voices, no detune: fundamental %.1f dB vs one voice", kWave[w], n, 20 * std::log10(got / one[w]));
        }
    // octave / fifth stacks: every voice's fundamental present at full strength (phases aligned)
    for (int w = 0; w < 5; ++w)
    {
        auto x = render({ { W, (float)w }, { S + kStVoices, 2 }, { S + kStInterval, 12 }, { S + kStDetune, 0.0f } }, 22050);
        CHECK(mag(x, 440) > 0.55 * one[w] && mag(x, 220) > 0.55 * one[w], "%s +12: 220 %.3f 440 %.3f (one %.3f)", kWave[w], mag(x, 220), mag(x, 440), one[w]);
    }
    // DETUNED stacks (2026-12-06, "severe phase issues"): random start phases, not near-even ones - evenly spaced
    // saws / squares cancel their low harmonics, so the note started hollow (-10 dB, squares -16) and swelled
    for (int w : { 2, 3 })
        for (int n : { 3, 4, 8 })
        {
            const double r1 = rms(render({ { W, (float)w } }, 8820));
            auto x = render({ { W, (float)w }, { S + kStVoices, (float)n }, { S + kStDetune, 8.0f }, { S + kStInterval, 0.0f } }, 8820);
            const double got = rms(x);
            CHECK(got > 0.6 * r1, "%s x %d voices, DETUNE 8: the start is %.1f dB below one voice (hollow)", kWave[w], n, 20 * std::log10(got / r1));
        }
    {   // LEVEL modulation slews like a VCA (2026-12-06): Dream Wings' bass (a sine, LFO 3 = a rising saw on LEVEL 3)
        // dropped 60 % within one sample on every beat - a click like clipping. Play its bus alone, look for steps.
        P p; p.set(P::kPort, 0.0f); p.prepare(44100.0, 512);
        int prog = -1; for (int i = 0; i < p.numPrograms(); ++i) if (std::string(p.programName(i)) == "Dream Wings") prog = i;
        CHECK(prog >= 0, "Dream Wings preset missing");
        if (prog >= 0)
        {
            p.setProgram(prog);
            for (int b : { 0, 1, 3, 4, 5, 6, 7 }) p.set(P::kBusVoice0 + b * kVP + kIdxLevel, 0.0f);
            p.set(P::kStack0 + 2 * kSP + kStBlend, 0.0f);                // the pure sine (the preset's saw has edges of its own)
            for (int r : { P::kDrvRet, P::kChRet, P::kDlRet, P::kRvRet }) p.set(r, 0.0f);
            std::vector<std::vector<float>> buf(24, std::vector<float>(512)); std::vector<float*> o(24); for (int c = 0; c < 24; ++c) o[c] = buf[c].data();
            p.voiceOn(2, 38, 100);
            std::vector<float> x;
            for (int done = 0; done < 44100 * 3; done += 512)
            { mpc::ProcessContext c; c.outputs = o.data(); c.numOutputs = 24; c.numFrames = 512; c.sampleRate = 44100.0; p.renderVoice(c, false); x.insert(x.end(), buf[0].begin(), buf[0].end()); }
            double pk = 0, d2 = 0; for (size_t i = 4410; i + 1 < x.size(); ++i) { pk = std::max(pk, (double)std::fabs(x[i])); d2 = std::max(d2, (double)std::fabs(x[i + 1] - 2 * x[i] + x[i - 1])); }
            // a 73 Hz sine's second difference is (2 pi 73 / 44100)^2 x peak ~ 1e-4 x peak; a 2 ms slew of a 60 % drop ~ 2e-2 x peak
            CHECK(pk > 0.02 && d2 < 0.03 * pk, "pumped bass: a step of %.4f on a peak of %.3f (LEVEL jumped)", d2, pk);
        }
    }
    {   // STOP closes a VCA held open by a free-running source (2026-12-06: Dream Wings + LFO 2 -> VCA 3 kept the bass
        // pulsing with the transport stopped). Play 2 s, stop, the output must die away (LFO 2: a sine over 4 bars); while playing it sounds.
        P p; p.set(P::kPort, 0.0f); p.prepare(44100.0, 256);
        int prog = -1; for (int i = 0; i < p.numPrograms(); ++i) if (std::string(p.programName(i)) == "Dream Wings") prog = i;
        if (prog >= 0)
        {
            p.setProgram(prog);
            p.set(P::kCable0 + 6, 5.0f); p.set(P::kCableCol0 + 6, 3.0f); p.set(P::kDepth0 + 6, 100.0f);   // OUT 6 (LFO 2) -> IN 7 (VCA 3)
            for (int b : { 0, 1, 3, 4, 5, 6, 7 }) p.set(P::kBusVoice0 + b * kVP + kIdxLevel, 0.0f);
            for (int r : { P::kDrvRet, P::kChRet, P::kDlRet, P::kRvRet }) p.set(r, 0.0f);
            std::vector<std::vector<float>> buf(24, std::vector<float>(256)); std::vector<float*> o(24); for (int c = 0; c < 24; ++c) o[c] = buf[c].data();
            double ePlay = 0, eStop = 0;
            for (int blk = 0; blk < 44100 * 16 / 256; ++blk)
            {
                const double t = blk * 256 / 44100.0;
                mpc::ProcessContext c; c.outputs = o.data(); c.numOutputs = 24; c.numFrames = 256; c.sampleRate = 44100.0;
                c.transport.valid = c.transport.tempoValid = c.transport.ppqValid = true; c.transport.bpm = 138;
                c.transport.playing = t < 2.0; c.transport.ppqPos = std::min(t, 2.0) * 138 / 60.0;
                p.process(c);
                for (int i = 0; i < 256; ++i) { const double x = buf[0][i]; if (t > 1.0 && t < 2.0) ePlay += x * x; if (t > 2.5) eStop += x * x; }
            }
            CHECK(ePlay > 1e-3, "LFO 2 -> VCA 3: no bass while playing (%.2e)", ePlay);
            CHECK(eStop < 1e-12, "LFO 2 -> VCA 3: sounding after STOP (2.5-16 s) (energy %.2e)", eStop);
        }
    }
    {   // FILTER MODE morph (2026-12-06): LP 0 -> band -> BP 50 -> band -> HP 100, at cutoff 1 kHz, a saw on A3 (220 Hz)
        const int M = P::kBusVoice0 + kIdxMode, C = P::kBusVoice0 + kIdxCutoff;
        const float c1k = cutoffPct(1000.0f);
        auto at = [&](float m) { return render({ { W, 2 }, { C, c1k }, { M, m } }, 22050); };
        auto lp = at(0), b40 = at(40), b75 = at(75), hp = at(100), bp = at(50);
        auto db = [](double a, double b) { return 20 * std::log10(a / b); };
        std::printf("mode  220 Hz / 880 / 2200 / 8800:\n");
        for (auto* x : { &lp, &b40, &bp, &b75, &hp }) std::printf("   %6.1f %6.1f %6.1f %6.1f dB\n", 20*std::log10(mag(*x,220)), 20*std::log10(mag(*x,880)), 20*std::log10(mag(*x,2200)), 20*std::log10(mag(*x,8800)));
        CHECK(db(mag(b40, 220), mag(lp, 220)) < -6, "40 %%: the low edge has climbed past 220 Hz");
        CHECK(db(mag(b40, 880), mag(lp, 880)) > -4, "40 %%: 880 Hz (near the cutoff) still there");
        CHECK(db(mag(b75, 2200), mag(lp, 2200)) > 8, "75 %%: the band opened above the cutoff (2.2 kHz)");
        CHECK(db(mag(b75, 220), mag(lp, 220)) < -12, "75 %%: lows gone");
        CHECK(db(mag(hp, 8800), mag(b75, 8800)) > 3 && db(mag(hp, 220), mag(lp, 220)) < -20, "100 %%: high-pass");
        CHECK(db(mag(bp, 220), mag(lp, 220)) < -20 && db(mag(bp, 880), mag(lp, 880)) > -12 && db(mag(bp, 8800), mag(hp, 8800)) < -20,
              "50 %%: a band around the cutoff (220 %.1f, 880 %.1f, 8.8k %.1f dB)", db(mag(bp, 220), mag(lp, 220)), db(mag(bp, 880), mag(lp, 880)), db(mag(bp, 8800), mag(hp, 8800)));
        // a slow sweep through the whole range (and the middle) never clicks: compare the sharpest sample step
        P p; p.set(P::kPort, 0.0f); p.prepare(44100.0, 512);
        for (int r : { P::kDrvRet, P::kChRet, P::kDlRet, P::kRvRet }) p.set(r, 0.0f);
        p.set(W, 0); p.set(C, c1k); p.set(P::kBusVoice0 + kIdxSustain, 100.0f); p.set(P::kBusVoice0 + kIdxEnvAmt, 0.0f); p.set(P::kBusVoice0 + kIdxRes, 60.0f);
        std::vector<std::vector<float>> buf(24, std::vector<float>(64)); std::vector<float*> o(24); for (int c = 0; c < 24; ++c) o[c] = buf[c].data();
        p.voiceOn(0, 69, 100);
        float worst = 0, prev = 0; double peak = 0;
        for (int blk = 0; blk < 44100 / 64; ++blk)
        {
            p.set(M, 100.0f * blk / (44100 / 64));
            mpc::ProcessContext c; c.outputs = o.data(); c.numOutputs = 24; c.numFrames = 64; c.sampleRate = 44100.0;
            p.renderVoice(c, false);
            for (int i = 0; i < 64; ++i) { if (blk > 20) worst = std::max(worst, std::fabs(buf[0][i] - prev)); prev = buf[0][i]; peak = std::max(peak, (double)std::fabs(buf[0][i])); }
        }
        // a 440 Hz sine of amplitude A moves at most 2*pi*440/44100*A per sample; allow 3x for the filters' ringing
        CHECK(worst < 3.0 * 2 * M_PI * 440 / 44100 * peak, "sweep: sharpest step %.4f vs peak %.3f", worst, peak);
    }
    std::printf(fails ? "phase_test FAILED (%d failures)\n" : "phase_test OK (0 failures)\n", fails);
    return fails ? 1 : 0;
}
