#!/bin/sh
# Compiles the translated game for Android (arm64). Run scripts/translate.sh first.
# usage: ANDROID_NDK_HOME=... scripts/build-android.sh <work folder>
set -eu
[ $# -eq 1 ] && [ -n "${ANDROID_NDK_HOME:-}" ] || { sed -n '3p' "$0"; exit 2; }
root=$(cd "$(dirname "$0")/.." && pwd); work=$(cd "$1" && pwd); export RT="$root/recomp/runtime" OUT="$work/android" CC="$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/darwin-x86_64/bin/clang --target=aarch64-linux-android29"
mkdir -p "$OUT/gen" "$OUT/gen-d3dx"
(cd "$work" && ls gen/part*.c gen/table.c gen-d3dx/part*.c gen-d3dx/table.c) | (cd "$work" && xargs -P "${JOBS:-4}" -I{} sh -c '
  o=$OUT/${1%.c}.o
  [ "$o" -nt "$1" ] && [ "$o" -nt "$RT/x86.h" ] || { $CC -O$(grep -q "pmulhw(" "$1" && echo 2 || echo 1) -w -fPIC -fvisibility=hidden -mllvm -aarch64-enable-mcr=false -I"$RT" -I"$(dirname "$1")" -c "$1" -o "$o.tmp" && mv "$o.tmp" "$o" && echo "compiled $1"; }' _ {})
echo "Compiled for Android in $OUT"
