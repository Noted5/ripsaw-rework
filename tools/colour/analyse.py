#!/usr/bin/env python3
"""Compare a captured UYVY 1920x1080 frame of tools/colour/pattern.html with the values each
YCbCr encoding would give (BT.709 / BT.601, limited / full range). Usage: analyse.py FRAME.yuv"""
import sys
W, H = 1920, 1080
d = open(sys.argv[1], 'rb').read()
assert len(d) >= W * H * 2, 'frame too short'

def patch(cx, cy, r=40):
    ys = cbs = crs = n = 0
    for y in range(cy - r, cy + r):
        row = y * W * 2
        for x in range((cx - r) & ~1, cx + r, 2):
            o = row + x * 2
            cb, y0, cr, y1 = d[o], d[o + 1], d[o + 2], d[o + 3]
            ys += y0 + y1; cbs += cb * 2; crs += cr * 2; n += 2
    return ys / n, cbs / n, crs / n

def enc(rgb, kr, kb, full):
    r, g, b = (v / 255 for v in rgb)
    y = kr * r + (1 - kr - kb) * g + kb * b
    cb = (b - y) / (2 * (1 - kb)); cr = (r - y) / (2 * (1 - kr))
    if full: return 255 * y, 128 + 255 * cb, 128 + 255 * cr
    return 16 + 219 * y, 128 + 224 * cb, 128 + 224 * cr

bars = [(255,255,255),(255,255,0),(0,255,255),(0,255,0),(255,0,255),(255,0,0),(0,0,255),(0,0,0)]
greys = [0, 16, 32, 64, 128, 192, 235, 255]
cols = [int((i + 0.5) * W / 8) for i in range(8)]
meas = [patch(x, H // 4) for x in cols] + [patch(x, 3 * H // 4) for x in cols]
ref = bars + [(v, v, v) for v in greys]
names = ['white','yellow','cyan','green','magenta','red','blue','black'] + ['grey%d' % v for v in greys]
modes = {'709 limited': (0.2126, 0.0722, False), '709 full': (0.2126, 0.0722, True),
         '601 limited': (0.299, 0.114, False), '601 full': (0.299, 0.114, True)}
print('%-9s %18s   %s' % ('patch', 'measured Y Cb Cr', '  '.join('%-18s' % m for m in modes)))
err = {m: 0.0 for m in modes}
for nm, m, rgb in zip(names, meas, ref):
    exp = {k: enc(rgb, *v) for k, v in modes.items()}
    for k in modes: err[k] += sum((a - b) ** 2 for a, b in zip(m, exp[k]))
    print('%-9s %5.1f %5.1f %5.1f   %s' % (nm, *m, '  '.join('%5.1f %5.1f %5.1f' % e for e in exp.values())))
print('\nRMS error per encoding (lower = better match):')
for k in sorted(err, key=err.get): print('  %-12s %6.2f' % (k, (err[k] / (len(meas) * 3)) ** 0.5))
