#!/usr/bin/env python3
"""Acesso mínimo ao sensor CanvasBio CB2100 via /dev/spidev (sem dependências).

ACPI (SFPS): SPI0, modo 2 (CPOL=1, CPHA=0), 2 MHz, 8 bits, CS ativo baixo.
Protocolo (igual ao CB2000, que é o mesmo sensor atrás de uma ponte USB):
  a8 <reg> 00..  lê registrador  -> resposta 'ff 00 <valor...>'
  a9 <reg> <v..> escreve registrador
"""
import ctypes
import fcntl
import os
import struct
import sys

SPI_IOC_MAGIC = ord("k")


def _IOW(t, nr, size):
    return (1 << 30) | (size << 16) | (t << 8) | nr


SPI_IOC_WR_MODE = _IOW(SPI_IOC_MAGIC, 1, 1)
SPI_IOC_WR_BITS_PER_WORD = _IOW(SPI_IOC_MAGIC, 3, 1)
SPI_IOC_WR_MAX_SPEED_HZ = _IOW(SPI_IOC_MAGIC, 4, 4)


class spi_ioc_transfer(ctypes.Structure):
    _fields_ = [
        ("tx_buf", ctypes.c_uint64), ("rx_buf", ctypes.c_uint64),
        ("len", ctypes.c_uint32), ("speed_hz", ctypes.c_uint32),
        ("delay_usecs", ctypes.c_uint16), ("bits_per_word", ctypes.c_uint8),
        ("cs_change", ctypes.c_uint8), ("tx_nbits", ctypes.c_uint8),
        ("rx_nbits", ctypes.c_uint8), ("word_delay_usecs", ctypes.c_uint8),
        ("pad", ctypes.c_uint8),
    ]


def SPI_IOC_MESSAGE(n):
    return _IOW(SPI_IOC_MAGIC, 0, ctypes.sizeof(spi_ioc_transfer) * n)


class Spi:
    def __init__(self, path="/dev/spidev0.0", mode=2, speed=2_000_000):
        self.fd = os.open(path, os.O_RDWR)
        self.speed = speed
        fcntl.ioctl(self.fd, SPI_IOC_WR_MODE, struct.pack("B", mode))
        fcntl.ioctl(self.fd, SPI_IOC_WR_BITS_PER_WORD, struct.pack("B", 8))
        fcntl.ioctl(self.fd, SPI_IOC_WR_MAX_SPEED_HZ, struct.pack("I", speed))

    def xfer(self, data):
        n = len(data)
        tx = ctypes.create_string_buffer(bytes(data), n)
        rx = ctypes.create_string_buffer(n)
        t = spi_ioc_transfer(tx_buf=ctypes.addressof(tx), rx_buf=ctypes.addressof(rx),
                             len=n, speed_hz=self.speed, bits_per_word=8)
        fcntl.ioctl(self.fd, SPI_IOC_MESSAGE(1), t)
        return rx.raw

    def xfer_multi(self, data, chunk=4096):
        """Uma mensagem SPI (CS preso) com vários transfers de até 'chunk' bytes."""
        parts = [data[i:i + chunk] for i in range(0, len(data), chunk)]
        txs = [ctypes.create_string_buffer(bytes(p), len(p)) for p in parts]
        rxs = [ctypes.create_string_buffer(len(p)) for p in parts]
        arr = (spi_ioc_transfer * len(parts))()
        for i, p in enumerate(parts):
            arr[i] = spi_ioc_transfer(tx_buf=ctypes.addressof(txs[i]), rx_buf=ctypes.addressof(rxs[i]),
                                      len=len(p), speed_hz=self.speed, bits_per_word=8)
        fcntl.ioctl(self.fd, SPI_IOC_MESSAGE(len(parts)), arr)
        return b"".join(r.raw for r in rxs)

    def read_reg(self, reg, n=1):
        return self.xfer(bytes([0xA8, reg]) + bytes(n))

    def write_reg(self, reg, *vals):
        return self.xfer(bytes([0xA9, reg, *vals]))


if __name__ == "__main__":
    mode = int(sys.argv[1]) if len(sys.argv) > 1 else 2
    s = Spi(mode=mode)
    print("modo", mode, "raw 4f80:", s.xfer(b"\x4f\x80").hex())
    print("a9 4f 80:", s.write_reg(0x4F, 0x80).hex())
    for reg in (0xB9, 0x20, 0x3E):
        print("reg %02x ->" % reg, s.read_reg(reg, 2).hex())
