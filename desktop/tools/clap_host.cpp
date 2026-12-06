// clap_host.cpp - a tiny CLAP host for testing Sixteen04.clap without a DAW: loads it, lists its ports and
// parameter count, picks a preset (by name), optionally sets parameters, plays the transport and writes a WAV of
// the main output; checks the state round trip.
//   clap_host <plugin.clap> <preset> <out.wav> [seconds=20] [bpm=138] [param-name=value ...]
//   param value: a number (plain for switches / choices, the shown value for others via text_to_value) or a choice name
#include <clap/clap.h>
#include <clap/ext/remote-controls.h>
#include <dlfcn.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

static bool g_callback = false;
static const void* hostExt(const clap_host_t*, const char* id)
{
    static const clap_host_params_t params = { [](const clap_host_t*, clap_param_rescan_flags) {}, [](const clap_host_t*, clap_id, clap_param_clear_flags) {},
                                               [](const clap_host_t*) {} };
    return !std::strcmp(id, CLAP_EXT_PARAMS) ? &params : nullptr;
}
static clap_host_t g_host = { CLAP_VERSION_INIT, nullptr, "clap_host test", "sixteen04", "", "0.1", hostExt,
                              [](const clap_host_t*) {}, [](const clap_host_t*) {}, [](const clap_host_t*) { g_callback = true; } };

struct Events { std::vector<std::vector<uint8_t>> ev; };
static uint32_t evSize(const clap_input_events_t* l) { return (uint32_t)static_cast<Events*>(l->ctx)->ev.size(); }
static const clap_event_header_t* evGet(const clap_input_events_t* l, uint32_t i) { return reinterpret_cast<const clap_event_header_t*>(static_cast<Events*>(l->ctx)->ev[i].data()); }
static int g_notesOut = 0;
static double g_blockSec = 0.0, g_sr = 44100.0, g_firstNote[16];   // NOTES=1: when each channel's first note left
static bool outPush(const clap_output_events_t*, const clap_event_header_t* h)
{
    if (h->type != CLAP_EVENT_NOTE_ON) return true;
    ++g_notesOut;
    const auto* e = reinterpret_cast<const clap_event_note_t*>(h);
    if (e->channel >= 0 && e->channel < 16 && g_firstNote[e->channel] < 0) g_firstNote[e->channel] = g_blockSec + h->time / g_sr;
    if (std::getenv("NOTELOG")) std::printf("note %.4f ch %d key %d\n", g_blockSec + h->time / g_sr, e->channel + 1, e->key);
    return true;
}

struct Buf { std::vector<uint8_t> d; size_t pos = 0; };
static int64_t osWrite(const clap_ostream_t* s, const void* b, uint64_t n) { auto* x = static_cast<Buf*>(s->ctx); x->d.insert(x->d.end(), (const uint8_t*)b, (const uint8_t*)b + n); return (int64_t)n; }
static int64_t isRead(const clap_istream_t* s, void* b, uint64_t n) { auto* x = static_cast<Buf*>(s->ctx); size_t k = std::min<size_t>(n, x->d.size() - x->pos); std::memcpy(b, x->d.data() + x->pos, k); x->pos += k; return (int64_t)k; }

