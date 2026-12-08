#!/usr/bin/env python3
"""Experimentos com o CB2100 (chip id 0x34, 112x96) via spidev.

Achados:
 - funciona com SPI_MODE_3 | SPI_CS_HIGH (=7). Com o CS como o ACPI descreve
   (ativo baixo) o sensor não responde.
 - leitura: tx "a8 reg", os dados vêm logo depois (índice 2).
 - escrita: 'a9 reg v0 [v1]'.
"""
import os, sys, time, subprocess
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from cbspi import Spi

W, H = 112, 96
INIT_34 = [  # (reg, b1, b2) da tabela 0x18001f160 do driver 3.2.32; frame a9 reg b2 b1
    (0x60,0x00,0x1b),(0x50,0x00,0x21),(0x61,0x00,0x00),(0x62,0x1a,0x00),(0x63,0x1a,0x00),
    (0x64,0x0a,0x04),(0x66,0x80,0x0f),(0x67,0x00,0x1b),(0x68,0x0f,0x00),(0x69,0x14,0x00),
    (0x6a,0x19,0x00),(0x6c,0x19,0x00),(0x40,0x00,0x43),(0x41,0x00,0x6f),(0x55,0x00,0x20),
    (0x5f,0x00,0x00),(0x52,0x00,0x27)]

class CB:
    def __init__(self):
        self.s = Spi(mode=7, speed=2_000_000)
    def x(self, *b):
        return self.s.xfer(bytes(b))
    def w(self, reg, *v):
        self.x(0xa9, reg, *v)
    def r(self, reg, n=1):
        return self.x(0xa8, reg, *([0] * n))[2:]
    def reset(self):
        g = lambda v: subprocess.run(["gpioset", "-c", "gpiochip0", "-t0", f"80={v}"], check=True)
        g(0); time.sleep(0.02); g(1); time.sleep(0.1)
    def irq(self):
        return subprocess.run(["gpioget", "-c", "gpiochip0", "--numeric", "202"],
                              capture_output=True, text=True).stdout.strip()
    def init(self):
        self.reset()
        self.x(0x4f, 0x80)
        self.w(0x4f, 0x80)
        cid = self.r(0xb9)[0]
        for reg, b1, b2 in INIT_34:
            self.w(reg, b2, b1)
        self.w(0x09, 0, 0)
        return cid
    def power_on(self):
        self.w(0x0c, 0); time.sleep(0.005)
        for _ in range(10):
            st = self.r(0x20, 2)
            if st == b"\x01\x02":
                return st
            time.sleep(0.01)
        return st
    def image(self):
        n = W * H
        raw = self.s.xfer_multi(bytes([0xa8, 0x06, 0x00]) + bytes(n))
        return raw[3:]

def pgm(path, data, w=W, h=H):
    with open(path, "wb") as f:
        f.write(b"P5\n%d %d\n255\n" % (w, h) + data)

if __name__ == "__main__":
    c = CB()
    print("chip", hex(c.init()), "irq", c.irq())
    print("status", c.power_on().hex(), "irq", c.irq())
    img = c.image()
    print("img len", len(img), "min/max/mean", min(img), max(img), sum(img) // len(img))
    pgm("/tmp/cb_raw.pgm", img)
