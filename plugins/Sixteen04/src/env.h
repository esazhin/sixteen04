// env.h - Sixteen04's ADSR (Eugene 2026-12-06: "AMP env release has a zone with no visible effect up to about 25 %").
// The SDK's ADSR counts a decay / release time to -80 dB: everything shown under ~50 ms was gone in a few ms, and
// every number on screen was about twice what you hear. Here the time is honest:
//   ATTACK   the time to reach full level
//   DECAY    the time to settle on SUSTAIN (the distance closed to -60 dB)
//   RELEASE  the time to fall to -60 dB: the tail you hear
// Same analogue-style curves as the SDK's (fast-start attack, exponential decay / release). No allocation.
#pragma once
#include <cmath>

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

} // namespace sixteen04
