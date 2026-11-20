#!/bin/zsh
# ripsaw-up.sh: bring the Ripsaw up with the approved, guarded sequence.
#   power-on state -> release, boardcfg, rxreset, edid, rxpower, vxmode
#   already up     -> nothing to do
#   anything else  -> refuse (replug the card for a clean power-on)
# Every step is an approved ripsawctl command with its own guard; the script
# stops at the first failure. Usage: scripts/ripsaw-up.sh [EDID_FILE]
set -u
B="${RIPSAWCTL:-$HOME/Code/ripsaw-build/main/ripsawctl}"
EDID="${1:-re/extracted/edid_0x56e00.bin}"
get() { "$B" i2cget "$1" "$2" 2>/dev/null | awk '/^i2c/{print $NF}'; }
step() {
  local out; out=$("$B" "$@" 2>&1); local rc=$?
  echo "$out" | grep -E 'sent|OK|guard|readback|0x7D|0xFB|STOPPED|failed' | grep -v -E '^\s+[0-9]+ ' | sed "s/^/  [$1] /"
  return $rc
}
out0=$(get e8 02); out1=$(get e8 03); cfg1=$(get e8 07)
echo "state: PCA out0=$out0 out1=$out1 cfg1=$cfg1"
if [[ "$out0" == 0x72 && "$out1" == 0x4F && "$cfg1" == 0x09 ]]; then
  rep=$(get 64 7d); pwr=$(get 40 0c); vx=$(get 30 8a)
  if [[ "$rep" == 0x01 && "$pwr" == 0x42 && "$vx" == 0x02 ]]; then echo "already up (EDID active, receiver powered, VX8897 outputs on)"; exit 0; fi
  echo "partly up (EDID $rep, receiver power $pwr, VX8897 $vx): replug the card for a clean power-on"; exit 2
fi
if [[ "$out0" != 0x31 || "$out1" != 0xCF || "$cfg1" != 0x89 ]]; then echo "unknown state: replug the card for a clean power-on"; exit 2; fi
step release   # exits 1 on purpose: the receiver id read fails while its reset is still held
[[ "$(get e8 02)" == 0x32 ]] || { echo "release did not reach out0=0x32"; exit 1; }
step boardcfg --send || exit 1
step rxreset || exit 1
step edid --send "$EDID" || exit 1
step rxpower --send || exit 1
step vxmode --send || exit 1
echo "up: done"
