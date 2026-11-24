#!/bin/zsh
# Ripsaw for OBS: installer. Double-click it in Finder (or run: zsh "Install.command").
# Installs for the current user only. No admin password, nothing outside your home folder:
#   ~/Library/Application Support/obs-studio/plugins/obs-ripsaw.plugin   the OBS plugin
#   ~/Library/Application Support/ripsaw/                                 LED helper + ripsawctl tool
#   ~/Library/LaunchAgents/local.ripsaw.led-agent.plist                   starts the LED helper at login (optional)
# Undo everything with Uninstall.command.
set -u
HERE="${0:A:h}"
PAYLOAD="$HERE/payload"
PLUGINS="$HOME/Library/Application Support/obs-studio/plugins"
APPDIR="$HOME/Library/Application Support/ripsaw"
LABEL="local.ripsaw.led-agent"
PLIST="$HOME/Library/LaunchAgents/$LABEL.plist"
LOGDIR="$HOME/Library/Logs/obs-ripsaw"

say() { print -r -- "$@"; }
finish() {
  say ""
  [[ -t 0 ]] && { read -rs -k1 "?Press any key to close this window." ; say ""; }
  exit "$1"
}
ask_yes() { # ask_yes "question" default(y/n)
  local ans=""
  if [[ -n "${RIPSAW_ASSUME:-}" ]]; then ans="$RIPSAW_ASSUME" # tests: answer every question the same way
  elif [[ -t 0 ]]; then read -r "ans?$1 " || ans=""
  else read -r ans || ans=""; fi
  [[ -z "$ans" ]] && ans="$2"
  [[ "$ans" == [Yy]* ]]
}

say "Ripsaw for OBS installer"
[[ -f "$PAYLOAD/VERSION" ]] && say "Version: $(head -1 "$PAYLOAD/VERSION")"
say ""

# ---- checks
if [[ "$(uname -m)" != "arm64" ]]; then
  say "This Mac has an Intel processor. Ripsaw for OBS needs a Mac with Apple silicon (M1 or later)."
  finish 1
fi
osmajor="$(sw_vers -productVersion | cut -d. -f1)"
if (( osmajor < 26 )); then
  say "This Mac runs macOS $(sw_vers -productVersion). Ripsaw for OBS needs macOS 26 or later."
  finish 1
fi
OBSAPP=""
for a in "/Applications/OBS.app" "$HOME/Applications/OBS.app"; do [[ -d "$a" ]] && { OBSAPP="$a"; break; }; done
if [[ -z "$OBSAPP" ]]; then
  say "OBS isn't installed in Applications. Install OBS Studio 33 from obsproject.com first, then run this again."
  finish 1
fi
obsver="$(defaults read "$OBSAPP/Contents/Info.plist" CFBundleShortVersionString 2>/dev/null || echo "?")"
say "Found OBS $obsver."
if [[ "$obsver" != 33.* ]]; then
  say "The plugin was built for OBS 33. Other versions may not load it."
  ask_yes "Install anyway? [y/N]" n || finish 1
fi
for f in "$PAYLOAD/obs-ripsaw.plugin/Contents/MacOS/obs-ripsaw" "$PAYLOAD/ripsaw-led-agent" "$PAYLOAD/ripsawctl"; do
  [[ -f "$f" ]] || { say "The package is incomplete (missing ${f:t}). Unzip it again and retry."; finish 1; }
done

# files copied from another Mac carry a quarantine flag that would stop OBS from loading the plugin
xattr -dr com.apple.quarantine "$HERE" 2>/dev/null || true

if pgrep -x OBS >/dev/null; then
  say "OBS is open. Quit OBS (OBS > Quit OBS), then come back here."
  while pgrep -x OBS >/dev/null; do
    if [[ -t 0 ]]; then read -rs -k1 "?Press any key once OBS is closed." ; say ""; else sleep 2; fi
  done
fi

