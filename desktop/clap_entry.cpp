// clap_entry.cpp - Sixteen04 as a CLAP plugin (Bitwig, MorningDAW, Reaper, ...). One engine for both builds: this
// file wraps the MPC SDK's mpc::Plugin interface (parameters, MIDI, transport, state, programs) in CLAP, and
// Sixteen04.cpp is compiled with SIXTEEN04_DESKTOP (Surge's filters and effects, see hq_dsp.h).
//
//   parameters   every engine parameter: floats as 0..1 (their curves stay the engine's, text shows the real value),
//                switches / choices / counts as stepped plain values; UI-only ones hidden. Plus PRESET (the built-in
//                programs): pick one and every parameter follows.
//   notes        note-in port (CLAP notes or MIDI): pads / Follow / pad bus, as on the MPC.
//                note-out port: the sequence's notes when OUTPUT is on (play other instruments with it).
//   transport    tempo and song position from the host: the sequencer locks to the timeline.
//   audio        12 stereo outputs: 1 = main mix (or bus 1 in SEPARATE), 2-8 = buses 2-8, 9-12 = sends 1-4.
//   state        the MPC's own chunk format, so a project saves everything (patterns, patch, voices).
#ifndef _USE_MATH_DEFINES
#define _USE_MATH_DEFINES
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <clap/clap.h>
#include <clap/ext/remote-controls.h>
#if __has_include(<clapwrapper/vst3.h>)
#include <clapwrapper/vst3.h>
#define SIXTEEN04_HAS_VST3_EXT 1
#endif
#include <map>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#define SIXTEEN04_DESKTOP 1
#include "Sixteen04.cpp"
#if defined(_WIN32)
#include "gui_win32.h"
#else
#include "gui_x11.h"
#endif
#include <mutex>

