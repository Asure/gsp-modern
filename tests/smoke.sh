#!/bin/sh
# Assemble, link and split a small program, then compare with checksums recorded on x86-64 Linux.
# Object and COFF headers hold a timestamp in bytes 5-8, which is skipped.
#   sh tests/smoke.sh          check
#   sh tests/smoke.sh record   rewrite tests/smoke/expected
set -e
top=$(cd "$(dirname "$0")/.." && pwd)
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
cp "$top"/tests/smoke/smoke.asm "$top"/tests/smoke/smoke.cmd "$work"
cd "$work"
sum() { printf '%s %s\n' "$1" "$(cksum | awk '{print $1, $2}')"; }
coff() { { head -c 4 "$1"; tail -c +9 "$1"; } | sum "$1"; }
# listings and maps: ignore the date and the line-end convention
text() { tr -d '\r' < "$1" | sed -E 's/[A-Z][a-z]{2} [A-Z][a-z]{2} [ 0-9]?[0-9] [0-9:]{8} [0-9]{4}/DATE/' | sum "$1"; }
for v in v10 v20; do
    "$top"/gspa smoke.asm smoke.obj smoke.lst -l -$v >/dev/null
    cp smoke.obj $v.obj; coff $v.obj >> got
    cp smoke.lst $v.lst; text $v.lst >> got
done
"$top"/gspa smoke.asm smoke.obj smoke.lst -v10 >/dev/null
"$top"/gsplnk smoke.obj smoke.cmd -o smoke.out -m smoke.map >/dev/null
coff smoke.out >> got
text smoke.map >> got
mkdir rom && cd rom
"$top"/bigsrec ../smoke.out -b ff800000 -i 2 -k 128 -n SMOKE -a >/dev/null
for f in *; do sum "$f" < "$f" >> ../got; done
cd ..
if [ "$1" = record ]; then cp got "$top"/tests/smoke/expected; cat got; exit; fi
if diff "$top"/tests/smoke/expected got; then echo "smoke test passed"; else echo "smoke test FAILED"; exit 1; fi
