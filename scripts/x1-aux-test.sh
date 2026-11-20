#!/bin/zsh
# Batch X1 test (docs/batches/X1-aux-mix-test.md): does the Aux jack reach the TI codec's LINE2?
# Needs: OBS closed, console on a silent screen (HDMI locked), music playing into the Aux jack.
# Captures 5 s of audio with LINE2 off, on, off again, and prints the RMS of each.
set -u
cd "$(dirname "$0")/.."
B=~/Code/ripsaw-build/main/ripsawctl
OUT=captures/raw/x1; mkdir -p "$OUT"
T="captures/transcripts/$(date +%Y-%m-%d-%H%M%S)-x1-aux-test.txt"
cap() { RS_SIDE_FILE="$OUT/$1.raw" "$B" --transcript "$T" run 5 >/dev/null 2>&1 || echo "capture $1 failed"; }
cap off1
"$B" --transcript "$T" x1 on --send | grep X1 || { echo "X1 on refused or failed"; exit 1; }
cap on
"$B" --transcript "$T" x1 off --send | grep X1
cap off2
python3 -I - "$OUT" <<'PY'
import sys, struct, math, os
d = sys.argv[1]
for n in ("off1", "on", "off2"):
    p = os.path.join(d, n + ".raw")
    b = open(p, "rb").read() if os.path.exists(p) else b""
    b = b[: len(b) // 4 * 4]
    if not b: print(f"{n:5s}: no audio"); continue
    s = struct.unpack("<%dh" % (len(b) // 2), b)
    l, r = s[0::2], s[1::2]
    rms = lambda x: math.sqrt(sum(v * v for v in x) / len(x)) if x else 0
    db = lambda v: 20 * math.log10(v / 32768) if v > 0 else -120
    print(f"{n:5s}: {len(l)/48000:4.1f} s  RMS L {db(rms(l)):6.1f} dBFS  R {db(rms(r)):6.1f} dBFS")
PY
echo "transcript: $T"
