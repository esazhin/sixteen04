// 1601 Probe - throwaway feasibility probe for the Sixteen01 sequencer plugin.
//
// Questions it answers on a STOCK MPC (official SDK, no root):
//   1. Can a plugin load libasound (dlopen) and open its own ALSA sequencer client?
//   2. Does MPC notice the plugin's "MIDI Out" port and subscribe to it (Subs > 0)?
//      Can another track then pick it as MIDI input and play the probe's notes?
//   3. Does a MIDI track's MIDI OUTPUT routed to the probe's "MIDI In" port arrive (Recv)?
//   4. What other ALSA clients are visible (MPC itself, APC64, ...)?
//   5. Do live value texts on the plugin's page refresh while it runs?
//
// Signal flow: every beat (from the host transport, or free-running at 120 BPM) the probe
// sends note-on/off to its own ALSA port AND plays a short internal beep. Notes arriving from
// the track (normal instrument MIDI) or on the ALSA "MIDI In" port also beep.
//
// Everything found is shown on the page (INFO/CLIENTS) and written to
// <plugin folder>/probe-report.txt by a helper thread (never from process()).

#include "mpc_plugin.h"

#include <dlfcn.h>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// ---------------------------------------------------------------------------
// Minimal hand-written libasound declarations (resolved at run time via dlsym).
// Layout of snd_seq_event_t is the kernel's struct snd_seq_event (28 bytes).
// ---------------------------------------------------------------------------
namespace alsa {
struct Addr { unsigned char client, port; };
struct Event
{
    unsigned char type, flags, tag, queue;
    unsigned int  time[2];
    Addr source, dest;
    union {
        struct { unsigned char channel, note, velocity, off_velocity; unsigned int duration; } note;
        struct { unsigned char channel, unused[3]; unsigned int param; int value; } ctrl;
        unsigned char raw8[12];
    } data;
};
static_assert(sizeof(Event) == 28, "snd_seq_event layout");

enum { EV_NOTEON = 6, EV_NOTEOFF = 7, EV_CONTROLLER = 10, EV_PGMCHANGE = 11, EV_PITCHBEND = 13,
       EV_PORT_SUBSCRIBED = 66, EV_PORT_UNSUBSCRIBED = 67 };
enum { QUEUE_DIRECT = 253, ADDR_SUBSCRIBERS = 254, ADDR_UNKNOWN = 253 };
enum { CAP_READ = 1 << 0, CAP_WRITE = 1 << 1, CAP_SUBS_READ = 1 << 5, CAP_SUBS_WRITE = 1 << 6 };
enum { TYPE_MIDI_GENERIC = 1 << 1, TYPE_APPLICATION = 1 << 20 };
enum { OPEN_DUPLEX = 3, NONBLOCK = 1 };

struct Api
{
    void* lib = nullptr;
    int  (*open)(void**, const char*, int, int) = nullptr;
    int  (*close)(void*) = nullptr;
    int  (*set_client_name)(void*, const char*) = nullptr;
    int  (*client_id)(void*) = nullptr;
    int  (*create_simple_port)(void*, const char*, unsigned, unsigned) = nullptr;
    int  (*event_output_direct)(void*, Event*) = nullptr;
    int  (*event_input)(void*, Event**) = nullptr;
    int  (*client_info_malloc)(void**) = nullptr;
    void (*client_info_free)(void*) = nullptr;
    void (*client_info_set_client)(void*, int) = nullptr;
    int  (*client_info_get_client)(const void*) = nullptr;
    const char* (*client_info_get_name)(void*) = nullptr;
    int  (*query_next_client)(void*, void*) = nullptr;
    int  (*port_info_malloc)(void**) = nullptr;
    void (*port_info_free)(void*) = nullptr;
    void (*port_info_set_client)(void*, int) = nullptr;
    void (*port_info_set_port)(void*, int) = nullptr;
    int  (*port_info_get_port)(const void*) = nullptr;
    const char* (*port_info_get_name)(const void*) = nullptr;
    unsigned (*port_info_get_capability)(const void*) = nullptr;
    int  (*port_info_get_read_use)(const void*) = nullptr;
    int  (*port_info_get_write_use)(const void*) = nullptr;
    int  (*query_next_port)(void*, void*) = nullptr;
    int  (*get_any_port_info)(void*, int, int, void*) = nullptr;
    int  (*query_subscribe_malloc)(void**) = nullptr;
    void (*query_subscribe_free)(void*) = nullptr;
    void (*query_subscribe_set_root)(void*, const Addr*) = nullptr;
    void (*query_subscribe_set_type)(void*, int) = nullptr;
    void (*query_subscribe_set_index)(void*, int) = nullptr;
    const Addr* (*query_subscribe_get_addr)(const void*) = nullptr;
    int  (*query_port_subscribers)(void*, void*) = nullptr;
    const char* (*strerror)(int) = nullptr;

