#!/usr/bin/env python3
"""Assemble every OBJ named in a MAKEFILE with the ORIGINAL GSPA (dosbox) and with the new gspa, compare.
usage: proj_cmp.py <root> <subdir> [scratch]   (root holds SYS/ and <subdir>/ with MAKEFILE + .ASM)"""
import os, re, shutil, subprocess, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import oracle
root, sub = os.path.abspath(sys.argv[1]), sys.argv[2]
if sub == '.': sub = ''
scr = os.path.abspath(sys.argv[3] if len(sys.argv) > 3 else '/tmp/projcmp')
GSPA = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'gspa')
mk = open(os.path.join(root, sub, [f for f in os.listdir(os.path.join(root, sub)) if f.upper() == 'MAKEFILE'][0]), errors='replace').read().replace('\\\r\n', ' ').replace('\\\n', ' ')
objs = sorted(set(m.upper() for m in re.findall(r'([A-Za-z0-9_]+)\.OBJ', mk, re.I)))
names = [o for o in objs if os.path.exists(os.path.join(root, sub, o + '.ASM')) or os.path.exists(os.path.join(root, sub, o.lower() + '.asm'))]
BIG = 2_000_000
def _ign(dirpath, names):
    out = []
    for n in names:
        fp = os.path.join(dirpath, n)
        u = n.upper()
        if os.path.isdir(fp):
            if u in ('BACKUP', 'DOSBOX-X', 'EMU', 'DEBUG', 'DOCS', '.GIT', 'OLD', 'ORIG', 'SNAPSHOTS'): out.append(n)
        elif u.endswith(('.OBJ', '.LST', '.OUT', '.MAP', '.ROM', '.REL', '.LOD', '.ZIP', '.EXE', '.COM')) or os.path.getsize(fp) > BIG: out.append(n)
    return out
for tag in (('m',) if os.environ.get('REUSE') else ('o', 'm')):
    d = os.path.join(scr, tag)
    shutil.rmtree(d, ignore_errors=True)
    shutil.copytree(root, d, ignore=_ign)
if not os.environ.get('REUSE'): oracle.run_batch(os.path.join(scr, 'o'), (['cd ' + sub.replace('/', '\\')] if sub else []) + ['gspa %s -h -l -v10 > %s.LOG' % (n, n) for n in names], timeout=7200)
ok = bad = 0; badl = []
for n in names:
    cwd = os.path.join(scr, 'm', sub)
    r = subprocess.run([GSPA, n, '-h', '-l', '-v10'], cwd=cwd, capture_output=True, text=True)
    a = os.path.join(scr, 'o', sub, n + '.OBJ'); b = os.path.join(cwd, n + '.OBJ')
    if not os.path.exists(b): b = os.path.join(cwd, n + '.obj')
    if not os.path.exists(a): a = os.path.join(scr, 'o', sub, n.lower() + '.obj')
    if os.path.exists(a) and os.path.exists(b) and open(a, 'rb').read()[8:] == open(b, 'rb').read()[8:]: ok += 1
    else: bad += 1; badl.append(n + ('' if os.path.exists(a) else '(no orig)') + ('' if os.path.exists(b) else '(no mine)'))
print('objects identical: %d  differing: %d  of %d' % (ok, bad, len(names))); print(' '.join(badl))
