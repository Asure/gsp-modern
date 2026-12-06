#!/usr/bin/env python3
"""Show the first differing section-data offsets and the source line there.  usage: ga_diff.py <corpusdir> <NAME>"""
import os, re, struct, subprocess, sys
G = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'gspa')
cd, n = sys.argv[1], sys.argv[2]
src = [f for f in os.listdir(cd) if f.lower() == n.lower() + '.axx'][0]
orig = [f for f in os.listdir(cd) if f.lower() == n.lower() + '.obj'][0]
lst = [f for f in os.listdir(cd) if f.lower() == n.lower() + '.lst'][0]
subprocess.run([G, src, '/tmp/_d.obj'], cwd=cd, capture_output=True)
a = open(os.path.join(cd, orig), 'rb').read(); b = open('/tmp/_d.obj', 'rb').read()
def secs(d):
    ns = struct.unpack_from('<H', d, 2)[0]; out = []
    for i in range(ns):
        o = 20 + 40 * i
        name = d[o:o + 8].rstrip(b'\0').decode(); size, ptr = struct.unpack_from('<II', d, o + 16)
        out.append((name, size, ptr))
    return out
sa, sb = secs(a), secs(b)
if [(x[0], x[1]) for x in sa] != [(x[0], x[1]) for x in sb]:
    print('section layout differs', sa, sb)
lines = open(os.path.join(cd, lst), errors='replace').read().replace('\r', '').split('\n')
for (nm, sz, pa), (_, _, pb) in zip(sa, sb):
    if not pa: continue
    nb = (sz + 7) // 8; da = a[pa:pa + nb]; db = b[pb:pb + nb]
    bad = [i for i in range(min(len(da), len(db))) if da[i] != db[i]]
    if not bad: continue
    print(nm, len(bad), 'bytes differ; first at byte', bad[0], 'addr %x' % (bad[0] * 8))
    ad = (bad[0] * 8) & ~15
    for l in lines:
        m = re.match(r'\s*(\d+) ([0-9a-f]{8})  ', l)
        if m and int(m.group(2), 16) <= ad: last = l
        elif m and int(m.group(2), 16) > ad: break
    print('  list:', last[:110]); print('  orig', da[bad[0] - 2:bad[0] + 6].hex(), 'mine', db[bad[0] - 2:bad[0] + 6].hex())
