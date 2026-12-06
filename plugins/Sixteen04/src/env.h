// env.h - Sixteen04's ADSR (Eugene 2026-12-06: "AMP env release has a zone with no visible effect up to about 25 %").
// The SDK's ADSR counts a decay / release time to -80 dB: everything shown under ~50 ms was gone in a few ms, and
// every number on screen was about twice what you hear. Here the time is honest:
//   ATTACK   the time to reach full level
//   DECAY    the time to settle on SUSTAIN (the distance closed to -60 dB)
//   RELEASE  the time to fall to -60 dB: the tail you hear
// Same analogue-style curves as the SDK's (fast-start attack, exponential decay / release). No allocation.
#pragma once
#include <cmath>
#include <cstdio>
#include <string>

namespace sixteen04 {

class Env
{
public:
    enum class Stage { Idle = 0, Attack, Decay, Sustain, Release };

    void setSampleRate(double sr) { sr_ = (float)sr; set(attackMs_, decayMs_, sustain_, releaseMs_); }
    void set(float attackMs, float decayMs, float sustain, float releaseMs)
    {
        if (attackMs == attackMs_ && decayMs == decayMs_ && sustain == sustain_ && releaseMs == releaseMs_ && sr_ == setSr_) return;
        attackMs_ = attackMs; decayMs_ = decayMs; releaseMs_ = releaseMs; setSr_ = sr_;
        sustain_ = sustain < 0.0f ? 0.0f : (sustain > 1.0f ? 1.0f : sustain);
        attackCoef_ = coef(attackMs, std::log((1.0f + kAttackRatio) / kAttackRatio));
        attackBase_ = (1.0f + kAttackRatio) * (1.0f - attackCoef_);
        decayCoef_ = coef(decayMs, kTailNepers);
        decayBase_ = (sustain_ - kRatio) * (1.0f - decayCoef_);
        releaseCoef_ = coef(releaseMs, kTailNepers);
        releaseBase_ = -kRatio * (1.0f - releaseCoef_);
    }
    void noteOn() { stage_ = Stage::Attack; }                 // from the current level: no click on a retrigger
    void noteOff() { if (stage_ != Stage::Idle) stage_ = Stage::Release; }
    void reset() { stage_ = Stage::Idle; level_ = 0.0f; }
    bool isActive() const { return stage_ != Stage::Idle; }
    Stage stage() const { return stage_; }
    float level() const { return level_; }

    float process()
    {
        switch (stage_)
        {
            case Stage::Idle: break;
            case Stage::Attack:
                level_ = attackBase_ + level_ * attackCoef_;
                if (level_ >= 1.0f) { level_ = 1.0f; stage_ = Stage::Decay; }
                break;
            case Stage::Decay:
                level_ = decayBase_ + level_ * decayCoef_;
                if (level_ <= sustain_) { level_ = sustain_; stage_ = Stage::Sustain; }
                break;
            case Stage::Sustain: level_ = sustain_; break;
            case Stage::Release:
                level_ = releaseBase_ + level_ * releaseCoef_;
                if (level_ <= kSilence) { level_ = 0.0f; stage_ = Stage::Idle; }
                break;
        }
        return level_;
    }

private:
    static constexpr float kAttackRatio = 0.3f;    // the attack aims past 1.0: an analogue-ish, fast-start curve
    static constexpr float kRatio = 0.0001f;       // decay / release aim just below the target, so they arrive
    static constexpr float kSilence = 0.0005f;     // -66 dB: the voice is finished
    // ln((1 + r) / (r + 0.001)): the time constants in one decay / release time, so it reaches -60 dB at that time
    static constexpr float kTailNepers = 6.8124f;
    float coef(float ms, float nepers) const
    {
        const float samples = ms * 0.001f * sr_;
        return samples < 1.0f ? 0.0f : std::exp(-nepers / samples);
    }
    float sr_ = 44100.0f, setSr_ = -1.0f;
    float attackMs_ = -1.0f, decayMs_ = -1.0f, sustain_ = -1.0f, releaseMs_ = -1.0f;
    float attackCoef_ = 0.0f, attackBase_ = 1.3f, decayCoef_ = 0.0f, decayBase_ = 0.8f, releaseCoef_ = 0.0f, releaseBase_ = 0.0f;
    Stage stage_ = Stage::Idle;
    float level_ = 0.0f;
};

// Old (0.1.8 and before) decay / release numbers -> honest ones that sound the same; amp SUSTAIN level -> fader.
inline float honestMs(float oldMs) { const float m = std::round(oldMs * (6.8124f / 9.2104f)); return m < 2.0f ? 2.0f : m; }
inline float sustainFader(float levelPct) { return std::round(100.0f * std::sqrt(levelPct / 100.0f)); }

// DECAY / RELEASE fader (Eugene 2026-12-06, second pass: "the first half is inaudible, 8-10 s takes too much"):
// 0 % 5 ms, 10 % 22 ms, 25 % 80 ms, 50 % 400 ms, 75 % 1.5 s, 100 % 5 s - the musical range spread over the travel.
constexpr float kTimeMinMs = 5.0f, kTimeRatio = 1000.0f, kTimeCurve = 0.66f;
inline float faderMs(float pct)
{
    const float x = pct < 0.0f ? 0.0f : (pct > 100.0f ? 1.0f : pct / 100.0f);
    return kTimeMinMs * std::pow(kTimeRatio, std::pow(x, kTimeCurve));
}
inline float msFader(float ms)
{
    if (ms <= kTimeMinMs) return 0.0f;
    const float u = std::log(ms / kTimeMinMs) / std::log(kTimeRatio);
    return u >= 1.0f ? 100.0f : 100.0f * std::pow(u, 1.0f / kTimeCurve);
}
inline std::string msText(float ms)
{
    char b[32];
    if (ms < 1000.0f) std::snprintf(b, sizeof b, "%.0f ms", ms);
    else std::snprintf(b, sizeof b, "%.1f s", ms / 1000.0f);
    return b;
}
// Old (0.1.9 and before) DECAY / RELEASE numbers in ms -> the new fader position that sounds the same.
inline float oldMsFader(float oldMs) { return std::round(msFader(honestMs(oldMs)) * 10.0f) / 10.0f; }

// RESONANCE (Eugene 2026-12-06: "only makes a difference at the top"; "at high cutoff super high"):
// the fader is even in dB - Q = 0.5 * 80^r (25 % ~ +3.5 dB, 50 % ~ +13 dB, 100 % near self-oscillation) - and above
// 2.5 kHz the peak is eased (the ear is most sensitive there). Returns the SDK SVF's 0..1 resonance.
inline float svfResonance(float r, float cutoffHz)
{
    r = r < 0.0f ? 0.0f : (r > 1.0f ? 1.0f : r);
    float q = 0.5f * std::pow(80.0f, r);
    if (cutoffHz > 2500.0f) q = 0.5f + (q - 0.5f) * std::sqrt(2500.0f / cutoffHz);
    const float k = 1.0f / q;                              // SDK SVF: k = 2 - 1.98 * resonance
    const float res = (2.0f - k) / 1.98f;
    return res < 0.0f ? 0.0f : (res > 1.0f ? 1.0f : res);
}
// Old (0.1.9 and before) RESONANCE % -> the new fader % with the same Q.
inline float oldResFader(float oldPct)
{
    const float q = 1.0f / (2.0f - 1.98f * oldPct / 100.0f);
    const float r = std::log(2.0f * q) / std::log(80.0f);
    return std::round((r < 0.0f ? 0.0f : r) * 1000.0f) / 10.0f;
}

} // namespace sixteen04
