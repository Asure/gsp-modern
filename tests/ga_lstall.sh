#!/bin/sh
# usage: ga_lstall.sh <corpusdir>   -- compare gspa listings with the originals (timestamps ignored)
ROOT=$(cd "$(dirname "$0")/.." && pwd)
d=$1; ok=0; bad=0; badl=""
for n in $(cat $d/_names); do
  [ -f $d/$n.OBJ ] || [ -f $d/$n.obj ] || continue
  [ -s $d/$n.OBJ ] || continue
  (cd $d && "$ROOT/gspa" $n.axx /tmp/_l.obj /tmp/_l.lst -l >/dev/null 2>&1)
  sed 's/ [A-Z][a-z][a-z] [A-Z][a-z][a-z] [0-9][0-9] [0-9:]* 20[0-9][0-9]$//' /tmp/_l.lst > /tmp/_m.txt
  tr -d '\r' < $d/$n.LST | sed 's/ [A-Z][a-z][a-z] [A-Z][a-z][a-z] [0-9][0-9] [0-9:]* 20[0-9][0-9]$//' > /tmp/_o.txt
  if cmp -s /tmp/_o.txt /tmp/_m.txt; then ok=$((ok+1)); else bad=$((bad+1)); badl="$badl $n"; fi
done
echo "listings identical: $ok  differing: $bad"; echo "$badl"
