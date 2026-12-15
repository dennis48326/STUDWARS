"""Disassemble main.dol: python tools/disasm.py <addr> [count] (Gekko, big-endian; names from analysis/names.tsv)."""
import sys, os, csv
sys.path.insert(0, os.path.dirname(__file__))
from dol import Dol
import capstone

def main():
    root = os.path.join(os.path.dirname(__file__), "..")
    dol = Dol(os.path.join(root, "extracted", "sys", "main.dol"))
    names = {}
    for r in csv.reader(open(os.path.join(root, "analysis", "names.tsv")), delimiter="\t"):
        if len(r) >= 2 and len(r[0]) == 8:
            try: names[int(r[0], 16)] = r[1]
            except ValueError: pass
    addr = int(sys.argv[1], 16)
    count = int(sys.argv[2]) if len(sys.argv) > 2 else 64
    md = capstone.Cs(capstone.CS_ARCH_PPC, capstone.CS_MODE_32 | capstone.CS_MODE_BIG_ENDIAN)
    md.skipdata = True
    s = dol.section_at(addr)
    code = s.data[addr - s.addr: addr - s.addr + count * 4]
    for i in md.disasm(code, addr):
        note = ""
        if i.mnemonic in ("bl", "b") and i.op_str.startswith("0x"):
            t = int(i.op_str, 16)
            note = names.get(t, "")
        print(f"{i.address:08X}  {i.mnemonic:8} {i.op_str:30} {note}")
        if i.mnemonic == "blr" and len(sys.argv) <= 2:
            break

main()
