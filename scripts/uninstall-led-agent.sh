#!/bin/zsh
# uninstall-led-agent.sh: stops and removes the LED helper installed by install-led-agent.sh.
set -eu
LABEL="local.ripsaw.led-agent"
launchctl bootout "gui/$(id -u)/$LABEL" 2>/dev/null && echo "stopped: $LABEL" || echo "not running: $LABEL"
rm -f "$HOME/Library/LaunchAgents/$LABEL.plist" && echo "removed: ~/Library/LaunchAgents/$LABEL.plist"
rm -f "$HOME/Library/Application Support/ripsaw/ripsaw-led-agent" && echo "removed: ~/Library/Application Support/ripsaw/ripsaw-led-agent"
rmdir "$HOME/Library/Application Support/ripsaw" 2>/dev/null || true
echo "done (the log ~/Library/Logs/obs-ripsaw/led-agent.log is kept)"