    std::string missing;   // first symbol that could not be resolved

    template <typename F> void sym(F& f, const char* name)
    {
        f = reinterpret_cast<F>(dlsym(lib, name));
        if (!f && missing.empty()) missing = name;
    }

    bool load(std::string& why)
    {
        const char* names[] = { "libasound.so.2", "libasound.so" };
        for (const char* n : names) { lib = dlopen(n, RTLD_NOW | RTLD_LOCAL); if (lib) break; }
        if (!lib) { const char* e = dlerror(); why = std::string("dlopen: ") + (e ? e : "?"); return false; }
        sym(open, "snd_seq_open");                 sym(close, "snd_seq_close");
        sym(set_client_name, "snd_seq_set_client_name"); sym(client_id, "snd_seq_client_id");
        sym(create_simple_port, "snd_seq_create_simple_port");
        sym(event_output_direct, "snd_seq_event_output_direct");
        sym(event_input, "snd_seq_event_input");
        sym(client_info_malloc, "snd_seq_client_info_malloc"); sym(client_info_free, "snd_seq_client_info_free");
        sym(client_info_set_client, "snd_seq_client_info_set_client");
        sym(client_info_get_client, "snd_seq_client_info_get_client");
        sym(client_info_get_name, "snd_seq_client_info_get_name");
        sym(query_next_client, "snd_seq_query_next_client");
        sym(port_info_malloc, "snd_seq_port_info_malloc"); sym(port_info_free, "snd_seq_port_info_free");
        sym(port_info_set_client, "snd_seq_port_info_set_client");
        sym(port_info_set_port, "snd_seq_port_info_set_port");
        sym(port_info_get_port, "snd_seq_port_info_get_port");
        sym(port_info_get_name, "snd_seq_port_info_get_name");
        sym(port_info_get_capability, "snd_seq_port_info_get_capability");
        sym(port_info_get_read_use, "snd_seq_port_info_get_read_use");
        sym(port_info_get_write_use, "snd_seq_port_info_get_write_use");
        sym(query_next_port, "snd_seq_query_next_port");
        sym(get_any_port_info, "snd_seq_get_any_port_info");
        sym(query_subscribe_malloc, "snd_seq_query_subscribe_malloc");
        sym(query_subscribe_free, "snd_seq_query_subscribe_free");
        sym(query_subscribe_set_root, "snd_seq_query_subscribe_set_root");
        sym(query_subscribe_set_type, "snd_seq_query_subscribe_set_type");
        sym(query_subscribe_set_index, "snd_seq_query_subscribe_set_index");
        sym(query_subscribe_get_addr, "snd_seq_query_subscribe_get_addr");
        sym(query_port_subscribers, "snd_seq_query_port_subscribers");
        sym(strerror, "snd_strerror");
        if (!missing.empty()) { why = "missing symbol " + missing; return false; }
        return true;
    }
};
} // namespace alsa

// ---------------------------------------------------------------------------

class Plugin1601Probe : public mpc::Plugin
{
public:
    enum P { kVolume, kMode, kBeep, kSend, kNote, kRescan,
             kStatus, kSubs, kSent, kRecv, kXport, kHost,
             kCl1, kCl2, kCl3, kCl4, kCl5, kCl6, kCl7, kCl8, kCl9, kCl10, kCl11, kCl12,
             kNumParams };
    static const int kNumClientLines = 12;

    Plugin1601Probe() : mpc::Plugin(makeInfo())
    {
        addParam(mpc::floatParam("volume", "Volume", 0.0f, 1.0f, 0.5f));
        addParam(mpc::choiceParam("mode", "Clock", { "Transport", "Free 120" }, 0));
        addParam(mpc::boolParam("beep", "Beep", true));
        addParam(mpc::boolParam("send", "Send", true));
        addParam(mpc::intParam("note", "Note", 36, 84, 60));
        addParam(mpc::boolParam("rescan", "Rescan", false));
        const char* info[] = { "ALSA", "Subs", "Sent", "Recv", "Xport", "Host" };
        const char* ids[]  = { "i_alsa", "i_subs", "i_sent", "i_recv", "i_xport", "i_host" };
        for (int i = 0; i < 6; ++i) { mpc::Param p = mpc::intParam(ids[i], info[i], 0, 1, 0); p.automatable = false; addParam(p); }
        for (int i = 0; i < kNumClientLines; ++i)
        {
            char id[16], nm[16]; std::snprintf(id, sizeof id, "i_cl%d", i + 1); std::snprintf(nm, sizeof nm, "Client %d", i + 1);
            mpc::Param p = mpc::intParam(id, nm, 0, 1, 0); p.automatable = false; addParam(p);
        }
        startAlsa();
        worker_ = std::thread([this] { workerLoop(); });
    }

