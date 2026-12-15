"""Prototype reader for Nu2 GameCube scenes (.csc). Usage: python gscn.py <iso> <path.csc> [what]"""
import os, struct, sys, collections
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gcdisc import Disc

def u32(d, o): return struct.unpack_from(">I", d, o)[0]
def s32(d, o): return struct.unpack_from(">i", d, o)[0]
def u16(d, o): return struct.unpack_from(">H", d, o)[0]
def rel(d, o):
    v = s32(d, o)
    return o + v if v else 0

def blocks(d):
    out = {}
    off = 16  # 02UN header + version + 0
    end = len(d)
    while off + 8 <= end:
        tag = d[off:off+4].decode('latin1')[::-1]
        size = abs(s32(d, off+4))
        if size < 8: break
        out[tag] = (off + 8, off + size)
        off += size
    return out

CMD = {0x80:'MTL',0x81:'TXTRLOAD',0x82:'GEOMCALL',0x83:'MTXLOAD',0x84:'TERMINATE',0x85:'MTL_CLIP',0x86:'CLUT',
       0x87:'DUMMY',0x88:'DLIST',0x8B:'DYNGEOM',0x8C:'TRANSFORM_REF',0x8D:'NEXT',0x8E:'END_ITEM',0x8F:'FACEON',
       0x90:'FACEON_TRANSFORM',0x94:'LIGHTS',0x9A:'CAMERA',0x93:'GEOMCALL2D',0xA0:'GEOM_CLIPPED'}

def main():
    d0 = Disc(sys.argv[1])
    want = sys.argv[2].lower()
    f = next(f for f in d0.files if f[0].lower() == want)
    d = d0.read(f[1], f[2])
    bl = blocks(d)
    print({k: (hex(a), b - a) for k, (a, b) in bl.items()})
    # textures
    a, _ = bl['TST0']
    n = u32(d, a); base = a + 8
    fmts = collections.Counter()
    for i in range(n):
        h = base + i * 0x3C
        fmts[(u16(d, h+8))] += 1
        if i < 4: print('tex', i, 'flags', hex(u32(d,h)), 'w', u16(d,h+4), 'h', u16(d,h+6), 'fmt', u16(d,h+8), 'mips', u16(d,h+10),
                        'data', hex(rel(d,h+12)), 'tlut', hex(rel(d,h+0x38)))
    print('texture formats', dict(fmts))
    # display scene
    p, pend = bl['DISP']
    print('PSID header words:', ' '.join(f'{u32(d,p+4*i):x}' for i in range(0x24)))
    cmds = rel(d, p + 8)
    c = collections.Counter(); o = cmds; first = {}
    while d[o] != 0x8E:
        c[d[o]] += 1
        first.setdefault(d[o], o)
        o += 8
    print('commands', {CMD.get(k, hex(k)): v for k, v in c.items()}, 'end at', hex(o))
    for k, o in first.items():
        print(CMD.get(k, hex(k)), 'at', hex(o), d[o:o+8].hex(' '), '->', hex(rel(d, o+4)) if s32(d,o+4) else 0)
    g = rel(d, first[0x82] + 4)
    print('GEOM payload', d[g:g+0x48].hex(' '))

import builtins
if __name__ == "__main__": main()

def geom_survey(d, bl):
    p, pend = bl['DISP']
    o = rel(d, p + 8)
    flags = collections.Counter(); mtx = {}; n = 0
    while d[o] != 0x8E:
        k = d[o]; t = o + s32(d, o+4) if s32(d,o+4) else 0
        if k == 0x83: mtx[t] = mtx.get(t, 0) + 1
        if k == 0x82:
            flags[hex(u32(d, t+4))] += 1
            if n < 3:
                print('GEOM', hex(t), d[t:t+0x54].hex(' '))
                print('  ptrs: pos-array-list', hex(rel(d,t+0x10)), 'nrm', hex(rel(d,t+0x14)), 'tex', hex(rel(d,t+0x18)), 'clr', hex(rel(d,t+0x1c)), 'dl', hex(rel(d,t+0x24)), 'dlsize', u32(d,t+0x28))
                n += 1
        o += 8
    print('vertex flag sets', dict(flags))
    print('matrices', len(mtx))
    for t in list(mtx)[:3]:
        print(' MTX', hex(t), [round(struct.unpack_from('>f', d, t+4+4*i)[0], 3) for i in range(16)])

# fn_8002EC3C: vertex descriptor from the geometry's flags -> (attr, type(1 direct/2 idx8/3 idx16), direct size)
def vtx_desc(fl):
    out = []
    if fl & 0x4000: out.append(('PNMTX', 1, 1))
    pos_direct = 12 if not fl & 0x1000 else 6
    if fl & 1: out.append(('POS', 2, 0))
    elif fl & 8: out.append(('POS', 3, 0))
    elif fl & 0x200: out.append(('POS', 1, pos_direct))
    if fl & 0x40140:
        if fl & 0x40000: out.append(('NRM', 1, 12))
        elif fl & 0x40: out.append(('NRM', 2, 0))
        elif fl & 0x100: out.append(('NRM', 3, 0))
    # GX order is POS, NRM, CLR0, TEX0 -- attr ids 9,10,11,13
    if fl & 0x824:
        if fl & 4: out.append(('CLR0', 2, 0))
        elif fl & 0x20: out.append(('CLR0', 3, 0))
        elif fl & 0x800: out.append(('CLR0', 1, 4))
    if fl & 0x412:
        tsz = 2 if fl & 0x2000 else 4
        if fl & 2: out.append(('TEX0', 2, 0))
        elif fl & 0x10: out.append(('TEX0', 3, 0))
        elif fl & 0x400: out.append(('TEX0', 1, tsz))
    return out

def scan_dl(d, a, n, desc):
    """Walk a GX display list; returns (ok, primitives, vertices, {attr: max index})."""
    o, end = a, a + n
    mx = {}; prims = verts = 0
    vsize = sum({1: s, 2: 1, 3: 2}[t] for _, t, s in desc)
    while o < end:
        op = d[o]
        if op == 0: o += 1; continue
        if op & 0x80 and (op & 0xF8) in (0x80, 0x90, 0x98, 0xA0, 0xA8, 0xB0, 0xB8):
            cnt = u16(d, o + 1); o += 3
            for _ in range(cnt):
                p = o
                for nm, t, s in desc:
                    if t == 2: mx[nm] = max(mx.get(nm, -1), d[p]); p += 1
                    elif t == 3: mx[nm] = max(mx.get(nm, -1), u16(d, p)); p += 2
                    else: p += s
                o += vsize
            prims += 1; verts += cnt
            continue
        return False, prims, verts, mx, op, o - a
    return o == end, prims, verts, mx, None, 0

def dl_check(d, bl):
    p, _ = bl['DISP']
    o = rel(d, p + 8); bad = 0; tot = 0; tv = 0
    while d[o] != 0x8E:
        if d[o] == 0x82:
            t = o + s32(d, o+4)
            fl = u32(d, t+4)
            r = scan_dl(d, rel(d, t+0x24), u32(d, t+0x28), vtx_desc(fl))
            tot += 1; tv += r[2]
            if not r[0]:
                bad += 1
                if bad < 4: print('bad DL', hex(t), hex(fl), r)
        o += 8
    print(f'display lists: {tot}, parse cleanly {tot-bad}, vertices {tv}')
