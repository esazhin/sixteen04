#!/usr/bin/env python3
"""Build Sixteen04 for the MPC with the HQ engine (Surge's filters and effects, GPL-3.0).

The SDK's tools/build.py compiles C++17 with only the framework and src/ on the include path; the Surge libraries need
C++20, their headers and SIMDe (SSE intrinsics on ARM). This wrapper runs the SDK builder unchanged, with those added:

    python3 tools/build_mpc.py [build.py options]          e.g.  --target native

SIMDe and {fmt} (header-only): desktop/external/<name> if present, else the system's (Arch packages simde, fmt).
"""
import os, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SDK_TOOLS = os.path.join(ROOT, "sdk", "tools")
EXT = os.path.join(ROOT, "desktop", "external")

LINK_DIR = os.path.join(ROOT, "plugins", "Sixteen04", "build", "inc")

def header_lib(name, probe, hint):
    """<name>/... headers: desktop/external/<name> if present, else the system's. The compiler gets a folder holding
    only a link to it (never all of /usr/include: the ARM builds must not see this computer's headers)."""
    for cand in (os.path.join(EXT, name, "include", name), os.path.join(EXT, name), "/usr/include/" + name):
        if os.path.isfile(os.path.join(cand, probe)):
            os.makedirs(LINK_DIR, exist_ok=True)
            link = os.path.join(LINK_DIR, name)
            if os.path.islink(link) and os.readlink(link) != cand: os.unlink(link)
            if not os.path.exists(link): os.symlink(cand, link)
            return
    sys.exit("%s not found: %s" % (name, hint))

def simde_root():
    header_lib("simde", "x86/sse2.h", "install SIMDe (e.g. pacman -S simde) or clone simd-everywhere/simde into desktop/external/simde")
    header_lib("fmt", "format.h", "install {fmt} (e.g. pacman -S fmt) or clone fmtlib/fmt into desktop/external/fmt")
    return LINK_DIR

def main():
    sys.path.insert(0, SDK_TOOLS)
    import build
    inc = [os.path.join(ROOT, "desktop"), simde_root()] + [os.path.join(EXT, d, "include") for d in
           ("sst-basic-blocks", "sst-filters", "sst-waveshapers", "sst-effects")]
    build.COMMON_FLAGS[:] = [f if f != "-std=c++17" else "-std=c++20" for f in build.COMMON_FLAGS] + \
        ["-I" + d for d in inc] + ["-fno-math-errno", "-fno-trapping-math",    # sqrtf etc. inline (review 2026-12-08: libm calls via the PLT)
         "-DSIXTEEN04_HQ=1", "-DFMT_HEADER_ONLY=1", "-Wno-unused-parameter", "-Wno-deprecated-enum-enum-conversion"]
    os.chdir(os.path.join(ROOT, "sdk"))
    return build.main([os.path.join(ROOT, "plugins", "Sixteen04")] + sys.argv[1:])

if __name__ == "__main__":
    sys.exit(main())