    ~Plugin1601Probe() override
    {
        quit_.store(true);
        if (worker_.joinable()) worker_.join();
        if (seq_ && api_.close) api_.close(seq_);
        if (ctl_ && api_.close) api_.close(ctl_);
    }

    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo i;
        i.name = "1601 Probe";
        i.vendor = "esazhin";
        i.uniqueId = MPC_FOURCC('E','I','O','a');
        i.version = 1000;
        i.isInstrument = true;
        i.numInputs = 0;
        i.numOutputs = 2;
        return i;
    }

    void prepare(double sampleRate, int) override { sr_ = (float)sampleRate; }
    void reset() override { env_ = 0.0f; }

    void parameterChanged(int index, float plain) override
    {
        if (index == kRescan && plain >= 0.5f) rescan_.store(true);
    }

    bool formatValue(int index, float, std::string& out) override
    {
        if (index < kStatus) return false;
        std::lock_guard<std::mutex> lk(textMu_);
        switch (index)
        {
            case kStatus: out = status_; return true;
            case kSubs:   out = subsText_; return true;
            case kSent:   { char b[32]; std::snprintf(b, sizeof b, "%u", sent_.load()); out = b; return true; }
            case kRecv:   { char b[48]; unsigned l = lastIn_.load();
                            std::snprintf(b, sizeof b, "%u last %02X %u", recv_.load(), (l >> 8) & 0xFF, l & 0xFF); out = b; return true; }
            case kXport:  out = xportText_; return true;
            case kHost:   out = hostText_; return true;
            default:
            {
                int line = index - kCl1;
                out = line < (int)clientLines_.size() ? clientLines_[(size_t)line] : "-";
                return true;
            }
        }
    }

    void process(mpc::ProcessContext& ctx) override
    {
        const int n = ctx.numFrames;
        const mpc::Transport& t = ctx.transport;
        xPlaying_.store(t.playing); xBpm_.store((float)t.bpm); xPpq_.store(t.ppqPos); xValid_.store(t.valid);

        // Notes from the track (normal instrument MIDI) beep at their pitch.
        for (int i = 0; i < ctx.numMidiEvents; ++i)
            if (ctx.midi[i].isNoteOn()) { trigger((float)ctx.midi[i].note()); hostIn_.fetch_add(1); }

        // Notes on our ALSA "MIDI In" port (non-blocking read, a few per block).
        if (seq_)
        {
            for (int k = 0; k < 32; ++k)
            {
                alsa::Event* ev = nullptr;
                int r = api_.event_input(seq_, &ev);
                if (r < 0 || ev == nullptr) break;
                recv_.fetch_add(1);
                lastIn_.store(((unsigned)ev->type << 8) | ev->data.note.note);
                if (ev->type == alsa::EV_NOTEON && ev->data.note.velocity > 0) trigger((float)ev->data.note.note);
            }
        }

        // Beat clock: one note per beat, gate = half a beat.
        const bool free = getInt(kMode) == 1;
        const double bpm = free ? 120.0 : t.bpm;
        const double blk = (double)n * bpm / (60.0 * (double)sr_);
        double ppq;
        bool running;
        if (free) { ppq = freePpq_; freePpq_ += blk; running = true; }
        else      { ppq = t.ppqPos; running = t.valid && t.playing; }

        if (running)
        {
            double beatAhead = std::floor(ppq + blk);     // a boundary inside this block?
            if (beatAhead > ppq - 1e-9 && (long long)beatAhead != lastBeat_ && beatAhead >= ppq - 1e-6)
            {
                lastBeat_ = (long long)beatAhead;
                if (noteOn_) sendNote(false);
                sendNote(true);
                if (getBool(kBeep)) trigger((float)getInt(kNote));
            }
            else if (noteOn_ && (ppq - std::floor(ppq)) >= 0.5) sendNote(false);
        }
        else
        {
            if (noteOn_) sendNote(false);
            lastBeat_ = -1000000;
            if (!free) freePpq_ = 0.0;
        }

        // Beep voice: sine with exponential decay.
        const float vol = get(kVolume);
        const float decay = std::exp(-1.0f / (0.12f * sr_));
        float* L = ctx.outputs[0];
        float* R = ctx.numOutputs > 1 ? ctx.outputs[1] : nullptr;
        for (int i = 0; i < n; ++i)
        {
            float s = std::sin(phase_) * env_ * vol;
            phase_ += inc_; if (phase_ > 6.2831853f) phase_ -= 6.2831853f;
            env_ *= decay;
            L[i] = s; if (R) R[i] = s;
        }
    }

