#!/bin/sh
# Builds and runs every Sixteen04 test on this machine (g++). Exit code != 0 if any fails.
set -e
cd "$(dirname "$0")"
OUT="${TMPDIR:-/tmp}/sixteen01-tests"; mkdir -p "$OUT"
# Sixteen01 is retired (Eugene 2026-12-05): its tests (looptest, echotest, outputs_test, voice_test) are no longer run.
# --- Sixteen04 ---
INC4="-I ../sdk/framework -I ../plugins/Sixteen04/src"
g++ -std=c++17 -O1 -Wall -I ../plugins/Sixteen04/src engine_test.cpp -o "$OUT/engine04"
g++ -std=c++17 -O1 -Wall -I ../plugins/Sixteen04/src lines_test.cpp -o "$OUT/lines_test"
g++ -std=c++17 -O1 $INC4 -include functional -include algorithm lines_timing_test.cpp -o "$OUT/lines_timing" -ldl -lpthread
echo "== 04 step order (64)"; "$OUT/engine04" | tail -1
echo "== 04 line plans";      "$OUT/lines_test" | tail -1
echo "== 04 line timing";     "$OUT/lines_timing" | tail -1
g++ -std=c++17 -O1 $INC4 fx_test.cpp -o "$OUT/fx_test" -ldl -lpthread
echo "== 04 send effects";    "$OUT/fx_test" | tail -1
g++ -std=c++17 -O1 $INC4 gate_test.cpp -o "$OUT/gate_test" -ldl -lpthread
echo "== 04 gate / echoes";   "$OUT/gate_test" | tail -1
g++ -std=c++17 -O1 $INC4 stack_test.cpp -o "$OUT/stack_test" -ldl -lpthread
echo "== 04 voice stack";    "$OUT/stack_test" | tail -1
g++ -std=c++17 -O1 $INC4 mute_test.cpp -o "$OUT/mute_test" -ldl -lpthread
echo "== 04 mute";           "$OUT/mute_test" | tail -1
g++ -std=c++17 -O1 $INC4 base_test.cpp -o "$OUT/base_test" -ldl -lpthread
echo "== 04 page bases";     "$OUT/base_test" | tail -1
g++ -std=c++17 -O1 $INC4 padbus_test.cpp -o "$OUT/padbus_test" -ldl -lpthread
echo "== 04 pad bus edit";   "$OUT/padbus_test" | tail -1
g++ -std=c++17 -O1 $INC4 voiceedit_test.cpp -o "$OUT/voiceedit_test" -ldl -lpthread
echo "== 04 one VOICE page (stand-ins)"; "$OUT/voiceedit_test" | tail -1
# skin name lists vs param ranges (a wrong length = an empty menu on the MPC); the desktop skin vs the desktop params
g++ -std=c++17 -O0 $INC4 param_ranges.cpp -o "$OUT/param_ranges" -ldl -lpthread && "$OUT/param_ranges" > "$OUT/ranges.txt"
EXT=../desktop/external
g++ -std=c++20 -O0 -DSIXTEEN04_DESKTOP=1 -DSIXTEEN04_HQ=1 -I$EXT/sst-basic-blocks/include -I$EXT/sst-filters/include -I$EXT/sst-waveshapers/include \
    -I$EXT/sst-effects/include -I ../desktop $INC4 param_ranges.cpp -o "$OUT/param_ranges_d" -ldl -lpthread && "$OUT/param_ranges_d" > "$OUT/ranges_d.txt"
g++ -std=c++17 -O1 $INC4 textlen_test.cpp -o "$OUT/textlen_test" -ldl -lpthread
echo "== 04 texts fit the MPC (31 chars)"; "$OUT/textlen_test" | tail -1
echo "== 04 skin menus (MPC / desktop)"
python3 check_skin_lists.py "$OUT/ranges.txt" ../plugins/Sixteen04/skins && python3 check_skin_lists.py "$OUT/ranges_d.txt" ../desktop/skin_desktop
g++ -std=c++17 -O1 $INC4 edit_test.cpp -o "$OUT/edit_test" -ldl -lpthread
echo "== 04 note entry / copy-paste";   "$OUT/edit_test" | tail -3
g++ -std=c++17 -O1 $INC4 spread_test.cpp -o "$OUT/spread_test" -ldl -lpthread
echo "== 04 stack spread";   "$OUT/spread_test" | tail -1
g++ -std=c++17 -O1 $INC4 preset_test.cpp -o "$OUT/preset_test" -ldl -lpthread
echo "== 04 presets";        "$OUT/preset_test" | tail -1
g++ -std=c++17 -O1 $INC4 fenv_test.cpp -o "$OUT/fenv_test" -ldl -lpthread
echo "== 04 filter envelope"; "$OUT/fenv_test" | tail -1
g++ -std=c++17 -O1 $INC4 patch_test.cpp -o "$OUT/patch_test" -ldl -lpthread
echo "== 04 patchbay";      "$OUT/patch_test" | tail -1
g++ -std=c++17 -O2 $INC4 phase_test.cpp -o "$OUT/phase_test" -ldl -lpthread
echo "== 04 phase";         "$OUT/phase_test" | tail -1
g++ -std=c++17 -O2 $INC4 env_test.cpp -o "$OUT/env_test"
echo "== 04 envelope times"; "$OUT/env_test" | tail -1
g++ -std=c++17 -O1 $INC4 shown_test.cpp -o "$OUT/shown_test" -ldl -lpthread
echo "== 04 fader caps";    "$OUT/shown_test" | tail -1
# --- Sixteen04 under AddressSanitizer + UBSan (memory bugs: 2026-12-05 the reverb read past its buffer) ---
for t in fx_test stack_test gate_test spread_test fenv_test patch_test phase_test env_test; do
  g++ -std=c++17 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer $INC4 $t.cpp -o "$OUT/${t}_asan" -ldl -lpthread
  printf "== 04 %-14s (asan) " "$t"; ASAN_OPTIONS=verify_asan_link_order=0 "$OUT/${t}_asan" 2>&1 | grep -cE "ERROR: AddressSanitizer|runtime error" | sed 's/$/ sanitizer reports/'
done
