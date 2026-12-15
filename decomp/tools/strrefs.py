"""String references per function: lis/addi(ori) pairs and r2/r13-relative addi, naive register tracking.

Usage: python strrefs.py <main.dol> <functions.tsv> <out.tsv>
Writes: function, instruction address, string address, string (escaped).
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from dol import Dol
from capstone import Cs, CS_ARCH_PPC, CS_MODE_32, CS_MODE_BIG_ENDIAN
from capstone.ppc import PPC_OP_REG, PPC_OP_IMM, PPC_OP_MEM

R2, R13 = int(os.environ.get("NU_R2", "8041FA40"), 16), int(os.environ.get("NU_R13", "8040FA40"), 16)  # (LSW1 defaults)


def string_at(d, addr):
    for s in d.data + d.text:
        if s.addr <= addr < s.end:
            b = s.data[addr - s.addr:addr - s.addr + 512]
            n = b.find(b"\0")
            if n < 4:
                return None
            t = b[:n]
            if not re.fullmatch(rb"[\x20-\x7e\t\n\r]+", t):
                return None
            return t.decode("ascii")
    return None


def main():
    d = Dol(sys.argv[1])
    rows = [l.split("\t") for l in open(sys.argv[2]).read().splitlines()[1:]]
    md = Cs(CS_ARCH_PPC, CS_MODE_32 | CS_MODE_BIG_ENDIAN)
    md.detail = True
    out = open(sys.argv[3], "w")
    out.write("function\tat\taddr\tstring\n")
    nrefs = 0
    for r in rows:
        start, size = int(r[0], 16), int(r[1])
        code = None
        for s in d.text:
            if s.addr <= start < s.end:
                code = s.data[start - s.addr:start - s.addr + size]
        if code is None:
            continue
        regs = {}
        for ins in md.disasm(code, start):
            ops = ins.operands
            m = ins.mnemonic
            target = None
            reg_name = lambda o: ins.reg_name(o.reg)
            if m == "lis" and len(ops) == 2:
                regs[ops[0].reg] = (ops[1].imm << 16) & 0xFFFFFFFF
                continue
            if m in ("addi", "ori", "la") and len(ops) == 3 and ops[1].type == PPC_OP_REG:
                src = reg_name(ops[1])
                if src == "r2":
                    target = (R2 + ops[2].imm) & 0xFFFFFFFF
                elif src == "r13":
                    target = (R13 + ops[2].imm) & 0xFFFFFFFF
                elif ops[1].reg in regs:
                    base = regs[ops[1].reg]
                    target = (base | (ops[2].imm & 0xFFFF)) if m == "ori" else (base + ops[2].imm) & 0xFFFFFFFF
                if target is not None:
                    regs[ops[0].reg] = target
            elif len(ops) >= 1 and ops[0].type == PPC_OP_REG and m not in ("cmpwi", "cmplwi", "cmpw", "cmplw"):
                regs.pop(ops[0].reg, None)
            if m in ("bl", "blr", "b", "bctrl"):
                pass
            if target is not None:
                st = string_at(d, target)
                if st:
                    out.write(f"{r[0]}\t{ins.address:08X}\t{target:08X}\t{st.encode('unicode_escape').decode()}\n")
                    nrefs += 1
    print(f"string references: {nrefs}")


if __name__ == "__main__":
    main()
