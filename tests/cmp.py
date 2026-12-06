#!/usr/bin/env python3
"""cmp.py <expected_dir> <cmdfile> : run ./gsplnk in a scratch copy and diff OUT/MAP vs oracle (ignoring timestamps)."""
import sys,os,shutil,subprocess,re,glob
exp,cmd=sys.argv[1],sys.argv[2]
w=exp.rstrip('/')+'_mine'
shutil.rmtree(w,ignore_errors=True); os.makedirs(w)
for f in os.listdir(exp):
    if f.upper().endswith(('.OBJ','.LIB','.CMD')): shutil.copy(os.path.join(exp,f),w)
exe=os.path.abspath(os.path.join(os.path.dirname(__file__),'..','gsplnk'))
r=subprocess.run([exe,cmd],cwd=w,capture_output=True,text=True)
log=r.stdout
elog=open(exp+'/_LOG.TXT',errors='replace').read().replace('\r','')
ok=True
if log.strip()!=elog.strip(): print('LOG DIFF\n--mine--\n',log[:600],'\n--orig--\n',elog[:600]); ok=False
for f in sorted(os.listdir(exp)):
    u=f.upper()
    if not u.endswith(('.OUT','.MAP','.REL','.RLO')): continue
    p=os.path.join(w,f)
    if not os.path.exists(p):
        cand=[x for x in os.listdir(w) if x.upper()==u]
        if not cand: print('MISSING',f); ok=False; continue
        p=os.path.join(w,cand[0])
    a=open(os.path.join(exp,f),'rb').read(); b=open(p,'rb').read()
    if u.endswith('.MAP'):
        a=re.sub(rb'\r\n[A-Z][a-z]{2} [A-Z][a-z]{2} \d\d \d\d:\d\d:\d\d \d{4}\r\n',b'\r\nDATE\r\n',a,1)
        b=re.sub(rb'\r\n[A-Z][a-z]{2} [A-Z][a-z]{2} \d\d \d\d:\d\d:\d\d \d{4}\r\n',b'\r\nDATE\r\n',b,1)
        def norm(x):
            L=x.split(b'\r\n')
            if b'GLOBAL SYMBOLS' in L:
                i=L.index(b'GLOBAL SYMBOLS')+4
                rows=[r for r in L[i:] if len(r)>42 and b'symbols]' not in r]
                left=sorted(r[:41].rstrip() for r in rows); left=[l.ljust(41) for l in left]; right=sorted(r[42:] for r in rows)
                L=L[:i]+[l+b' '+r for l,r in zip(left,right)]+[b'',L[-2] if L[-1]==b'' else L[-1],b'']
            return b'\r\n'.join(L)
        a,b=norm(a),norm(b)
        if a!=b:
            al,bl=a.split(b'\r\n'),b.split(b'\r\n')
            for i,(x,y) in enumerate(zip(al,bl)):
                if x!=y: print(f,'line',i+1,'\n  orig:',x,'\n  mine:',y); break
            else: print(f,'length differs',len(al),len(bl))
            ok=False
    else:
        a=a[:4]+b'\0'*4+a[8:]; b=b[:4]+b'\0'*4+b[8:]
        if a!=b:
            d=[i for i in range(min(len(a),len(b))) if a[i]!=b[i]]
            print(f,'differs: sizes',len(a),len(b),'first diff',d[:5],len(d)); ok=False
print('OK' if ok else 'FAIL',exp)
