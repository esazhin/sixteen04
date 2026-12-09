// shape_osc.h - Sixteen04's oscillator with one SHAPE control (Eugene 2026-12-05: "pulse width for square, pulse ...
// maybe saw, tri, noise shape adjusted with this as well"). SHAPE 0..1; at 0.5 every wave is the plain one, so
// presets made before SHAPE existed sound the same.
//   0 Sine      above 50 %: wave-folding (brighter, more harmonics); below 50 %: a plain sine
//   1 Triangle  the peak moves: 50 % triangle, towards either end a ramp (saw-like)
//   2 Saw       the ramp bends (phase distortion): below 50 % soft and rounded, above 50 % sharp and buzzy
//   3 Square    pulse width = SHAPE (50 % square)
//   4 Pulse     pulse width = SHAPE / 2 (50 % -> the old 25 % pulse)
// Steps (saw wrap, pulse edges) are band-limited with polyBLEP. Noise's colour is done in the voice (one source).
// PHASE (Eugene 2026-12-06: "avoid cancellations"): every wave is drawn so its fundamental is in phase with the
// sine's - the saw falls (1 - 2t: all its harmonics in sine phase, so octave stacks add up), the triangle and the
// pulses are moved so their fundamental crosses zero rising at phase 0. Blending two waves is then a crossfade, not
// a comb (before: up to -25 dB of fundamental lost).
#pragma once
#include <algorithm>
#include <cmath>

namespace sixteen04 {

class ShapeOsc
{
public:
    void setSampleRate(double sr) { sr_ = (float)sr; }
    void setFrequency(float hz) { inc_ = std::min(0.49f, std::max(0.0f, hz / sr_)); }
    void resetPhase(float p) { ph_ = p - std::floor(p); }
    void set(int wave, float shape)
    {
        if (wave == lastWave_ && shape == lastShape_) return;   // called every 16 samples: nothing to redo (review 2026-12-08)
        lastWave_ = wave; lastShape_ = shape;
        wave_ = wave < 0 ? 0 : (wave > 4 ? 4 : wave);
        shape_ = shape < 0.0f ? 0.0f : (shape > 1.0f ? 1.0f : shape);
        bendK_ = std::exp2((0.5f - shape_) * 4.0f);               // saw: t^k, k = 4 .. 1/4
        bend_ = std::fabs(shape_ - 0.5f) > 0.004f;
        sawDc_ = bend_ ? (bendK_ - 1.0f) / (bendK_ + 1.0f) : 0.0f;   // the mean of 1 - 2 t^k: taken out (review 2026-12-08:
                                                                     // up to +-0.6 DC, thumps when SHAPE is modulated)
        if (wave_ == 1) off_ = 0.5f * (0.05f + 0.9f * shape_);                    // the triangle's fundamental peaks at p / 2 + 1/4
        else if (wave_ >= 3)
        {
            float pw = wave_ == 3 ? shape_ : shape_ * 0.5f;                         // a pulse's fundamental peaks mid-pulse
            pw = pw < 0.03f ? 0.03f : (pw > 0.97f ? 0.97f : pw);
            off_ = pw * 0.5f - 0.25f; if (off_ < 0.0f) off_ += 1.0f;
        }
        else off_ = 0.0f;
    }
    float process()
    {
        float t = ph_ + off_; if (t >= 1.0f) t -= 1.0f;
        const float dt = inc_;
        float y;
        switch (wave_)
        {
            case 0:
            {
                const float a = shape_ > 0.5f ? (shape_ - 0.5f) * 2.0f : 0.0f;
                if (a > 0.0f)                                 // sin(g * asin(sin 2 pi t)): folds as g grows. asin(sin 2 pi t)
                {                                             // is a triangle, computed directly (one sin instead of three calls)
                    const float tri = t < 0.25f ? 6.2831853f * t : (t < 0.75f ? 3.1415927f - 6.2831853f * t : 6.2831853f * t - 6.2831853f);
                    y = std::sin(tri * (1.0f + 4.0f * a));
                }
                else y = std::sin(6.2831853f * t);
                break;
            }
            case 1:
            {
                const float p = 0.05f + 0.9f * shape_;            // the peak
                y = t < p ? -1.0f + 2.0f * t / p : 1.0f - 2.0f * (t - p) / (1.0f - p);
                break;
            }
            case 2:
                y = 1.0f - 2.0f * (bend_ ? std::pow(t, bendK_) : t) - sawDc_ + blep(t, dt);   // falling: in sine phase
                break;
            default:
            {
                float pw = wave_ == 3 ? shape_ : shape_ * 0.5f;
                pw = pw < 0.03f ? 0.03f : (pw > 0.97f ? 0.97f : pw);
                y = t < pw ? 1.0f : -1.0f;
                y += blep(t, dt);
                float t2 = t + 1.0f - pw; if (t2 >= 1.0f) t2 -= 1.0f;
                y -= blep(t2, dt);
                break;
            }
        }
        ph_ += inc_; if (ph_ >= 1.0f) ph_ -= 1.0f;
        return y;
    }
private:
    static float blep(float t, float dt)
    {
        if (dt <= 0.0f) return 0.0f;
        if (t < dt) { t /= dt; return t + t - t * t - 1.0f; }
        if (t > 1.0f - dt) { t = (t - 1.0f) / dt; return t * t + t + t + 1.0f; }
        return 0.0f;
    }
    float sr_ = 44100.0f, inc_ = 0.0f, ph_ = 0.0f, shape_ = 0.5f, bendK_ = 1.0f, off_ = 0.0f, sawDc_ = 0.0f;
    int wave_ = 0;
    bool bend_ = false;
    int lastWave_ = -1; float lastShape_ = -1.0f;
};

// Noise colour for SHAPE: below 50 % darker (low-pass), above 50 % brighter (the lows taken out). 50 % = white.
struct NoiseColour
{
    float lp = 0.0f;
    float process(float x, float shape)
    {
        if (shape < 0.495f)
        {
            const float k = std::exp2((shape - 0.5f) * 12.0f);    // 1 .. 1/64
            lp += (x - lp) * k;
            return lp * std::min(4.0f, 1.0f / std::sqrt(k));      // roughly level-matched
        }
        if (shape > 0.505f)
        {
            const float k = (shape - 0.5f) * 1.8f;                 // 0 .. 0.9
            lp += (x - lp) * k;
            return (x - lp) * (1.0f + k);
        }
        return x;
    }
};

} // namespace sixteen04