namespace {

// Sixteen04 with the bits of the SDK's VST2 glue this wrapper needs (prepare / process / state / programs).
struct Engine : public Sixteen04
{
    void activate(double sr, int maxFrames)
    {
        sampleRate_ = sr; blockSize_ = maxFrames;
        prepare(sr, maxFrames); prepared_ = true;
        reset();
    }
    void run(float* const* outs, int nOuts, int frames, const mpc::MidiEvent* midi, int nMidi, const mpc::Transport& t)
    {
        mpc::ScopedDenormalsOff denormalsOff;
        if (!prepared_) { prepare(sampleRate_, blockSize_ > 0 ? blockSize_ : frames); prepared_ = true; }
        if (stateLoadPending_.exchange(false, std::memory_order_acq_rel)) reset();
        if (frames > blockSize_) blockSize_ = frames;
        for (int c = 0; c < nOuts; ++c) if (outs[c]) std::memset(outs[c], 0, sizeof(float) * (size_t)frames);
        mpc::ProcessContext ctx;
        ctx.outputs = outs; ctx.numOutputs = nOuts; ctx.numInputs = 0; ctx.numFrames = frames;
        ctx.midi = midi; ctx.numMidiEvents = nMidi; ctx.sampleRate = sampleRate_; ctx.transport = t;
        process(ctx);
    }
};

constexpr int kPairs = 12;                       // Sixteen04's 24 outputs as stereo pairs
const char* const kPairNames[kPairs] = { "Main", "Bus 2", "Bus 3", "Bus 4", "Bus 5", "Bus 6", "Bus 7", "Bus 8",
                                         "Send 1 (Drive)", "Send 2 (Chorus)", "Send 3 (Delay)", "Send 4 (Reverb)" };

const char* const kFeatures[] = { CLAP_PLUGIN_FEATURE_INSTRUMENT, CLAP_PLUGIN_FEATURE_SYNTHESIZER, CLAP_PLUGIN_FEATURE_STEREO, "sequencer", nullptr };

const clap_plugin_descriptor_t kDesc = {
    CLAP_VERSION_INIT,
    "org.sixteen04.sixteen04",
    "Sixteen04",
    "Sixteen04",
    "",
    "",
    "",
    kVersionText,
    "A 1601-style analogue step sequencer with eight voices, a patchbay and Surge's filters and effects",
    kFeatures,
};

struct Plug
{
    clap_plugin_t plugin;
    const clap_host_t* host = nullptr;
    const clap_host_params_t* hostParams = nullptr;
    std::unique_ptr<Engine> eng;
    int nParams = 0;                             // engine parameters (ids 0 .. nParams-1)
    // PRESET's CLAP id: fixed, outside the engine's range. Engine params are append-only, so an id of nParams would
    // move with the next appended parameter and hand old Preset automation to it (review 2026-12-14).
    static constexpr int kPresetId = 0x7FFF0000;
    std::vector<int> exposed;                    // the engine parameters the host sees (automatable ones), then PRESET
    bool isExposed(int id) const { return id == kPresetId || (id >= 0 && id < nParams && eng->param(id).automatable); }
    double sr = 44100.0;
    std::vector<std::vector<float>> scratch;     // for outputs the host left out
    std::vector<mpc::MidiEvent> midi;
    struct NoteOut { bool on; int ch, note, vel; uint32_t time; };
    std::vector<NoteOut> notesOut;
    struct Page { std::string section, name; clap_id ids[CLAP_REMOTE_CONTROLS_COUNT]; };
    std::vector<Page> pages;                     // Bitwig's device panel / controller pages (remote controls)
    std::atomic<int> pendingProgram{ -1 };
    std::atomic<bool> pendingRescan{ false };
    std::atomic<int> program{ 0 };
    // the editor: edits made there, to report to the host (value / gesture begin / gesture end)
    struct OutEv { int type; int id; double v; };
    std::mutex outMx;
    std::vector<OutEv> outQ;
#if defined(_WIN32)
    std::unique_ptr<s04tui::Win32Window> gui;
#else
    std::unique_ptr<s04tui::X11Window> gui;
#endif
    std::atomic<int> uiTab{ 0 };                 // the editor's tab (its Q-Links lead the remote-control pages)
    std::atomic<bool> pendingRemote{ false };
    const clap_host_remote_controls_t* hostRemote = nullptr;
    static constexpr int kQPages = 2;           // "Q-LINKS" pages: the open tab's 16 Q-Links, as on the MPC
    void queue(int type, int id, double v)
    {
        { std::lock_guard<std::mutex> l(outMx); if (outQ.size() < 4096) outQ.push_back({ type, id, v }); }
        if (hostParams) hostParams->request_flush(host);
    }
    // audio / flush thread: hand the editor's edits to the host (never blocks: try_lock)
    void emitQueued(const clap_output_events_t* out)
    {
        if (!out) return;
        std::unique_lock<std::mutex> l(outMx, std::try_to_lock);
        if (!l.owns_lock() || outQ.empty()) return;
        for (auto& q : outQ)
        {
            if (q.type == 0)
            {
                clap_event_param_value_t e{}; e.header.size = sizeof e; e.header.space_id = CLAP_CORE_EVENT_SPACE_ID; e.header.type = CLAP_EVENT_PARAM_VALUE;
                e.param_id = (clap_id)q.id; e.note_id = -1; e.port_index = -1; e.channel = -1; e.key = -1; e.value = q.v;
                out->try_push(out, &e.header);
            }
            else
            {
                clap_event_param_gesture_t e{}; e.header.size = sizeof e; e.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
                e.header.type = q.type == 1 ? CLAP_EVENT_PARAM_GESTURE_BEGIN : CLAP_EVENT_PARAM_GESTURE_END; e.param_id = (clap_id)q.id;
                out->try_push(out, &e.header);
            }
        }
        outQ.clear();
    }
    s04tui::EditorHost editorHost()
    {
        s04tui::EditorHost h; h.eng = eng.get();
        h.setNorm = [this](int id, float v) {          // as the MPC's host does: normalised 0..1
            if (id < 0 || id >= nParams) return;
            eng->setNormalised(id, v);
            if (isExposed(id)) queue(0, id, toHost(id));
        };
        h.tabChanged = [this](int fn, int sub) {
            auto& t = s04tui::Skin::get().tabs;
            for (size_t i = 0; i < t.size(); ++i) if (t[i].fn == fn && t[i].sub == sub) uiTab.store((int)i);
            pendingRemote.store(true); if (host) host->request_callback(host);
        };
        h.setProgram = [this](int prog) { pendingProgram.store(prog); program.store(prog); if (host) host->request_callback(host); };
        h.program = [this] { return program.load(); };
        h.gesture = [this](int id, bool on) { if (isExposed(id)) queue(on ? 1 : 2, id, 0.0); };
        return h;
    }

    static Plug* of(const clap_plugin_t* p) { return static_cast<Plug*>(p->plugin_data); }

