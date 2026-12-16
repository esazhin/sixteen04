#!/bin/sh
# build_win.sh - Cross-compile Windows x86_64 Sixteen04.vst3 + Sixteen04.clap from Linux
# using MinGW-w64 + clap-wrapper + static Windows Cairo/FreeType (zero external DLLs).
#   sh desktop/build_win.sh           -> desktop/build-win/out/{CLAP,VST3}
#   sh desktop/build_win.sh dist      -> also packages dist/Sixteen04-0.3.2-win64.zip
set -eu

D=$(cd "$(dirname "$0")" && pwd)
R=$(cd "$D/.." && pwd)
B="$D/build-win"
CMAKE="${CMAKE:-$([ -x /usr/bin/cmake ] && echo /usr/bin/cmake || command -v cmake)}"
JOBS=$(nproc 2>/dev/null || echo 4)

# 1. Ensure static Windows Cairo + FreeType is built
sh "$D/build_win_cairo.sh"

# 2. Configure & build Windows x86_64 CLAP + VST3 bundle via clap-wrapper
"$CMAKE" -S "$D" -B "$B" -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$D/mingw-w64-x86_64.cmake" \
  -DCMAKE_BUILD_TYPE=Release
"$CMAKE" --build "$B" --target sixteen04_all -j"$JOBS"

VST3_BIN="$B/out/VST3/Sixteen04.vst3/Contents/x86_64-win/Sixteen04.vst3"
CLAP_BIN="$B/out/CLAP/Sixteen04.clap"
echo "Built Windows CLAP: $CLAP_BIN"
echo "Built Windows VST3: $B/out/VST3/Sixteen04.vst3"

echo "==> Checking PE DLL imports (must be standard Windows DLLs only):"
x86_64-w64-mingw32-objdump -p "$VST3_BIN" | grep "DLL Name:" || true

if [ "${1:-}" = "dist" ]; then
  VER="0.3.2"
  STAGE="/tmp/sixteen04-win64-dist"
  SIB_EXT="$R/../ExciteBBD/external"
  rm -rf "$STAGE"
  mkdir -p "$STAGE/Licenses"
  cp -a "$B/out/VST3/Sixteen04.vst3" "$STAGE/"
  cp -a "$CLAP_BIN" "$STAGE/"
  [ -f "$R/LICENSE" ] && cp "$R/LICENSE" "$STAGE/Licenses/LICENSE-Sixteen04.txt"
  [ -f "$D/LICENSE" ] && cp "$D/LICENSE" "$STAGE/Licenses/LICENSE-GPL-3.0.txt"
  [ -f "$R/sdk/LICENSE" ] && cp "$R/sdk/LICENSE" "$STAGE/Licenses/LICENSE-MPC-SDK.txt"
  [ -f "$D/fonts/OFL-TitilliumWeb.txt" ] && cp "$D/fonts/OFL-TitilliumWeb.txt" "$STAGE/Licenses/OFL-TitilliumWeb.txt"
  [ -f "$D/fonts/OFL-FiraSans.txt" ] && cp "$D/fonts/OFL-FiraSans.txt" "$STAGE/Licenses/OFL-FiraSans.txt"
  [ -f "$SIB_EXT/clap-wrapper/LICENSE" ] && cp "$SIB_EXT/clap-wrapper/LICENSE" "$STAGE/Licenses/LICENSE-clap-wrapper.txt"
  [ -f "$SIB_EXT/vst3sdk/LICENSE.txt" ] && cp "$SIB_EXT/vst3sdk/LICENSE.txt" "$STAGE/Licenses/LICENSE-vst3sdk.txt"
  [ -f "$SIB_EXT/fmt/LICENSE" ] && cp "$SIB_EXT/fmt/LICENSE" "$STAGE/Licenses/LICENSE-fmt.txt"
  [ -f "/tmp/sixteen04-win-cairo/freetype-2.13.3/docs/FTL.TXT" ] && cp "/tmp/sixteen04-win-cairo/freetype-2.13.3/docs/FTL.TXT" "$STAGE/Licenses/LICENSE-FreeType.txt"
  [ -f "/tmp/sixteen04-win-cairo/cairo-1.18.2/COPYING-LGPL-2.1" ] && cp "/tmp/sixteen04-win-cairo/cairo-1.18.2/COPYING-LGPL-2.1" "$STAGE/Licenses/LICENSE-Cairo-LGPL-2.1.txt"
  cat > "$STAGE/README-Windows.txt" <<EOF
Sixteen04 ${VER} (Windows x86_64 - VST3 & CLAP)
=============================================

A four-page, 1601-style analog step sequencer with eight built-in voices,
a 48-jack patchbay, and Surge's filters and send effects. All skin assets
and fonts are embedded directly in the plugin binaries (zero external DLLs).

Installation:
  VST3: Copy the entire "Sixteen04.vst3" folder to:
        C:\\Program Files\\Common Files\\VST3\\

  CLAP: Copy "Sixteen04.clap" to:
        C:\\Program Files\\Common Files\\CLAP\\

Controls:
  - Right-click (or double-click) a control to open its MPC pop-up overlay.
  - Mouse wheel adjusts the control under the cursor (hold Shift for fine).
  - F1..F5 switch pages (press again for sub-tabs); Escape closes pop-ups.

Licence:
  This binary distribution includes GPL-3.0 filter and effect components
  (Surge Synth Team sst-filters / sst-effects) and is therefore distributed
  under GPL-3.0-or-later. Third-party notices are in Licenses\\.
EOF
  mkdir -p "$R/dist"
  OUT_ZIP="$R/dist/Sixteen04-${VER}-win64.zip"
  rm -f "$OUT_ZIP"
  (cd "$STAGE" && zip -qr "$OUT_ZIP" .)
  echo "Packaged: $OUT_ZIP ($(du -h "$OUT_ZIP" | cut -f1))"
fi
