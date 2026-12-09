// hq_dsp.h - Sixteen04's desktop (CLAP) DSP: the Surge synth team's open-source filters and effects behind the same
// small interfaces the MPC build uses, so the engine code stays one code base (Eugene 2026-12-06: "use the best
// available open source libraries ... surge xt is a very good start").
//   Filter   the voice's main low-pass: CLEAN (Sixteen04's own SVF, as on the MPC) or one of seven sst-filters models
//   Reverb   sst-effects Reverb 2 (Surge's "Reverb 2") on the REVERB send
//   Delay    sst-effects Delay (Surge's stereo delay, ping-pong through its crossfeed) on the DELAY send
// The sst libraries process in fixed 16-sample blocks; these wrappers keep that inside (16 samples of latency on the
// send effects, none on the filter: coefficients are latched every 16 samples, which the engine already does).
// Licence: sst-filters / sst-effects / sst-basic-blocks are GPL-3.0; so is the desktop build of Sixteen04.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "svf_fast.h"
#include "sst/filters++.h"
#include "sst/effects/ConcreteConfig.h"
#include "sst/effects/Reverb2.h"
#include "sst/effects/Delay.h"
#include "dsp/svf.h"

namespace sixteen04hq {

namespace sfpp = sst::filtersplusplus;

// ---- FILTER MODEL -----------------------------------------------------------------------------------------------
struct ModelDef { const char* name; sfpp::FilterModel model; const char* config; float gain; };
// gain: level trim so every model sits near CLEAN at the same settings (measured by desktop/tools/filter_levels)
inline const ModelDef kModels[] = {
    { "CLEAN",  sfpp::FilterModel::None,           "",                                   1.0f },
    { "OB 12",  sfpp::FilterModel::OBXD_2Pole,     "Lowpass Standard",                   1.365f },
    { "OB 24",  sfpp::FilterModel::OBXD_4Pole,     "Lowpass 24 dB",                      1.778f },
    { "LADDER", sfpp::FilterModel::VintageLadder,  "Lowpass Runge-Kutta Compensated",    1.900f },
    { "DIODE",  sfpp::FilterModel::DiodeLadder,    "Lowpass 24 dB",                      1.166f },
    { "K35",    sfpp::FilterModel::K35,            "Lowpass Moderate",                   0.833f },
    { "WARM",   sfpp::FilterModel::CutoffWarp,     "Lowpass OJD 2 Stage",                0.430f },
    { "SURGE",  sfpp::FilterModel::VemberClassic,  "Lowpass 24 dB Driven",               1.406f },
};
constexpr int kNumModels = (int)(sizeof(kModels) / sizeof(kModels[0]));
inline std::vector<std::string> modelNames() { std::vector<std::string> v; for (auto& m : kModels) v.push_back(m.name); return v; }

// The voice's main low-pass. Same calls as mpc::dsp::SVF (setSampleRate / set / setDrive / process / reset), plus
// setModel and the raw RESONANCE fader (the models have their own resonance curves; CLEAN uses the SVF value).
class Filter
{
public:
    static constexpr int kBlock = 16;
    void setSampleRate(double sr) { sr_ = sr; svf_.setSampleRate(sr); dirty_ = true; }
    void setDrive(float d) { svf_.setDrive(d); }
    void setModel(int m)
    {
        m = m < 0 ? 0 : (m >= kNumModels ? kNumModels - 1 : m);
        if (m != model_) { model_ = m; dirty_ = true; }
    }
    int model() const { return model_; }
    // cutoff in Hz; svfRes = the SDK SVF's 0..1 (CLEAN); raw = the RESONANCE fader 0..1 (the models)
    void set(float cutoffHz, float svfRes, float raw = -1.0f)
    {
        svf_.set(cutoffHz, svfRes);
        note_ = 12.0f * std::log2(std::max(5.0f, cutoffHz) / 440.0f);
        raw_ = raw < 0.0f ? svfRes : raw;
    }
    void reset() { svf_.reset(); if (f_) f_->reset(); pos_ = 0; }
    float process(float x, mpc::dsp::SVF::Mode mode)
    {
        if (model_ == 0) return svf_.process(x, mode);
        if (dirty_) rebuild();
        if (!f_) return svf_.process(x, mode);
        if (pos_ == 0)
        {
            // the models' resonance: 0..~0.95 of the fader (1.0 self-oscillates hard on most of them)
            f_->makeCoefficients(0, note_, std::min(0.97f, raw_ * 0.97f));
            f_->prepareBlock();
        }
        const float y = f_->processMonoSample(x) * kModels[model_].gain;
        if (++pos_ == kBlock) { f_->concludeBlock(); pos_ = 0; }
        return y;
    }
private:
    void rebuild()
    {
        dirty_ = false; pos_ = 0; f_.reset();
        if (model_ == 0) return;
        const ModelDef& d = kModels[model_];
        auto f = std::make_unique<sfpp::Filter>();
        f->setFilterModel(d.model);
        bool found = false;
        for (auto& c : sfpp::Filter::availableModelConfigurations(d.model))
            if (c.toString() == d.config) { f->setModelConfiguration(c); found = true; break; }
        if (!found) return;                                   // (unknown config: stay on CLEAN rather than guess)
        f->setSampleRateAndBlockSize(sr_, kBlock);
        f->setMono();
        const size_t dl = sfpp::Filter::requiredDelayLinesSizes(d.model, f->getModelConfiguration());
        if (dl > 0) { delay_.assign(dl * 4 + 64, 0.0f); f->provideAllDelayLines(delay_.data()); }
        if (!f->prepareInstance()) return;
        f->reset();
        f_ = std::move(f);
    }
    double sr_ = 44100.0;
    mpc::dsp::SVF svf_;
    std::unique_ptr<sfpp::Filter> f_;
    std::vector<float> delay_;
    int model_ = 0, pos_ = 0;
    bool dirty_ = true;
    float note_ = 0.0f, raw_ = 0.0f;
};

// A FILTER PER STACK VOICE (2026-12-06, "borrow from the analog world"): like a polysynth in unison, each of up to
// 16 voices goes through its own filter - same model, its own cutoff (ANALOG gives each voice a slightly different
// one), its own state, so the voices ring and shift phase differently instead of sharing one filter. The Surge models
// run four voices per SIMD instance (quad); CLEAN uses one MPC SVF per voice.
class StackFilter
{
public:
    static constexpr int kMax = 16, kQuads = kMax / 4, kBlock = 16;
    // Every model's filters are built here, off the audio thread (prepare()); a model change on the audio thread only
    // picks another set (review 2026-12-08: the rebuild ran new / delete / string matching inside process()).
    void setSampleRate(double sr) { sr_ = sr; svf_.setSampleRate(sr); buildAll(); }
    void setDrive(float d) { svf_.setDrive(d); }
    void setModel(int m)
    {
        m = m < 0 ? 0 : (m >= kNumModels ? kNumModels - 1 : m);
        if (m != model_) { model_ = m; pos_ = 0; used_ = 0; for (auto& q : q_[m]) q.live = false; }   // (reset on first use)
    }
    // voice k: cutoff in Hz, svfRes = the SDK SVF's 0..1 (CLEAN), raw = the RESONANCE fader 0..1 (the models).
    // Only what the current model uses is computed: CLEAN the SVF's tan(), a Surge model the note (log2).
    void set(int k, float cutoffHz, float svfRes, float raw)
    {
        if (surge()) note_[k] = 12.0f * std::log2(std::max(5.0f, cutoffHz) / 440.0f);
        else svf_.set(k, cutoffHz, svfRes);
        raw_ = raw;
    }
    void setSame(int n, float cutoffHz, float svfRes, float raw)   // voices 0..n-1 on one cutoff: computed once
    {
        if (surge()) { const float nt = 12.0f * std::log2(std::max(5.0f, cutoffHz) / 440.0f); for (int k = 0; k < n; ++k) note_[k] = nt; }
        else svf_.setSame(n, cutoffHz, svfRes);
        raw_ = raw;
    }
    void reset() { svf_.reset(); for (auto& m : q_) for (auto& q : m) { if (q.f) q.f->reset(); q.live = false; } pos_ = 0; }
    // in place: x[0..n) -> filtered
    bool surge() const { return model_ != 0 && ok_[model_]; }
    void process(float* x, int n, mpc::dsp::SVF::Mode mode)
    {
        if (!surge()) { svf_.lowpass(x, n); return; }     // CLEAN (the low-pass: the only mode the voices use)
        (void)mode;
        Quad* qs = q_[model_];
        if (pos_ == 0)                                    // a new 16-sample block: coefficients for the quads in use
        {
            used_ = (n + 3) / 4;
            const float res = std::min(0.97f, raw_ * 0.97f);
            for (int i = 0; i < used_; ++i)
            {
                Quad& q = qs[i];
                if (!q.live) { q.f->reset(); q.live = true; }   // (back in use: no stale ringing)
                for (int l = 0; l < 4; ++l) q.f->makeCoefficients(l, note_[std::min(i * 4 + l, n - 1)], res);
                q.f->prepareBlock();
            }
            for (int i = used_; i < kQuads; ++i) qs[i].live = false;
        }
        const float g = kModels[model_].gain;
        for (int i = 0; i < used_; ++i)
        {
            float in[4] = { 0, 0, 0, 0 }, out[4];
            for (int l = 0; l < 4 && i * 4 + l < n; ++l) in[l] = x[i * 4 + l];
            qs[i].f->processQuadSample(in, out);
            for (int l = 0; l < 4 && i * 4 + l < n; ++l) x[i * 4 + l] = out[l] * g;
        }
        if (used_ * 4 < n) svf_.lowpass(x, n, used_ * 4);   // (more voices mid-block: until the next one)
        if (++pos_ == kBlock) { for (int i = 0; i < used_; ++i) qs[i].f->concludeBlock(); pos_ = 0; }
    }
private:
    struct Quad { std::unique_ptr<sfpp::Filter> f; std::vector<float> delay; bool live = false; };
    void buildAll()
    {
        pos_ = 0; used_ = 0;
        for (int m = 1; m < kNumModels; ++m)
        {
            ok_[m] = false;
            const ModelDef& d = kModels[m];
            for (auto& q : q_[m])
            {
                q.f.reset(); q.live = false;
                auto f = std::make_unique<sfpp::Filter>();
                f->setFilterModel(d.model);
                bool found = false;
                for (auto& c : sfpp::Filter::availableModelConfigurations(d.model))
                    if (c.toString() == d.config) { f->setModelConfiguration(c); found = true; break; }
                if (!found) break;                        // (unknown config: this model plays CLEAN rather than guess)
                f->setSampleRateAndBlockSize(sr_, kBlock);
                f->setQuad();
                const size_t dl = sfpp::Filter::requiredDelayLinesSizes(d.model, f->getModelConfiguration());
                if (dl > 0) { q.delay.assign(dl * 4 + 64, 0.0f); f->provideAllDelayLines(q.delay.data()); }
                if (!f->prepareInstance()) break;
                f->reset();
                q.f = std::move(f);
            }
            ok_[m] = true;
            for (auto& q : q_[m]) if (!q.f) ok_[m] = false;
        }
    }
    double sr_ = 44100.0;
    sixteen04::SvfBank<kMax> svf_;
    Quad q_[kNumModels][kQuads];                          // [model][quad]; model 0 (CLEAN) uses svf_
    float note_[kMax] = {}, raw_ = 0.0f;
    int model_ = 0, pos_ = 0, used_ = 0;
    bool ok_[kNumModels] = {};
};

// ---- send effects -----------------------------------------------------------------------------------------------
namespace sfx = sst::effects;
using Cfg = sfx::core::ConcreteConfig;

// Runs an sst effect on a mono send in 16-sample blocks: process(x, l, r) returns the output 16 samples late.
template <typename FX> class Blocked
{
public:
    void prepare(float sr)
    {
        gs_ = std::make_unique<Cfg::GlobalStorage>(sr);
        fx_ = std::make_unique<FX>(gs_.get(), &es_, nullptr);
        for (int i = 0; i < FX::numParams; ++i) fx_->paramStorage[i] = fx_->paramAt(i).defaultVal;
        fx_->initialize();
        reset();
    }
    void reset()
    {
        if (fx_) fx_->initialize();
        std::memset(in_, 0, sizeof in_); std::memset(oL_, 0, sizeof oL_); std::memset(oR_, 0, sizeof oR_); pos_ = 0;
    }
    float& param(int i) { return fx_->paramStorage[i]; }
    void process(float x, float& l, float& r)
    {
        l = oL_[pos_]; r = oR_[pos_];
        in_[pos_] = x;
        if (++pos_ == Cfg::blockSize)
        {
            pos_ = 0;
            for (int i = 0; i < Cfg::blockSize; ++i) { oL_[i] = in_[i]; oR_[i] = in_[i]; }
            fx_->processBlock(oL_, oR_);
        }
    }
    bool ready() const { return (bool)fx_; }
protected:
    std::unique_ptr<Cfg::GlobalStorage> gs_;
    Cfg::EffectStorage es_;
    std::unique_ptr<FX> fx_;
    float in_[Cfg::blockSize] = {};
    alignas(16) float oL_[Cfg::blockSize] = {};
    alignas(16) float oR_[Cfg::blockSize] = {};
    int pos_ = 0;
};

// REVERB: Surge's Reverb 2, 100 % wet. Same set() as sixteen04::Reverb: size 0..1, damp 0..1, pre-delay ms 0..100.
class Reverb : public Blocked<sfx::reverb2::Reverb2<Cfg>>
{
    using R = sfx::reverb2::Reverb2<Cfg>;
public:
    void prepare(float sr) { Blocked::prepare(sr); set(0.5f, 0.3f, 10.0f); }
    void set(float size, float damp, float preMs)
    {
        if (!ready()) return;
        size = std::clamp(size, 0.0f, 1.0f);
        param(R::rev2_room_size) = -0.6f + 1.5f * size;                 // a small room .. a large hall
        param(R::rev2_decay_time) = -0.5f + 3.6f * size;                // 0.7 s .. 8.6 s (log2 seconds)
        param(R::rev2_hf_damping) = 0.1f + 0.75f * std::clamp(damp, 0.0f, 1.0f);
        param(R::rev2_lf_damping) = 0.25f;
        param(R::rev2_predelay) = std::log2(std::max(4.0f, preMs) / 1000.0f);
        param(R::rev2_diffusion) = 0.9f; param(R::rev2_buildup) = 0.8f; param(R::rev2_modulation) = 0.45f;
        param(R::rev2_width) = 3.0f;                                    // a little wider than the source
        param(R::rev2_mix) = 1.0f;
    }
};

// DELAY: Surge's delay, 100 % wet, ping-pong (the mono send enters on the left; the crossfeed throws each repeat
// to the other side). Same set() as sixteen04::PingPong: time in s, feedback 0..0.95, tone 0..1 (high cut 1..16 kHz).
class Delay : public Blocked<sfx::delay::Delay<Cfg>>
{
    using D = sfx::delay::Delay<Cfg>;
public:
    void prepare(float sr) { Blocked::prepare(sr); set(0.375f, 0.4f, 0.6f); }
    void set(float seconds, float feedback, float tone)
    {
        if (!ready()) return;
        const float t = std::log2(std::clamp(seconds, 0.01f, 3.0f));
        param(D::dly_time_left) = t; param(D::dly_time_right) = t;
        param(D::dly_feedback) = 0.0f;
        param(D::dly_crossfeed) = std::clamp(feedback, 0.0f, 0.95f);
        param(D::dly_input_channel) = -1.0f;                            // the send enters on the left
        param(D::dly_highcut) = 12.0f * std::log2(1000.0f * std::pow(16.0f, std::clamp(tone, 0.0f, 1.0f)) / 440.0f);
        param(D::dly_lowcut) = 12.0f * std::log2(120.0f / 440.0f);       // keeps the repeats out of the bass
        param(D::dly_mod_rate) = -2.0f; param(D::dly_mod_depth) = 0.08f; // a hint of tape wow
        param(D::dly_mix) = 1.0f; param(D::dly_width) = 0.0f;
    }
};

} // namespace sixteen04hq
