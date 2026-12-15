"""Pair TOT functions with LSW1's through the call graph.

lsw1_match.tsv (gamematch.py) pairs functions by hash / shape and misses many that only moved fields; this walks out
from every known pair, aligning the two callers' callee lists (in call order), and proposes the unknown callees that
line up. A proposal is kept when the normalised decompiles agree (ratio >= --min, sizes within x2). Repeats until
nothing new.

  python tools/callpair.py [--min 0.5] [--out analysis/callpair.tsv] [--show LSW1ADDR ...]

Output columns: tot, lsw1, ratio, how (match = lsw1_match, call = this walk), tot size, lsw1 size.
"""
import argparse
import difflib
import re
import sys

ROOT = 'Q:/Claude/INDIANA/'


def calls(path):
    out = {}
    for line in open(path).read().splitlines():
        f = line.split('\t')
        out[f[0].upper()] = (int(f[1]), [c.upper() for c in f[2].split(',')] if len(f) > 2 and f[2] else [])
    return out


def bodies(path):
    t = open(path, encoding='latin1').read()
    out = {}
    for m in re.finditer(r'^// ==== \S+ @ ([0-9a-f]{8})$', t, re.M):
        out.setdefault(m.group(1).upper(), m.end())
    return t, out


NORM = [(re.compile(r'\b(DAT|PTR_DAT|PTR_FUN|FUN|LAB|joined_r0x|switchD|caseD)_[0-9a-fA-F]{8}\w*'), 'X'),
        (re.compile(r'\b[a-z][a-z0-9]*_[0-9A-Fa-f]{8}\b'), 'X'),
        (re.compile(r'\bs_\w+'), 'S'),
        (re.compile(r'\b[a-zA-Z]+Var\d+\b|\bparam_\d+\b|\bauStack_\w+|\blocal_\w+|\bunaff_\w+|\bin_\w+'), 'v')]


class Dec:
    def __init__(self, path):
        self.text, self.at = bodies(path)
        self.cache = {}

    def lines(self, a):
        if a in self.cache:
            return self.cache[a]
        s = self.at.get(a)
        if s is None:
            self.cache[a] = None
            return None
        e = self.text.find('\n// ==== ', s)
        out = []
        for l in self.text[s:e].split('\n'):
            if not l.strip() or re.match(r'^  [a-z][\w *\[\]]*;$', l) or l.startswith('/*'):
                continue
            # a renamed function (e.g. NuTexCreate) reads as any call
            l = re.sub(r'\b[A-Z][A-Za-z0-9_]*\(', 'F(', l)
            for r, s2 in NORM:
                l = r.sub(s2, l)
            out.append(l.strip())
        self.cache[a] = out
        return out


