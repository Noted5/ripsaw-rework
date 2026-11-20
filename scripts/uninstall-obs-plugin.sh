#!/bin/zsh
# uninstall-obs-plugin.sh: remove the obs-ripsaw plugin installed by install-obs-plugin.sh.
# Idempotent; touches only ~/Library/Application Support/obs-studio/plugins/obs-ripsaw.plugin.
set -eu
DEST="$HOME/Library/Application Support/obs-studio/plugins/obs-ripsaw.plugin"
if pgrep -x OBS >/dev/null; then echo "OBS is running: quit OBS first, then run this again."; exit 1; fi
if [[ -d "$DEST" ]]; then rm -rf "$DEST"; echo "removed: $DEST"; else echo "not installed: nothing to do ($DEST)"; fi
echo "kept: USB transcripts in ~/Library/Logs/obs-ripsaw/ (delete by hand if you want)"
