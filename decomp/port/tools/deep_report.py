import os, re, sys, collections
d = sys.argv[1]
stubs = collections.defaultdict(set)
crashes = collections.defaultdict(list)
exits = collections.Counter()
frames_seen = {}
for f in sorted(x for x in os.listdir(d) if x.endswith('.txt')):
    t = open(os.path.join(d, f), encoding='utf-8', errors='ignore').read().splitlines()
    run = f[:-4]
    for l in t:
        m = re.match(r'\[stub #\d+\] (\S+) ([^\s:]+)(?:: (.*))?$', l)  # (a stub without a text: its name)
        if m: stubs[(m.group(1), m.group(3) or m.group(2))].add(run)
    ex = next((l for l in reversed(t) if l.startswith('exit ')), 'exit ?')
    exits[ex] += 1
    if ex != 'exit 0':
        why = ''
        for l in t:
            if l.startswith(('[gcmem] bad', '[crash] exception', '[fatal]')): why = l; break
        top = ''
        for l in t:
            m = re.match(r'\[crash\]\s+(?:c\+\+ )?#\d+ (\S+)', l)
            if m and not any(k in m.group(1) for k in ('BadAddress', 'CrashReport', 'report', 'abort', 'raise', 'Rtl', 'Kernel', 'Ki', 'Base', 'Exception', 'strncpy', '_C_specific', '_chkstk', '_Throw', '?')):
                top = m.group(1) + (' ' + l.split()[-1].split('\\')[-1] if ':' in l.split()[-1] else ''); break
        crashes[(why[:70], top)].append(run + ' (' + ex + ')')
print('runs', sum(exits.values()), dict(exits))
print('\n== crashes / non-zero exits by place')
for (why, top), runs in sorted(crashes.items(), key=lambda x: -len(x[1])):
    print(f'{len(runs):3d}  {top}  | {why}')
    print('      ', ', '.join(runs[:8]) + (' ...' if len(runs) > 8 else ''))
print('\n== stubs by runs hit')
for (a, txt), runs in sorted(stubs.items(), key=lambda x: -len(x[1])):
    lv = sorted({r.split('.')[0] for r in runs})
    print(f'{len(runs):3d}  {a}  {txt}  [{", ".join(lv[:6])}{" ..." if len(lv) > 6 else ""}]')
