#!/bin/sh
# usage: ga_logall.sh <corpusdir>   -- compare gspa console output with the original .LOG
ROOT=$(cd "$(dirname "$0")/.." && pwd)
d=$1; ok=0; bad=0; badl=""
for n in $(cat $d/_names); do
  [ -s $d/$n.OBJ ] || continue
  (cd $d && "$ROOT/gspa" $n.axx /tmp/_l.obj /tmp/_l.lst -l -v10 > /tmp/_m.log 2>&1)
  tr -d '\r' < $d/$n.LOG > /tmp/_o.log
  if cmp -s /tmp/_o.log /tmp/_m.log; then ok=$((ok+1)); else bad=$((bad+1)); badl="$badl $n"; fi
done
echo "logs identical: $ok  differing: $bad"; echo "$badl"
