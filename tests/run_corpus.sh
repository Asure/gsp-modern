#!/bin/bash
# usage: run_corpus.sh <corpus_dir>   -- compares ./gsplnk against stored original outputs
C=${1:?corpus dir}; pass=0; fail=0
for d in "$C"/*/; do d=${d%/}; case $d in *_mine) continue;; esac
  [ -f "$d/_cmdname" ] || continue
  if python3 "$(dirname "$0")/cmp.py" "$d" "$(cat "$d/_cmdname")" | tail -1 | grep -q '^OK'; then pass=$((pass+1)); else fail=$((fail+1)); echo "FAIL $d"; fi
done
echo "passed $pass, failed $fail"
