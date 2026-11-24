#!/bin/zsh
# Ripsaw for OBS: uninstaller. Removes everything Install.command added. OBS itself and its settings stay.
set -u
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

say "Ripsaw for OBS uninstaller"
say ""
if pgrep -x OBS >/dev/null; then
  say "OBS is open. Quit OBS (OBS > Quit OBS), then come back here."
  while pgrep -x OBS >/dev/null; do
    if [[ -t 0 ]]; then read -rs -k1 "?Press any key once OBS is closed." ; say ""; else sleep 2; fi
  done
fi

if [[ -d "$PLUGINS/obs-ripsaw.plugin" ]]; then rm -rf "$PLUGINS/obs-ripsaw.plugin"; say "Removed the OBS plugin."
else say "The OBS plugin wasn't installed."; fi

if [[ -f "$PLIST" ]]; then
  [[ -z "${RIPSAW_TEST_NO_LAUNCHCTL:-}" ]] && launchctl bootout "gui/$(id -u)/$LABEL" 2>/dev/null
  rm -f "$PLIST"
  say "Stopped and removed the LED helper."
else
  say "The LED helper wasn't installed."
fi

if [[ -d "$APPDIR" ]]; then rm -rf "$APPDIR"; say "Removed ~/Library/Application Support/ripsaw."; fi

if [[ -d "$LOGDIR" ]]; then
  ans=""
  if [[ -t 0 ]]; then read -r "ans?Also delete the logs in ~/Library/Logs/obs-ripsaw? [y/N] " || ans=""; else ans="${RIPSAW_ASSUME:-n}"; fi
  if [[ "$ans" == [Yy]* ]]; then rm -rf "$LOGDIR"; say "Deleted the logs."; else say "Kept the logs."; fi
fi

say ""
say "Done. The card's source stays listed in your OBS scenes until you remove it there."
finish 0
