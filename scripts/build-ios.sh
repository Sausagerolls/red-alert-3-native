#!/bin/sh
# Compiles the translated game for iPhone and iPad. Run scripts/build-mac.sh first: it writes the translated sources.
# usage: scripts/build-ios.sh <work folder>
set -eu
[ $# -eq 1 ] || { sed -n '3p' "$0"; exit 2; }
root=$(cd "$(dirname "$0")/.." && pwd); work=$(cd "$1" && pwd); export RT="$root/recomp/runtime" OUT="$work/ios" SDK="$(xcrun --sdk iphoneos --show-sdk-path)"
mkdir -p "$OUT/gen" "$OUT/gen-d3dx"
(cd "$work" && ls gen/part*.c gen/table.c gen-d3dx/part*.c gen-d3dx/table.c) | (cd "$work" && xargs -P "${JOBS:-4}" -I{} sh -c '
  o=$OUT/${1%.c}.o
  [ "$o" -nt "$1" ] && [ "$o" -nt "$RT/x86.h" ] || { clang -target arm64-apple-ios17.0 -isysroot "$SDK" -O$(grep -q "pmulhw(" "$1" && echo 2 || echo 1) -w -mllvm -aarch64-enable-mcr=false -I"$RT" -I"$(dirname "$1")" -c "$1" -o "$o.tmp" && mv "$o.tmp" "$o"; }' _ {})
echo "Compiled for iOS in $OUT"
