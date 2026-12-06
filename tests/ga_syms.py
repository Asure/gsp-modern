#!/usr/bin/env python3
"""list symbol names present only in the original or only in mine.  usage: ga_syms.py orig.obj mine.obj"""
import struct, sys
def syms(f):
    d = open(f, 'rb').read(); sp, n = struct.unpack_from('<II', d, 8); st = sp + 18 * n
    out = []; i = 0
    while i < n:
        e = d[sp + 18 * i:sp + 18 * i + 18]
        if e[:4] == b'\0\0\0\0': off = struct.unpack_from('<I', e, 4)[0]; nm = d[st + off:d.index(b'\0', st + off)].decode()
        else: nm = e[:8].rstrip(b'\0').decode()
        out.append((nm, struct.unpack_from('<h', e, 12)[0], e[16])); i += 1 + e[17]
    return out
a, b = syms(sys.argv[1]), syms(sys.argv[2])
na = {x[0] for x in a}; nb = {x[0] for x in b}
print('only orig:', [x for x in a if x[0] not in nb][:20]); print('only mine:', [x for x in b if x[0] not in na][:20])
