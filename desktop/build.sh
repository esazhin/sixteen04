#!/bin/sh
# build.sh - build Sixteen04.clap (Linux, x86-64). Everything is header-only: one compiler call.
#   sh desktop/build.sh            -> desktop/build/Sixteen04.clap
#   sh desktop/build.sh install    -> also copies it to ~/.clap (where Bitwig / MorningDAW look)
set -e
D=$(cd "$(dirname "$0")" && pwd)
R="$D/.."
E="$D/external"
mkdir -p "$D/build"
${CXX:-g++} -std=c++20 -O2 -fPIC -shared -fvisibility=hidden -march=x86-64-v2 -DNDEBUG \
  -I"$E/clap/include" -I"$E/sst-basic-blocks/include" -I"$E/sst-filters/include" -I"$E/sst-waveshapers/include" \
  -I"$E/sst-effects/include" $(pkg-config --cflags cairo x11) -I"$R/sdk/framework" -I"$R/plugins/Sixteen04/src" -I"$D" \
  -static-libstdc++ -static-libgcc "$D/clap_entry.cpp" -x c "$D/glibc_compat.c" -x none -Wl,--wrap=sqrtf,--wrap=asinf -o "$D/build/Sixteen04.clap" $(pkg-config --libs cairo x11) -lpthread -ldl
echo "built $D/build/Sixteen04.clap"
if [ "$1" = "install" ]; then mkdir -p "$HOME/.clap" && cp "$D/build/Sixteen04.clap" "$HOME/.clap/" && echo "installed to ~/.clap"; fi
