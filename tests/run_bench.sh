#!/bin/bash
# CPU benchmark of the shipping (HQ-capable) engine, built like the MPC build. Usage: run_bench.sh <outdir> [seconds]
#   then: /tmp/sixteen01-tests/bench_render --compare <dirA> <dirB>   (sound: before vs after)
set -e
cd "$(dirname "$0")"
OUT="${TMPDIR:-/tmp}/sixteen01-tests"; mkdir -p "$OUT" "$1"
EXT=../desktop/external
g++ -std=c++20 -O2 -fno-math-errno -fno-trapping-math -DNDEBUG -DSIXTEEN04_HQ=1 -DFMT_HEADER_ONLY=1 -I$EXT/sst-basic-blocks/include \
    -I$EXT/sst-filters/include -I$EXT/sst-waveshapers/include -I$EXT/sst-effects/include -I ../desktop -I ../sdk/framework \
    -I ../plugins/Sixteen04/src bench_render.cpp -o "$OUT/bench_render" -ldl -lpthread 2>&1 | grep -E "error" || true
"$OUT/bench_render" "$1" "${2:-8}"
