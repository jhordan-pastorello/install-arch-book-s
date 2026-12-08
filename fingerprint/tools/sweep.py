#!/usr/bin/env python3
"""Arma a detecção, espera o dedo (linha 202 ou brilho) e salva capturas em /tmp/cbf_*.png."""
import sys, time, zlib, struct
sys.path.insert(0, "/home/jhordanpastorello/Projetos/book-s-fingerprint")
from cb2100 import *

def png(path, data, w=W, h=H, scale=4):
    rows = b""
    for y in range(h):
        line = bytes(v for v in data[y * w:(y + 1) * w] for _ in range(scale))
        rows += (b"\x00" + line) * scale
    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w * scale, h * scale, 8, 0, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))

c = CB()
print("chip", hex(c.init()), "pwr", c.power_on().hex(), flush=True)

def arm():
    c.w(0x5d, 0x4d, 0); c.w(0x51, 0xa8, 0x25); c.w(0x03, 0); c.w(0x38, 1, 0); c.w(0x10, 0x60, 0)
    c.w(0x3b, 0x14, 0); c.w(0x3d, 0xff, 0x0f); c.w(0x26, 0x30, 0); c.w(0x2f, 0xf6, 0xff)
    c.w(0x09, 0, 0); c.w(0x0c, 0); time.sleep(0.02); c.r(0x20, 2); time.sleep(0.014); c.w(0x04, 0)

def cap(v5d, v51):
    c.r(0x08); c.w(0x09, 0, 0); c.r(0x3e, 2); c.w(0x03, 0, 0); c.r(0x20, 2)
    c.w(0x0d, 0); c.w(0x10, 0, 1); c.w(0x26, 0, 0); c.w(0x09, 0, 0); c.w(0x0c, 0); time.sleep(0.012)
    c.r(0x20, 2)
    c.w(0x5d, *v5d); c.w(0x51, *v51); c.w(0x04, 0, 0); c.w(0x09, 0, 0)
    return c.image()


GRID = [((0x4d, 0), (e, 0x25)) for e in (0x08, 0x18, 0x28, 0x38, 0x48, 0x58, 0x68, 0x78, 0x88, 0x98, 0xa8, 0xc8)]
t0 = time.time(); rounds = 0
while time.time() - t0 < float(sys.argv[1] if len(sys.argv) > 1 else 600) and rounds < 3:
    arm()
    fired = False
    for _ in range(30):
        if c.irq() == "1":
            fired = True; break
        time.sleep(0.015)
    if not fired:
        continue
    time.sleep(0.2)
    res = []
    for v5d, v51 in GRID:
        i = cap(v5d, v51)
        m = sum(i) / len(i)
        tag = "%d_%02x" % (rounds, v51[0])
        png(f"/tmp/sw_{tag}.png", i); pgm(f"/tmp/sw_{tag}.pgm", i)
        res.append("%02x=%.0f" % (v51[0], m))
    print("%.1fs" % (time.time() - t0), " ".join(res), flush=True)
    rounds += 1
    time.sleep(1.5)
print("fim", rounds)
