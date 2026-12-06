#!/usr/bin/env python3
"""first labels whose address differs from the original listing.  usage: ga_lab.py <corpusdir> <NAME>"""
import os, re, subprocess, sys
G = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'gspa')
cd, n = sys.argv[1], sys.argv[2]
lst = [f for f in os.listdir(cd) if f.lower() == n.lower() + '.lst'][0]
orig = {}; order = []
for l in open(os.path.join(cd, lst), errors='replace').read().replace('\r', '').split('\n'):
    m = re.match(r'\s*(\d+) ([0-9a-f]{8})\s+(\w+):?\s*(?:$|\s)', l)
    if m and not re.match(r'\s*\d+ [0-9a-f]{8}\s+[0-9a-f]{4}\s', l) and m.group(3) not in orig:
        orig[m.group(3)] = (int(m.group(2), 16), int(m.group(1)))
r = subprocess.run([G, n + '.axx', '/tmp/_x.obj'], cwd=cd, capture_output=True, text=True, env=dict(os.environ, GSPA_DUMP='1'), errors='replace')
shown = 0
for l in r.stderr.split('\n'):
    p = l.split()
    if len(p) == 7 and p[6] != '-' and p[6] in orig and p[2] == '0':
        if int(p[3], 16) != orig[p[6]][0]:
            print(p[6], 'orig %x mine %s  (orig line %d)' % (orig[p[6]][0], p[3], orig[p[6]][1])); shown += 1
            if shown >= 4: break
