"""Print the start of disc files as hex + ASCII.  Usage: python peek.py <iso> <path> [bytes] [offset]"""
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gcdisc import Disc
d = Disc(sys.argv[1])
want = sys.argv[2].lower()
n = int(sys.argv[3]) if len(sys.argv) > 3 else 128
o = int(sys.argv[4], 0) if len(sys.argv) > 4 else 0
for f in d.files:
    if f[0].lower() == want:
        b = d.read(f[1] + o, min(n, f[2] - o))
        print(f"{f[0]}  size {f[2]}")
        for i in range(0, len(b), 16):
            c = b[i:i + 16]
            print(f"{o+i:08X}  {c.hex(' '):48}  {''.join(chr(x) if 32 <= x < 127 else '.' for x in c)}")
        break
else:
    print("not found")
