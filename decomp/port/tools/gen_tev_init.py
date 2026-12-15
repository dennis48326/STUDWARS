"""Writes port/src/nu2/ngc_tev_init.inc from the decompiled 80030E3C (one T(offset, value) per store)."""
import re

src = open('Q:/Claude/INDIANA/decomp/analysis/dec/all.c', encoding='utf-8', errors='replace').read()
body = src.split('// ==== fn_80030E3C @ 80030e3c', 1)[1].split('// ==== ', 1)[0]
out = ['// Generated from the decompiled 80030E3C (tools/gen_tev_init.py): the stores into the TEV stage tables at',
       '// 80220CB0.., by offset from 80220CB0 (word index = offset / 4). DAT_80220E40 is 8 (TEXC), or 12 (ONE)',
       '// when DAT_80407F18 (a debug "no textures" switch, 0) is set: T_E40 below.']
for m in re.finditer(r'DAT_80220([0-9a-f]{3}) = ([^;]+);', body):
    off = int('80220' + m.group(1), 16) - 0x80220CB0
    v = m.group(2).strip()
    if v == 'DAT_80220e40':
        v = 'T_E40'
    elif v.startswith('0x'):
        v = str(int(v, 16))
    if m.group(1) == 'e40':
        continue  # set by the caller (the conditional)
    out.append(f'T(0x{off:03X}, {v});')
open('Q:/Claude/INDIANA/decomp/port/src/nu2/ngc_tev_init.inc', 'w', newline='\n').write('\n'.join(out) + '\n')
print(len(out) - 3, 'stores')
