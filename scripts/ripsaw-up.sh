#!/bin/zsh
# ripsaw-up.sh: bring the Ripsaw up (video, audio, HDMI pass-through) with the approved,
# guarded sequence, doing only the steps that are still missing.
# Since Phase 4 this is a thin wrapper around `ripsawctl up` (libripsaw rs_bringup), which
# implements exactly the sequence this script used to run step by step.
# Usage: scripts/ripsaw-up.sh [EDID_FILE]
set -u
B="${RIPSAWCTL:-$HOME/Code/ripsaw-build/main/ripsawctl}"
EDID="${1:-re/extracted/edid_0x56e00.bin}"
"$B" up "$EDID" 2>&1 | grep -v -E '^Razer Ripsaw|^link:|claimed OK'
exit ${pipestatus[1]}
