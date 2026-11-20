#!/bin/zsh
# ripsaw-up.sh: bring the Ripsaw up with the approved, guarded sequence, from whatever
# state it is in, and do only the steps that are still missing.
#   1. video   power-on state -> release, boardcfg, rxreset, edid, rxpower, vxmode
#              (already up -> skip; anything else -> refuse: replug for a clean power-on)
#   2. audio   FPGA audio format (A), GL730 reset release (G1), mixer set-up (G2), volumes (G3),
#              TI codec start-up (C1), audio source = HDMI (M1: PCA P0 0x72 -> 0x71)
#   3. HDMI OUT pass-through: txup (T1 -> T2 -> T3, then T5 HDMI audio if the monitor is HDMI)
# Every step is an approved ripsawctl command with its own guard; the script stops at
# the first failure. Usage: scripts/ripsaw-up.sh [EDID_FILE]
set -u
B="${RIPSAWCTL:-$HOME/Code/ripsaw-build/main/ripsawctl}"
EDID="${1:-re/extracted/edid_0x56e00.bin}"
get() { "$B" i2cget "$1" "$2" 2>/dev/null | awk '/^i2c/{print $NF}'; }
step() {
  local out; out=$("$B" "$@" 2>&1); local rc=$?
  echo "$out" | grep -E 'sent|OK|guard|readback|0x7D|0xFB|STOPPED|failed|nothing to do|pass-through|FPGA reg' | grep -v -E '^\s+[0-9]+ |claimed OK' | sed "s/^/  [$1] /"
  return $rc
}

# ---- 1. video ----
out0=$(get e8 02); out1=$(get e8 03); cfg1=$(get e8 07)
echo "state: PCA out0=$out0 out1=$out1 cfg1=$cfg1"
if [[ "$out0" == 0x31 && "$out1" == 0xCF && "$cfg1" == 0x89 ]]; then
  echo "video: power-on state, bringing up"
  step release   # exits 1 on purpose: the receiver id read fails while its reset is still held
  [[ "$(get e8 02)" == 0x32 ]] || { echo "release did not reach out0=0x32"; exit 1; }
  step boardcfg --send || exit 1
  step rxreset || exit 1
  step edid --send "$EDID" || exit 1
  step rxpower --send || exit 1
  step vxmode --send || exit 1
  out0=$(get e8 02); out1=$(get e8 03); cfg1=$(get e8 07)
elif [[ ( "$out0" == 0x72 || "$out0" == 0x71 ) && "$cfg1" == 0x09 && ( "$out1" == 0x4F || "$out1" == 0xCF ) ]]; then
  # (0x30 is the TI codec, not a VX8897: its reg 0x8A is no longer a valid "vxmode done" check)
  rep=$(get 64 7d); pwr=$(get 40 0c)
  if [[ "$rep" != 0x01 || "$pwr" != 0x42 ]]; then
    echo "partly up (EDID $rep, receiver power $pwr): replug the card for a clean power-on"; exit 2
  fi
  echo "video: already up"
else
  echo "unknown state: replug the card for a clean power-on"; exit 2
fi

# ---- 2. audio ----
[[ "$(get 20 07)" == 0x0F ]] && echo "audio: FPGA format already set" || { step audiofmt --send || exit 1; }
if [[ "$out1" == 0x4F ]]; then
  step glreset --send || exit 1   # G1: release the GL730 from reset (P1 0x4F -> 0xCF)
fi
gl47=$(get 94 47)
case "$gl47" in
  0x3F) step glinit --send || exit 1; step glvol --send || exit 1 ;;   # fresh after reset: G2 + G3
  0x01) step glvol --send || exit 1 ;;                                  # G2 done: G3
  0x00) echo "audio: mixer already set up" ;;
  *)    echo "audio: unexpected GL730 reg 0x47 = $gl47, mixer left alone" ;;
esac

codec3=$(get 30 03)
if [[ "$codec3" == 0x10 ]]; then
  if [[ "$(get e8 02)" == 0x72 ]]; then step codecinit --send || exit 1     # C1 (its reset pulse uses P0 0x72/0x52)
  else echo "audio: codec at defaults but P0 is not 0x72; codec left alone"; fi
elif [[ "$codec3" == 0x91 ]]; then echo "audio: codec already running"
else echo "audio: unexpected codec reg 3 = $codec3, codec left alone"; fi
case "$(get e8 02)" in
  0x72) step audiomux --send || exit 1 ;;                               # M1: HDMI audio source
  0x71) echo "audio: source already HDMI" ;;
  *)    echo "audio: unexpected P0 = $(get e8 02), source left alone" ;;
esac

# ---- 3. HDMI OUT pass-through ----
step txup --send || exit 1
echo "up: done (keep the pass-through alive across monitor power cycles with 'run' or 'txwatch')"
