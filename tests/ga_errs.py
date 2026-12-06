#!/usr/bin/env python3
import os, re, subprocess, sys, collections
G = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'gspa')
cd = sys.argv[1]; names = [n for n in open(os.path.join(cd, '_names')).read().split('\n') if n]
cnt = collections.Counter(); ex = {}
for n in names:
    if not [f for f in os.listdir(cd) if f.lower() == n.lower() + '.obj']: continue
    src = [f for f in os.listdir(cd) if f.lower() == n.lower() + '.axx'][0]
    try: r = subprocess.run([G, src, '/tmp/_e.obj'], cwd=cd, capture_output=True, timeout=60, text=True, errors='replace').stdout
    except Exception: continue
    ls = r.split('\n')
    for i, l in enumerate(ls):
        m = re.match(r'"([^"]+)", line (\d+):\s+(.*)', l)
        if m and i > 0:
            k = m.group(3); cnt[k] += 1
            if k not in ex: ex[k] = (n, ls[i - 1].strip(), m.group(1), m.group(2))
for k, c in cnt.most_common(int(sys.argv[2]) if len(sys.argv) > 2 else 15): print(c, k, '|', ex[k])
