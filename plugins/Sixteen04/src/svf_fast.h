// The SDK's state-variable filter (sdk/framework/dsp/svf.h), the same arithmetic sample for sample, plus what the voice
// loop needs to save work (review 2026-12-08): the drive's normaliser computed once (not fastTanh(drive) per sample),
// and coefficients copied from another filter, so a stack whose voices share a cutoff computes tan() once, not per voice.
#pragma once
#include <cmath>
#include "dsp/math.h"

namespace sixteen04 {

class Svf
{
public:
    using Mode = mpc::dsp::SVF::Mode;
    void setSampleRate(double sr) { sr_ = (float)sr; nyq_ = 0.49f * sr_; }
    void set(float cutoffHz, float resonance)
    {
        cutoffHz = mpc::dsp::clamp(cutoffHz, 5.0f, nyq_);
        resonance = mpc::dsp::clamp(resonance, 0.0f, 1.0f);
        g_ = std::tan(mpc::dsp::kPi * cutoffHz / sr_);
        k_ = 2.0f - 1.98f * resonance;
        a1_ = 1.0f / (1.0f + g_ * (g_ + k_));
        a2_ = g_ * a1_;
        a3_ = g_ * a2_;
    }
    void copyCoeffs(const Svf& o) { g_ = o.g_; k_ = o.k_; a1_ = o.a1_; a2_ = o.a2_; a3_ = o.a3_; }
    void setDrive(float drive)
    {
        const float d = drive < 1.0f ? 1.0f : drive;
        if (d != drive_) { drive_ = d; tanhDrive_ = mpc::dsp::fastTanh(d); }
    }
    void reset() { ic1eq_ = ic2eq_ = 0.0f; }
    float process(float x, Mode mode)
    {
        if (drive_ > 1.0f) x = mpc::dsp::fastTanh(x * drive_) / tanhDrive_;
        const float v3 = x - ic2eq_;
        const float v1 = a1_ * ic1eq_ + a2_ * v3;
        const float v2 = ic2eq_ + a2_ * ic1eq_ + a3_ * v3;
        ic1eq_ = 2.0f * v1 - ic1eq_;
        ic2eq_ = 2.0f * v2 - ic2eq_;
        const float hp = x - k_ * v1 - v2;
        switch (mode)
        {
            case Mode::Lowpass:  return v2;
            case Mode::Bandpass: return v1;
            case Mode::Highpass: return hp;
            case Mode::Notch:    return v2 + hp;
            case Mode::Peak:     return v2 - hp;
        }
        return v2;
    }
private:
    float sr_ = 44100.0f, nyq_ = 21609.0f;
    float g_ = 0.1f, k_ = 1.0f, a1_ = 1.0f, a2_ = 0.0f, a3_ = 0.0f;
    float ic1eq_ = 0.0f, ic2eq_ = 0.0f;
    float drive_ = 1.0f, tanhDrive_ = 1.0f;
};

} // namespace sixteen04

namespace sixteen04 {

// N of the filters above side by side (one per stack voice), stored per coefficient so the compiler can run four voices
// per instruction (NEON on the MPC, SSE on the desktop). Per voice the arithmetic is the scalar filter's, unchanged.
// One drive for the bank (the voices of a bus share it). Review 2026-12-08: the voice loop ran 16 + 16 filters a
// sample one by one and was most of the ECO engine's time.
template <int N>
class SvfBank
{
public:
    void setSampleRate(double sr) { sr_ = (float)sr; nyq_ = 0.49f * sr_; }
    void set(int k, float cutoffHz, float resonance)
    {
        cutoffHz = mpc::dsp::clamp(cutoffHz, 5.0f, nyq_);
        resonance = mpc::dsp::clamp(resonance, 0.0f, 1.0f);
        const float g = std::tan(mpc::dsp::kPi * cutoffHz / sr_), kk = 2.0f - 1.98f * resonance;
        k_[k] = kk; a1_[k] = 1.0f / (1.0f + g * (g + kk)); a2_[k] = g * a1_[k]; a3_[k] = g * a2_[k];
    }
    void copy(int to, int from) { k_[to] = k_[from]; a1_[to] = a1_[from]; a2_[to] = a2_[from]; a3_[to] = a3_[from]; }
    void setSame(int n, float cutoffHz, float resonance) { set(0, cutoffHz, resonance); for (int k = 1; k < n; ++k) copy(k, 0); }
    void setDrive(float drive)
    {
        const float d = drive < 1.0f ? 1.0f : drive;
        if (d != drive_) { drive_ = d; tanhDrive_ = mpc::dsp::fastTanh(d); }
    }
    void reset() { for (int k = 0; k < N; ++k) ic1_[k] = ic2_[k] = 0.0f; }
    void resetVoice(int k) { ic1_[k] = ic2_[k] = 0.0f; }
    // in place, voices 0..n-1: high-pass (the low cut) or low-pass
    void highpass(float* x, int n) { run<true>(x, 0, n); }
    void lowpass(float* x, int n, int from = 0) { run<false>(x, from, n); }
private:
    template <bool HP> void run(float* __restrict x, int from, int n)
    {
        if (drive_ > 1.0f) for (int k = from; k < n; ++k) x[k] = mpc::dsp::fastTanh(x[k] * drive_) / tanhDrive_;
        float* __restrict c1 = ic1_; float* __restrict c2 = ic2_;
        for (int k = from; k < n; ++k)
        {
            const float v3 = x[k] - c2[k];
            const float v1 = a1_[k] * c1[k] + a2_[k] * v3;
            const float v2 = c2[k] + a2_[k] * c1[k] + a3_[k] * v3;
            c1[k] = 2.0f * v1 - c1[k];
            c2[k] = 2.0f * v2 - c2[k];
            x[k] = HP ? x[k] - k_[k] * v1 - v2 : v2;
        }
    }
    float sr_ = 44100.0f, nyq_ = 21609.0f, drive_ = 1.0f, tanhDrive_ = 1.0f;
    alignas(16) float k_[N] = {}, a1_[N] = {}, a2_[N] = {}, a3_[N] = {}, ic1_[N] = {}, ic2_[N] = {};
};

} // namespace sixteen04
