"""Names the LSW1 port gave to original functions: a C++ function whose comment block starts "// <addr>..." or
"// Name (<addr>...": address -> the C++ function's name.

Usage: python port_names.py <lsw1 port src dir> <out.tsv>
"""
import os
import re
import sys

DEF = re.compile(r"^(?:static\s+|inline\s+|constexpr\s+)*[\w:<>*&\s]+?\b([A-Za-z_]\w*)\s*\([^;]*$")
ADDR = re.compile(r"^//\s*(?:[A-Za-z_]\w*\s*\(\s*)?(8[0-9A-Fa-f]{7})\b")


def main():
    found = {}
    for root, _, files in os.walk(sys.argv[1]):
        for fn in sorted(files):
            if not fn.endswith((".cpp", ".inc")):
                continue
            lines = open(os.path.join(root, fn), encoding="utf-8", errors="replace").read().splitlines()
            for i, line in enumerate(lines):
                if not line or line[0] in " \t/#}" or line.endswith(";"):
                    continue
                m = DEF.match(line)
                if not m or m.group(1) in ("if", "for", "while", "switch", "return"):
                    continue
                j = i - 1
                while j >= 0 and lines[j].startswith("//"):
                    j -= 1
                if j + 1 < i:
                    a = ADDR.match(lines[j + 1])
                    if a:
                        found.setdefault(a.group(1).upper(), (m.group(1), fn))
    with open(sys.argv[2], "w") as w:
        w.write("address\tname\tfile\n")
        for a in sorted(found):
            w.write(f"{a}\t{found[a][0]}\t{found[a][1]}\n")
    print(f"port names: {len(found)}")


if __name__ == "__main__":
    main()
