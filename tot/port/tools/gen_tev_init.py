"""Writes port/src/nu2/ngc_tev_init.inc from TOT's decompiled 80148170 (one T(offset, value) per store)."""
import re

src = open('Q:/Claude/INDIANA/tot/analysis/dec/all.c', encoding='utf-8', errors='replace').read()
body = src.split('// ==== fn_80148170 @ 80148170', 1)[1].split('// ==== ', 1)[0]
out = ['// Generated from the decompiled 80148170 (tools/gen_tev_init.py): the stores into the TEV stage tables at',
       '// 802ABAB0.., by offset from 802ABAB0 (word index = offset / 4). (TOT has no debug-switch entry: LSW1 set',
       '// its 80220E40 from DAT_80407F18; every store here is a constant.)']
for m in re.finditer(r'DAT_802ab([0-9a-f]{3}) = ([^;]+);', body):
    off = int('802ab' + m.group(1), 16) - 0x802ABAB0
    v = m.group(2).strip()
    if v.startswith('0x'):
        v = str(int(v, 16))
    out.append(f'T(0x{off:03X}, {v});')
open('Q:/Claude/INDIANA/tot/port/src/nu2/ngc_tev_init.inc', 'w', newline='\n').write('\n'.join(out) + '\n')
print(len(out) - 3, 'stores')
