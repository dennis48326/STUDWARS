"""Dump TOT's static level and area tables from main.dol.

Levels: 802290A8, 0xB4 (180) entries x 0x78 bytes: +0x00 flags (word; 0x40 tested by main), +0x04 directory, +0x08 name,
+0x2C area index (byte; 255 in the DOL for every level: filled at run time). Areas: 8022E508 (right after the levels),
29 entries x 0x6C: +0x00 directory, +0x04 name, +0x08 code ("e4_01"), +0x0C control, +0x10 mini camera, +0x18 lock,
+0x2E flags (byte), +0x33.. bytes, +0x3C byte.

Usage: python tables.py <main.dol> <levels.tsv> <areas.tsv>
"""
import os
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "..", "decomp", "tools"))
from dol import Dol  # noqa: E402

LEVELS, LSIZE, LCOUNT = 0x802290A8, 0x78, 0xB4
AREAS, ASIZE = 0x8022E508, 0x6C


def main():
    d = Dol(sys.argv[1])

    def rd(a, n):
        s = d.section_at(a)
        return s.data[a - s.addr:a - s.addr + n]

    def ptr(v):
        return d.cstr(v) if v and d.section_at(v) else ""

    with open(sys.argv[2], "w") as w:
        w.write("index\taddress\tflags\tdir\tname\tarea\traw\n")
        for i in range(LCOUNT):
            a = LEVELS + i * LSIZE
            b = rd(a, LSIZE)
            f, p1, p2 = struct.unpack(">3I", b[:12])
            w.write(f"{i}\t{a:08X}\t{f:08X}\t{ptr(p1)}\t{ptr(p2)}\t{b[0x2C]}\t{b.hex()}\n")
    n = 0
    with open(sys.argv[3], "w") as w:
        w.write("index\taddress\tdir\tname\tcode\tcontrol\tminicam\tlock\tflags2E\traw\n")
        while True:
            a = AREAS + n * ASIZE
            b = rd(a, ASIZE)
            p = struct.unpack(">7I", b[:28])
            if not ptr(p[0]):
                break
            w.write(f"{n}\t{a:08X}\t{ptr(p[0])}\t{ptr(p[1])}\t{ptr(p[2])}\t{ptr(p[3])}\t{ptr(p[4])}\t{ptr(p[6])}\t"
                    f"{b[0x2E]:02X}\t{b.hex()}\n")
            n += 1
    print(f"levels {LCOUNT}, areas {n}")


if __name__ == "__main__":
    main()
