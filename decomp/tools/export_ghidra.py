"""Write every function as a Ghidra symbol line ("name 0xADDR f").
Known names are used; functions with a known source file get <file stem>_<addr>; the rest fn_<addr>.

Usage: python export_ghidra.py <functions.tsv> <names.tsv> <files.tsv> <out.txt>
"""
import os
import re
import sys

names = {}
for line in open(sys.argv[2]).read().splitlines()[1:]:
    a, n, s = line.split("\t")
    names[a] = re.sub(r"[^A-Za-z0-9_]", "_", n).strip("_")
stem = {}
for line in open(sys.argv[3]).read().splitlines()[1:]:
    a, sz, f, how = line.split("\t")
    stem[a] = re.sub(r"[^A-Za-z0-9_]", "_", os.path.splitext(os.path.basename(f))[0])
with open(sys.argv[4], "w") as w:
    for line in open(sys.argv[1]).read().splitlines()[1:]:
        a = line.split("\t")[0]
        w.write(f"{names.get(a) or (stem[a] + '_' + a if a in stem else 'fn_' + a)} 0x{a} f\n")
