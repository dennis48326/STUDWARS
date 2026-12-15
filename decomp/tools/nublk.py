"""Walk Nu2 block files (big-endian {tag, size including the 8-byte header}) from the disc.

Usage: python nublk.py <iso> <path> [depth]
Blocks whose payload starts with a plausible nested block are expanded (to depth). Prints tag, offset, size.
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gcdisc import Disc


def is_tag(b):
    return len(b) == 4 and all(48 <= c <= 57 or 65 <= c <= 90 or c == 95 for c in b)


def walk(data, off, end, depth, maxd, out):
    while off + 8 <= end:
        tag = data[off:off + 4]
        size = abs(struct.unpack(">i", data[off + 4:off + 8])[0])
        if not is_tag(tag) or size < 8 or off + size > end:
            out.append(f"{'  ' * depth}?? at {off:08X}: {data[off:off+16].hex(' ')}")
            return
        head = data[off + 8:off + 24]
        out.append(f"{'  ' * depth}{tag.decode()}  @{off:08X}  size {size}  {head.hex(' ')}")
        if depth < maxd:
            # nested blocks may follow a few header words
            for skip in (0, 4, 8, 12, 16):
                p = off + 8 + skip
                if p + 8 <= off + size and is_tag(data[p:p + 4]):
                    s2 = abs(struct.unpack(">i", data[p + 4:p + 8])[0])
                    if 8 <= s2 <= off + size - p:
                        walk(data, p, off + size, depth + 1, maxd, out)
                        break
        off += size


def main():
    d = Disc(sys.argv[1])
    want = sys.argv[2].lower()
    maxd = int(sys.argv[3]) if len(sys.argv) > 3 else 2
    f = next(f for f in d.files if f[0].lower() == want)
    data = d.read(f[1], f[2])
    out = []
    walk(data, 0, len(data), 0, maxd, out)
    print("\n".join(out))


if __name__ == "__main__":
    main()
