// filter_levels.cpp - each FILTER MODEL's level against CLEAN (saw, several notes / cutoffs / resonances), to set
// the gain trims in hq_dsp.h. Prints the trim (dB) to apply so every model sits near CLEAN.
#include <cstdio>
#include "hq_dsp.h"
#include "env.h"
int main()
{
    const double sr = 44100.0;
    std::printf("%-8s", "model"); for (float fc : { 300.f, 1000.f, 3000.f }) for (float r : { 0.f, .4f, .7f }) std::printf(" %5.0f/%.1f", fc, r); std::printf("   mean\n");
    double ref[3][3][3];
    for (int m = 0; m < sixteen04hq::kNumModels; ++m)
    {
        std::printf("%-8s", sixteen04hq::kModels[m].name); double sum = 0; int cnt = 0;
        int fi = 0;
        for (float fc : { 300.f, 1000.f, 3000.f })
        {
            int ri = 0;
            for (float r : { 0.f, .4f, .7f })
            {
                double e = 0;
                for (int ni = 0; ni < 3; ++ni)
                {
                    const float hz = (float)(110.0 * std::pow(2.0, ni));
                    sixteen04hq::Filter f; f.setSampleRate(sr); f.setModel(m);
                    const float sres = sixteen04::svfResonance(r, fc);
                    float ph = 0;
                    for (int i = 0; i < 44100; ++i)
                    {
                        if ((i & 15) == 0) f.set(fc, sres, r);
                        const float x = 0.5f * (1.0f - 2.0f * ph); ph += hz / (float)sr; if (ph >= 1) ph -= 1;
                        const float y = f.process(x, mpc::dsp::SVF::Mode::Lowpass);
                        if (i > 4410) e += (double)y * y;
                    }
                }
                const double db = 10 * std::log10(e + 1e-20);
                if (m == 0) ref[0][fi][ri] = db;
                const double d = db - ref[0][fi][ri];
                std::printf(" %+9.1f", d); sum += d; ++cnt; ++ri;
            }
            ++fi;
        }
        std::printf("   %+5.1f dB  -> trim %.3f\n", sum / cnt, std::pow(10.0, -sum / cnt / 20.0) * sixteen04hq::kModels[m].gain);
    }
}
