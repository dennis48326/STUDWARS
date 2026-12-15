"""Match the functions of LEGO Star Wars II (TOT, GL7E64) against LEGO Star Wars (LSW1, GL5E4F).

Both games are Traveller's Tales Nu2 builds with the same toolchain, so a function that did not change compiles to
the same instructions apart from link-dependent fields (branch targets, lis/addi halves, r2/r13 offsets). Those are
masked (sigmatch.mask_code) and the rest compared.

Passes:
  1. same masked code, unique on both sides                          -> "same"
  2. call-graph propagation: for every matched pair, their bl targets in order; when both lists have the same
     length, unmatched targets are paired in place (and repeated until nothing new)  -> "same" or "changed"
  3. link order: between two matched neighbours, runs of unmatched functions of equal length are paired in order
     when their sizes are within 2x                                                   -> "same" or "changed"
  "changed" pairs get a similarity (matching masked words, aligned by difflib) so small edits stand out.
Unpaired TOT functions are "new"; unpaired LSW1 functions are "gone".

Usage: python gamematch.py <tot main.dol> <tot functions.tsv> <lsw1 main.dol> <lsw1 functions.tsv>
                           <lsw1 names.tsv,...> <lsw1 port src dir> <out.tsv>
"""
import collections
import difflib
import os
import re
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "..", "decomp", "tools"))
from dol import Dol  # noqa: E402
from sigmatch import mask_code  # noqa: E402


def load_funcs(dol, tsv):
    out = {}
    for line in open(tsv):
        if line.startswith("start"):
            continue
        a, size = line.split("\t")[:2]
        a, size = int(a, 16), int(size)
        s = dol.section_at(a)
        if s is None:
            continue
        o = a - s.addr
        out[a] = s.data[o:o + size]
    return out


def calls(code, addr):
    res = []
    for i in range(0, len(code) - 3, 4):
        w = struct.unpack(">I", code[i:i + 4])[0]
        if w >> 26 == 18 and (w & 3) == 1:  # bl
            d = w & 0x03FFFFFC
            if d & 0x02000000:
                d -= 0x04000000
            res.append(addr + i + d)
    return res


def words(code):
    m = mask_code(code)
    return struct.unpack(f">{len(m) // 4}I", m)


def mask_loose(code):
    """mask_code plus every 16-bit immediate / displacement (struct offsets, constants): the code's shape."""
    out = []
    for w in words(code):
        op = w >> 26
        if op in (7, 8, 10, 11, 12, 13, 14, 15, 24, 25, 26, 27, 28, 29) or 32 <= op <= 55:
            w &= 0xFFFF0000
        elif op == 16:  # bc: target
            w &= 0xFFFF0003
        out.append(w)
    return tuple(out)


def load_strrefs(path):
    res = collections.defaultdict(set)
    if path and os.path.exists(path):
        for line in open(path, encoding="utf-8", errors="replace").read().splitlines()[1:]:
            p = line.split("\t")
            if len(p) >= 4:
                res[int(p[0], 16)].add(p[3])
    return res


def similarity(a, b):
    return difflib.SequenceMatcher(None, words(a), words(b), autojunk=False).ratio()


