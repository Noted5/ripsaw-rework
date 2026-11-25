#!/bin/zsh
# install-obs-plugin.sh: build (if needed) and install the obs-ripsaw OBS Studio plugin for
# the current user. Idempotent: re-running replaces the installed copy and says what changed.
#   1. builds ~/Code/ripsaw-build/obs-plugin/obs-ripsaw.plugin (CMake)
#   2. copies it to ~/Library/Application Support/obs-studio/plugins/obs-ripsaw.plugin
#   3. adds the Razer EDID (local file, never committed) as Resources/ripsaw-edid.bin if it is there,
#      so "Razer original" stays selectable; without it the plugin uses its own "Ripsaw rework" EDID
#   4. signs the bundle ad-hoc (codesign --sign -); OBS allows this (disable-library-validation)
# Nothing outside your home folder is touched. No sudo.
set -eu
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="$HOME/Code/ripsaw-build/obs-plugin"
SRC_BUNDLE="$BUILD/obs-ripsaw.plugin"
DEST_DIR="$HOME/Library/Application Support/obs-studio/plugins"
DEST="$DEST_DIR/obs-ripsaw.plugin"
EDID="${1:-$ROOT/re/extracted/edid_0x56e00.bin}"
PIN=e01e7501a633651b6a0fbc865ca1a128c55685ccc2572c38aa498b14502fab6b

if pgrep -x OBS >/dev/null; then echo "OBS is running: quit OBS first, then run this again."; exit 1; fi
if [[ -f "$EDID" ]]; then
  sum=$(shasum -a 256 "$EDID" | awk '{print $1}')
  [[ "$sum" == "$PIN" ]] || { echo "EDID file is not the verified Razer EDID (sha256 $sum)"; exit 1; }
fi

echo "build: $BUILD"
cmake -S "$ROOT/plugins/obs-ripsaw" -B "$BUILD" >/dev/null
cmake --build "$BUILD" 2>&1 | grep -E 'error|Built target' || true
[[ -f "$SRC_BUNDLE/Contents/MacOS/obs-ripsaw" ]] || { echo "build failed"; exit 1; }
file "$SRC_BUNDLE/Contents/MacOS/obs-ripsaw" | grep -q 'arm64' || { echo "not an arm64 binary"; exit 1; }

mkdir -p "$DEST_DIR"
if [[ -d "$DEST" ]]; then echo "replacing: $DEST"; rm -rf "$DEST"; else echo "installing: $DEST"; fi
ditto "$SRC_BUNDLE" "$DEST"
if [[ -f "$EDID" ]]; then cp "$EDID" "$DEST/Contents/Resources/ripsaw-edid.bin"; echo "added: Razer EDID (optional)"; else echo "no Razer EDID file: the plugin uses Ripsaw rework"; fi
codesign --force --sign - "$DEST" >/dev/null 2>&1
codesign --verify "$DEST" && echo "signed: ad-hoc ($(codesign -dv "$DEST" 2>&1 | grep -E '^Signature' | head -1))"
echo "done. Start OBS, add a source: + > Razer Ripsaw. Logs: ~/Library/Logs/obs-ripsaw/ (USB transcript) and OBS's log."
echo "note: while OBS uses the card, ripsawctl cannot open it (one owner at a time)."
