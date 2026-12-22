#!/bin/bash
# Builds and runs every Sixteen04 test on this machine (g++). Exit code != 0 if any test fails or crashes
# (review 2026-12-08: the old "| tail -1" under sh hid every failure). A compile error stops the run at once.
set -e
FAILS=0
# run "<title>" <binary> [args]: shows the last line; a non-zero exit (failure, crash, sanitizer abort) is counted
run() { local t="$1"; shift; local out rc=0; out=$("$@" 2>&1) || rc=$?; echo "== $t"; echo "$out" | tail -${TAILN:-1}
        if [ $rc -ne 0 ]; then echo "$out" | grep -E "FAIL|ERROR|error" | head -20; echo "!! FAILED: $t (exit $rc)"; FAILS=$((FAILS + 1)); fi; }
cd "$(dirname "$0")"
OUT="${TMPDIR:-/tmp}/sixteen01-tests"; mkdir -p "$OUT"
# Sixteen01 is retired (Eugene 2026-12-05): its tests (looptest, echotest, outputs_test, voice_test) are no longer run.
# --- Sixteen04 ---
INC4="-I ../sdk/framework -I ../plugins/Sixteen04/src"
g++ -std=c++17 -O1 -Wall -I ../plugins/Sixteen04/src engine_test.cpp -o "$OUT/engine04"
g++ -std=c++17 -O1 -Wall -I ../plugins/Sixteen04/src lines_test.cpp -o "$OUT/lines_test"
g++ -std=c++17 -O1 $INC4 -include functional -include algorithm lines_timing_test.cpp -o "$OUT/lines_timing" -ldl -lpthread
run "04 step order (64)" "$OUT/engine04"
run "04 line plans" "$OUT/lines_test"
run "04 line timing" "$OUT/lines_timing"
g++ -std=c++17 -O1 $INC4 fx_test.cpp -o "$OUT/fx_test" -ldl -lpthread
run "04 send effects" "$OUT/fx_test"
g++ -std=c++17 -O1 $INC4 gate_test.cpp -o "$OUT/gate_test" -ldl -lpthread
run "04 gate" "$OUT/gate_test"
g++ -std=c++17 -O1 $INC4 retrigger_test.cpp -o "$OUT/retrigger_test" -ldl -lpthread
run "04 gate retrigger (same note and velocity as the sequence)" "$OUT/retrigger_test"
g++ -std=c++17 -O1 $INC4 portnotice_test.cpp -o "$OUT/portnotice_test" -ldl -lpthread
run "04 MIDI OUT default + port notice" "$OUT/portnotice_test"
g++ -std=c++17 -O1 $INC4 ctlon_test.cpp -o "$OUT/ctlon_test" -ldl -lpthread
run "04 CONTROL switch turns its step on" "$OUT/ctlon_test"
g++ -std=c++17 -O1 $INC4 stack_test.cpp -o "$OUT/stack_test" -ldl -lpthread
run "04 voice stack" "$OUT/stack_test"
g++ -std=c++17 -O1 $INC4 mute_test.cpp -o "$OUT/mute_test" -ldl -lpthread
run "04 mute" "$OUT/mute_test"
g++ -std=c++17 -O1 $INC4 base_test.cpp -o "$OUT/base_test" -ldl -lpthread
run "04 page bases" "$OUT/base_test"
g++ -std=c++17 -O1 $INC4 padbus_test.cpp -o "$OUT/padbus_test" -ldl -lpthread
run "04 pad bus edit" "$OUT/padbus_test"
g++ -std=c++17 -O1 $INC4 voiceedit_test.cpp -o "$OUT/voiceedit_test" -ldl -lpthread
run "04 one VOICE page (stand-ins)" "$OUT/voiceedit_test"
# skin name lists vs param ranges (a wrong length = an empty menu on the MPC); the desktop skin vs the desktop params
g++ -std=c++17 -O0 $INC4 param_ranges.cpp -o "$OUT/param_ranges" -ldl -lpthread && "$OUT/param_ranges" > "$OUT/ranges.txt"
EXT=../desktop/external
g++ -std=c++20 -O0 -DSIXTEEN04_DESKTOP=1 -DSIXTEEN04_HQ=1 -I$EXT/sst-basic-blocks/include -I$EXT/sst-filters/include -I$EXT/sst-waveshapers/include \
    -I$EXT/sst-effects/include -I ../desktop $INC4 param_ranges.cpp -o "$OUT/param_ranges_d" -ldl -lpthread && "$OUT/param_ranges_d" > "$OUT/ranges_d.txt"
