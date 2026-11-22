#!/bin/zsh
# install-led-agent.sh: per-user background helper that turns the Ripsaw's LED off when the card is
# plugged in while OBS isn't using it (src/tools/ripsaw-led-agent.c). Idempotent.
#   1. builds a release copy in ~/Code/ripsaw-build/release (no sanitizers)
#   2. copies it to ~/Library/Application Support/ripsaw/ripsaw-led-agent and signs it ad-hoc
#   3. writes ~/Library/LaunchAgents/local.ripsaw.led-agent.plist (starts at login, restarts if it exits)
#   4. loads it now with launchctl (your user session only)
# No sudo. Nothing outside your home folder. Undo: scripts/uninstall-led-agent.sh
set -eu
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="$HOME/Code/ripsaw-build/release"
APPDIR="$HOME/Library/Application Support/ripsaw"
BIN="$APPDIR/ripsaw-led-agent"
LABEL="local.ripsaw.led-agent"
PLIST="$HOME/Library/LaunchAgents/$LABEL.plist"
LOG="$HOME/Library/Logs/obs-ripsaw/led-agent.log"

cmake -S "$ROOT" -B "$BUILD" -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$BUILD" --target ripsaw-led-agent 2>&1 | grep -E 'error|Built target' || true
file "$BUILD/ripsaw-led-agent" | grep -q arm64 || { echo "build failed or not arm64"; exit 1; }

mkdir -p "$APPDIR" "$HOME/Library/LaunchAgents" "$HOME/Library/Logs/obs-ripsaw"
launchctl bootout "gui/$(id -u)/$LABEL" 2>/dev/null || true
cp "$BUILD/ripsaw-led-agent" "$BIN"
codesign --force --sign - "$BIN" >/dev/null 2>&1
cat > "$PLIST" <<PL
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>Label</key><string>$LABEL</string>
  <key>ProgramArguments</key><array><string>$BIN</string></array>
  <key>RunAtLoad</key><true/>
  <key>KeepAlive</key><true/>
  <key>ProcessType</key><string>Background</string>
  <key>StandardOutPath</key><string>$LOG</string>
  <key>StandardErrorPath</key><string>$LOG</string>
</dict>
</plist>
PL
launchctl bootstrap "gui/$(id -u)" "$PLIST"
echo "installed: $BIN"
echo "login item: $PLIST (loaded now)"
echo "log: $LOG"