    // ---- parameters ----------------------------------------------------------------------------------------
    bool isFloat(int i) const { return eng->param(i).kind == mpc::Param::Kind::Float; }
    double toHost(int i) const { return isFloat(i) ? (double)eng->getNormalised(i) : (double)eng->get(i); }
    void fromHost(int i, double v)
    {
        if (i == kPresetId) { pendingProgram.store((int)std::lround(v)); if (host) host->request_callback(host); return; }
        if (!isExposed(i)) return;                   // displays / patch state: the engine's own (saved in the state)
        if (isFloat(i)) eng->setNormalised(i, (float)v); else eng->set(i, (float)v);
    }
    std::string module(int i) const
    {
        const std::string n = eng->param(i).name;
        if (n.size() > 2 && n[0] == 'B' && n[1] >= '1' && n[1] <= '8' && n[2] == ' ') return std::string("Bus ") + n[1];
        if (i >= Sixteen04::kPitch0 && i < Sixteen04::kCtlOn0 + sixteen04::kMaxSteps) return "Steps";
        if (i >= Sixteen04::kFx0 && i < Sixteen04::kStack0) return "Effects";
        if (i >= Sixteen04::kCable0 && i < Sixteen04::kPitchShown0) return "Patch";
        return "Sequencer";
    }
    void applyProgram(int prog)
    {
        if (prog < 0 || prog >= eng->numPrograms()) return;
        program = prog;
        eng->setProgram(prog);
        if (hostParams) hostParams->rescan(host, CLAP_PARAM_RESCAN_VALUES);
    }
    // audio thread: never grows past what pInit reserved (no allocation in process); a flood beyond it is dropped
    void pushMidi(const mpc::MidiEvent& m) { if (midi.size() < midi.capacity()) midi.push_back(m); }
    void handleEvent(const clap_event_header_t* h)
    {
        if (h->space_id != CLAP_CORE_EVENT_SPACE_ID) return;
        switch (h->type)
        {
            case CLAP_EVENT_PARAM_VALUE:
            {
                auto* e = reinterpret_cast<const clap_event_param_value_t*>(h);
                fromHost((int)e->param_id, e->value);
                break;
            }
            case CLAP_EVENT_NOTE_ON: case CLAP_EVENT_NOTE_OFF: case CLAP_EVENT_NOTE_CHOKE:
            {
                auto* e = reinterpret_cast<const clap_event_note_t*>(h);
                const int ch = e->channel < 0 ? 0 : (e->channel & 15);
                const bool on = h->type == CLAP_EVENT_NOTE_ON && e->velocity > 0.0;
                if (e->key < 0)
                {   // a wildcard note-off / choke (key -1 = every key): the engine's all-notes-off, as MIDI CC 123
                    if (!on) pushMidi(mpc::MidiEvent::cc(ch, 123, 0, (int)h->time));
                    break;
                }
                if (e->key > 127) break;
                pushMidi(on ? mpc::MidiEvent::noteOn(ch, (int)e->key, std::max(1, (int)std::lround(e->velocity * 127.0)), (int)h->time)
                            : mpc::MidiEvent::noteOff(ch, (int)e->key, (int)h->time));
                break;
            }
            case CLAP_EVENT_MIDI:
            {
                auto* e = reinterpret_cast<const clap_event_midi_t*>(h);
                mpc::MidiEvent m; m.sampleOffset = (int)h->time; m.size = 3;
                m.data[0] = e->data[0]; m.data[1] = e->data[1]; m.data[2] = e->data[2];
                pushMidi(m);
                break;
            }
            default: break;
        }
    }
};

// ---- clap_plugin --------------------------------------------------------------------------------------------
bool pInit(const clap_plugin_t* p)
{
    Plug* s = Plug::of(p);
    s->eng = std::make_unique<Engine>();
    s->nParams = s->eng->numParams();
    for (int i = 0; i < s->nParams; ++i) if (s->eng->param(i).automatable) s->exposed.push_back(i);
    s->exposed.push_back(Plug::kPresetId);
    {   // remote-control pages: 8 knobs each, by parameter name (a missing name leaves the knob empty)
        std::map<std::string, int> byName;
        for (int i = 0; i < s->nParams; ++i) if (s->eng->param(i).automatable) byName[s->eng->param(i).name] = i;
        byName["Preset"] = Plug::kPresetId;
        auto page = [&](const std::string& sec, const std::string& nm, std::vector<std::string> names) {
            Plug::Page pg; pg.section = sec; pg.name = nm;
            for (int k = 0; k < CLAP_REMOTE_CONTROLS_COUNT; ++k)
            { auto it = k < (int)names.size() ? byName.find(names[(size_t)k]) : byName.end(); pg.ids[k] = it == byName.end() ? CLAP_INVALID_ID : (clap_id)it->second; }
            s->pages.push_back(pg); };
        page("Sequencer", "Play", { "Preset", "Step Length", "Gate", "Quantize Pitch", "Follow", "Humanize", "Velocity", "Volume" });
        page("Sequencer", "Pages", { "Page 1 In Use", "Page 2 In Use", "Page 3 In Use", "Page 4 In Use", "Page 1 Base", "Page 2 Base", "Page 3 Base", "Page 4 Base" });
        for (int q = 0; q < 8; ++q)
        {
            std::vector<std::string> n; for (int k = 1; k <= 8; ++k) n.push_back("Step " + std::to_string(8 * q + k));
            page("Steps", "Steps " + std::to_string(8 * q + 1) + "-" + std::to_string(8 * q + 8), n);
        }
        for (int b = 1; b <= 8; ++b)
        {
            const std::string B = "B" + std::to_string(b) + " ", sec = "Bus " + std::to_string(b);
            page(sec, B + "Sound", { B + "Wave", B + "Cutoff", B + "Resonance", B + "Env Amt", B + "Attack", B + "Decay", B + "Sustain", B + "Release" });
            page(sec, B + "Filter", { B + "Filter Model", B + "Filter", B + "Drive", B + "Accent", B + "Key Trk", B + "Shape", B + "Glide", B + "Level" });
            page(sec, B + "Stack", { B + "Voices", B + "Detune", B + "Interval", B + "Spread", B + "Analog", B + "Blend Wave", B + "Blend", B + "LFO Rate" });
        }
        page("Effects", "FX", { "Drive", "Chorus Depth", "Delay Time", "Delay Feedback", "Reverb Size", "Reverb Damp", "Delay Return", "Reverb Return" });
        page("Effects", "FX 2", { "Drive Return", "Drive Tone", "Chorus Rate", "Chorus Return", "Delay Tone", "Reverb Pre-Delay", "Drive Low Cut", "FX Mode" });
    }
    s->hostParams = static_cast<const clap_host_params_t*>(s->host->get_extension(s->host, CLAP_EXT_PARAMS));
    s->hostRemote = static_cast<const clap_host_remote_controls_t*>(s->host->get_extension(s->host, CLAP_EXT_REMOTE_CONTROLS));
    s->midi.reserve(4096); s->notesOut.reserve(512);
    // the engine's own changes (NOTE ENTRY, PASTE, the VOICE stand-ins...), from its worker thread
    s->eng->paramOut_ = [s](int id) { if (id >= 0 && id < s->nParams && s->isExposed(id)) s->queue(0, id, s->toHost(id)); };
    s->eng->noteOut_ = [s](bool on, int ch, int note, int vel) { if (s->notesOut.size() < 512) s->notesOut.push_back({ on, ch, note, vel, (uint32_t)std::max(0, s->eng->noteFrame()) }); };
    return true;
}
// the engine first: its destructor joins the worker, which may still be reporting through paramOut_ into outQ
void pDestroy(const clap_plugin_t* p) { Plug* s = Plug::of(p); s->gui.reset(); s->eng.reset(); delete s; }
bool pActivate(const clap_plugin_t* p, double sr, uint32_t, uint32_t maxFrames)
{
    Plug* s = Plug::of(p);
    s->sr = sr;
    s->scratch.assign(2 * kPairs, std::vector<float>(maxFrames > 0 ? maxFrames : 4096));
    s->eng->activate(sr, (int)maxFrames);
    return true;
}
void pDeactivate(const clap_plugin_t*) {}
bool pStart(const clap_plugin_t*) { return true; }
void pStop(const clap_plugin_t*) {}
void pReset(const clap_plugin_t* p) { Plug::of(p)->eng->reset(); }

clap_process_status pProcess(const clap_plugin_t* p, const clap_process_t* pr)
{
    Plug* s = Plug::of(p);
    const int frames = (int)pr->frames_count;
    s->midi.clear();
    if (pr->in_events)
    {
        const uint32_t n = pr->in_events->size(pr->in_events);
        for (uint32_t k = 0; k < n; ++k) s->handleEvent(pr->in_events->get(pr->in_events, k));
    }
    for (auto& m : s->midi) if (m.sampleOffset >= frames) m.sampleOffset = frames > 0 ? frames - 1 : 0;
    mpc::Transport t;
    if (pr->transport)
    {
        const clap_event_transport_t* ct = pr->transport;
        t.valid = true;
        t.playing = (ct->flags & CLAP_TRANSPORT_IS_PLAYING) != 0;
        t.recording = (ct->flags & CLAP_TRANSPORT_IS_RECORDING) != 0;
        t.cycling = (ct->flags & CLAP_TRANSPORT_IS_LOOP_ACTIVE) != 0;
        t.tempoValid = (ct->flags & CLAP_TRANSPORT_HAS_TEMPO) != 0;
        t.ppqValid = (ct->flags & CLAP_TRANSPORT_HAS_BEATS_TIMELINE) != 0;
        if (t.tempoValid) t.bpm = ct->tempo;
        if (t.ppqValid)
        {
            t.ppqPos = (double)ct->song_pos_beats / (double)CLAP_BEATTIME_FACTOR;
            t.barStartPpq = (double)ct->bar_start / (double)CLAP_BEATTIME_FACTOR;
            t.cycleStartPpq = (double)ct->loop_start_beats / (double)CLAP_BEATTIME_FACTOR;
            t.cycleEndPpq = (double)ct->loop_end_beats / (double)CLAP_BEATTIME_FACTOR;
        }
        if (ct->flags & CLAP_TRANSPORT_HAS_TIME_SIGNATURE) { t.timeSigNumerator = ct->tsig_num; t.timeSigDenominator = ct->tsig_denom; }
    }
    float* outs[2 * kPairs];
    for (int k = 0; k < kPairs; ++k)
        for (int c = 0; c < 2; ++c)
        {
            float* buf = nullptr;
            if ((uint32_t)k < pr->audio_outputs_count && pr->audio_outputs[k].data32 && pr->audio_outputs[k].channel_count > (uint32_t)c)
                buf = pr->audio_outputs[k].data32[c];
            if (!buf) { auto& v = s->scratch[(size_t)(2 * k + c)]; if ((int)v.size() < frames) v.resize((size_t)frames); buf = v.data(); }
            outs[2 * k + c] = buf;
        }
    s->notesOut.clear();
    s->eng->run(outs, 2 * kPairs, frames, s->midi.data(), (int)s->midi.size(), t);
    s->emitQueued(pr->out_events);
    if (pr->out_events)
        for (auto& n : s->notesOut)
        {
            clap_event_note_t e{};
            e.header.size = sizeof e; e.header.time = n.time;   // the frame the step played at (sample-accurate stepping)
            e.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
            e.header.type = n.on ? CLAP_EVENT_NOTE_ON : CLAP_EVENT_NOTE_OFF; e.header.flags = 0;
            e.note_id = -1; e.port_index = 0; e.channel = (int16_t)(n.ch & 15); e.key = (int16_t)n.note;
            e.velocity = n.on ? n.vel / 127.0 : 0.0;
            pr->out_events->try_push(pr->out_events, &e.header);
        }
    return CLAP_PROCESS_CONTINUE;
}

// ---- params ---------------------------------------------------------------------------------------------------
uint32_t parCount(const clap_plugin_t* p) { return (uint32_t)Plug::of(p)->exposed.size(); }
bool parInfo(const clap_plugin_t* p, uint32_t pos, clap_param_info_t* info)
{
    Plug* s = Plug::of(p);
    if (pos >= s->exposed.size()) return false;
    const uint32_t index = (uint32_t)s->exposed[pos];
    std::memset(info, 0, sizeof *info);
    info->id = index;
    if ((int)index == Plug::kPresetId)
    {
        info->flags = CLAP_PARAM_IS_STEPPED | CLAP_PARAM_IS_ENUM | CLAP_PARAM_IS_AUTOMATABLE;
        std::snprintf(info->name, sizeof info->name, "Preset");
        std::snprintf(info->module, sizeof info->module, "Sequencer");
        info->min_value = 0; info->max_value = s->eng->numPrograms() - 1; info->default_value = 0;
        return true;
    }
    if ((int)index >= s->nParams) return false;
    const mpc::Param& q = s->eng->param((int)index);
    std::snprintf(info->name, sizeof info->name, "%s", q.name.c_str());
    std::snprintf(info->module, sizeof info->module, "%s", s->module((int)index).c_str());
    if (q.kind == mpc::Param::Kind::Float) { info->min_value = 0.0; info->max_value = 1.0; info->default_value = q.toNormalised(q.def); }
    else
    {
        info->flags |= CLAP_PARAM_IS_STEPPED;
        if (q.kind == mpc::Param::Kind::Choice) { info->flags |= CLAP_PARAM_IS_ENUM; info->min_value = 0; info->max_value = (double)std::max<size_t>(1, q.choices.size()) - 1; }
        else { info->min_value = q.min; info->max_value = q.max; }
        info->default_value = q.def;
    }
    info->flags |= CLAP_PARAM_IS_AUTOMATABLE;
    return true;
}
bool parValue(const clap_plugin_t* p, clap_id id, double* v)
{
    Plug* s = Plug::of(p);
    if ((int)id == Plug::kPresetId) { *v = s->program; return true; }
    if (!s->isExposed((int)id)) return false;
    *v = s->toHost((int)id); return true;
}
std::string textOf(Plug* s, int id, double v)
{
    if (id == Plug::kPresetId) return s->eng->programName((int)std::lround(v));
    const mpc::Param& q = s->eng->param(id);
    const float plain = q.kind == mpc::Param::Kind::Float ? q.toPlain((float)v) : (float)v;
    std::string t;
    if (!s->eng->formatValue(id, plain, t)) { t = q.display(plain); if (!q.unit.empty()) t += " " + q.unit; }
    return t;
}
bool parToText(const clap_plugin_t* p, clap_id id, double v, char* out, uint32_t size)
{
    Plug* s = Plug::of(p);
    if (!s->isExposed((int)id)) return false;
    std::snprintf(out, size, "%s", textOf(s, (int)id, v).c_str());
    return true;
}
bool parFromText(const clap_plugin_t* p, clap_id id, const char* text, double* v)
{
    Plug* s = Plug::of(p);
    if (!s->isExposed((int)id)) return false;
    if ((int)id == Plug::kPresetId)
    {
        for (int k = 0; k < s->eng->numPrograms(); ++k) if (std::strcmp(text, s->eng->programName(k)) == 0) { *v = k; return true; }
        return false;
    }
    const int i = (int)id;
    const mpc::Param& q = s->eng->param(i);
    if (q.kind == mpc::Param::Kind::Choice)
        for (size_t k = 0; k < q.choices.size(); ++k) if (q.choices[k] == text) { *v = (double)k; return true; }
    // a number, read as the value shown (plain) - if it formats back to the same text, done
    char* end = nullptr; const double x = std::strtod(text, &end);
    const bool num = end != text;
    double cand = num ? (q.kind == mpc::Param::Kind::Float ? (double)q.toNormalised((float)x) : x) : 0.0;
    if (num && textOf(s, i, cand) == text) { *v = cand; return true; }
    // the engine's own texts (5 ms, 1.7 kHz, C#3, 141-1.0k ...): find the value that shows exactly this
    const bool fl = q.kind == mpc::Param::Kind::Float;
    const int steps = fl ? 4000 : (int)(q.max - q.min);
    for (int k = 0; k <= steps; ++k)
    {
        const double c = fl ? (double)k / steps : q.min + k;
        if (textOf(s, i, c) == text) { *v = c; return true; }
    }
    if (!num) return false;
    *v = cand; return true;
}
void parFlush(const clap_plugin_t* p, const clap_input_events_t* in, const clap_output_events_t* out)
{
    Plug* s = Plug::of(p);
    s->emitQueued(out);
    if (!in) return;
    const uint32_t n = in->size(in);
    for (uint32_t k = 0; k < n; ++k)
    {
        const clap_event_header_t* h = in->get(in, k);
        if (h->space_id == CLAP_CORE_EVENT_SPACE_ID && h->type == CLAP_EVENT_PARAM_VALUE) s->handleEvent(h);
    }
}
const clap_plugin_params_t kParams = { parCount, parInfo, parValue, parToText, parFromText, parFlush };

// ---- state ------------------------------------------------------------------------------------------------------
bool stSave(const clap_plugin_t* p, const clap_ostream_t* os)
{
    Plug* s = Plug::of(p);
    std::vector<uint8_t> data = s->eng->internalSaveState();
    data.push_back((uint8_t)(s->program & 0xFF));                // + the PRESET shown
    size_t done = 0;
    while (done < data.size())
    {
        const int64_t w = os->write(os, data.data() + done, data.size() - done);
        if (w <= 0) return false;
        done += (size_t)w;
    }
    return true;
}
bool stLoad(const clap_plugin_t* p, const clap_istream_t* is)
{
    Plug* s = Plug::of(p);
    std::vector<uint8_t> data; uint8_t buf[4096];
    for (;;) { const int64_t r = is->read(is, buf, sizeof buf); if (r < 0) return false; if (r == 0) break; data.insert(data.end(), buf, buf + r); }
    if (data.empty()) return false;
    const int prog = data.back();
    if (!s->eng->internalLoadState(data.data(), data.size() - 1)) return false;
    s->program = prog < s->eng->numPrograms() ? prog : 0;
    if (s->hostParams) s->hostParams->rescan(s->host, CLAP_PARAM_RESCAN_VALUES);
    return true;
}
const clap_plugin_state_t kState = { stSave, stLoad };

// ---- ports ------------------------------------------------------------------------------------------------------
uint32_t apCount(const clap_plugin_t*, bool isInput) { return isInput ? 0 : kPairs; }
bool apGet(const clap_plugin_t*, uint32_t index, bool isInput, clap_audio_port_info_t* info)
{
    if (isInput || index >= (uint32_t)kPairs) return false;
    std::memset(info, 0, sizeof *info);
    info->id = index; std::snprintf(info->name, sizeof info->name, "%s", kPairNames[index]);
    info->flags = index == 0 ? CLAP_AUDIO_PORT_IS_MAIN : 0;
    info->channel_count = 2; info->port_type = CLAP_PORT_STEREO; info->in_place_pair = CLAP_INVALID_ID;
    return true;
}
const clap_plugin_audio_ports_t kAudioPorts = { apCount, apGet };

uint32_t npCount(const clap_plugin_t*, bool) { return 1; }
bool npGet(const clap_plugin_t*, uint32_t index, bool isInput, clap_note_port_info_t* info)
{
    if (index != 0) return false;
    std::memset(info, 0, sizeof *info);
    info->id = isInput ? 0 : 1;
    info->supported_dialects = CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI;
    info->preferred_dialect = CLAP_NOTE_DIALECT_CLAP;
    std::snprintf(info->name, sizeof info->name, "%s", isInput ? "Pads / keys" : "Sequence");
    return true;
}
const clap_plugin_note_ports_t kNotePorts = { npCount, npGet };

uint32_t rcCount(const clap_plugin_t* p) { return (uint32_t)Plug::of(p)->pages.size() + Plug::kQPages; }
bool rcGet(const clap_plugin_t* p, uint32_t i, clap_remote_controls_page_t* page)
{
    Plug* s = Plug::of(p);
    std::memset(page, 0, sizeof *page);
    if (i < (uint32_t)Plug::kQPages)
    {   // the open tab's Q-Links, top row first (13-16, 9-12 | 5-8, 1-4), like the MPC's 4 x 4 knobs
        auto& tabs = s04tui::Skin::get().tabs;
        const int ti = std::clamp(s->uiTab.load(), 0, std::max(0, (int)tabs.size() - 1));
        std::snprintf(page->section_name, sizeof page->section_name, "Q-Links");
        std::snprintf(page->page_name, sizeof page->page_name, "%s %s", tabs.empty() ? "" : tabs[(size_t)ti].name.c_str(), i == 0 ? "top" : "bottom");
        page->page_id = 1000 + i;
        static const int order[2][8] = { { 13, 14, 15, 16, 9, 10, 11, 12 }, { 5, 6, 7, 8, 1, 2, 3, 4 } };
        for (int k = 0; k < CLAP_REMOTE_CONTROLS_COUNT; ++k)
        {
            const int prm = tabs.empty() ? -1 : tabs[(size_t)ti].qlinks[(size_t)order[i][k]];
            page->param_ids[k] = s->isExposed(prm) && prm != Plug::kPresetId ? (clap_id)prm : CLAP_INVALID_ID;
        }
        return true;
    }
    i -= Plug::kQPages;
    if (i >= s->pages.size()) return false;
    const auto& pg = s->pages[i];
    std::snprintf(page->section_name, sizeof page->section_name, "%s", pg.section.c_str());
    std::snprintf(page->page_name, sizeof page->page_name, "%s", pg.name.c_str());
    page->page_id = i;
    for (int k = 0; k < CLAP_REMOTE_CONTROLS_COUNT; ++k) page->param_ids[k] = pg.ids[k];
    page->is_for_preset = false;
    return true;
}
const clap_plugin_remote_controls_t kRemote = { rcCount, rcGet };

// ---- gui (Win32 / X11, resizable with fixed aspect) ---------------------------------------------------------------
#if defined(_WIN32)
constexpr const char* kGuiApi = CLAP_WINDOW_API_WIN32;
#else
constexpr const char* kGuiApi = CLAP_WINDOW_API_X11;
#endif
bool guiApi(const clap_plugin_t*, const char* api, bool floating) { return api && !std::strcmp(api, kGuiApi) && !floating; }
bool guiPref(const clap_plugin_t*, const char** api, bool* floating) { *api = kGuiApi; *floating = false; return true; }
bool guiCreate(const clap_plugin_t* p, const char* api, bool floating)
{
    if (!guiApi(p, api, floating)) return false;
    Plug* s = Plug::of(p);
#if defined(_WIN32)
    s->gui = std::make_unique<s04tui::Win32Window>(s->editorHost());
#else
    s->gui = std::make_unique<s04tui::X11Window>(s->editorHost());
#endif
    return true;
}
void guiDestroy(const clap_plugin_t* p) { Plug::of(p)->gui.reset(); }
bool guiScale(const clap_plugin_t* p, double scale)
{
#if defined(_WIN32)
    Plug* s = Plug::of(p);
    if (s->gui) s->gui->setScale(scale);
    return true;
#else
    (void)p; (void)scale;
    return false;
#endif
}
// the MPC's 1280 x 800 screen, at any size with that aspect (shrinks for small displays)
bool guiSize(const clap_plugin_t* p, uint32_t* w, uint32_t* h)
{
    Plug* s = Plug::of(p);
    *w = s->gui ? (uint32_t)s->gui->width() : (uint32_t)s04tui::Ui::W; *h = s->gui ? (uint32_t)s->gui->height() : (uint32_t)s04tui::Ui::H;
    return true;
}
bool guiCanResize(const clap_plugin_t*) { return true; }
bool guiHints(const clap_plugin_t*, clap_gui_resize_hints_t* r)
{
    r->can_resize_horizontally = r->can_resize_vertically = true; r->preserve_aspect_ratio = true;
    r->aspect_ratio_width = s04tui::Ui::W; r->aspect_ratio_height = s04tui::Ui::H;
    return true;
}
bool guiAdjust(const clap_plugin_t*, uint32_t* w, uint32_t* h)
{
    const double k = std::clamp(std::min(*w / (double)s04tui::Ui::W, *h / (double)s04tui::Ui::H), 0.5, 2.0);
    *w = (uint32_t)std::lround(s04tui::Ui::W * k); *h = (uint32_t)std::lround(s04tui::Ui::H * k);
    return true;
}
bool guiSetSize(const clap_plugin_t* p, uint32_t w, uint32_t h)
{
    Plug* s = Plug::of(p);
    if (!s->gui || w < 320 || h < 200) return false;
    s->gui->setSize((int)w, (int)h);
    return true;
}
bool guiParent(const clap_plugin_t* p, const clap_window_t* win)
{
    Plug* s = Plug::of(p);
    if (!s->gui || !win) return false;
#if defined(_WIN32)
    return s->gui->open(win->win32);
#else
    return s->gui->open((unsigned long)win->x11);
#endif
}
bool guiTransient(const clap_plugin_t*, const clap_window_t*) { return false; }
void guiTitle(const clap_plugin_t*, const char*) {}
bool guiShow(const clap_plugin_t* p) { Plug* s = Plug::of(p); if (!s->gui) return false; s->gui->setVisible(true); return true; }
bool guiHide(const clap_plugin_t* p) { Plug* s = Plug::of(p); if (!s->gui) return false; s->gui->setVisible(false); return true; }
const clap_plugin_gui_t kGui = { guiApi, guiPref, guiCreate, guiDestroy, guiScale, guiSize, guiCanResize, guiHints, guiAdjust, guiSetSize,
                                 guiParent, guiTransient, guiTitle, guiShow, guiHide };

#ifdef SIXTEEN04_HAS_VST3_EXT
uint32_t vst3MidiCh(const clap_plugin_t*, uint32_t) { return 16; }
uint32_t vst3NoteExpr(const clap_plugin_t*) { return AS_VST3_NOTE_EXPRESSION_PRESSURE; }
const clap_plugin_as_vst3_t kAsVst3 = { vst3MidiCh, vst3NoteExpr };
#endif

const void* pExt(const clap_plugin_t*, const char* id)
{
    if (!std::strcmp(id, CLAP_EXT_GUI)) return &kGui;
    if (!std::strcmp(id, CLAP_EXT_REMOTE_CONTROLS)) return &kRemote;
    if (!std::strcmp(id, CLAP_EXT_PARAMS)) return &kParams;
    if (!std::strcmp(id, CLAP_EXT_STATE)) return &kState;
    if (!std::strcmp(id, CLAP_EXT_AUDIO_PORTS)) return &kAudioPorts;
    if (!std::strcmp(id, CLAP_EXT_NOTE_PORTS)) return &kNotePorts;
#ifdef SIXTEEN04_HAS_VST3_EXT
    if (!std::strcmp(id, CLAP_PLUGIN_AS_VST3)) return &kAsVst3;
#endif
    return nullptr;
}
void pMain(const clap_plugin_t* p)
{
    Plug* s = Plug::of(p);
    const int prog = s->pendingProgram.exchange(-1);
    if (prog >= 0) s->applyProgram(prog);
    if (s->pendingRemote.exchange(false) && s->hostRemote)
    {   // the editor moved to another tab: its Q-Links become the first remote-control page
        s->hostRemote->changed(s->host);
        if (s->hostRemote->suggest_page) s->hostRemote->suggest_page(s->host, 1000);
    }
}

// ---- factory / entry ----------------------------------------------------------------------------------------------
uint32_t fCount(const clap_plugin_factory_t*) { return 1; }
const clap_plugin_descriptor_t* fDesc(const clap_plugin_factory_t*, uint32_t i) { return i == 0 ? &kDesc : nullptr; }
const clap_plugin_t* fCreate(const clap_plugin_factory_t*, const clap_host_t* host, const char* id)
{
    if (!clap_version_is_compatible(host->clap_version) || std::strcmp(id, kDesc.id)) return nullptr;
    Plug* s = new Plug();
    s->host = host;
    s->plugin = { &kDesc, s, pInit, pDestroy, pActivate, pDeactivate, pStart, pStop, pReset, pProcess, pExt, pMain };
    return &s->plugin;
}
const clap_plugin_factory_t kFactory = { fCount, fDesc, fCreate };

bool eInit(const char*) { return true; }
void eDeinit() {}
const void* eFactory(const char* id) { return !std::strcmp(id, CLAP_PLUGIN_FACTORY_ID) ? &kFactory : nullptr; }

} // namespace

bool sixteen04_clap_init(const char* path) { return eInit(path); }
void sixteen04_clap_deinit(void) { eDeinit(); }
const void* sixteen04_clap_get_factory(const char* id) { return eFactory(id); }

#ifndef SIXTEEN04_NO_CLAP_EXPORT
extern "C" CLAP_EXPORT const clap_plugin_entry_t clap_entry = { CLAP_VERSION_INIT, eInit, eDeinit, eFactory };
#endif
