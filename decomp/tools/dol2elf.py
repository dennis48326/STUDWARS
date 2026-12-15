"""Convert a DOL to a big-endian PPC ELF with named sections, a .bss and a symbol table,
so Ghidra (or objdump) imports it with the right memory map and function names.

Usage: python dol2elf.py <main.dol> <ghidra_symbols.txt> <out.elf>
Section names follow the SN ProDG layout identified in stage 1.
"""
import struct
import sys

from dol import Dol

NAMES = {0x80003100: ".init", 0x800034A0: ".text", 0x8018CB00: ".rodata", 0x801B0640: ".data",
         0x80407A40: ".sdata", 0x8040B300: ".sdata2"}


def main():
    dol = Dol(sys.argv[1])
    syms = []
    for line in open(sys.argv[2]):
        p = line.split()
        if len(p) >= 2:
            syms.append((p[0], int(p[1], 16)))
    sizes = {}
    for line in open(sys.argv[2].replace("ghidra_symbols.txt", "functions.tsv")).read().splitlines()[1:]:
        a, s = line.split("\t")[:2]
        sizes[int(a, 16)] = int(s)

    secs = []  # (name, type, flags, addr, data or size)
    for s in dol.sections:
        nm = NAMES.get(s.addr, f".{s.name}")
        flags = 2 | (4 if s.kind == "text" else 1)  # ALLOC | EXEC or WRITE
        secs.append((nm, 1, flags, s.addr, s.data))
    # .bss / .sbss / .sbss2 all live in the DOL's single bss range; gaps between initialised
    # sections inside it are the parts that are really zero-filled
    bss_lo, bss_hi = dol.bss_addr, dol.bss_addr + dol.bss_size
    cur = bss_lo
    n = 0
    for s in sorted(dol.sections, key=lambda x: x.addr):
        if s.addr >= bss_lo and s.addr > cur:
            secs.append((".bss" if n == 0 else f".sbss{n}" if n == 1 else f".sbss2", 8, 3, cur, s.addr - cur))
            n += 1
        if s.end > cur and s.addr >= bss_lo:
            cur = s.end
    if cur < bss_hi:
        secs.append((f".bss{n}", 8, 3, cur, bss_hi - cur))
    secs.sort(key=lambda x: x[3])

    shstr = b"\0"
    strtab = b"\0"
    name_off = []
    for s in secs:
        name_off.append(len(shstr))
        shstr += s[0].encode() + b"\0"
    for extra in (".symtab", ".strtab", ".shstrtab"):
        name_off.append(len(shstr))
        shstr += extra.encode() + b"\0"

    symtab = b"\0" * 16
    sec_index = lambda a: next((i + 1 for i, s in enumerate(secs) if s[3] <= a < s[3] + (len(s[4]) if s[1] == 1 else s[4])), 0)
    for name, addr in syms:
        no = len(strtab)
        strtab += name.encode() + b"\0"
        symtab += struct.pack(">IIIBBH", no, addr, sizes.get(addr, 0), (1 << 4) | 2, 0, sec_index(addr))

    out = bytearray(b"\0" * 0x34)
    phdrs_off = len(out)
    loadable = [s for s in secs]
    out += b"\0" * (32 * len(loadable))
    offsets = []
    for s in secs:
        if s[1] == 1:
            while len(out) % 32:
                out.append(0)
            offsets.append(len(out))
            out += s[4]
        else:
            offsets.append(len(out))
    sym_off = len(out); out += symtab
    str_off = len(out); out += strtab
    shs_off = len(out); out += shstr
    while len(out) % 4:
        out.append(0)
    sh_off = len(out)
    shdrs = [b"\0" * 40]
    for i, s in enumerate(secs):
        size = len(s[4]) if s[1] == 1 else s[4]
        shdrs.append(struct.pack(">10I", name_off[i], s[1], s[2], s[3], offsets[i], size, 0, 0, 32, 0))
    nsec = len(secs)
    shdrs.append(struct.pack(">10I", name_off[nsec], 2, 0, 0, sym_off, len(symtab), nsec + 2, 1, 4, 16))
    shdrs.append(struct.pack(">10I", name_off[nsec + 1], 3, 0, 0, str_off, len(strtab), 0, 0, 1, 0))
    shdrs.append(struct.pack(">10I", name_off[nsec + 2], 3, 0, 0, shs_off, len(shstr), 0, 0, 1, 0))
    for h in shdrs:
        out += h
    # program headers
    for i, s in enumerate(loadable):
        size = len(s[4]) if s[1] == 1 else s[4]
        filesz = size if s[1] == 1 else 0
        flags = 5 if s[2] & 4 else 6
        struct.pack_into(">8I", out, phdrs_off + 32 * i, 1, offsets[i], s[3], s[3], filesz, size, flags, 32)
    ident = b"\x7fELF\x01\x02\x01" + b"\0" * 9
    struct.pack_into(">16sHHIIIIIHHHHHH", out, 0, ident, 2, 20, 1, dol.entry, phdrs_off, sh_off, 0,
                     0x34, 32, len(loadable), 40, len(shdrs), len(shdrs) - 1)
    open(sys.argv[3], "wb").write(out)
    print(f"{sys.argv[3]}: {len(secs)} sections, {len(syms)} symbols, {len(out)} bytes")
    for s in secs:
        print(f"  {s[0]:12} {s[3]:08X} {len(s[4]) if s[1] == 1 else s[4]:>8}")


if __name__ == "__main__":
    main()