def ratio(dt, dl, t, l):
    a, b = dt.lines(t), dl.lines(l)
    if not a or not b:
        return 0.0
    return difflib.SequenceMatcher(None, a, b, autojunk=False).ratio()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--min', type=float, default=0.5)
    ap.add_argument('--out', default=ROOT + 'tot/analysis/callpair.tsv')
    ap.add_argument('--show', nargs='*', default=[])
    a = ap.parse_args()
    ct = calls(ROOT + 'tot/analysis/calls.tsv')
    cl = calls(ROOT + 'decomp/analysis/calls.tsv')
    dt = Dec(ROOT + 'tot/analysis/dec/all.c')
    dl = Dec(ROOT + 'decomp/analysis/dec/all.c')
    l2t, t2l, how = {}, {}, {}
    for line in open(ROOT + 'tot/analysis/lsw1_match.tsv').read().splitlines()[1:]:
        f = line.split('\t')
        if f[3] and f[2] in ('same', 'changed'):
            t, l = f[0].upper(), f[3].upper()
            if l not in l2t and t not in t2l:
                l2t[l], t2l[t], how[t] = t, l, ('match', float(f[5] or 0))
    try:  # hand-found pairs (tot, lsw1, note)
        for line in open(ROOT + 'tot/analysis/manual_pairs.tsv').read().splitlines()[1:]:
            f = line.split('\t')
            t, l = f[0].upper(), f[1].upper()
            if t in t2l:
                l2t.pop(t2l.pop(t), None)
            if l in l2t:
                t2l.pop(l2t.pop(l), None)
            l2t[l], t2l[t], how[t] = t, l, ('hand', ratio(dt, dl, t, l))
    except FileNotFoundError:
        pass
    callers_t, callers_l = {}, {}
    for k, (_, cs) in ct.items():
        for c in set(cs):
            callers_t.setdefault(c, []).append(k)
    for k, (_, cs) in cl.items():
        for c in set(cs):
            callers_l.setdefault(c, []).append(k)
    work = list(t2l.items())
    rejected = set()
    while work:
        nxt = []
        for t, l in work:
            if t not in ct or l not in cl:
                continue
            seq_t = ct[t][1]
            seq_l = [l2t.get(x, 'L' + x) for x in cl[l][1]]
            sm = difflib.SequenceMatcher(None, seq_t, seq_l, autojunk=False)
            for op, i1, i2, j1, j2 in sm.get_opcodes():
                if op != 'replace':
                    continue
                cands = ([(seq_t[i1 + k], cl[l][1][j1 + k]) for k in range(i2 - i1)] if i2 - i1 == j2 - j1 else
                         sorted(((seq_t[i], cl[l][1][j]) for i in range(i1, i2) for j in range(j1, j2)),
                                key=lambda p: -ratio(dt, dl, p[0], p[1])) if (i2 - i1) * (j2 - j1) <= 64 else [])
                for tt, ll in cands:
                    if tt in t2l or ll in l2t or (tt, ll) in rejected or tt not in ct or ll not in cl:
                        continue
                    st, sl = ct[tt][0], cl[ll][0]
                    if not (sl / 2 <= st <= sl * 2):
                        rejected.add((tt, ll))
                        continue
                    r = ratio(dt, dl, tt, ll)
                    if r < a.min:
                        rejected.add((tt, ll))
                        continue
                    l2t[ll], t2l[tt], how[tt] = tt, ll, ('call', r)
                    nxt.append((tt, ll))
            # the callers of a pair: unpaired ones on both sides, best decompile agreement first
            ut = [x for x in callers_t.get(t, []) if x not in t2l]
            ul = [x for x in callers_l.get(l, []) if x not in l2t]
            if ut and ul and len(ut) * len(ul) <= 64:
                for tt, ll in sorted(((x, y) for x in ut for y in ul), key=lambda p: -ratio(dt, dl, p[0], p[1])):
                    if tt in t2l or ll in l2t or (tt, ll) in rejected:
                        continue
                    st, sl = ct[tt][0], cl[ll][0]
                    r = ratio(dt, dl, tt, ll) if sl / 2 <= st <= sl * 2 else 0.0
                    if r < a.min:
                        rejected.add((tt, ll))
                        continue
                    l2t[ll], t2l[tt], how[tt] = tt, ll, ('caller', r)
                    nxt.append((tt, ll))
        work = nxt
        print(f'pass: {len(nxt)} new', file=sys.stderr)
    with open(a.out, 'w', newline='\n') as f:
        f.write('tot\tlsw1\tratio\thow\ttot_size\tlsw1_size\n')
        for t in sorted(t2l):
            l = t2l[t]
            f.write(f'{t}\t{l}\t{how[t][1]:.3f}\t{how[t][0]}\t{ct.get(t, (0,))[0]}\t{cl.get(l, (0,))[0]}\n')
    n = sum(1 for v in how.values() if v[0] in ('call', 'caller'))
    print(f'{len(t2l)} pairs ({n} from the call walk) -> {a.out}', file=sys.stderr)
    for l in a.show:
        l = l.upper()
        print(l, '->', l2t.get(l, '?'), how.get(l2t.get(l, ''), ''))


if __name__ == '__main__':
    main()
