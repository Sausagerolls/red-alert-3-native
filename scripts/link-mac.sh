#!/bin/sh
# Rebuilds only the runtime and links it with parts already translated. usage: scripts/link-mac.sh <work folder>
set -eu
root=$(cd "$(dirname "$0")/.." && pwd); work=$1; cd "$root/recomp"
for f in runtime/*.c runtime/*.m gfx/*.c; do
  [ -f "$f" ] && [ "$f" != runtime/gles.c ] || continue   # gles.c is for Android
  o="$work/rt_$(basename "${f%.*}").o"
  [ "$o" -nt "$f" ] && [ -z "$(find runtime gfx -name '*.h' -newer "$o")" ] || clang -O1 -g -w -fobjc-arc -Iruntime -Igfx -c "$f" -o "$o"
done
for f in cloud/*.cpp cloud/*.mm; do
  o="$work/rt_$(basename "${f%.*}").o"; [ "$o" -nt "$f" ] && [ -z "$(find cloud -name '*.h' -newer "$o")" ] || clang -std=c++20 -O1 -g -w -fobjc-arc -Icloud -c "$f" -o "$o"
done
clang -O1 "$work"/gen/*.o "$work"/gen-d3dx/*.o "$work"/rt_*.o -lc++ -framework Cocoa -framework Metal -framework QuartzCore -framework AudioToolbox -Wl,-stack_size,0x10000000 -o "$work/ra3-native"
echo "Built $work/ra3-native"
