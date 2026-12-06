#!/usr/bin/env python3
"""Stage a source dir and run the ORIGINAL GSPA.EXE over every .axx in it (one dosbox session).
usage: ga_corpus.py <srcdir> <destdir> [-v10 flags...]"""
import os, shutil, sys, re
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import oracle
TEXT = ('.asm', '.axx', '.equ', '.inc', '.hdr', '.h', '.tbl', '.glo', '.ini', '.mac', '.lib', '.i')
def main():
    src, dest = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    flags = sys.argv[3] if len(sys.argv) > 3 else '-h -l -v10'
    shutil.rmtree(dest, ignore_errors=True); os.makedirs(dest)
    names = []
    for f in sorted(os.listdir(src)):
        p = os.path.join(src, f)
        if not os.path.isfile(p) or os.path.getsize(p) > 4_000_000: continue
        if f.lower().endswith(TEXT):
            if len(re.sub(r'\.[^.]*$', '', f)) > 8 or len(f.rsplit('.', 1)[-1]) > 3: continue
            shutil.copy(p, os.path.join(dest, f))
            if f.lower().endswith('.axx'): names.append(f[:-4])
    lines = []
    for n in names:
        lines.append('gspa %s.axx %s.obj %s.lst %s > %s.log' % (n, n, n, flags, n))
    with open(os.path.join(dest, '_names'), 'w') as f: f.write('\n'.join(names))
    oracle.run_batch(dest, lines, timeout=3000)
    ok = sum(os.path.exists(os.path.join(dest, n + '.OBJ')) or os.path.exists(os.path.join(dest, n + '.obj')) for n in names)
    print('%s: %d sources, %d objects' % (src, len(names), ok))
main()
