"""Find code that forms given addresses with lis/addi/ori chains (naive constant tracking per instruction stream).
Usage: python tools/find_refs.py ADDR [ADDR...]   (NU_DOL=<main.dol> for another game)"""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dol
from capstone import Cs, CS_ARCH_PPC, CS_MODE_32, CS_MODE_BIG_ENDIAN
from capstone.ppc import PPC_OP_REG, PPC_OP_IMM

want = {int(a, 16) for a in sys.argv[1:]}
d = dol.Dol(os.environ.get('NU_DOL') or os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'extracted', 'sys', 'main.dol'))  # NU_DOL: another game's (TOT)
md = Cs(CS_ARCH_PPC, CS_MODE_32 | CS_MODE_BIG_ENDIAN)
md.detail = True
for sec in d.text:
    regs = {}
    for off in range(0, sec.size, 4):
        word = sec.data[off:off + 4]
        ins = next(md.disasm(word, sec.addr + off), None)
        if ins is None:
            regs = {}
            continue
        ops = ins.operands
        m = ins.mnemonic
        try:
            if m == 'lis':
                regs[ops[0].reg] = (ops[1].imm << 16) & 0xFFFFFFFF
            elif m in ('addi', 'ori') and len(ops) == 3 and ops[1].type == PPC_OP_REG and ops[1].reg in regs:
                v = (regs[ops[1].reg] + ops[2].imm) & 0xFFFFFFFF if m == 'addi' else regs[ops[1].reg] | ops[2].imm
                regs[ops[0].reg] = v
                if v in want:
                    print(f'{ins.address:08X} {m} -> {v:08X}')
            elif m in ('blr', 'bctr') or m.startswith('b') and m in ('b',):
                pass
            elif ops and ops[0].type == PPC_OP_REG and m not in ('stw', 'stb', 'sth', 'stfs', 'stfd', 'cmpw', 'cmplw', 'cmpwi', 'cmplwi', 'stwu', 'mtctr', 'mtlr', 'bl', 'beq', 'bne'):
                regs.pop(ops[0].reg, None)
        except Exception:
            pass
