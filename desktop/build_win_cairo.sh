#!/bin/sh
# build_win_cairo.sh - Build static Windows x86_64 Cairo + FreeType (zlib + libpng + freetype + pixman + cairo)
# using MinGW-w64 so Sixteen04.vst3 / .clap ships with zero external DLL dependencies while keeping
# bundled TTF fonts (Titillium Web / Fira Sans via cairo_ft_*).
set -eu

D=$(cd "$(dirname "$0")" && pwd)
PREFIX="${WIN_DEPS_PREFIX:-$D/build-win-deps}"
WORK="${WIN_DEPS_WORK:-/tmp/sixteen04-win-cairo}"
STAGE="$WORK/stage"   # spaceless path for pkg-config / meson ("Claude projects" has a space)
HOST="x86_64-w64-mingw32"
JOBS=$(nproc 2>/dev/null || echo 4)
CMAKE="${CMAKE:-$([ -x /usr/bin/cmake ] && echo /usr/bin/cmake || command -v cmake)}"

if [ -f "$PREFIX/lib/libcairo.a" ] && [ -f "$PREFIX/lib/libfreetype.a" ] && [ "${FORCE_REBUILD:-0}" != "1" ]; then
  echo "Static Windows Cairo + FreeType already built in $PREFIX (set FORCE_REBUILD=1 to rebuild)"
  exit 0
fi

mkdir -p "$STAGE/include" "$STAGE/lib/pkgconfig" "$WORK"

CROSS_FILE="$WORK/mingw-x86_64.ini"
cat > "$CROSS_FILE" <<EOF
[binaries]
c = '${HOST}-gcc'
cpp = '${HOST}-g++'
ar = '${HOST}-ar'
strip = '${HOST}-strip'
windres = '${HOST}-windres'
pkg-config = 'pkg-config'

[built-in options]
c_args = ['-I${STAGE}/include', '-I${STAGE}/include/freetype2', '-DCAIRO_WIN32_STATIC_BUILD=1']
cpp_args = ['-I${STAGE}/include', '-I${STAGE}/include/freetype2', '-DCAIRO_WIN32_STATIC_BUILD=1']
c_link_args = ['-L${STAGE}/lib']
cpp_link_args = ['-L${STAGE}/lib']

[properties]
pkg_config_libdir = '${STAGE}/lib/pkgconfig'
needs_exe_wrapper = true

[host_machine]
system = 'windows'
cpu_family = 'x86_64'
cpu = 'x86_64'
endian = 'little'
EOF

export PKG_CONFIG_LIBDIR="$STAGE/lib/pkgconfig"
export PKG_CONFIG_PATH="$STAGE/lib/pkgconfig"

fetch() {
  url="$1"; out="$2"; base="$(basename "$out")"
  if [ ! -f "$out" ]; then
    if [ -f "/tmp/bbrigadier-win-cairo/$base" ]; then
      cp "/tmp/bbrigadier-win-cairo/$base" "$out"
    else
      echo "==> Fetching $url"
      curl -fsSL "$url" -o "$out"
    fi
  fi
}

# 1. zlib 1.3.1
ZLIB_VER="1.3.1"
fetch "https://github.com/madler/zlib/releases/download/v${ZLIB_VER}/zlib-${ZLIB_VER}.tar.gz" "$WORK/zlib.tar.gz"
if [ ! -f "$STAGE/lib/libz.a" ]; then
  echo "==> Building static zlib ${ZLIB_VER}"
  rm -rf "$WORK/zlib-${ZLIB_VER}"
  tar -xzf "$WORK/zlib.tar.gz" -C "$WORK"
  make -C "$WORK/zlib-${ZLIB_VER}" -f win32/Makefile.gcc PREFIX="${HOST}-" CFLAGS="-O2" libz.a -j"$JOBS"
  cp "$WORK/zlib-${ZLIB_VER}/libz.a" "$STAGE/lib/"
  cp "$WORK/zlib-${ZLIB_VER}/zlib.h" "$WORK/zlib-${ZLIB_VER}/zconf.h" "$STAGE/include/"
  cat > "$STAGE/lib/pkgconfig/zlib.pc" <<EOF
prefix=${STAGE}
libdir=\${prefix}/lib
includedir=\${prefix}/include

Name: zlib
Description: zlib compression library
Version: ${ZLIB_VER}
Libs: -L\${libdir} -lz
Cflags: -I\${includedir}
EOF
fi

