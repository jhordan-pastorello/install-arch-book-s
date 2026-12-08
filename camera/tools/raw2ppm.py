#!/usr/bin/env python3
"""Converte um frame RAW10 (16 bits LE, 1292x732, stride 2624) do hi1a1 em PPM (meia resolução, sem demosaic fino).
Uso: raw2ppm.py <arquivo.raw> <frame> <saida.ppm> [ordem: GRBG|BGGR|RGGB|GBRG]"""
import struct, sys
W, H, STRIDE = 1292, 732, 2624
fn, idx, out = sys.argv[1], int(sys.argv[2]), sys.argv[3]
order = sys.argv[4] if len(sys.argv) > 4 else "GRBG"
fsz = STRIDE * H
with open(fn, "rb") as f:
    f.seek(idx * fsz); buf = f.read(fsz)
row = lambda y: struct.unpack_from("<%dH" % W, buf, y * STRIDE)
vals = [v for y in range(0, H, 8) for v in row(y)[::8]]
print("min %d max %d mean %.1f" % (min(vals), max(vals), sum(vals) / len(vals)))
pos = {c: [] for c in "RGB"}
for i, c in enumerate(order):
    pos[c].append((i // 2, i % 2))
hi = sorted(vals)[int(len(vals) * 0.99)] or 1
pix = bytearray()
for y in range(0, H - 1, 2):
    r0, r1 = row(y), row(y + 1)
    rows = (r0, r1)
    for x in range(0, W - 1, 2):
        px = []
        for c in "RGB":
            s = sum(rows[dy][x + dx] for dy, dx in pos[c]) / len(pos[c])
            px.append(min(255, int(255 * (s / hi) ** (1 / 2.2))))
        pix += bytes(px)
with open(out, "wb") as f:
    f.write(b"P6\n%d %d\n255\n" % (W // 2, H // 2)); f.write(pix)
