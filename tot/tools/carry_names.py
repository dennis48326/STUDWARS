"""Carry LEGO Star Wars (LSW1) names and source files over to TOT through the stage 1 matches.

Usage: python carry_names.py <lsw1_match.tsv> <lsw1 names.tsv> <lsw1 files.tsv> <tot analysis dir> [<port names.tsv>]

<port names.tsv> (port_names.py: the C++ names the LSW1 port gave original functions) fills in where LSW1's
names.tsv has none; those are carried with how = "lsw1port".

A TOT function takes its LSW1 partner's name when the pair is trustworthy:
  same                                   (code identical apart from link fields)
  changed, matched by hash/shape/strings (the same shape or the same strings: offsets / constants moved)
  changed, matched by calls/order with similarity >= 0.8
TOT's own names (names.tsv from names.py: manual, SDK, messages) win. Generic LSW1 names (fn_*, <stem>_<addr>) are
not carried. A carried name already taken in TOT gets "_2", "_3" ...
Rewrites <dir>/names.tsv and <dir>/files.tsv (how = "lsw1"), and writes <dir>/carried.tsv (address, name, lsw1, kind,
matched_by, similarity) for review.
"""
import os
import re
import sys


def main():
    match, l1_names, l1_files, d = sys.argv[1:5]
    ln = {}
    for line in open(l1_names).read().splitlines()[1:]:
        p = line.split("\t")
        if len(p) >= 2:
            ln[p[0]] = p[1]
    lp = {}
    if len(sys.argv) > 5:
        for line in open(sys.argv[5]).read().splitlines()[1:]:
            p = line.split("\t")
            if len(p) >= 2 and p[0] not in ln:
                lp[p[0]] = p[1]
    lf = {}
    for line in open(l1_files).read().splitlines()[1:]:
        p = line.split("\t")
        if len(p) >= 3:
            lf[p[0]] = p[2]

    names_path, files_path = os.path.join(d, "names.tsv"), os.path.join(d, "files.tsv")
    rows = [l.split("\t") for l in open(names_path).read().splitlines()]
    head, names = rows[0], {r[0]: (r[1], r[2] if len(r) > 2 else "") for r in rows[1:]}
    frows = [l.split("\t") for l in open(files_path).read().splitlines()]
    fhead, files = frows[0], {r[0]: r[1:] for r in frows[1:]}
    taken = {n for n, _ in names.values()}

    carried = []
    for line in open(match).read().splitlines()[1:]:
        p = line.split("\t")
        t, size, kind, l, _, sim, by = p[0], p[1], p[2], p[3], p[4], p[5], p[6]
        if not t or kind not in ("same", "changed"):
            continue
        ok = kind == "same" or by in ("hash", "shape", "strings") or float(sim or 0) >= 0.8
        if not ok:
            continue
        n, src = ln.get(l), "lsw1"
        if (not n or re.search(r"^(fn|FUN)_|_[0-9A-F]{8}$", n)) and l in lp:
            n, src = lp[l], "lsw1port"
        if t not in names and n and not re.search(r"^(fn|FUN)_|_[0-9A-F]{8}$", n):
            base, k = n, 2
            while n in taken:
                n, k = f"{base}_{k}", k + 1
            names[t] = (n, src)
            taken.add(n)
            carried.append((t, n, l, kind, by, sim))
        if t not in files and l in lf:
            files[t] = [size, lf[l], "lsw1"]

    with open(names_path, "w") as w:
        w.write("\t".join(head) + "\n")
        for a in sorted(names):
            w.write(f"{a}\t{names[a][0]}\t{names[a][1]}\n")
    with open(files_path, "w") as w:
        w.write("\t".join(fhead) + "\n")
        for a in sorted(files):
            w.write(a + "\t" + "\t".join(files[a]) + "\n")
    with open(os.path.join(d, "carried.tsv"), "w") as w:
        w.write("address\tname\tlsw1\tkind\tmatched_by\tsimilarity\n")
        for c in carried:
            w.write("\t".join(c) + "\n")
    print(f"carried {len(carried)} names; names {len(names)}; source files {len(files)}")


if __name__ == "__main__":
    main()
