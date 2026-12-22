// portnotice_test.cpp - MIDI OUT (0.4.0): off by default on the MPC, on on the desktop. On the MPC, switching it on shows
// the PORT NOTICE until GOT IT; after that it stays hidden on this MPC (a flag file), also for other instances and when
// a project puts "shown" back. The desktop never shows it.
#include <unistd.h>
#include <cstdlib>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <dlfcn.h>
#define private public
#define protected public
#include "Sixteen04.cpp"
using P = Sixteen04;
static int fails = 0, cases = 0;
#define CHECK(c, ...) do { ++cases; if (!(c)) { ++fails; std::printf("FAIL: "); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

// the worker polls every 8 ms: wait up to 1 s for the notice to reach `want`
static bool settles(P& p, int want)
{
    for (int k = 0; k < 125; ++k) { if (p.getInt(P::kPortNotice) == want) return true; std::this_thread::sleep_for(std::chrono::milliseconds(8)); }
    return p.getInt(P::kPortNotice) == want;
}
static void hostSet(P& p, int i, float v) { p.set(i, v); p.parameterChanged(i, v); }

int main()
{
    // Work in a temporary folder, never the real plugin folder: a run that stops early would leave the flag
    // behind there and an install would carry it to the MPC (the notice would then never show).
    char tmpl[] = "/tmp/sixteen04-portnotice-XXXXXX";
    const char* tmp = mkdtemp(tmpl);
    if (!tmp) { std::printf("FAIL: mkdtemp\n"); return 1; }
    setenv("MPC_PLUGIN_FOLDER", tmp, 1);                     // read by mpc::pluginFolder() on its first call
    const std::string flag = mpc::pluginFolder() + "/port-notice-seen.txt";
    if (mpc::pluginFolder() != tmp) { std::printf("FAIL: plugin folder is %s, not the temp folder\n", mpc::pluginFolder().c_str()); return 1; }
    std::remove(flag.c_str());
#ifdef SIXTEEN04_DESKTOP
    {
        P p; p.prepare(44100.0, 256);
        CHECK(p.getBool(P::kPort), "desktop: MIDI OUT should default to on");
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        CHECK(p.getInt(P::kPortNotice) == 0, "desktop: the notice must never show");
        p.setProgram(0);
        CHECK(p.getBool(P::kPort), "desktop: Init preset should keep MIDI OUT on");
    }
#else
    {
        P p; p.prepare(44100.0, 256);
        CHECK(!p.getBool(P::kPort), "MPC: MIDI OUT should default to off");
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        CHECK(p.getInt(P::kPortNotice) == 0, "MPC: notice shown with MIDI OUT off");
        hostSet(p, P::kPort, 1.0f);
        CHECK(settles(p, 1), "MPC: MIDI OUT on did not show the notice");
        hostSet(p, P::kPort, 0.0f);
        CHECK(settles(p, 0), "MPC: MIDI OUT off did not hide the notice");
        hostSet(p, P::kPort, 1.0f);
        CHECK(settles(p, 1), "MPC: MIDI OUT on again did not show the notice again (not dismissed yet)");
        hostSet(p, P::kPortNotice, 2.0f);                     // GOT IT
        CHECK(settles(p, 0), "MPC: GOT IT did not hide the notice");
        FILE* f = std::fopen(flag.c_str(), "r");
        CHECK(f != nullptr, "MPC: GOT IT did not write %s", flag.c_str());
        if (f) std::fclose(f);
        hostSet(p, P::kPort, 0.0f); std::this_thread::sleep_for(std::chrono::milliseconds(50));
        hostSet(p, P::kPort, 1.0f); std::this_thread::sleep_for(std::chrono::milliseconds(100));
        CHECK(p.getInt(P::kPortNotice) == 0, "MPC: notice came back after GOT IT");
        hostSet(p, P::kPortNotice, 1.0f);                     // a project saved while it showed
        CHECK(settles(p, 0), "MPC: a state with the notice shown was not corrected");
        P q; q.prepare(44100.0, 256);                          // a second instance
        hostSet(q, P::kPort, 1.0f); std::this_thread::sleep_for(std::chrono::milliseconds(100));
        CHECK(q.getInt(P::kPortNotice) == 0, "MPC: another instance shows the notice after GOT IT");
        p.setProgram(0);
        CHECK(!p.getBool(P::kPort), "MPC: Init preset should have MIDI OUT off");
    }
    std::remove(flag.c_str());
#endif
    std::remove(flag.c_str()); rmdir(tmp);
    std::printf("%d cases, %d failed\n", cases, fails);
    return fails ? 1 : 0;
}