g++ -std=c++17 -O1 $INC4 textlen_test.cpp -o "$OUT/textlen_test" -ldl -lpthread
run "04 texts fit the MPC (31 chars)" "$OUT/textlen_test"
run "04 skin lists (MPC)" python3 check_skin_lists.py "$OUT/ranges.txt" ../plugins/Sixteen04/skins
run "04 skin lists (desktop)" python3 check_skin_lists.py "$OUT/ranges_d.txt" ../desktop/skin_desktop
g++ -std=c++17 -O1 $INC4 edit_test.cpp -o "$OUT/edit_test" -ldl -lpthread
TAILN=3 run "04 note entry / copy-paste" "$OUT/edit_test"
g++ -std=c++17 -O1 $INC4 spread_test.cpp -o "$OUT/spread_test" -ldl -lpthread
run "04 stack spread" "$OUT/spread_test"
g++ -std=c++17 -O1 $INC4 preset_test.cpp -o "$OUT/preset_test" -ldl -lpthread
run "04 presets" "$OUT/preset_test"
g++ -std=c++17 -O1 $INC4 fenv_test.cpp -o "$OUT/fenv_test" -ldl -lpthread
run "04 filter envelope" "$OUT/fenv_test"
g++ -std=c++17 -O1 $INC4 patch_test.cpp -o "$OUT/patch_test" -ldl -lpthread
run "04 patchbay" "$OUT/patch_test"
g++ -std=c++17 -O2 $INC4 phase_test.cpp -o "$OUT/phase_test" -ldl -lpthread
run "04 phase" "$OUT/phase_test"
g++ -std=c++17 -O2 $INC4 env_test.cpp -o "$OUT/env_test"
run "04 envelope times" "$OUT/env_test"
g++ -std=c++17 -O1 $INC4 shown_test.cpp -o "$OUT/shown_test" -ldl -lpthread
run "04 fader caps" "$OUT/shown_test"
# --- Sixteen04 under AddressSanitizer + UBSan (memory bugs: 2026-12-05 the reverb read past its buffer) ---
for t in fx_test stack_test gate_test spread_test fenv_test patch_test phase_test env_test; do
  g++ -std=c++17 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer $INC4 $t.cpp -o "$OUT/${t}_asan" -ldl -lpthread
  # halt_on_error: a UBSan "runtime error" aborts with a non-zero exit too
  ASAN_OPTIONS=verify_asan_link_order=0 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 run "04 $t (asan+ubsan)" "$OUT/${t}_asan"
done
# --- the HQ engine the MPC ships (0.3.0: Surge filters / FX; review 2026-12-08: no test built it) and the desktop ---
HQF="-std=c++20 -O1 -DSIXTEEN04_HQ=1 -DFMT_HEADER_ONLY=1 -I$EXT/sst-basic-blocks/include -I$EXT/sst-filters/include \
     -I$EXT/sst-waveshapers/include -I$EXT/sst-effects/include -I ../desktop $INC4 -include functional -include algorithm"
for t in fx_test stack_test spread_test gate_test patch_test preset_test fenv_test voiceedit_test mute_test textlen_test lines_timing_test; do
  g++ $HQF $t.cpp -o "$OUT/${t}_hq" -ldl -lpthread
  run "04 $t (HQ)" "$OUT/${t}_hq"
done
g++ $HQF rt_alloc_test.cpp -o "$OUT/rt_alloc" -ldl -lpthread
run "04 no allocation inside process() (HQ, every preset, model / quality switches)" "$OUT/rt_alloc"
g++ $HQF fxsleep_test.cpp -o "$OUT/fxsleep" -ldl -lpthread
run "04 send effects sleep on silence and wake with sound (HQ)" "$OUT/fxsleep"
g++ $INC4 -std=c++17 -O1 fxsleep_test.cpp -o "$OUT/fxsleep_eco" -ldl -lpthread
run "04 send effects sleep on silence and wake with sound (MPC-only build)" "$OUT/fxsleep_eco"
for t in fx_test stack_test preset_test retrigger_test portnotice_test ctlon_test; do
  g++ $HQF -DSIXTEEN04_DESKTOP=1 $t.cpp -o "$OUT/${t}_desk" -ldl -lpthread
  run "04 $t (desktop)" "$OUT/${t}_desk"
done
for t in fx_test stack_test spread_test; do
  g++ $HQF -g -fsanitize=address,undefined -fno-omit-frame-pointer $t.cpp -o "$OUT/${t}_hq_asan" -ldl -lpthread
  ASAN_OPTIONS=verify_asan_link_order=0 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 run "04 $t (HQ asan+ubsan)" "$OUT/${t}_hq_asan"
done
echo
if [ $FAILS -ne 0 ]; then echo "$FAILS TEST(S) FAILED"; exit 1; fi
echo "ALL TESTS PASSED"
