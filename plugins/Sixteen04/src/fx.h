// fx.h - Sixteen04's four built-in send effects (FX Mode = Internal). Each takes a MONO send bus and returns stereo.
//   DRIVE   parallel saturation: low cut -> tanh -> tone low-pass
//   CHORUS  two modulated taps (left / right a quarter cycle apart)
//   DELAY   tempo-synced ping-pong, low-pass in the feedback
//   REVERB  Freeverb-style: pre-delay, 4 combs + 2 allpasses per side
// No allocation after prepare(); prepare() sizes every buffer for the sample rate.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

namespace sixteen04 {

class Ring
{
public:
    void init(int n) { b_.assign((size_t)(n < 4 ? 4 : n), 0.0f); w_ = 0; }
    void clear() { std::fill(b_.begin(), b_.end(), 0.0f); w_ = 0; }
    void push(float x) { b_[(size_t)w_] = x; if (++w_ >= (int)b_.size()) w_ = 0; }
    // the sample written d samples ago (d >= 1, fractional: linear interpolation)
    float tap(float d) const
    {
        const int n = (int)b_.size();
        if (d < 1.0f) d = 1.0f;
        if (d > (float)(n - 2)) d = (float)(n - 2);
        // integer part and fraction separately: a float wrap (w - d + n) can round up to exactly n, one past the end
        // (ASan 2026-12-05: the reverb read past its buffer and blew up)
        const int di = (int)d; const float f0 = d - (float)di;            // d = di + f0, 0 <= f0 < 1
        int i1 = w_ - di; if (i1 < 0) i1 += n;                            // the sample di ago
        int i0 = i1 - 1; if (i0 < 0) i0 += n;                             // one older (d + 1 ago)
        const float f = 1.0f - f0;                                         // weight towards i1 as f0 -> 0
        return b_[(size_t)i0] + (b_[(size_t)i1] - b_[(size_t)i0]) * f;   // = i1 at f0 = 0, i0 at f0 -> 1
    }
private:
    std::vector<float> b_;
    int w_ = 0;
};

inline float onePoleK(float hz, float sr) { return 1.0f - std::exp(-6.2831853f * hz / sr); }

class Drive
{
public:
    void prepare(float sr) { sr_ = sr; rel_ = std::exp(-1.0f / (0.05f * sr)); reset(); }
    void reset() { hp_ = lp_ = env_ = 0.0f; }
    // amount 0..1, tone 0..1 (low-pass 500 Hz..12 kHz), lowCut 0..1 (20 Hz..1 kHz)
    void set(float amount, float tone, float lowCut)
    {
        g_ = 1.0f + amount * amount * 60.0f;         // up to fuzz
        bias_ = 0.35f * amount;                      // asymmetry: even harmonics, more grit as it drives
        norm_ = 0.55f / (std::tanh(g_ + bias_) - std::tanh(bias_));
        kLp_ = onePoleK(500.0f * std::pow(24.0f, tone), sr_);
        kHp_ = onePoleK(20.0f * std::pow(50.0f, lowCut), sr_);
    }
    // Level-independent: saturate relative to the input's own peak level, then scale back to it, so the character
    // is the same quiet or loud and the return sits at about the level of what went in.
    float process(float x)
    {
        hp_ += (x - hp_) * kHp_;
        const float v = x - hp_, a = std::fabs(v);
        env_ = a > env_ ? a : env_ * rel_;
        const float lvl = env_ > 1e-5f ? env_ : 1e-5f;
        const float y = (std::tanh(v / lvl * g_ + bias_) - std::tanh(bias_)) * norm_ * lvl;
        lp_ += (y - lp_) * kLp_;
        return lp_;
    }
private:
    float sr_ = 44100.0f, g_ = 1.0f, bias_ = 0.0f, norm_ = 1.0f, kLp_ = 1.0f, kHp_ = 0.0f, hp_ = 0.0f, lp_ = 0.0f, env_ = 0.0f, rel_ = 0.999f;
};

class Chorus
{
public:
    void prepare(float sr) { sr_ = sr; ring_.init((int)(sr * 0.06f)); reset(); }
    void reset() { ring_.clear(); ph_ = 0.0f; }
    // rate Hz, depth 0..1 (+-12 ms), delay 0..1 (5..30 ms)
    void set(float rateHz, float depth, float delay) { inc_ = rateHz / sr_; depth_ = depth * 0.012f * sr_; base_ = (0.005f + delay * 0.025f) * sr_; }
    void process(float x, float& l, float& r)
    {
        ring_.push(x);
        const float a = std::sin(6.2831853f * ph_), b = std::cos(6.2831853f * ph_);
        l = ring_.tap(base_ + depth_ * a);
        r = ring_.tap(base_ + depth_ * b);
        ph_ += inc_; if (ph_ >= 1.0f) ph_ -= 1.0f;
    }
private:
    Ring ring_;
    float sr_ = 44100.0f, ph_ = 0.0f, inc_ = 0.0f, depth_ = 0.0f, base_ = 441.0f;
};

class PingPong
{
public:
    void prepare(float sr) { sr_ = sr; l_.init((int)(sr * 3.1f)); r_.init((int)(sr * 3.1f)); reset(); }
    void reset() { l_.clear(); r_.clear(); lpL_ = lpR_ = 0.0f; }
    // time in seconds (<= 3 s), feedback 0..0.95, tone 0..1 (low-pass 1..16 kHz in the loop)
    void set(float seconds, float feedback, float tone)
    { d_ = std::min(seconds, 3.0f) * sr_; fb_ = feedback; k_ = onePoleK(1000.0f * std::pow(16.0f, tone), sr_); }
    void process(float x, float& l, float& r)
    {
        const float outL = l_.tap(d_), outR = r_.tap(d_);
        lpL_ += (outL - lpL_) * k_; lpR_ += (outR - lpR_) * k_;
        l_.push(x + lpR_ * fb_);                         // ping-pong: left echo -> right echo -> (x feedback) left ...
        r_.push(lpL_);                                   // feedback applied once per echo pair, so repeats last
        l = outL; r = outR;
    }
private:
    Ring l_, r_;
    float sr_ = 44100.0f, d_ = 1.0f, fb_ = 0.0f, k_ = 1.0f, lpL_ = 0.0f, lpR_ = 0.0f;
};

class Reverb
{
public:
    void prepare(float sr)
    {
        const float s = sr / 44100.0f;
        static const int combs[4] = { 1116, 1188, 1277, 1356 }, aps[2] = { 556, 441 };
        for (int c = 0; c < 2; ++c)
        {
            const int spread = c ? 23 : 0;
            for (int k = 0; k < 4; ++k) comb_[c][k].init((int)((float)(combs[k] + spread) * s) + 1);
            for (int k = 0; k < 2; ++k) ap_[c][k].init((int)((float)(aps[k] + spread) * s) + 1);
        }
        pre_.init((int)(sr * 0.11f));
        sr_ = sr; reset();
    }
    void reset()
    {
        for (auto& side : comb_) for (Comb& c : side) c.clear();
        for (auto& side : ap_) for (Allpass& a : side) a.clear();
        pre_.clear();
    }
    // size 0..1, damp 0..1, pre-delay ms 0..100
    void set(float size, float damp, float preMs) { fb_ = 0.7f + size * 0.28f; damp_ = damp * 0.4f; pre_d_ = std::max(1.0f, preMs * 0.001f * sr_); }
    void process(float x, float& l, float& r)
    {
        pre_.push(x);
        const float in = pre_.tap(pre_d_) * 0.12f;               // Freeverb-style wet gain (4 combs per side)
        float o[2];
        for (int c = 0; c < 2; ++c)
        {
            float s = 0.0f;
            for (Comb& k : comb_[c]) s += k.process(in, fb_, damp_);
            for (Allpass& a : ap_[c]) s = a.process(s);
            o[c] = s;
        }
        l = o[0]; r = o[1];
    }
private:
    struct Comb
    {
        std::vector<float> b; int i = 0; float store = 0.0f;
        void init(int n) { b.assign((size_t)n, 0.0f); i = 0; store = 0.0f; }
        void clear() { std::fill(b.begin(), b.end(), 0.0f); i = 0; store = 0.0f; }
        float process(float x, float fb, float damp)
        {
            const float y = b[(size_t)i];
            store = y * (1.0f - damp) + store * damp;
            b[(size_t)i] = x + store * fb;
            if (++i >= (int)b.size()) i = 0;
            return y;
        }
    };
    struct Allpass
    {
        std::vector<float> b; int i = 0;
        void init(int n) { b.assign((size_t)n, 0.0f); i = 0; }
        void clear() { std::fill(b.begin(), b.end(), 0.0f); i = 0; }
        float process(float x)
        {
            const float y = b[(size_t)i];
            b[(size_t)i] = x + y * 0.5f;
            if (++i >= (int)b.size()) i = 0;
            return y - x;
        }
    };
    Comb comb_[2][4];
    Allpass ap_[2][2];
    Ring pre_;
    float sr_ = 44100.0f, fb_ = 0.84f, damp_ = 0.2f, pre_d_ = 1.0f;
};

} // namespace sixteen04
