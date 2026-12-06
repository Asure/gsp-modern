#!/usr/bin/env python3
"""Compare gspa output with original GSPA objects.  usage: ga_cmp.py <corpusdir> [name...]"""
import os, subprocess, sys, shutil
GSPA = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'gspa')
def run(cdir, names=None, verbose=1):
    names = names or [n for n in open(os.path.join(cdir, '_names')).read().split('\n') if n]
    out = os.path.join(cdir, '_mine'); shutil.rmtree(out, ignore_errors=True); os.makedirs(out)
    ok = bad = skip = 0; fails = []
    for n in names:
        orig = [f for f in os.listdir(cdir) if f.lower() == n.lower() + '.obj']
        if not orig: skip += 1; continue
        src = [f for f in os.listdir(cdir) if f.lower() == n.lower() + '.axx'][0]
        obj = os.path.join(out, n + '.obj')
        try:
            r = subprocess.run([GSPA, n + '.axx', obj, os.path.join(out, n + '.lst'), '-l', '-v10'], cwd=cdir, capture_output=True, timeout=60, text=True, errors='replace')
        except subprocess.TimeoutExpired:
            fails.append((n, 'TIMEOUT')); bad += 1; continue
        a = open(os.path.join(cdir, orig[0]), 'rb').read()
        b = open(obj, 'rb').read() if os.path.exists(obj) else b''
        if len(a) > 8 and len(b) > 8 and a[:4] == b[:4] and a[8:] == b[8:]: ok += 1
        else:
            bad += 1
            why = 'noobj: ' + r.stdout.strip().split('\n')[-3:][0][:70] if not b else 'diff len %d/%d' % (len(a), len(b))
            if b:
                for i in range(min(len(a), len(b))):
                    if a[i] != b[i] and i >= 8: why += ' firstdiff@%d' % i; break
            fails.append((n, why))
    print('%s: ok %d  bad %d  skipped %d' % (cdir, ok, bad, skip))
    if verbose:
        for n, w in fails[:60]: print('  ', n, w)
    return fails
if __name__ == '__main__':
    run(sys.argv[1], sys.argv[2:] or None)
