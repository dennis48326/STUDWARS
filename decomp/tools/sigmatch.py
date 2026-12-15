"""Name functions by matching their code against a symbolised GameCube ELF.

Instruction fields that change with link addresses (branch targets, lis/addi/ori halves,
r2/r13 small-data offsets, loads/stores through a lis-loaded base) are masked before hashing.

Usage: python sigmatch.py <main.dol> <functions.tsv> <ref.elf> [<ref.elf> ...] > out.tsv
Prints: address, size, name, source ELF, ambiguity count.
"""
import collections
import hashlib
import struct
import sys

from dol import Dol

MIN_SIZE = 24  # shorter functions match too many unrelated ones


def mask_code(code):
    words = list(struct.unpack(f">{len(code) // 4}I", code[:len(code) // 4 * 4]))
    lis_regs = set()
    out = []
    for w in words:
        op = w >> 26
        rd = (w >> 21) & 31
        ra = (w >> 16) & 31
        m = w
        if op == 18:                       # b / bl
            m = w & 0xFC000003
        elif op == 15:                     # addis / lis
            m = w & 0xFFFF0000
            if ra == 0:
                lis_regs.add(rd)
        elif op in (14, 24) and (ra in (2, 13) or ra in lis_regs):   # addi / ori
            m = w & 0xFFFF0000
        elif 32 <= op <= 55 and (ra in (2, 13) or ra in lis_regs):  # D-form load/store
            m = w & 0xFFFF0000
        out.append(m)
    return struct.pack(f">{len(out)}I", *out)


def sig(code):
    return hashlib.sha1(mask_code(code)).hexdigest()


def read_elf_funcs(path):
    raw = open(path, "rb").read()
    assert raw[:4] == b"\x7fELF"
    e_shoff, = struct.unpack(">I", raw[0x20:0x24])
    e_shentsize, e_shnum, e_shstrndx = struct.unpack(">HHH", raw[0x2E:0x34])
    shdrs = [struct.unpack(">10I", raw[e_shoff + i * e_shentsize:e_shoff + i * e_shentsize + 40])
             for i in range(e_shnum)]
    funcs = []
    for sh in shdrs:
        if sh[1] != 2:  # SHT_SYMTAB
            continue
        strtab = shdrs[sh[6]]
        sym_off, sym_size = sh[4], sh[5]
        for i in range(0, sym_size, 16):
            name_off, value, size, info, other, shndx = struct.unpack(">IIIBBH", raw[sym_off + i:sym_off + i + 16])
            if info & 0xF != 2 or size < MIN_SIZE or shndx == 0 or shndx >= len(shdrs):
                continue
            tsh = shdrs[shndx]
            o = tsh[4] + (value - tsh[3])
            if tsh[1] != 1 or not (tsh[4] <= o and o + size <= tsh[4] + tsh[5]):  # PROGBITS
                continue
            s = strtab[4] + name_off
            name = raw[s:raw.index(b"\0", s)].decode("latin1")
            funcs.append((name, raw[o:o + size]))
    return funcs


def read_map_funcs(elf_path, map_path):
    """Symbols from a CodeWarrior/SN linker map, code bytes from the matching (stripped) ELF.
    Names get the library they came from, e.g. 'OSInit  [os.a]'."""
    raw = open(elf_path, "rb").read()
    e_shoff, = struct.unpack(">I", raw[0x20:0x24])
    e_shnum, = struct.unpack(">H", raw[0x30:0x32])
    progbits = []
    for i in range(e_shnum):
        sh = struct.unpack(">10I", raw[e_shoff + i * 40:e_shoff + i * 40 + 40])
        if sh[1] == 1 and sh[2] & 4:  # executable PROGBITS
            progbits.append((sh[3], sh[5], sh[4]))
    funcs = []
    obj = ""
    for line in open(map_path, encoding="latin1"):
        parts = line.rstrip("\n").split(None, 3)
        if len(parts) < 4:
            continue
        try:
            addr, size, align = int(parts[0], 16), int(parts[1], 16), int(parts[2])
        except ValueError:
            continue
        rest = parts[3]
        indent = line.find(rest)
        if indent < 45:              # section or object-file line
            if (".a(" in rest or rest.endswith((".o", ".obj", ")"))) and align:
                obj = rest.replace("\\", "/").split("/")[-1]
            continue
        if size < MIN_SIZE:
            continue
        for va, sz, off in progbits:
            if va <= addr and addr + size <= va + sz:
                funcs.append((f"{rest}  [{obj}]", raw[off + addr - va:off + addr - va + size]))
                break
    return funcs


def main():
    dol = Dol(sys.argv[1])
    rows = [l.split("\t") for l in open(sys.argv[2]).read().splitlines()[1:]]
    index = collections.defaultdict(set)
    for ref in sys.argv[3:]:
        if "=" in ref:  # elf=map
            elf, mp = ref.split("=", 1)
            funcs = read_map_funcs(elf, mp)
        else:
            elf = ref
            funcs = read_elf_funcs(elf)
        print(f"# {ref}: {len(funcs)} reference functions", file=sys.stderr)
        for name, code in funcs:
            index[(len(code), sig(code))].add((name, elf.replace("\\", "/").split("/")[-1]))
    print("address\tsize\tname\tsource\tcandidates")
    hits = 0
    for st, sz, *_ in rows:
        a, n = int(st, 16), int(sz)
        sec = dol.section_at(a)
        code = sec.data[a - sec.addr:a - sec.addr + n]
        # functions may carry trailing alignment padding in our table
        cands = index.get((n, sig(code)))
        if not cands:
            trimmed = code
            while len(trimmed) >= 8 and trimmed[-4:] == b"\0\0\0\0":
                trimmed = trimmed[:-4]
            cands = index.get((len(trimmed), sig(trimmed)))
        if cands:
            names = sorted({c[0] for c in cands})
            print(f"{st}\t{n}\t{names[0]}\t{sorted(cands)[0][1]}\t{len(names)}")
            hits += 1
    print(f"# matched {hits} of {len(rows)}", file=sys.stderr)


if __name__ == "__main__":
    main()
