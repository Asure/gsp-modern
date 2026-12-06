#!/usr/bin/env python3
"""Build the regression corpus: run the ORIGINAL GSPLNK.EXE (via DOSBox-X) on real
project link jobs and store its outputs as the expected results.

usage: make_corpus.py <corpus_dir> <cmdfile>...      (cmdfile paths absolute)
Each job lands in <corpus_dir>/<slug>/ with the inputs, the original's outputs,
_LOG.TXT (its console output) and _cmdname.
"""
import os, re, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import corpus, oracle
dest = sys.argv[1]
for c in sys.argv[2:]:
    slug = re.sub(r'[^A-Za-z0-9]+', '_', c.strip('/'))[-80:]
    w = os.path.join(dest, slug)
    corpus.stage(c, w)
    oracle.run(w, os.path.basename(c))
    open(os.path.join(w, '_cmdname'), 'w').write(os.path.basename(c))
    print(slug)
