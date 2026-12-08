#!/bin/sh
# build.sh - build Sixteen04.clap (Linux, x86-64): one compiler call (everything is header-only) plus the MPC skin
# and fonts packed into the binary (tools/pack_skin.py), so the plugin is a single self-contained file.
#   sh desktop/build.sh            -> desktop/build/Sixteen04.clap
#   sh desktop/build.sh install    -> also copies it to ~/.clap (where Bitwig / MorningDAW look)
#   sh desktop/build.sh tools      -> also the test tools (clap_host, gui_test, skin_png) in desktop/build
set -e
D=$(cd "$(dirname "$0")" && pwd)
R="$D/.."
E="$D/external"
B="$D/build"
mkdir -p "$B"
python3 "$D/tools/pack_skin.py" "$B/skin.bin" >/dev/null
printf '.section .rodata\n.balign 16\n.global s04_skin_blob\n.hidden s04_skin_blob\ns04_skin_blob:\n.incbin "%s"\n.global s04_skin_blob_end\n.hidden s04_skin_blob_end\ns04_skin_blob_end:\n.section .note.GNU-stack,"",@progbits\n' "$B/skin.bin" > "$B/skin_blob.S"
LIBS="$(pkg-config --libs cairo x11 freetype2) -lpthread -ldl"
CXX=${CXX:-g++}
# (the paths may contain spaces: every -I is quoted)
cxx() { $CXX -I"$E/clap/include" -I"$E/sst-basic-blocks/include" -I"$E/sst-filters/include" -I"$E/sst-waveshapers/include" \
             -I"$E/sst-effects/include" -I"$R/sdk/framework" -I"$R/plugins/Sixteen04/src" -I"$D" $(pkg-config --cflags cairo x11 freetype2) "$@"; }
cxx -std=c++20 -O2 -fno-math-errno -fno-trapping-math -fPIC -shared -fvisibility=hidden -march=x86-64-v2 -DNDEBUG \
  -static-libstdc++ -static-libgcc "$D/clap_entry.cpp" "$B/skin_blob.S" -x c "$D/glibc_compat.c" -x none \
  -Wl,--wrap=sqrtf,--wrap=asinf -o "$B/Sixteen04.clap" $LIBS
echo "built $B/Sixteen04.clap"
if [ "$1" = "tools" ]; then
  $CXX -std=c++20 -O1 -I"$E/clap/include" "$D/tools/clap_host.cpp" -o "$B/clap_host" -ldl
  $CXX -std=c++20 -O1 -I"$E/clap/include" $(pkg-config --cflags cairo x11) "$D/tools/gui_test.cpp" -o "$B/gui_test" $(pkg-config --libs cairo x11) -ldl -lpthread
  cxx -std=c++20 -O1 -march=x86-64-v2 "$D/tools/skin_png.cpp" "$B/skin_blob.S" -o "$B/skin_png" $LIBS
  cxx -std=c++20 -O1 -march=x86-64-v2 "$D/tools/text_test.cpp" "$B/skin_blob.S" -o "$B/text_test" $LIBS
  MPC_SKIN=1 python3 "$D/tools/pack_skin.py" "$B/skin_mpc.bin" >/dev/null   # skin_png_mpc: the MPC's skin (its look only:
  sed "s#$B/skin.bin#$B/skin_mpc.bin#" "$B/skin_blob.S" > "$B/skin_mpc_blob.S"    # the desktop engine's ANALOG index differs)
  cxx -std=c++20 -O1 -march=x86-64-v2 "$D/tools/skin_png.cpp" "$B/skin_mpc_blob.S" -o "$B/skin_png_mpc" $LIBS
  echo "built the tools"
fi
if [ "$1" = "install" ]; then mkdir -p "$HOME/.clap" && cp "$B/Sixteen04.clap" "$HOME/.clap/" && echo "installed to ~/.clap"; fi