def main():
    tot_dol, tot_tsv, l1_dol, l1_tsv, name_files, port_src, out_path = sys.argv[1:8]
    T = load_funcs(Dol(tot_dol), tot_tsv)
    L = load_funcs(Dol(l1_dol), l1_tsv)
    th = {a: mask_code(c) for a, c in T.items()}
    lh = {a: mask_code(c) for a, c in L.items()}

    by_t, by_l = collections.defaultdict(list), collections.defaultdict(list)
    for a, h in th.items():
        by_t[h].append(a)
    for a, h in lh.items():
        by_l[h].append(a)

    pair = {}   # tot -> lsw1
    rpair = {}  # lsw1 -> tot
    how = {}

    def add(t, l, why):
        if t in pair or l in rpair:
            return False
        pair[t], rpair[l], how[t] = l, t, why
        return True

    for h, ts in by_t.items():
        ls = by_l.get(h)
        if ls and len(ts) == 1 and len(ls) == 1:
            add(ts[0], ls[0], "hash")

    # 1b. the same shape (offsets / constants masked), unique on both sides
    tl, ll = collections.defaultdict(list), collections.defaultdict(list)
    for a, c in T.items():
        if a not in pair and len(c) >= 24:
            tl[mask_loose(c)].append(a)
    for a, c in L.items():
        if a not in rpair and len(c) >= 24:
            ll[mask_loose(c)].append(a)
    for h, ts in tl.items():
        ls = ll.get(h)
        if ls and len(ts) == 1 and len(ls) == 1:
            add(ts[0], ls[0], "shape")

    # 1c. the same set of referenced strings (at least one distinctive), unique on both sides
    ts_ = load_strrefs(os.environ.get("TOT_STRREFS"))
    ls_ = load_strrefs(os.environ.get("LSW1_STRREFS"))
    bt, bl = collections.defaultdict(list), collections.defaultdict(list)
    for a, v in ts_.items():
        if a in T and a not in pair:
            bt[frozenset(v)].append(a)
    for a, v in ls_.items():
        if a in L and a not in rpair:
            bl[frozenset(v)].append(a)
    for k, ts in bt.items():
        ls = bl.get(k)
        if ls and len(ts) == 1 and len(ls) == 1:
            add(ts[0], ls[0], "strings")

    tcalls = {a: calls(c, a) for a, c in T.items()}
    lcalls = {a: calls(c, a) for a, c in L.items()}

    def propagate():
        n = 0
        for t, l in list(pair.items()):
            ct, cl = tcalls[t], lcalls[l]
            if len(ct) != len(cl):
                continue
            for x, y in zip(ct, cl):
                if x in T and y in L and x not in pair and y not in rpair:
                    a, b = len(T[x]), len(L[y])
                    if min(a, b) * 2 >= max(a, b):
                        n += add(x, y, "calls")
        return n

    def link_order():
        n = 0
        ts, ls = sorted(T), sorted(L)
        tpos = {a: i for i, a in enumerate(ts)}
        anchors = sorted((tpos[t], ls.index(l)) for t, l in pair.items())
        for (ti, li), (tj, lj) in zip(anchors, anchors[1:]):
            if tj - ti != lj - li or tj - ti <= 1:
                continue
            for k in range(1, tj - ti):
                x, y = ts[ti + k], ls[li + k]
                if x in pair or y in rpair:
                    continue
                a, b = len(T[x]), len(L[y])
                if min(a, b) * 2 >= max(a, b):
                    n += add(x, y, "order")
        return n

    while True:
        n = 0
        while propagate():
            n += 1
        if not link_order() and not n:
            break

    names = {}
    for f in name_files.split(","):
        if not os.path.exists(f):
            continue
        for line in open(f, encoding="utf-8", errors="replace"):
            p = line.rstrip("\n").split("\t")
            if len(p) >= 2 and re.fullmatch(r"[0-9A-Fa-f]{8}", p[0]):
                names.setdefault(int(p[0], 16), p[1])

    ported = set()
    for root, _, files in os.walk(port_src):
        for fn in files:
            if fn.endswith((".cpp", ".hpp", ".inc", ".c", ".h")):
                for m in re.finditer(r"\b8[0-9A-Fa-f]{7}\b", open(os.path.join(root, fn), encoding="utf-8",
                                                                     errors="replace").read()):
                    ported.add(int(m.group(0), 16))

    rows = []
    counts = collections.Counter()
    for t in sorted(T):
        if t in pair:
            l = pair[t]
            same = th[t] == lh[l]
            kind = "same" if same else "changed"
            sim = 1.0 if same else similarity(T[t], L[l])
            rows.append((t, len(T[t]), kind, f"{l:08X}", len(L[l]), f"{sim:.3f}", how[t], names.get(l, ""),
                         "ported" if l in ported else ""))
        else:
            kind = "new"
            rows.append((t, len(T[t]), kind, "", "", "", "", "", ""))
        counts[kind] += 1
    gone = [l for l in L if l not in rpair]
    with open(out_path, "w") as w:
        w.write("tot\tsize\tkind\tlsw1\tlsw1_size\tsimilarity\tmatched_by\tlsw1_name\tlsw1_ported\n")
        for r in rows:
            w.write(f"{r[0]:08X}\t" + "\t".join(str(x) for x in r[1:]) + "\n")
        for l in sorted(gone):
            w.write(f"\t\tgone\t{l:08X}\t{len(L[l])}\t\t\t{names.get(l, '')}\t{'ported' if l in ported else ''}\n")
    counts["gone"] = len(gone)
    print("functions: TOT", len(T), "LSW1", len(L))
    for k in ("same", "changed", "new", "gone"):
        print(f"{k:8} {counts[k]}")
    ch = [r for r in rows if r[2] == "changed"]
    for lo, hi in ((0.95, 1.01), (0.8, 0.95), (0.5, 0.8), (0.0, 0.5)):
        print(f"changed, similarity {lo:.2f}..{min(hi, 1):.2f}: {sum(lo <= float(r[5]) < hi for r in ch)}")
    tb = sum(r[1] for r in rows)
    sb = sum(r[1] for r in rows if r[2] == "same")
    print(f"bytes: same {sb} of {tb} ({100 * sb / tb:.1f}%)")
    pl = [r for r in rows if r[2] in ("same", "changed") and r[8]]
    print("matched to a ported LSW1 function:", len(pl), "(same", sum(r[2] == "same" for r in pl), ")")


if __name__ == "__main__":
    main()
