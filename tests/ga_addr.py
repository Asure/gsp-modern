#!/usr/bin/env python3
"""find first statement whose address differs from the original listing.  usage: ga_addr.py <corpusdir> <NAME>"""
import os, re, subprocess, sys
G = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'gspa')
cd, n = sys.argv[1], sys.argv[2]
src = [f for f in os.listdir(cd) if f.lower() == n.lower() + '.axx'][0]
lst = [f for f in os.listdir(cd) if f.lower() == n.lower() + '.lst'][0]
orig = {}
for l in open(os.path.join(cd, lst), errors='replace').read().replace('\r', '').split('\n'):
    m = re.match(r'\s*(\d+) ([0-9a-f]{8}) ', l)
    if m and l[18:].strip(): orig[int(m.group(1))] = int(m.group(2), 16)
r = subprocess.run([G, src, '/tmp/_x.obj'], cwd=cd, capture_output=True, text=True, env=dict(os.environ, GSPA_DUMP='1'), errors='replace')
srcl = open(os.path.join(cd, src), errors='replace').read().replace('\r', '').split('\n')
shown = 0
for l in r.stderr.split('\n'):
    p = l.split()
    if len(p) not in (6, 7) or p[0].lower() != src.lower() or p[5] == '1': continue
    ln, sect, addr = int(p[1]), int(p[2]), int(p[3], 16)
    if re.search(r'(\.(bss|sect|usect|text|data|even|align)\b|\b(equ|set)\b)', srcl[ln-1], re.I) or p[4] == '0' and False: continue
    if sect == 0 and ln in orig and orig[ln] != addr and orig[ln] != 0 or (ln in orig and sect == 0 and orig[ln] != addr):
        print('line', ln, 'orig %x mine %x' % (orig[ln], addr), '|', srcl[ln - 1][:70]); shown += 1
        if shown >= 3: break
