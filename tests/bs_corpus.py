#!/usr/bin/env python3
"""Stage + run original BIGSREC on a .LRN job.  usage: bs_corpus.py <dest> <lrn>..."""
import os, re, shutil, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import oracle

def ci_find(base, rel):
    cur = base
    for part in rel.replace('\\', '/').split('/'):
        if part in ('', '.'): continue
        if part == '..': cur = os.path.dirname(cur); continue
        hit = [f for f in os.listdir(cur) if f.lower() == part.lower()] if os.path.isdir(cur) else []
        if not hit: return None
        cur = os.path.join(cur, hit[0])
    return cur

def stage(lrn, dest):
    lrn = os.path.abspath(lrn); ldir = os.path.dirname(lrn)
    lines = open(lrn, errors='replace').read().replace('\r', '').split('\n')
    refs = [l.strip() for l in lines[1:] if re.search(r'\.(out|irw|mot|lod|rel|lif|mon)$', l.strip(), re.I) and ':' not in l]
    refs = [r for r in refs if not r.startswith(';')]
    ups = max([r.replace('\\', '/').count('../') for r in refs] + [0])
    anchor = ldir
    for _ in range(ups): anchor = os.path.dirname(anchor)
    rel_l = os.path.relpath(ldir, anchor)
    shutil.rmtree(dest, ignore_errors=True); os.makedirs(os.path.join(dest, rel_l) if rel_l != '.' else dest)
    for r in refs:
        src = ci_find(ldir, r)
        if not src: return None
        d = os.path.join(dest, os.path.relpath(src, anchor))
        os.makedirs(os.path.dirname(d), exist_ok=True); shutil.copy(src, d)
    shutil.copy(lrn, os.path.join(dest, rel_l, os.path.basename(lrn)))
    return rel_l if rel_l != '.' else ''

if __name__ == '__main__':
    dest = sys.argv[1]
    for l in sys.argv[2:]:
        slug = re.sub(r'[^A-Za-z0-9]+', '_', l.strip('/'))[-70:]
        w = os.path.join(dest, slug)
        rel = stage(l, w)
        if rel is None: print('SKIP (missing inputs)', l); continue
        cw = rel.replace('/', '\\')
        try: oracle.run(w, '<' + os.path.basename(l), timeout=120, tool='bigsrec', cwd=cw)
        except Exception as e: print('TIMEOUT', l)
        open(os.path.join(w, '_job'), 'w').write(rel + '\n' + os.path.basename(l) + '\n')
        print('ok', slug)
