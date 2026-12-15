"""Dump TOT's static level and area tables from main.dol.

Levels: 802290A4, 0xB4 (180) entries x 0x78 bytes (LSW1: 801D68E0, 127 x 0xA8): +0x04 flags (word; 0x40 tested by
main, 0x462 == 2 = takes the area's music), +0x08 directory, +0x0C name, +0x2C music id (halfword, set at run time by
800AD48C from the chapter .txt's music=), +0x30 area index (byte: 255 in the DOL, set at run time by 8001C890 from the
areas' level lists), +0x4E music (halfword, copied with +0x2C).
Areas: 8022E504, 29 entries x 0x6C (LSW1: 801DC074 x 0x68): +0x00 pointer to the area's level list (halfwords),
+0x04 directory, +0x08 name, +0x0C chapter code ("e4_01"), +0x10 control, +0x14 mini camera, +0x1C lock, +0x2A flags
(byte; bit 2 = no chapter .txt), +0x37 level count (run time; the list ends at -1), +0x38 byte, +0x64 (word 0x19 at run time) the chapter's characters,
+0x68 music id (halfword, run time).

Usage: python tables.py <main.dol> <levels.tsv> <areas.tsv>
"""
import os
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "..", "decomp", "tools"))
from dol import Dol  # noqa: E402

LEVELS, LSIZE, LCOUNT = 0x802290A4, 0x78, 0xB4
AREAS, ASIZE, ACOUNT = 0x8022E504, 0x6C, 0x1D


def main():
    d = Dol(sys.argv[1])

    def rd(a, n):
        s = d.section_at(a)
        return s.data[a - s.addr:a - s.addr + n]

    def ptr(v):
        return d.cstr(v) if v and d.section_at(v) else ""

    names = []
    for i in range(LCOUNT):
        b = rd(LEVELS + i * LSIZE, LSIZE)
        names.append(ptr(struct.unpack(">I", b[0xC:0x10])[0]))
    area_of = {}
    with open(sys.argv[3], "w") as w:
        w.write("index\taddress\tdir\tname\tcode\tcontrol\tminicam\tlock\tflags2A\tlevels\traw\n")
        for n in range(ACOUNT):
            a = AREAS + n * ASIZE
            b = rd(a, ASIZE)
            p = struct.unpack(">8I", b[:32])
            lv = []  # (the list ends at -1; +0x37, its count, is set at run time)
            q = p[0]
            while q and d.section_at(q):
                x = struct.unpack(">h", rd(q, 2))[0]
                if x < 0:
                    break
                lv.append(x)
                q += 2
            for x in lv:
                area_of.setdefault(x, n)
            w.write(f"{n}\t{a:08X}\t{ptr(p[1])}\t{ptr(p[2])}\t{ptr(p[3])}\t{ptr(p[4])}\t{ptr(p[5])}\t{ptr(p[7])}\t"
                    f"{b[0x2A]:02X}\t{' '.join(f'{x}:{names[x]}' for x in lv)}\t{b.hex()}\n")
    with open(sys.argv[2], "w") as w:
        w.write("index\taddress\tflags\tdir\tname\tarea_from_lists\traw\n")
        for i in range(LCOUNT):
            a = LEVELS + i * LSIZE
            b = rd(a, LSIZE)
            f, p1, p2 = struct.unpack(">3I", b[4:16])
            w.write(f"{i}\t{a:08X}\t{f:08X}\t{ptr(p1)}\t{ptr(p2)}\t{area_of.get(i, -1)}\t{b.hex()}\n")
    print(f"levels {LCOUNT}, areas {ACOUNT}, levels in an area list {len(area_of)}")


if __name__ == "__main__":
    main()
