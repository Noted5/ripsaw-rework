#!/bin/bash
# Builds the Windows x64 tools, tests and OBS plugin with MinGW-w64, from Linux (decision 023).
# Needs: gcc-mingw-w64-x86-64 cmake ninja-build pkg-config curl bzip2.
# Output: $RIPSAW_BUILD/windows (default ~/Code/ripsaw-build/windows). libusb is linked statically,
# so the .exe files need nothing but Windows itself.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="${RIPSAW_BUILD:-$HOME/Code/ripsaw-build}"
VER=1.0.30
SHA=fea36f34f9156400209595e300840767ab1a385ede1dc7ee893015aea9c6dbaf
PREFIX="$OUT/libusb-$VER-win64"
mkdir -p "$OUT"
if [ ! -f "$PREFIX/lib/libusb-1.0.a" ]; then
  curl -fsSL -o "$OUT/libusb-$VER.tar.bz2" "https://github.com/libusb/libusb/releases/download/v$VER/libusb-$VER.tar.bz2"
  echo "$SHA  $OUT/libusb-$VER.tar.bz2" | sha256sum -c -
  mkdir -p "$OUT/libusb-src"
  tar xjf "$OUT/libusb-$VER.tar.bz2" -C "$OUT/libusb-src"
  (cd "$OUT/libusb-src/libusb-$VER" &&
    ./configure -q --host=x86_64-w64-mingw32 --prefix="$PREFIX" --disable-shared --enable-static CC=x86_64-w64-mingw32-gcc-posix &&
    make -s -j4 && make -s install) >"$OUT/libusb-build.log" 2>&1 || { tail -20 "$OUT/libusb-build.log"; exit 1; }
fi
export PKG_CONFIG_LIBDIR="$PREFIX/lib/pkgconfig"
cmake -S "$ROOT" -B "$OUT/windows" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="$ROOT/cmake/mingw-w64.cmake" >/dev/null
cmake --build "$OUT/windows"

# OBS plugin: headers only, from the same OBS tag as the Mac build (scripts/setup-mac.sh)
OBS_TAG=33.0.1
OBS_COMMIT=65c320b46e1af5c7a555161aea6182cdf7a8c524
if [ ! -d "$OUT/obs-studio/libobs" ]; then
  git -c advice.detachedHead=false clone -q --depth 1 --branch "$OBS_TAG" --filter=blob:none --sparse https://github.com/obsproject/obs-studio.git "$OUT/obs-studio"
  git -C "$OUT/obs-studio" sparse-checkout set libobs frontend/api
  [ "$(git -C "$OUT/obs-studio" rev-parse HEAD)" = "$OBS_COMMIT" ] || { echo "OBS tag $OBS_TAG is not the expected commit"; rm -rf "$OUT/obs-studio"; exit 1; }
  mkdir -p "$OUT/obs-studio/frontend-api"
  cp "$OUT/obs-studio/frontend/api/obs-frontend-api.h" "$OUT/obs-studio/frontend-api/"
fi
if [ ! -d "$OUT/simde/simde" ]; then
  git -c advice.detachedHead=false clone -q --depth 1 --branch v0.8.2 https://github.com/simd-everywhere/simde.git "$OUT/simde"
fi
cmake -S "$ROOT/plugins/obs-ripsaw" -B "$OUT/obs-plugin-windows" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE="$ROOT/cmake/mingw-w64.cmake" -DOBS_SRC="$OUT/obs-studio" -DSIMDE_DIR="$OUT/simde" >/dev/null
cmake --build "$OUT/obs-plugin-windows"
ls -l "$OUT/windows"/*.exe "$OUT/obs-plugin-windows/package/obs-ripsaw"
