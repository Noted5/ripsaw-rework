#!/bin/zsh
# make-installer.sh: builds the "Ripsaw for OBS" package for installing on another Mac.
#   - OBS plugin (release build, ad-hoc signed) with the built-in "Ripsaw rework" EDID (decision 021)
#   - ripsaw-led-agent and ripsawctl with libusb linked in (no Homebrew needed on the other Mac)
#   - installer/Install.command, Uninstall.command, "Read me.txt"
# Output: ~/Code/ripsaw-build/dist/Ripsaw for OBS/ and a zip of it (also copied to the Desktop).
# No Razer data goes in: the Razer EDID file is left out, and the package fails if one is found.
set -eu
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
B="$HOME/Code/ripsaw-build"
TOOLS="$B/dist-tools"
PLUG="$B/obs-plugin"
DIST="$B/dist"
PKG="$DIST/Ripsaw for OBS"

echo "== tests (debug build, sanitizers)"
cmake --build "$B/main" -j8 2>&1 | grep -E ' error' && exit 1
for t in test_core test_capture test_parser test_session test_aclock test_edid; do
  "$B/main/$t" >/dev/null 2>&1 || { echo "test failed: $t"; exit 1; }
done
echo "all tests pass"

echo "== tools (release, static libusb)"
cmake -S "$ROOT" -B "$TOOLS" -DCMAKE_BUILD_TYPE=Release -DRS_STATIC_LIBUSB=ON -DCMAKE_OSX_DEPLOYMENT_TARGET=26.0 >/dev/null
cmake --build "$TOOLS" --target ripsaw-led-agent ripsawctl -j8 2>&1 | grep -E ' error' && exit 1

echo "== plugin"
cmake -S "$ROOT/plugins/obs-ripsaw" -B "$PLUG" -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$PLUG" -j8 2>&1 | grep -E ' error' && exit 1
"$PLUG/render-screens" "$(mktemp -d)" >/dev/null || { echo "status screen check failed"; exit 1; }

echo "== package"
rm -rf "$PKG"
mkdir -p "$PKG/payload"
ditto "$PLUG/obs-ripsaw.plugin" "$PKG/payload/obs-ripsaw.plugin"
rm -f "$PKG/payload/obs-ripsaw.plugin/Contents/Resources/ripsaw-edid.bin"
codesign --force --sign - "$PKG/payload/obs-ripsaw.plugin" >/dev/null 2>&1
cp "$TOOLS/ripsaw-led-agent" "$TOOLS/ripsawctl" "$PKG/payload/"
codesign --force --sign - "$PKG/payload/ripsaw-led-agent" "$PKG/payload/ripsawctl" >/dev/null 2>&1
cp "$ROOT/installer/Install.command" "$ROOT/installer/Uninstall.command" "$ROOT/installer/Read me.txt" "$PKG/"
chmod 755 "$PKG/Install.command" "$PKG/Uninstall.command"
rev="$(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null || echo unknown)"
dirty="$(git -C "$ROOT" status --porcelain 2>/dev/null | grep -q . && echo "+local changes" || true)"
printf '%s (%s%s)\nbuilt %s\n' "$(date +%Y-%m-%d)" "$rev" "${dirty:+ $dirty}" "$(date '+%Y-%m-%d %H:%M')" > "$PKG/payload/VERSION"

# no Razer data: no EDID file, and no copy of the Razer EDID bytes anywhere in the package
if find "$PKG" -name '*.bin' | grep -q .; then echo "unexpected .bin file in the package"; exit 1; fi
RAZER="$ROOT/re/extracted/edid_0x56e00.bin"
if [[ -f "$RAZER" ]]; then
  needle="$(xxd -p -s 8 -l 16 "$RAZER" | tr -d '\n')" # maker, product and name area of the Razer image
  find "$PKG" -type f -print0 | while IFS= read -r -d '' f; do
    if xxd -p "$f" | tr -d '\n' | grep -q "$needle"; then echo "Razer EDID bytes found in $f"; exit 1; fi
  done
fi

# every binary must be arm64 and need nothing outside macOS and OBS
for f in "$PKG/payload/ripsaw-led-agent" "$PKG/payload/ripsawctl" "$PKG/payload/obs-ripsaw.plugin/Contents/MacOS/obs-ripsaw"; do
  file "$f" | grep -q arm64 || { echo "not arm64: $f"; exit 1; }
  if otool -L "$f" | tail -n +2 | grep -vE '/System/Library/|/usr/lib/|@rpath/(libobs|obs-frontend-api)' | grep -q .; then
    echo "depends on something outside macOS/OBS: $f"; otool -L "$f"; exit 1
  fi
done

zip="$DIST/Ripsaw-for-OBS-$(date +%Y-%m-%d)-$rev.zip"
rm -f "$zip"
(cd "$DIST" && ditto -c -k --keepParent "Ripsaw for OBS" "$zip")
cp "$zip" "$HOME/Desktop/"
echo "package: $PKG"
echo "zip:     $zip ($(du -h "$zip" | cut -f1)), copied to ~/Desktop"
echo "sha256:  $(shasum -a 256 "$zip" | cut -d' ' -f1)"
