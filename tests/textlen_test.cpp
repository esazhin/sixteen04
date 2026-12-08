// textlen_test.cpp - the MPC shows at most 31 characters of a value text (the SDK copies 31 + NUL): every help /
// status message and every param's display text must fit, or it ends mid-word on the device (2026-12-08).
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <dlfcn.h>
#define private public
#define protected public
#include "Sixteen04.cpp"
using P = Sixteen04;
static int fails = 0;
static void chk(const std::string& t, const char* what)
{ if (t.size() > 31) { if (++fails < 20) std::printf("FAIL %s: %zu chars \"%s\"\n", what, t.size(), t.c_str()); } }
int main()
{
    for (int r = 0; r < kOutRoles; ++r) chk(outRoleName(r) + " picked: tap an IN", "out picked");
    for (int r = 0; r < kInRoles; ++r) chk(inRoleName(r) + " picked: tap an OUT", "in picked");
    for (int a = 0; a < kOutRoles; ++a) for (int b = 0; b < kInRoles; ++b)
    {
        const std::string n = outRoleName(a) + " -> " + inRoleName(b);
        for (const char* how : { " patched", " moved", " replaced", " already", " removed" }) chk(n + how, "cable message");
    }
    P p; p.set(P::kPort, 0.0f);
    for (int j = 0; j < 2 * kJacks; ++j)                    // tap every jack, then every pair, through the real code
    {
        p.set(P::kJackTap, (float)(j + 1)); chk(p.patchMsg_, "tap");
        p.set(P::kRolePick, (float)(j + 1)); chk(p.patchMsg_, "role picker");
        p.set(P::kPatchSel, (float)j); chk(p.infoText(), "info");
    }
    for (int o = 0; o < kJacks; ++o) for (int i = 0; i < kJacks; ++i) { p.connect(o, i); chk(p.patchMsg_, "connect"); }
    for (int pr = 0; pr < p.numPrograms(); ++pr)
    {
        p.setProgram(pr);
        for (int i = 0; i < p.numParams(); ++i) chk(p.displayText(i), p.param(i).name.c_str());
    }
    if (p.tooLong_) { ++fails; std::printf("FAIL %d help messages were cut to 31 characters, e.g. \"%s\"\n", p.tooLong_, p.tooLongLast_.c_str()); }
    std::printf(fails ? "FAIL (%d)\n" : "PASS\n", fails);
    return fails ? 1 : 0;
}
