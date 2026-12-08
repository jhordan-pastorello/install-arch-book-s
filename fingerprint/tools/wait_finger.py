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

VARIANTS = {"a": ((0x4d, 0), (0x88, 0x01)), "b": ((0x4d, 0), (0xa8, 0x25)), "c": ((0x3d, 0), (0x68, 0x01))}
t0 = time.time(); saved = 0
while time.time() - t0 < float(sys.argv[1] if len(sys.argv) > 1 else 180) and saved < 3:
    arm()
    fired = False
    for _ in range(30):
        if c.irq() == "1":
            fired = True; break
        time.sleep(0.015)
    imgs = {k: cap(*v) for k, v in VARIANTS.items()}
    means = {k: sum(i) / len(i) for k, i in imgs.items()}
    if fired or max(means.values()) > 15:
        time.sleep(0.15)
        imgs2 = {k + "2": cap(*v) for k, v in VARIANTS.items()}
        imgs.update(imgs2)
        for k, i in imgs.items():
            png(f"/tmp/cbf_{saved}_{k}.png", i); pgm(f"/tmp/cbf_{saved}_{k}.pgm", i)
        print("%.1fs irq=%s means=%s" % (time.time() - t0, fired,
              {k: round(sum(i) / len(i), 1) for k, i in imgs.items()}), flush=True)
        saved += 1
        time.sleep(1.0)
print("fim, salvas", saved)