# 2. libpng 1.6.44
PNG_VER="1.6.44"
fetch "https://download.sourceforge.net/libpng/libpng-${PNG_VER}.tar.xz" "$WORK/libpng.tar.xz"
if [ ! -f "$STAGE/lib/libpng16.a" ]; then
  echo "==> Building static libpng ${PNG_VER}"
  rm -rf "$WORK/libpng-${PNG_VER}" "$WORK/build-libpng"
  tar -xJf "$WORK/libpng.tar.xz" -C "$WORK"
  "$CMAKE" -S "$WORK/libpng-${PNG_VER}" -B "$WORK/build-libpng" -G Ninja \
    -DCMAKE_SYSTEM_NAME=Windows \
    -DCMAKE_C_COMPILER="${HOST}-gcc" \
    -DCMAKE_AR="$(command -v ${HOST}-ar)" \
    -DCMAKE_RANLIB="$(command -v ${HOST}-ranlib)" \
    -DCMAKE_INSTALL_PREFIX="$STAGE" \
    -DCMAKE_BUILD_TYPE=Release \
    -DZLIB_INCLUDE_DIR="$STAGE/include" \
    -DZLIB_LIBRARY="$STAGE/lib/libz.a" \
    -DPNG_SHARED=OFF -DPNG_STATIC=ON -DPNG_TESTS=OFF -DPNG_TOOLS=OFF
  "$CMAKE" --build "$WORK/build-libpng" -j"$JOBS"
  "$CMAKE" --install "$WORK/build-libpng"
  rm -f "$STAGE/lib/pkgconfig/libpng.pc" "$STAGE/lib/pkgconfig/libpng16.pc"
  cat > "$STAGE/lib/pkgconfig/libpng.pc" <<EOF
prefix=${STAGE}
libdir=\${prefix}/lib
includedir=\${prefix}/include

Name: libpng
Description: Loads and saves PNG files
Version: ${PNG_VER}
Requires.private: zlib
Libs: -L\${libdir} -lpng16
Libs.private: -lz -lm
Cflags: -I\${includedir}
EOF
  cp "$STAGE/lib/pkgconfig/libpng.pc" "$STAGE/lib/pkgconfig/libpng16.pc"
fi

# 3. FreeType 2.13.3 (static, zlib only; no png/bzip2/brotli/harfbuzz)
FT_VER="2.13.3"
fetch "https://download.savannah.gnu.org/releases/freetype/freetype-${FT_VER}.tar.xz" "$WORK/freetype.tar.xz"
if [ ! -f "$STAGE/lib/libfreetype.a" ]; then
  echo "==> Building static freetype ${FT_VER}"
  rm -rf "$WORK/freetype-${FT_VER}" "$WORK/build-freetype"
  tar -xJf "$WORK/freetype.tar.xz" -C "$WORK"
  meson setup "$WORK/build-freetype" "$WORK/freetype-${FT_VER}" \
    --cross-file "$CROSS_FILE" \
    --prefix="$STAGE" --libdir=lib \
    --buildtype=release --default-library=static \
    -Dzlib=enabled -Dpng=disabled -Dbzip2=disabled -Dbrotli=disabled -Dharfbuzz=disabled -Dtests=disabled
  ninja -C "$WORK/build-freetype" -j"$JOBS"
  ninja -C "$WORK/build-freetype" install
fi

# 4. pixman 0.44.2
PIXMAN_VER="0.44.2"
fetch "https://www.cairographics.org/releases/pixman-${PIXMAN_VER}.tar.gz" "$WORK/pixman.tar.gz"
if [ ! -f "$STAGE/lib/libpixman-1.a" ]; then
  echo "==> Building static pixman ${PIXMAN_VER}"
  rm -rf "$WORK/pixman-${PIXMAN_VER}" "$WORK/build-pixman"
  tar -xzf "$WORK/pixman.tar.gz" -C "$WORK"
  meson setup "$WORK/build-pixman" "$WORK/pixman-${PIXMAN_VER}" \
    --cross-file "$CROSS_FILE" \
    --prefix="$STAGE" --libdir=lib \
    --buildtype=release --default-library=static \
    -Dtests=disabled -Ddemos=disabled -Dgtk=disabled -Dlibpng=disabled -Dopenmp=disabled
  ninja -C "$WORK/build-pixman" -j"$JOBS"
  ninja -C "$WORK/build-pixman" install
fi

# 5. cairo 1.18.2 (image + win32 + png + freetype, static, zero Fontconfig/GLib/DWrite)
CAIRO_VER="1.18.2"
fetch "https://www.cairographics.org/releases/cairo-${CAIRO_VER}.tar.xz" "$WORK/cairo.tar.xz"
if [ ! -f "$STAGE/lib/libcairo.a" ]; then
  echo "==> Building static cairo ${CAIRO_VER}"
  rm -rf "$WORK/cairo-${CAIRO_VER}" "$WORK/build-cairo"
  tar -xJf "$WORK/cairo.tar.xz" -C "$WORK"
  meson setup "$WORK/build-cairo" "$WORK/cairo-${CAIRO_VER}" \
    --cross-file "$CROSS_FILE" \
    --prefix="$STAGE" --libdir=lib \
    --buildtype=release --default-library=static \
    -Dpng=enabled -Dzlib=enabled -Dfreetype=enabled \
    -Dfontconfig=disabled -Dglib=disabled \
    -Dxlib=disabled -Dxcb=disabled -Dquartz=disabled \
    -Dspectre=disabled -Dsymbol-lookup=disabled -Dtee=disabled \
    -Dtests=disabled -Ddwrite=disabled
  ninja -C "$WORK/build-cairo" -j"$JOBS"
  ninja -C "$WORK/build-cairo" install
fi

mkdir -p "$PREFIX/include" "$PREFIX/lib"
cp -a "$STAGE/include/." "$PREFIX/include/"
cp -a "$STAGE/lib/"*.a "$PREFIX/lib/"

echo "==> Static Windows Cairo + FreeType ready in $PREFIX"
ls -lh "$PREFIX/lib/"*.a
