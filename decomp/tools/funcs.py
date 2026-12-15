"""Find function boundaries in a CodeWarrior-built DOL.

Sources of function starts, strongest first:
  - entry point, .ctors/.dtors entries, extabindex entries (exact start and size)
  - bl targets (direct calls)
  - word-aligned pointers in data sections into text (vtables, callback and native tables),
    unless they are switch-table case labels
  - linear sweep: a new function begins after a terminator (blr, rfi, unconditional b or bctr)
    once no earlier branch in the current function reaches past it.

Usage: python funcs.py <main.dol> <out.tsv>
Writes one line per function: start, size, how it was found.
"""
import collections
import struct
import sys

from dol import Dol

BLR = 0x4E800020
BCTR = 0x4E800420
RFI = 0x4C000064


def s_ext(v, bits):
    return v - (1 << bits) if v & (1 << (bits - 1)) else v


def branch(ins, pc):
    """Return (target, link, conditional) for b/bc with a direct target, else None."""
    op = ins >> 26
    if op == 18:
        li = s_ext(ins & 0x03FFFFFC, 26)
        aa, lk = (ins >> 1) & 1, ins & 1
        return ((li if aa else pc + li) & 0xFFFFFFFF, lk, False)
    if op == 16:
        bd = s_ext(ins & 0xFFFC, 16)
        aa, lk = (ins >> 1) & 1, ins & 1
        bo = (ins >> 21) & 0x1F
        cond = (bo & 0x14) != 0x14
        return ((bd if aa else pc + bd) & 0xFFFFFFFF, lk, cond)
    return None


def find_jump_tables(dol):
    """Runs of >= 2 data words pointing into one small text range (switch tables)."""
    tables = []
    for s in dol.data:
        words = struct.unpack(f">{s.size // 4}I", s.data[:s.size // 4 * 4])
        i = 0
        while i < len(words):
            j = i
            while j < len(words) and dol.is_text(words[j]):
                j += 1
            run = words[i:j]
            if len(run) >= 2:
                # split the run where neighbouring targets jump far apart (vtables point anywhere)
                lo, hi = min(run), max(run)
                if hi - lo < 0x4000 and len(set(run)) < len(run) or (hi - lo < 0x1000 and len(run) >= 3):
                    tables.append((s.addr + i * 4, run))
            i = max(j, i + 1)
    return tables


def analyze(dol):
    starts = {}  # addr -> reason

    def add(a, why):
        if dol.is_text(a) and a % 4 == 0 and a not in starts:
            starts[a] = why

    add(dol.entry, "entry")
    exact = {}
    # extabindex: (start, size, extab) triples in the small data section right before .text
    for s in dol.data:
        if s.addr < dol.text[-1].addr and s.size % 12 == 0:
            ok = True
            ents = [struct.unpack(">III", s.data[i:i + 12]) for i in range(0, s.size, 12)]
            for st, sz, ex in ents:
                if not (dol.is_text(st) and 0 < sz < 0x100000):
                    ok = False
                    break
            if ok and ents:
                for st, sz, ex in ents:
                    exact[st] = sz
                    add(st, "extabindex")
    # .ctors/.dtors: the first data section after .text holds static init function pointers
    after_text = [s for s in dol.data if s.addr >= dol.text[-1].end]
    if after_text:
        ctors = after_text[0]
        for i in range(0, ctors.size, 4):
            add(struct.unpack(">I", ctors.data[i:i + 4])[0], "ctors")

    tables = find_jump_tables(dol)
    case_labels = set()
    for _, run in tables:
        case_labels.update(run)

    calls = collections.Counter()
    for s in dol.text:
        for o in range(0, s.size, 4):
            ins = struct.unpack(">I", s.data[o:o + 4])[0]
            b = branch(ins, s.addr + o)
            if b and b[1]:
                calls[b[0]] += 1
                add(b[0], "call")

    data_ptrs = 0
    for s in dol.data:
        for o in range(0, s.size - 3, 4):
            v = struct.unpack(">I", s.data[o:o + 4])[0]
            if dol.is_text(v) and v % 4 == 0 and v not in case_labels:
                if v not in starts:
                    data_ptrs += 1
                add(v, "dataptr")

    # linear sweep inside each text section
    table_by_label = {}
    for _, run in tables:
        for t in run:
            table_by_label[t] = run
    funcs = []
    for s in dol.text:
        a = s.addr
        cur = None
        reach = 0
        while a < s.end:
            ins = struct.unpack(">I", s.data[a - s.addr:a - s.addr + 4])[0]
            if cur is None:
                if ins == 0:  # alignment padding
                    a += 4
                    continue
                cur, reach = a, a
                why = starts.get(a, "sweep")
            elif a in starts and starts[a] != "dataptr" and a > reach:
                funcs.append((cur, a - cur, why))
                cur, reach, why = a, a, starts[a]
            elif a in starts and starts[a] == "dataptr" and a > reach and a not in case_labels:
                funcs.append((cur, a - cur, why))
                cur, reach, why = a, a, "dataptr"
            if cur in exact:
                end = cur + exact[cur]
                reach = max(reach, end - 4)
            b = branch(ins, a)
            if b and not b[1] and cur <= b[0] < s.end:
                if b[0] > a and (b[2] or b[0] not in starts):
                    reach = max(reach, b[0])
            term = ins in (BLR, RFI) or (ins == BCTR) or (b is not None and not b[1] and not b[2])
            if ins == BCTR:
                # switch: case labels of a table that starts right after this function begins
                nxt = a + 4
                for lab in (nxt, nxt + 4, nxt + 8):
                    if lab in table_by_label:
                        reach = max(reach, max(table_by_label[lab]))
                        break
            if term and a >= reach and (a + 4) not in case_labels:
                funcs.append((cur, a + 4 - cur, why))
                cur = None
            a += 4
        if cur is not None:
            funcs.append((cur, s.end - cur, why))
    return funcs, starts, calls, tables, data_ptrs


def main():
    dol = Dol(sys.argv[1])
    funcs, starts, calls, tables, data_ptrs = analyze(dol)
    with open(sys.argv[2], "w") as w:
        w.write("start\tsize\tfound_by\tcallers\n")
        for st, sz, why in funcs:
            w.write(f"{st:08X}\t{sz}\t{why}\t{calls.get(st, 0)}\n")
    why = collections.Counter(f[2] for f in funcs)
    code = sum(s.size for s in dol.text)
    print("sections:", *dol.sections, sep="\n  ")
    print(f"entry {dol.entry:08X}, bss {dol.bss_addr:08X} +{dol.bss_size}")
    print(f"functions: {len(funcs)} covering {sum(f[1] for f in funcs)} of {code} code bytes")
    print("found by:", dict(why))
    print(f"switch tables: {len(tables)}")
    sizes = sorted(f[1] for f in funcs)
    print(f"size median {sizes[len(sizes) // 2]}, p90 {sizes[len(sizes) * 9 // 10]}, max {sizes[-1]}")


if __name__ == "__main__":
    main()