# ---- plugin
mkdir -p "$PLUGINS"
if [[ -d "$PLUGINS/obs-ripsaw.plugin" ]]; then say "Replacing the installed plugin."; rm -rf "$PLUGINS/obs-ripsaw.plugin"; fi
ditto "$PAYLOAD/obs-ripsaw.plugin" "$PLUGINS/obs-ripsaw.plugin" || { say "Could not copy the plugin."; finish 1; }
xattr -dr com.apple.quarantine "$PLUGINS/obs-ripsaw.plugin" 2>/dev/null || true
codesign --force --sign - "$PLUGINS/obs-ripsaw.plugin" >/dev/null 2>&1
if codesign --verify "$PLUGINS/obs-ripsaw.plugin" 2>/dev/null; then say "Installed the OBS plugin."
else say "Installed the OBS plugin (signature check failed; OBS may refuse to load it)."; fi

# ---- tools
mkdir -p "$APPDIR" "$LOGDIR"
for tool in ripsawctl ripsaw-led-agent; do
  if [[ "$tool" == ripsaw-led-agent ]] && [[ -z "${RIPSAW_TEST_NO_LAUNCHCTL:-}" ]]; then
    launchctl bootout "gui/$(id -u)/$LABEL" 2>/dev/null || true # a running helper keeps the old file busy
  fi
  cp "$PAYLOAD/$tool" "$APPDIR/$tool" && chmod 755 "$APPDIR/$tool"
  xattr -d com.apple.quarantine "$APPDIR/$tool" 2>/dev/null || true
  codesign --force --sign - "$APPDIR/$tool" >/dev/null 2>&1
done
say "Installed the tools in ~/Library/Application Support/ripsaw."

# ---- LED helper (optional)
say ""
say "The card's LED is steady red whenever it has power. The LED helper turns it off when you plug the card in"
say "and OBS isn't using it. It runs quietly in the background and starts at login."
if ask_yes "Install the LED helper? [Y/n]" y; then
  mkdir -p "$HOME/Library/LaunchAgents"
  cat > "$PLIST" <<PL
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>Label</key><string>$LABEL</string>
  <key>ProgramArguments</key><array><string>$APPDIR/ripsaw-led-agent</string></array>
  <key>RunAtLoad</key><true/>
  <key>KeepAlive</key><true/>
  <key>ProcessType</key><string>Background</string>
  <key>StandardOutPath</key><string>$LOGDIR/led-agent.log</string>
  <key>StandardErrorPath</key><string>$LOGDIR/led-agent.log</string>
</dict>
</plist>
PL
  if [[ -n "${RIPSAW_TEST_NO_LAUNCHCTL:-}" ]]; then
    say "Installed the LED helper (test mode: not started)."
  elif launchctl bootstrap "gui/$(id -u)" "$PLIST" 2>/dev/null; then
    say "Installed and started the LED helper."
  else
    say "Installed the LED helper; it starts at your next login."
  fi
else
  if [[ -f "$PLIST" ]]; then
    [[ -z "${RIPSAW_TEST_NO_LAUNCHCTL:-}" ]] && launchctl bootout "gui/$(id -u)/$LABEL" 2>/dev/null
    rm -f "$PLIST"
    say "Removed the LED helper that was installed before."
  else
    say "Skipped the LED helper."
  fi
fi

[[ -f "$PAYLOAD/VERSION" ]] && cp "$PAYLOAD/VERSION" "$APPDIR/VERSION"

say ""
say "Done. Next:"
say "  1. Plug the Ripsaw into a USB 3 port. If macOS asks whether to allow the accessory, click Allow."
say "  2. Open OBS, click + under Sources and choose Razer Ripsaw."
say "  3. Your options (LED, brightness, volume, status screens) are in the source's Properties."
if [[ -t 0 ]] && ask_yes "Open OBS now? [y/N]" n; then open -a "$OBSAPP"; fi
finish 0
