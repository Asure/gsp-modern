#!/usr/bin/env python3
"""Run the original DOS GSPLNK.EXE under DOSBox-X (headless) as a reference oracle.

usage: oracle.py <workdir> <args...>     (workdir holds the OBJ/CMD files; outputs land there)
The original GSPLNK.EXE is mounted as T: and run with the given arguments.
"""
import os, subprocess, sys, tempfile, shutil
HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.join(HERE, '..', 'tools')

def run_batch(workdir, lines, timeout=1800, cwd=''):
    """run arbitrary DOS command lines (T: = tools dir on PATH) in workdir"""
    workdir = os.path.abspath(workdir)
    conf = os.path.join(workdir, '_run.conf')
    with open(conf, 'w') as f:
        f.write("[sdl]\noutput=surface\n[dosbox]\nquit warning=false\n[cpu]\ncycles=max\n[autoexec]\n")
        f.write("mount t %s\nmount c %s\nc:\nset PATH=T:\\;Z:\\\n%s" % (os.path.abspath(TOOLS), workdir, ("cd " + cwd + "\n") if cwd else ""))
        f.write("call _run.bat\nexit\n")
    with open(os.path.join(workdir, '_run.bat'), 'w', newline='') as f:
        f.write("@echo off\r\n" + "".join(l + "\r\n" for l in lines))
    env = dict(os.environ, SDL_VIDEODRIVER='dummy')
    p = subprocess.Popen(['dosbox-x', '-conf', conf, '-silent', '-nogui', '-fastlaunch'],
                         cwd=workdir, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        p.wait(timeout=timeout)
    except subprocess.TimeoutExpired:
        p.kill(); p.wait()
    os.remove(conf)

def run(workdir, args, timeout=600, tool='gsplnk', cwd=''):
    workdir = os.path.abspath(workdir)
    conf = os.path.join(workdir, '_run.conf')
    with open(conf, 'w') as f:
        f.write("[sdl]\noutput=surface\n[dosbox]\nquit warning=false\n[cpu]\ncycles=max\n[autoexec]\n")
        f.write("mount t %s\nmount c %s\nc:\n%s" % (os.path.abspath(TOOLS), workdir, ("cd " + cwd + "\n") if cwd else ""))
        f.write("t:\\%s.exe %s > _LOG.TXT\nexit\n" % (tool, args))
    env = dict(os.environ, SDL_VIDEODRIVER='dummy')
    subprocess.run(['dosbox-x', '-conf', conf, '-silent', '-nogui', '-fastlaunch'],
                   cwd=workdir, env=env, timeout=timeout,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    os.remove(conf)
    p = os.path.join(workdir, cwd.replace('\\','/'), '_LOG.TXT')
    return open(p, errors='replace').read() if os.path.exists(p) else None

if __name__ == '__main__':
    print(run(sys.argv[1], ' '.join(sys.argv[2:])) or '')
