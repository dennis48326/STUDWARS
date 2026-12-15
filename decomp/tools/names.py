"""Function names and source files for main.dol.

Usage: python names.py <functions.tsv> <sdk_matches.tsv> <string_refs.tsv> <outdir>
Writes <outdir>/names.tsv (address, name, source) and <outdir>/files.tsv (address, size, file, how).

Names, in priority order:
  sdk        signature match against the Sims 2 ELF (same SN ProDG toolchain), unique and >= 40 bytes,
             SDK / runtime libraries only (C++ game names there are coincidences)
  message    the function's own messages start with "Name - ", "Name: ", "Name(" ... and no other
             function claims that name with as many messages
  manual     analysis/manual_names.tsv (hand-kept, wins over everything)
Source files: a function referencing "<path>.c" belongs to it; functions between two of the same file's
functions with no other file in between are filled ("range").
"""
import collections
import os
import re
import sys

SDK_LIBS = ("os.a", "gx.a", "dvd.a", "card.a", "ax.a", "exi.a", "si.a", "ai.a", "vi.a", "pad.a", "dsp.a",
            "mtx.a", "ar.a", "db.a", "base.a", "gd.a", "axfx.a", "mix.a", "libm.a", "libc.a", "libgcc.a",
            "libsn.a", "DebuggerDriver.o", "__ppc_eabi_init", "OdemuExi2", "amcstubs", "odenotstub", "hio.a",
            "thp.a", "dtk.a", "sp.a", "perf.a", "demo.a", "fileCache", "texPalette", "syn.a", "seq.a")
MSG = re.compile(r"^\s*([A-Za-z_][A-Za-z0-9_]{3,})\s*(?:\(\s*\)\s*)?(?:-|:|\(|\s\"|\s'|\s%|\s\[)")
STOP = {"Warning", "Error", "ERROR", "WARNING", "Unknown", "Failed", "Cannot", "Could", "Unable", "Too", "Mem",
        "Waiting", "Version", "Invalid", "Not", "Out", "Bad", "Mismatch", "Panic", "NOTE", "Note", "Info", "Debug",
        "Loading", "Reading", "Saving", "Writing", "opening", "Opening", "Assert", "ASSERT", "Exception", "Level",
        "Texture", "Memory", "File", "Load", "Save", "Card", "Sound", "Stream", "Block", "Buffer", "Free", "Total"}


def main():
    funcs = [l.split("\t") for l in open(sys.argv[1]).read().splitlines()[1:]]
    addrs = [f[0] for f in funcs]
    size = {f[0]: int(f[1]) for f in funcs}
    out = sys.argv[4]
    names, how = {}, {}

    # 1. SDK / runtime signatures
    for l in open(sys.argv[2]).read().splitlines():
        if l.startswith("#") or l.startswith("address"):
            continue
        a, sz, n, src, cands = l.split("\t")
        lib = re.search(r"\[(.*)\]", n)
        lib = lib.group(1) if lib else ""
        if int(cands) != 1 or int(sz) < 40 or "::" in n:
            continue
        if not any(k in lib for k in SDK_LIBS):
            continue
        names[a] = re.sub(r"\s+\[.*\]$", "", n).split("(")[0].strip()
        how[a] = "sdk"

    # 2. messages + source files
    claims = collections.defaultdict(collections.Counter)  # name -> func -> count
    srcfile = {}
    for l in open(sys.argv[3]).read().splitlines()[1:]:
        f, at, sa, s = l.split("\t", 3)
        if re.search(r"\.(c|cpp)$", s):
            srcfile.setdefault(f, collections.Counter())[re.sub(r"^.*?(\.\./)+", "", s.replace("/ngc_obj/../", "/")).lstrip("./")] += 1
            continue
        m = MSG.match(s)
        if m and m.group(1) not in STOP and re.search(r"[a-z]", m.group(1)) and re.search(r"[a-z][A-Z]|_", m.group(1)):
            claims[m.group(1)][f] += 1
    taken = set(names.values())
    msg_named = 0
    by_func = collections.defaultdict(list)
    for n, c in claims.items():
        best = c.most_common(2)
        if len(best) > 1 and best[1][1] == best[0][1]:
            continue  # tie: ambiguous
        by_func[best[0][0]].append((best[0][1], n))
    for f, lst in by_func.items():
        lst.sort(reverse=True)
        if len(lst) > 1 and lst[0][0] == lst[1][0]:
            continue
        n = lst[0][1]
        if f in names or n in taken:
            continue
        names[f] = n
        how[f] = "message"
        taken.add(n)
        msg_named += 1

    # 3. manual names
    manual = os.path.join(out, "manual_names.tsv")
    if os.path.exists(manual):
        for l in open(manual).read().splitlines():
            if l and not l.startswith("#"):
                a, n = l.split("\t")[:2]
                names[a.upper()] = n
                how[a.upper()] = "manual"

    # 4. source files by reference, then ranges
    fileof = {a: (c.most_common(1)[0][0], "ref") for a, c in srcfile.items()}
    idx = {a: i for i, a in enumerate(addrs)}
    known = sorted((idx[a], fileof[a][0]) for a in fileof)
    for (i, fa), (j, fb) in zip(known, known[1:]):
        if fa == fb:
            for k in range(i + 1, j):
                fileof.setdefault(addrs[k], (fa, "range"))

    with open(os.path.join(out, "names.tsv"), "w") as w:
        w.write("address\tname\tsource\n")
        for a in addrs:
            if a in names:
                w.write(f"{a}\t{names[a]}\t{how[a]}\n")
    with open(os.path.join(out, "files.tsv"), "w") as w:
        w.write("address\tsize\tfile\thow\n")
        for a in addrs:
            if a in fileof:
                w.write(f"{a}\t{size[a]}\t{fileof[a][0]}\t{fileof[a][1]}\n")
    c = collections.Counter(how.values())
    fc = collections.Counter(h for _, h in fileof.values())
    print(f"names: {len(names)} ({dict(c)})")
    print(f"source files: {len(fileof)} functions in {len(set(f for f, _ in fileof.values()))} files ({dict(fc)}),"
          f" {sum(size[a] for a in fileof)} of {sum(size.values())} code bytes")


if __name__ == "__main__":
    main()
