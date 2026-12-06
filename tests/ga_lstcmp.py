#!/usr/bin/env python3
"""compare my listing with the original, by source line number.  usage: ga_lstcmp.py orig.lst mine.lst [show]"""
import re, sys
def body(path):
    d = {}; cur = None; order = []
    for l in open(path, errors='replace').read().replace('\r', '').split('\n'):
        l = l.rstrip()
        m = re.match(r'\s*(\d+)(?: |$)', l)
        if m and not l.startswith(' Copyright') and 'PAGE' not in l:
            cur = int(m.group(1)); d[cur] = [l]; order.append(cur)
        elif re.match(r'\s{9}[0-9a-f]{8} ', l) and cur is not None: d[cur].append(l)
    return d, order
o, oo = body(sys.argv[1]); m, mo = body(sys.argv[2])
bad = [k for k in oo if k in m and o[k] != m[k]]
miss = [k for k in oo if k not in m]; extra = [k for k in mo if k not in o]
print('lines orig %d mine %d  differing %d  missing %d  extra %d' % (len(oo), len(mo), len(bad), len(miss), len(extra)))
for k in bad[:int(sys.argv[3]) if len(sys.argv) > 3 else 0]:
    print('O:', *o[k], sep='\n   '); print('M:', *m[k], sep='\n   ')
