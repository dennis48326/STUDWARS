"""GameCube disc image reader: header, DOL and file system table (FST).

Usage:
  python gcdisc.py <iso> list                 list every file with size
  python gcdisc.py <iso> extract <outdir> [--max-size BYTES]
      writes sys/ (boot.bin, bi2.bin, apploader.img, main.dol, fst.bin)
      and files/ (every file up to --max-size, default 4 MB; bulk assets stay in the image)
"""
import os
import struct
import sys


class Disc:
    def __init__(self, path):
        self.f = open(path, "rb")
        h = self.read(0, 0x440)
        self.game_id = h[0:6].decode("ascii")
        self.title = h[0x20:0x60].split(b"\0")[0].decode("latin1")
        self.dol_off, self.fst_off, self.fst_size = struct.unpack(">III", h[0x420:0x42C])
        self.files = self._parse_fst()

    def read(self, off, size):
        self.f.seek(off)
        return self.f.read(size)

    def _parse_fst(self):
        d = self.read(self.fst_off, self.fst_size)
        self.fst = d
        n = struct.unpack(">I", d[8:12])[0]
        strtab = n * 12
        ents = []
        for i in range(n):
            e = d[i * 12:i * 12 + 12]
            is_dir = e[0]
            name_off = int.from_bytes(e[1:4], "big")
            a, b = struct.unpack(">II", e[4:])
            name = d[strtab + name_off:d.index(b"\0", strtab + name_off)].decode("latin1") if i else ""
            ents.append((is_dir, name, a, b))
        files = []

        def walk(i, end, prefix):
            while i < end:
                is_dir, name, a, b = ents[i]
                if is_dir:
                    walk(i + 1, b, prefix + name + "/")
                    i = b
                else:
                    files.append((prefix + name, a, b))
                    i += 1

        walk(1, n, "")
        return files

    def dol_size(self):
        h = self.read(self.dol_off, 0x100)
        offs = struct.unpack(">18I", h[0:72])
        sizes = struct.unpack(">18I", h[144:216])
        return max(o + s for o, s in zip(offs, sizes) if s)

    def apploader_size(self):
        h = self.read(0x2440, 0x20)
        size, trailer = struct.unpack(">II", h[0x14:0x1C])
        return 0x20 + size + trailer


def main():
    disc = Disc(sys.argv[1])
    cmd = sys.argv[2]
    if cmd == "list":
        print(f"{disc.game_id}  {disc.title}")
        for path, off, size in disc.files:
            print(f"{size:>11}  {path}")
        return
    if cmd == "extract":
        out = sys.argv[3]
        max_size = 4 << 20
        if "--max-size" in sys.argv:
            max_size = int(sys.argv[sys.argv.index("--max-size") + 1])
        sysdir = os.path.join(out, "sys")
        os.makedirs(sysdir, exist_ok=True)
        parts = {
            "boot.bin": (0, 0x440),
            "bi2.bin": (0x440, 0x2000),
            "apploader.img": (0x2440, disc.apploader_size()),
            "main.dol": (disc.dol_off, disc.dol_size()),
            "fst.bin": (disc.fst_off, disc.fst_size),
        }
        for name, (off, size) in parts.items():
            with open(os.path.join(sysdir, name), "wb") as w:
                w.write(disc.read(off, size))
            print(f"sys/{name}  {size}")
        kept = skipped = 0
        for path, off, size in disc.files:
            if size > max_size:
                skipped += 1
                continue
            dst = os.path.join(out, "files", *path.split("/"))
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            with open(dst, "wb") as w:
                w.write(disc.read(off, size))
            kept += 1
        print(f"files: {kept} extracted, {skipped} larger than {max_size} left in the image")


if __name__ == "__main__":
    main()
