#!/usr/bin/env python3
"""Joins vsync-counter's presented times with ripsawctl lagtrace's USB times by counter value.

Usage: lag-join.py PRESENTED.csv LAGTRACE.csv
For every counter seen on both sides it prints statistics of:
  first byte  - presented: Mac starts sending the frame on HDMI -> its first bytes reach the Mac over USB
  complete    - presented: -> the whole frame is in libripsaw
  span        = complete - first byte
All times are on the mach host clock (presentedTime is documented as the time the drawable was
displayed, which for a display is the start of that refresh)."""
import sys


def load(path, cols):
    rows = {}
    with open(path) as f:
        next(f)
        for line in f:
            p = line.strip().split(",")
            if len(p) == cols:
                rows[int(p[0])] = [int(x) for x in p[1:]]
    return rows


def stats(name, v):
    v = sorted(v)
    n = len(v)
    pct = lambda q: v[min(n - 1, int(q * n))]
    print(f"{name:22s} n={n:5d}  min {v[0]:6.2f}  p5 {pct(0.05):6.2f}  median {pct(0.5):6.2f}  "
          f"mean {sum(v) / n:6.2f}  p95 {pct(0.95):6.2f}  max {v[-1]:6.2f}  ms")


def main():
    pres = load(sys.argv[1], 2)
    usb = load(sys.argv[2], 3)
    common = sorted(set(pres) & set(usb))
    if not common:
        print("no counter value on both sides")
        return 1
    first = [(usb[k][0] - pres[k][0]) / 1e6 for k in common]
    done = [(usb[k][1] - pres[k][0]) / 1e6 for k in common]
    span = [(usb[k][1] - usb[k][0]) / 1e6 for k in common]
    print(f"presented {len(pres)}, captured with counter {len(usb)}, matched {len(common)}")
    stats("first byte - presented", first)
    stats("complete - presented", done)
    stats("span (first..complete)", span)
    return 0


if __name__ == "__main__":
    sys.exit(main())
