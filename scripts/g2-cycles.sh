#!/bin/zsh
# g2-cycles.sh: Gate G2 stop/start test. Runs `ripsawctl run SECS` N times
# (each run = approved batch R start, stream, batch R stop) and checks every
# cycle: frames ~= 60 * SECS, no frame-id gaps, no ring drops, no USB errors.
# Usage: scripts/g2-cycles.sh [N=20] [SECS=3]
set -u
B="${RIPSAWCTL:-$HOME/Code/ripsaw-build/main/ripsawctl}"
N="${1:-20}"; SECS="${2:-3}"
fail=0
for i in $(seq 1 "$N"); do
  out=$("$B" run "$SECS" 2>&1); rc=$?
  s=$(echo "$out" | grep '^summary:')
  ok=$(echo "$s" | sed -E 's/.*assembler ok ([0-9]+).*/\1/')
  gaps=$(echo "$s" | sed -E 's/.*frame-id gaps ([0-9]+).*/\1/')
  drops=$(echo "$s" | sed -E 's/.*ring drops ([0-9]+).*/\1/')
  uerr=$(echo "$s" | sed -E 's/.*usb: [0-9]+ ok ([0-9]+) timeouts ([0-9]+) errors.*/\1+\2/')
  fps=$(echo "$s" | sed -E 's/.*\(([0-9.]+) fps\).*/\1/')
  verdict=PASS
  min=$(( 60 * SECS - 3 ))
  if [[ $rc -ne 0 || -z "$ok" || $ok -lt $min || $gaps -ne 0 || $drops -ne 0 || "$uerr" != "0+0" ]]; then verdict=FAIL; fail=$((fail+1)); fi
  printf "cycle %2d: %s  frames_ok=%s fps=%s id_gaps=%s ring_drops=%s usb_to+err=%s exit=%s\n" "$i" "$verdict" "$ok" "$fps" "$gaps" "$drops" "$uerr" "$rc"
done
echo "result: $((N-fail))/$N cycles passed"
[[ $fail -eq 0 ]]
