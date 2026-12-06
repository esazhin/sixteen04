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
    std::printf(fails ? "env_test FAILED (%d failures)\n" : "env_test OK (0 failures)\n", fails);
    return fails ? 1 : 0;
}
