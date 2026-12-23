#!/bin/sh
# Translates your own copy of the game and builds the native Mac program.
# usage: scripts/build-mac.sh <your ra3_1.12.game> <your d3dx9_35.dll> <work folder outside the repository>
set -eu
[ $# -eq 3 ] || { sed -n '2,3p' "$0"; exit 2; }
root=$(cd "$(dirname "$0")/.." && pwd); "$root/scripts/translate.sh" "$1" "$2" "$3"; work=$(cd "$3" && pwd); export RT="$root/recomp/runtime"
# Each translated part depends on its source and x86.h.
# The machine combiner pass is switched off: it takes many minutes on very long blocks.
(cd "$work" && ls gen/part*.c gen/table.c gen-d3dx/part*.c gen-d3dx/table.c) | (cd "$work" && xargs -P "${JOBS:-4}" -I{} sh -c '
  o=${1%.c}.o
  [ "$o" -nt "$1" ] && [ "$o" -nt "$RT/x86.h" ] || { clang -O$(grep -q "pmulhw(" "$1" && echo 2 || echo 1) -w -mllvm -aarch64-enable-mcr=false -I"$RT" -I"$(dirname "$1")" -c "$1" -o "$o.tmp" && mv "$o.tmp" "$o" && echo "compiled $1"; }' _ {})
"$root/scripts/link-mac.sh" "$work"
