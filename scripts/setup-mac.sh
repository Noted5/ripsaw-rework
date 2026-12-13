#!/bin/zsh
# setup-mac.sh: prepares a fresh Apple-silicon Mac to build, test and install this project.
#   1. Homebrew tools: cmake, pkg-config, libusb (Homebrew itself must already be installed)
#   2. build dependencies outside the repository, in ~/Code/ripsaw-build (decision 009):
#        obs-studio libobs headers, tag 33.0.1 (sparse, shallow git clone, about 5 MB)
#        obs-frontend-api.h from the same tag (SHA-256 checked)
#        SIMDe v0.8.2 headers (release tarball from GitHub)
#   3. a first build and the tests
# Nothing goes outside your home folder except Homebrew's own install. No sudo. Safe to run again.
# The Razer EDID file (re/extracted/) is optional: without it the plugin uses its own "Ripsaw rework" EDID.
set -eu
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
B="$HOME/Code/ripsaw-build"
FRONTEND_SHA=a8e93d8baa2179eee32dcd298e79dfafe24178e6e860e6e3f5562a88d6f56760

[[ "$(uname -m)" == arm64 ]] || { echo "This project needs an Apple-silicon Mac."; exit 1; }
command -v brew >/dev/null || { echo "Install Homebrew first (https://brew.sh), then run this again."; exit 1; }

echo "== Homebrew tools"
brew install cmake pkg-config libusb

mkdir -p "$B"
echo "== libobs headers (obs-studio 33.0.1)"
if [[ ! -d "$B/obs-studio/libobs" ]]; then
  git clone --depth 1 --branch 33.0.1 --filter=blob:none --sparse https://github.com/obsproject/obs-studio.git "$B/obs-studio"
  git -C "$B/obs-studio" sparse-checkout set libobs
fi
mkdir -p "$B/obs-studio/frontend-api"
F="$B/obs-studio/frontend-api/obs-frontend-api.h"
if [[ ! -f "$F" ]]; then
  curl -fsSL -o "$F" https://raw.githubusercontent.com/obsproject/obs-studio/33.0.1/frontend/api/obs-frontend-api.h
fi
[[ "$(shasum -a 256 "$F" | awk '{print $1}')" == "$FRONTEND_SHA" ]] || { echo "obs-frontend-api.h is not the expected file"; exit 1; }

echo "== SIMDe 0.8.2 headers"
if [[ ! -d "$B/simde/simde" ]]; then
  T="$(mktemp -d)"
  curl -fsSL -o "$T/simde.tar.gz" https://github.com/simd-everywhere/simde/archive/refs/tags/v0.8.2.tar.gz
  tar -xzf "$T/simde.tar.gz" -C "$T"
  rm -rf "$B/simde" && mv "$T/simde-0.8.2" "$B/simde"
  rm -rf "$T"
fi

echo "== build and tests (debug, sanitizers)"
cmake -S "$ROOT" -B "$B/main" >/dev/null
cmake --build "$B/main" -j8 2>&1 | grep -E ' error' && exit 1
for t in test_core test_capture test_parser test_session test_aclock test_edid; do
  printf '%s: ' "$t"; "$B/main/$t" 2>&1 | tail -1
done
echo "== OBS plugin"
if [[ -d /Applications/OBS.app ]]; then
  cmake -S "$ROOT/plugins/obs-ripsaw" -B "$B/obs-plugin" >/dev/null
  cmake --build "$B/obs-plugin" -j8 2>&1 | grep -E ' error' && exit 1
  echo "built. Install it with scripts/install-obs-plugin.sh (quit OBS first)."
else
  echo "OBS isn't in /Applications: install OBS Studio 33 to build the plugin."
fi