int main(int argc, char** argv)
{
    if (argc < 4) { std::fprintf(stderr, "usage: clap_host plugin.clap preset out.wav [seconds] [bpm] [name=value ...]\n"); return 2; }
    const double secs = argc > 4 ? std::atof(argv[4]) : 20.0, bpm = argc > 5 ? std::atof(argv[5]) : 138.0;
    void* lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!lib) { std::fprintf(stderr, "dlopen: %s\n", dlerror()); return 1; }
    auto* entry = static_cast<const clap_plugin_entry_t*>(dlsym(lib, "clap_entry"));
    if (!entry || !entry->init(argv[1])) { std::fprintf(stderr, "no clap_entry\n"); return 1; }
    auto* fac = static_cast<const clap_plugin_factory_t*>(entry->get_factory(CLAP_PLUGIN_FACTORY_ID));
    const clap_plugin_descriptor_t* d = fac->get_plugin_descriptor(fac, 0);
    std::printf("plugin: %s (%s) v%s\n", d->name, d->id, d->version);
    const clap_plugin_t* p = fac->create_plugin(fac, &g_host, d->id);
    if (!p || !p->init(p)) { std::fprintf(stderr, "create/init failed\n"); return 1; }
    auto* params = static_cast<const clap_plugin_params_t*>(p->get_extension(p, CLAP_EXT_PARAMS));
    auto* state = static_cast<const clap_plugin_state_t*>(p->get_extension(p, CLAP_EXT_STATE));
    auto* aports = static_cast<const clap_plugin_audio_ports_t*>(p->get_extension(p, CLAP_EXT_AUDIO_PORTS));
    auto* nports = static_cast<const clap_plugin_note_ports_t*>(p->get_extension(p, CLAP_EXT_NOTE_PORTS));
    if (!params || !state || !aports || !nports) { std::fprintf(stderr, "missing extension\n"); return 1; }
    const uint32_t np = params->count(p), nOut = aports->count(p, false);
    int visible = 0; clap_id presetId = CLAP_INVALID_ID;
    std::vector<clap_param_info_t> infos(np);
    for (uint32_t i = 0; i < np; ++i)
    {
        params->get_info(p, i, &infos[i]);
        if (!(infos[i].flags & CLAP_PARAM_IS_HIDDEN)) ++visible;
        if (!std::strcmp(infos[i].name, "Preset")) presetId = infos[i].id;
    }
    if (auto* rc = static_cast<const clap_plugin_remote_controls_t*>(p->get_extension(p, CLAP_EXT_REMOTE_CONTROLS)))
    {
        int empty = 0; const uint32_t n = rc->count(p);
        for (uint32_t i = 0; i < n; ++i) { clap_remote_controls_page_t pg; rc->get(p, i, &pg); for (auto id : pg.param_ids) if (id == CLAP_INVALID_ID) { ++empty; if (std::getenv("RC")) std::printf("  empty knob on page %s\n", pg.page_name); } }
        std::printf("remote-control pages: %u (%d empty knobs)\n", n, empty);
    }
    std::printf("params: %u (%d visible), audio outs: %u, note ports in %u / out %u\n", np, visible, nOut, nports->count(p, true), nports->count(p, false));
    // the preset, by name
    double pv = -1; if (!params->text_to_value(p, presetId, argv[2], &pv)) { std::fprintf(stderr, "no preset '%s'\n", argv[2]); return 1; }
    Events in; in.ev.clear();
    auto paramEvent = [&](clap_id id, double v) {
        clap_event_param_value_t e{}; e.header.size = sizeof e; e.header.space_id = CLAP_CORE_EVENT_SPACE_ID; e.header.type = CLAP_EVENT_PARAM_VALUE;
        e.param_id = id; e.note_id = -1; e.port_index = -1; e.channel = -1; e.key = -1; e.value = v;
        std::vector<uint8_t> b(sizeof e); std::memcpy(b.data(), &e, sizeof e); in.ev.push_back(b); };
    paramEvent(presetId, pv);
    clap_input_events_t inl = { &in, evSize, evGet };
    clap_output_events_t outl = { nullptr, outPush };
    params->flush(p, &inl, &outl);
    if (g_callback) { g_callback = false; p->on_main_thread(p); }
    in.ev.clear();
    for (int a = 6; a < argc; ++a)                           // name=value overrides, after the preset
    {
        std::string s = argv[a]; const size_t eq = s.find('='); if (eq == std::string::npos) continue;
        const std::string name = s.substr(0, eq), val = s.substr(eq + 1);
        bool ok = false;
        for (auto& inf : infos)
            if (name == inf.name) { double v; if (params->text_to_value(p, inf.id, val.c_str(), &v)) { paramEvent(inf.id, v); ok = true; } break; }
        std::printf("  set %s = %s%s\n", name.c_str(), val.c_str(), ok ? "" : "  (NOT FOUND)");
    }
    params->flush(p, &inl, &outl); in.ev.clear();
    // state round trip (before playing): save, load, save again - must match
    Buf a, b; clap_ostream_t osa = { &a, osWrite }, osb = { &b, osWrite };
    state->save(p, &osa); clap_istream_t isa = { &a, isRead }; const bool loaded = state->load(p, &isa); state->save(p, &osb);
    std::printf("state: %zu bytes, reload %s, %s\n", a.d.size(), loaded ? "ok" : "FAILED", a.d == b.d ? "identical" : "DIFFERS");
    const int block = std::getenv("BLOCK") ? std::atoi(std::getenv("BLOCK")) : 256;
    const double sr = std::getenv("SR") ? std::atof(std::getenv("SR")) : 44100.0;
    const double start = std::getenv("START") ? std::atof(std::getenv("START")) : 0.0;   // song position (beats) at play
    g_sr = sr; for (double& x : g_firstNote) x = -1.0;
    p->activate(p, sr, 1, block); p->start_processing(p);
    std::vector<std::vector<float>> bufs(2 * nOut, std::vector<float>(block));
    std::vector<float*> ptrs(2 * nOut); for (size_t i = 0; i < ptrs.size(); ++i) ptrs[i] = bufs[i].data();
    std::vector<clap_audio_buffer_t> outs(nOut);
    for (uint32_t k = 0; k < nOut; ++k) { outs[k] = {}; outs[k].data32 = &ptrs[2 * k]; outs[k].channel_count = 2; }
    std::vector<int16_t> pcm; float peak = 0; double e2 = 0; long nS = 0;
    const long blocks = (long)(secs * sr / block);
    for (long bl = 0; bl < blocks; ++bl)
    {
        clap_event_transport_t t{}; t.header.size = sizeof t; t.header.type = CLAP_EVENT_TRANSPORT; t.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
        const bool stopped = std::getenv("STOP") && (double)bl * block / sr >= std::atof(std::getenv("STOP"));   // STOP=<s>: transport stops
        t.flags = CLAP_TRANSPORT_HAS_TEMPO | CLAP_TRANSPORT_HAS_BEATS_TIMELINE | (stopped ? 0 : CLAP_TRANSPORT_IS_PLAYING) | CLAP_TRANSPORT_HAS_TIME_SIGNATURE;
        t.tempo = bpm; const double beats = start + bl * block * bpm / 60.0 / sr;
        g_blockSec = (double)bl * block / sr;
        t.song_pos_beats = (clap_beattime)std::llround(beats * CLAP_BEATTIME_FACTOR); t.bar_start = (clap_beattime)std::llround(std::floor(beats / 4) * 4 * CLAP_BEATTIME_FACTOR);
        t.tsig_num = 4; t.tsig_denom = 4;
        clap_process_t pr{}; pr.steady_time = bl * block; pr.frames_count = block; pr.transport = (stopped && std::getenv("NOTRANSPORT")) ? nullptr : &t;   // NOTRANSPORT=1: none once stopped
        pr.audio_outputs = outs.data(); pr.audio_outputs_count = nOut; pr.in_events = &inl; pr.out_events = &outl;
        p->process(p, &pr);
        for (int i = 0; i < block; ++i) for (int c = 0; c < 2; ++c)
        {
            const float x = bufs[(size_t)c][(size_t)i];
            if (!std::isfinite(x)) { std::fprintf(stderr, "NaN/Inf at block %ld\n", bl); return 1; }
            peak = std::max(peak, std::fabs(x)); e2 += (double)x * x; ++nS;
            if (std::getenv("SECDB")) { static double se = 0; static long sn = 0; se += (double)x * x; if (++sn == (long)(2 * sr)) { std::printf("sec %3ld: %7.1f dB\n", (long)((double)bl * block / sr), 10 * std::log10(se / sn + 1e-30)); se = 0; sn = 0; } }
            pcm.push_back((int16_t)std::lround(std::max(-1.0f, std::min(1.0f, x)) * 32767));
        }
    }
    p->stop_processing(p); p->deactivate(p); p->destroy(p); entry->deinit(); dlclose(lib);
    if (std::getenv("NOTES"))
        for (int c = 0; c < 16; ++c) if (g_firstNote[c] >= 0)
            std::printf("channel %2d: first note at %.4f s (beat %.3f of the song)\n", c + 1, g_firstNote[c], start + g_firstNote[c] * bpm / 60.0);
    FILE* f = std::fopen(argv[3], "wb"); if (!f) return 1;
    const uint32_t data = (uint32_t)(pcm.size() * 2), rate = (uint32_t)sr, br = rate * 4, sz = 36 + data, f16 = 16; const uint16_t fmt = 1, ch = 2, ba = 4, bits = 16;
    std::fwrite("RIFF", 1, 4, f); std::fwrite(&sz, 4, 1, f); std::fwrite("WAVEfmt ", 1, 8, f); std::fwrite(&f16, 4, 1, f);
    std::fwrite(&fmt, 2, 1, f); std::fwrite(&ch, 2, 1, f); std::fwrite(&rate, 4, 1, f); std::fwrite(&br, 4, 1, f); std::fwrite(&ba, 2, 1, f); std::fwrite(&bits, 2, 1, f);
    std::fwrite("data", 1, 4, f); std::fwrite(&data, 4, 1, f); std::fwrite(pcm.data(), 2, pcm.size(), f); std::fclose(f);
    std::printf("%s: %.0f s at %.0f BPM, peak %.2f, rms %.1f dBFS%s, %d sequence notes out\n", argv[3], secs, bpm, peak,
                20 * std::log10(std::sqrt(e2 / std::max(1L, nS)) + 1e-12), peak > 1.0f ? " (CLIPPED)" : "", g_notesOut);
    return 0;
}
