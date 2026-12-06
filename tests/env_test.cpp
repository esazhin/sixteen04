// env_test.cpp - honest envelope times (Eugene 2026-12-06: "release has a zone with no visible effect up to ~25 %").
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include "dsp/adsr.h"
#include "env.h"
static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { ++fails; std::printf("FAIL: "); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)
static const float SR = 44100.0f;
// ms from note-off until the level is below `db`
static float releaseTo(float relMs, float db)
{
    sixteen04::Env e; e.setSampleRate(SR); e.set(0.5f, 2.0f, 1.0f, relMs); e.noteOn();
    for (int i = 0; i < 4410; ++i) e.process();
    e.noteOff(); const float lim = std::pow(10.0f, db / 20.0f);
    for (int i = 0; i < 60 * 44100; ++i) if (e.process() < lim) return i / 44.1f;
    return -1.0f;
}
int main()
{
    for (float ms : { 5.0f, 20.0f, 100.0f, 1000.0f, 10000.0f })
    {
        const float t = releaseTo(ms, -60.0f);
        CHECK(std::fabs(t - ms) < 0.03f * ms + 0.1f, "RELEASE %g ms reaches -60 dB at %.2f ms", ms, t);
    }
    {   // the fader: log 2 ms .. 10 s, so every part of the travel does something audible
        auto at = [](float pos) { return 2.0f * std::pow(5000.0f, pos); };
        std::printf("fader:"); for (float pos : { 0.1f, 0.2f, 0.25f, 0.3f, 0.5f, 0.75f, 1.0f }) std::printf("  %3.0f%% %.0f ms", pos * 100, at(pos)); std::printf("\n");
        CHECK(at(0.25f) > 15.0f && at(0.5f) > 100.0f && at(0.5f) < 200.0f, "the first quarter is not dead");
    }
    {   // attack: full level at the time shown
        sixteen04::Env e; e.setSampleRate(SR); e.set(100.0f, 100.0f, 1.0f, 100.0f); e.noteOn();
        int n = 0; while (e.level() < 1.0f && n < 44100) { e.process(); ++n; }
        CHECK(std::fabs(n / 44.1f - 100.0f) < 2.0f, "ATTACK 100 ms: full at %.1f ms", n / 44.1f);
    }
    {   // the presets' numbers, converted, sound the same as before: old SDK curve vs new curve
        for (float old : { 120.0f, 150.0f, 250.0f, 600.0f, 900.0f })
        {
            mpc::dsp::ADSR a; a.setSampleRate(SR); a.set(5.0f, old, 0.6f, old); a.noteOn();
            sixteen04::Env b; b.setSampleRate(SR); b.set(5.0f, sixteen04::honestMs(old), 0.6f, sixteen04::honestMs(old)); b.noteOn();
            float worst = 0.0f;
            for (int i = 0; i < 44100 * 3; ++i)
            {
                if (i == 44100) { a.noteOff(); b.noteOff(); }
                const float x = a.process(), y = b.process();
                worst = std::fmax(worst, std::fabs(x - y));
            }
            CHECK(worst < 0.01f, "preset time %g ms -> %g ms: curves differ by %.4f", old, sixteen04::honestMs(old), worst);
        }
        for (float lvl : { 0.0f, 10.0f, 35.0f, 60.0f, 90.0f, 100.0f })
        {
            const float f = sixteen04::sustainFader(lvl) / 100.0f;
            CHECK(std::fabs(f * f * 100.0f - lvl) < 1.2f, "SUSTAIN level %g %% -> fader %g %% -> level %.1f %%", lvl, f * 100, f * f * 100);
        }
    }
    {   // DECAY / RELEASE fader: the musical range spread out (second pass, 2026-12-06)
        std::printf("time fader:"); for (float f : { 0.f, 10.f, 25.f, 50.f, 75.f, 100.f }) std::printf("  %3.0f%% %s", f, sixteen04::msText(sixteen04::faderMs(f)).c_str()); std::printf("\n");
        CHECK(sixteen04::faderMs(25) > 60 && sixteen04::faderMs(25) < 100, "25 %% ~ 80 ms (%.0f)", sixteen04::faderMs(25));
        CHECK(sixteen04::faderMs(50) > 300 && sixteen04::faderMs(50) < 500, "50 %% ~ 400 ms (%.0f)", sixteen04::faderMs(50));
        CHECK(sixteen04::faderMs(100) < 5001 && sixteen04::faderMs(0) >= 5, "5 ms .. 5 s");
        for (float ms : { 10.f, 80.f, 400.f, 2000.f }) CHECK(std::fabs(sixteen04::faderMs(sixteen04::msFader(ms)) - ms) < 0.01f * ms, "fader <-> ms round trip %g", ms);
        for (float old : { 120.f, 150.f, 250.f, 600.f, 900.f })   // presets keep their sound
        { const float now = sixteen04::faderMs(sixteen04::oldMsFader(old)), want = sixteen04::honestMs(old);
          CHECK(std::fabs(now - want) < 0.03f * want, "preset %g ms: %.1f vs %.1f", old, now, want); }
    }
    {   // RESONANCE: even in dB over the fader (peak of the low-pass at the cutoff = Q)
        auto qOf = [](float r, float fc) { const float res = sixteen04::svfResonance(r, fc); return 1.0f / (2.0f - 1.98f * res); };
        std::printf("resonance @1 kHz:"); for (float r : { 0.f, .25f, .5f, .75f, 1.f }) std::printf("  %3.0f%% %+.1f dB", r * 100, 20 * std::log10(qOf(r, 1000) / 0.5f)); std::printf("\n");
        const float d1 = 20 * std::log10(qOf(.5f, 1000) / qOf(.25f, 1000)), d2 = 20 * std::log10(qOf(.75f, 1000) / qOf(.5f, 1000));
        CHECK(std::fabs(d1 - d2) < 1.0f && d1 > 6.0f, "each quarter adds the same dB (%.1f, %.1f)", d1, d2);
        CHECK(qOf(.25f, 1000) > 1.2f, "a quarter is already audible (Q %.2f)", qOf(.25f, 1000));
        CHECK(qOf(.6f, 10000) < 0.6f * qOf(.6f, 1000), "eased high up (Q %.1f at 10 kHz vs %.1f at 1 kHz)", qOf(.6f, 10000), qOf(.6f, 1000));
        for (float old : { 0.f, 30.f, 45.f, 75.f, 95.f })     // presets keep their Q (below 2.5 kHz)
        { const float want = 1.0f / (2.0f - 1.98f * old / 100.0f), now = qOf(sixteen04::oldResFader(old) / 100.0f, 1000);
          CHECK(std::fabs(now - want) < 0.03f * want, "preset resonance %g %%: Q %.2f vs %.2f", old, now, want); }
    }
    std::printf(fails ? "env_test FAILED (%d failures)\n" : "env_test OK (0 failures)\n", fails);
    return fails ? 1 : 0;
}