private:
    void trigger(float note)
    {
        inc_ = 6.2831853f * mpc::noteToHz(note) / sr_;
        env_ = 1.0f;
    }

    void sendNote(bool on)
    {
        noteOn_ = on;
        if (!seq_ || !getBool(kSend)) return;
        alsa::Event ev; std::memset(&ev, 0, sizeof ev);
        ev.type = on ? alsa::EV_NOTEON : alsa::EV_NOTEOFF;
        ev.queue = alsa::QUEUE_DIRECT;
        ev.source.port = (unsigned char)outPort_;
        ev.dest.client = alsa::ADDR_SUBSCRIBERS;
        ev.dest.port = alsa::ADDR_UNKNOWN;
        ev.data.note.channel = 0;
        ev.data.note.note = (unsigned char)(on ? (sentNote_ = getInt(kNote)) : sentNote_);
        ev.data.note.velocity = on ? 100 : 0;
        int r = api_.event_output_direct(seq_, &ev);
        if (r >= 0) { if (on) sent_.fetch_add(1); } else lastSendErr_.store(r);
    }

    void startAlsa()
    {
        std::string why;
        if (!api_.load(why)) { setStatus("FAIL " + why); return; }
        int r = api_.open(&seq_, "default", alsa::OPEN_DUPLEX, alsa::NONBLOCK);
        if (r < 0) { seq_ = nullptr; setStatus(std::string("FAIL open: ") + api_.strerror(r)); return; }
        api_.set_client_name(seq_, "1601 Probe");
        clientId_ = api_.client_id(seq_);
        outPort_ = api_.create_simple_port(seq_, "MIDI Out", alsa::CAP_READ | alsa::CAP_SUBS_READ,
                                           alsa::TYPE_MIDI_GENERIC | alsa::TYPE_APPLICATION);
        inPort_ = api_.create_simple_port(seq_, "MIDI In", alsa::CAP_WRITE | alsa::CAP_SUBS_WRITE,
                                          alsa::TYPE_MIDI_GENERIC | alsa::TYPE_APPLICATION);
        // A second, port-less client for the worker's queries, so the audio thread owns seq_ alone.
        if (api_.open(&ctl_, "default", alsa::OPEN_DUPLEX, alsa::NONBLOCK) < 0) ctl_ = nullptr;
        else api_.set_client_name(ctl_, "1601 Probe ctl");
        char b[96];
        std::snprintf(b, sizeof b, "OK c%d out%d in%d", clientId_, outPort_, inPort_);
        setStatus(b);
    }

    void setStatus(const std::string& s) { std::lock_guard<std::mutex> lk(textMu_); status_ = s; }

    // Who reads from our MIDI Out (should become the MPC's own client).
    std::string subscribers()
    {
        if (!ctl_ || outPort_ < 0) return "n/a";
        std::string s;
        void* pi = nullptr; api_.port_info_malloc(&pi);
        int readUse = -1, writeUse = -1;
        if (api_.get_any_port_info(ctl_, clientId_, outPort_, pi) >= 0) readUse = api_.port_info_get_read_use(pi);
        if (api_.get_any_port_info(ctl_, clientId_, inPort_, pi) >= 0) writeUse = api_.port_info_get_write_use(pi);
        api_.port_info_free(pi);
        char b[64]; std::snprintf(b, sizeof b, "out:%d in:%d", readUse, writeUse); s = b;
        void* q = nullptr; api_.query_subscribe_malloc(&q);
        alsa::Addr root{ (unsigned char)clientId_, (unsigned char)outPort_ };
        api_.query_subscribe_set_root(q, &root);
        api_.query_subscribe_set_type(q, 0 /* READ: who reads from us */);
        for (int i = 0; i < 8; ++i)
        {
            api_.query_subscribe_set_index(q, i);
            if (api_.query_port_subscribers(ctl_, q) < 0) break;
            const alsa::Addr* a = api_.query_subscribe_get_addr(q);
            std::snprintf(b, sizeof b, " >%d:%d", a->client, a->port); s += b;
        }
        api_.query_subscribe_free(q);
        return s;
    }

    // Every client and port on the system.
    std::vector<std::string> scanClients(std::string& full)
    {
        std::vector<std::string> lines;
        if (!ctl_) return lines;
        void* ci = nullptr; void* pi = nullptr;
        api_.client_info_malloc(&ci); api_.port_info_malloc(&pi);
        api_.client_info_set_client(ci, -1);
        while (api_.query_next_client(ctl_, ci) >= 0)
        {
            int c = api_.client_info_get_client(ci);
            std::string line = std::to_string(c) + " " + api_.client_info_get_name(ci);
            full += "client " + std::to_string(c) + " '" + api_.client_info_get_name(ci) + "'\n";
            int nports = 0;
            api_.port_info_set_client(pi, c);
            api_.port_info_set_port(pi, -1);
            while (api_.query_next_port(ctl_, pi) >= 0)
            {
                unsigned cap = api_.port_info_get_capability(pi);
                char b[200];
                std::snprintf(b, sizeof b, "  %d:%d '%s' cap=0x%x%s%s rd=%d wr=%d\n", c, api_.port_info_get_port(pi),
                              api_.port_info_get_name(pi), cap, (cap & alsa::CAP_READ) ? " R" : "",
                              (cap & alsa::CAP_WRITE) ? " W" : "", api_.port_info_get_read_use(pi), api_.port_info_get_write_use(pi));
                full += b;
                ++nports;
            }
            line += " (" + std::to_string(nports) + "p)";
            lines.push_back(line);
        }
        api_.client_info_free(ci); api_.port_info_free(pi);
        return lines;
    }

    void workerLoop()
    {
        const std::string reportPath = mpc::pluginFolder().empty() ? std::string() : mpc::pluginFolder() + "/probe-report.txt";
        int tick = 0;
        std::string lastReport;
        while (!quit_.load())
        {
            bool doScan = (tick % 5 == 0) || rescan_.exchange(false);
            std::string subs = subscribers();
            char xb[96], hb[64];
            std::snprintf(xb, sizeof xb, "%s%s %.1f q%.2f", xValid_.load() ? "" : "nv ",
                          xPlaying_.load() ? "PLAY" : "stop", xBpm_.load(), xPpq_.load());
            std::snprintf(hb, sizeof hb, "trk notes %u err %d", hostIn_.load(), lastSendErr_.load());
            std::string full;
            std::vector<std::string> lines;
            if (doScan) lines = scanClients(full);
            {
                std::lock_guard<std::mutex> lk(textMu_);
                subsText_ = subs; xportText_ = xb; hostText_ = hb;
                if (doScan) clientLines_ = lines;
            }
            if (doScan && !reportPath.empty())
            {
                std::string rep;
                { std::lock_guard<std::mutex> lk(textMu_);
                  rep = "status: " + status_ + "\nsubs: " + subsText_ + "\nsent: " + std::to_string(sent_.load()) +
                        "\nrecv: " + std::to_string(recv_.load()) + "\nxport: " + xportText_ + "\nhost: " + hostText_ + "\n"; }
                rep += "folder: " + mpc::pluginFolder() + "\n\n" + full;
                if (rep != lastReport)
                {
                    if (FILE* f = std::fopen(reportPath.c_str(), "w")) { std::fputs(rep.c_str(), f); std::fclose(f); lastReport = rep; }
                }
            }
            requestDisplayUpdate();
            for (int i = 0; i < 10 && !quit_.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
            ++tick;
        }
    }

    alsa::Api api_;
    void* seq_ = nullptr;   // audio thread: our ports, send + receive
    void* ctl_ = nullptr;   // worker thread: queries only
    int clientId_ = -1, outPort_ = -1, inPort_ = -1;

    std::thread worker_;
    std::atomic<bool> quit_{ false }, rescan_{ false };
    std::atomic<unsigned> sent_{ 0 }, recv_{ 0 }, lastIn_{ 0 }, hostIn_{ 0 };
    std::atomic<int> lastSendErr_{ 0 };
    std::atomic<bool> xPlaying_{ false }, xValid_{ false };
    std::atomic<float> xBpm_{ 0.0f };
    std::atomic<double> xPpq_{ 0.0 };

    std::mutex textMu_;
    std::string status_ = "starting", subsText_ = "-", xportText_ = "-", hostText_ = "-";
    std::vector<std::string> clientLines_;

    float sr_ = 44100.0f, phase_ = 0.0f, inc_ = 0.0f, env_ = 0.0f;
    double freePpq_ = 0.0;
    long long lastBeat_ = -1000000;
    bool noteOn_ = false;
    int sentNote_ = 60;
};

MPC_PLUGIN_ENTRY(Plugin1601Probe)
