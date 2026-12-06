#!/usr/bin/env python3
"""Stage a project's CMD + inputs into a work dir (all lowercase-insensitive copies)."""
import os, shutil, re, sys
def stage(cmdpath, workdir):
    d = os.path.dirname(os.path.abspath(cmdpath))
    os.makedirs(workdir, exist_ok=True)
    for f in os.listdir(d):
        if f.lower().endswith(('.obj', '.lib', '.cmd', '.lnk')):
            shutil.copy(os.path.join(d, f), os.path.join(workdir, f))
