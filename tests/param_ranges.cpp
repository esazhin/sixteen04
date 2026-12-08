// param_ranges.cpp - prints "index steps" for every param with whole-number ends; check_skin_lists.py compares
// them with the skins' replacementStrings (a list of the wrong length shows as an empty menu on the MPC).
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
#include "Sixteen04.cpp"
int main()
{
    Sixteen04 p;
    for (int i = 0; i < p.numParams(); ++i)
    {
        const mpc::Param& q = p.param(i);
        if (q.kind == mpc::Param::Kind::Float && (q.min != std::floor(q.min) || q.max != std::floor(q.max) || q.max - q.min < 2.0f)) continue;   // continuous (0..1: the pitch faders have stops, not names)
        std::printf("%d %d\n", i, (int)std::lround(q.max - q.min) + 1);
    }
}
