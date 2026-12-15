// alsa_seq.h - minimal ALSA sequencer output/input port, libasound loaded at run time.
//
// The MPC host discards a plugin's VST MIDI output. Instead the plugin opens its own ALSA
// sequencer client; MPC OS notices the new port, mirrors it ("<client> <port>") and subscribes,
// so any track can pick it as a MIDI input. Verified on a stock Live III (MPC 3.10.1.12,
// 2026-12-04, "1601 Probe").
//
// libasound is dlopen()ed (the SDK validator allows only libc/libm/libdl/libpthread links).
// Declarations are hand-written: snd_seq_event_t is the kernel's 28-byte struct snd_seq_event.
#pragma once
#include <cstring>
#include <string>

#if defined(_WIN32)
namespace alsa {
class OutPort
{
public:
    bool open(const char*, const char*) { status_ = "unsupported on win32"; return false; }
    void close() {}
    bool ok() const { return false; }
    const std::string& status() const { return status_; }
    void note(bool, int, int, int) {}
private:
    std::string status_ = "closed";
};
} // namespace alsa
#else
#include <dlfcn.h>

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

enum { EV_NOTEON = 6, EV_NOTEOFF = 7, EV_CONTROLLER = 10 };
enum { QUEUE_DIRECT = 253, ADDR_SUBSCRIBERS = 254, ADDR_UNKNOWN = 253 };
enum { CAP_READ = 1 << 0, CAP_WRITE = 1 << 1, CAP_SUBS_READ = 1 << 5, CAP_SUBS_WRITE = 1 << 6 };
enum { TYPE_MIDI_GENERIC = 1 << 1, TYPE_APPLICATION = 1 << 20 };
enum { OPEN_DUPLEX = 3, NONBLOCK = 1 };

// One client with one output port. open() from the constructor or prepare(), never process().
class OutPort
{
public:
    ~OutPort() { close(); }

    bool open(const char* clientName, const char* portName)
    {
        if (seq_) return true;
        if (!lib_)
        {
            const char* names[] = { "libasound.so.2", "libasound.so" };
            for (const char* n : names) { lib_ = dlopen(n, RTLD_NOW | RTLD_LOCAL); if (lib_) break; }
            if (!lib_) { status_ = "no libasound"; return false; }
            sym(open_, "snd_seq_open"); sym(close_, "snd_seq_close");
            sym(setName_, "snd_seq_set_client_name"); sym(createPort_, "snd_seq_create_simple_port");
            sym(output_, "snd_seq_event_output_direct");
            if (!open_ || !close_ || !setName_ || !createPort_ || !output_) { status_ = "libasound symbols missing"; return false; }
        }
        if (open_(&seq_, "default", OPEN_DUPLEX, NONBLOCK) < 0) { seq_ = nullptr; status_ = "seq open failed"; return false; }
        setName_(seq_, clientName);
        port_ = createPort_(seq_, portName, CAP_READ | CAP_SUBS_READ, TYPE_MIDI_GENERIC | TYPE_APPLICATION);
        if (port_ < 0) { close(); status_ = "port create failed"; return false; }
        status_ = "ok";
        return true;
    }

    void close() { if (seq_ && close_) close_(seq_); seq_ = nullptr; }
    bool ok() const { return seq_ != nullptr; }
    const std::string& status() const { return status_; }

    // Real-time safe enough: one direct write() syscall, no allocation.
    void note(bool on, int channel, int note, int velocity)
    {
        if (!seq_) return;
        Event ev; std::memset(&ev, 0, sizeof ev);
        ev.type = on ? EV_NOTEON : EV_NOTEOFF;
        ev.queue = QUEUE_DIRECT;
        ev.source.port = (unsigned char)port_;
        ev.dest.client = ADDR_SUBSCRIBERS;
        ev.dest.port = ADDR_UNKNOWN;
        ev.data.note.channel = (unsigned char)(channel & 15);
        ev.data.note.note = (unsigned char)(note & 127);
        ev.data.note.velocity = (unsigned char)(on ? (velocity & 127) : 0);
        output_(seq_, &ev);
    }

private:
    template <typename F> void sym(F& f, const char* name) { f = reinterpret_cast<F>(dlsym(lib_, name)); }

    void* lib_ = nullptr;
    void* seq_ = nullptr;
    int port_ = -1;
    std::string status_ = "closed";
    int  (*open_)(void**, const char*, int, int) = nullptr;
    int  (*close_)(void*) = nullptr;
    int  (*setName_)(void*, const char*) = nullptr;
    int  (*createPort_)(void*, const char*, unsigned, unsigned) = nullptr;
    int  (*output_)(void*, Event*) = nullptr;
};

} // namespace alsa
#endif
