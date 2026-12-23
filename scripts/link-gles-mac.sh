#!/bin/sh
# For developers: a Mac program that draws with gles.c, the Android renderer, through ANGLE. Run scripts/build-mac.sh first.
# usage: ANGLE=<folder with EGL, GLES2, GLES3 and KHR headers, and lib/libEGL.dylib and lib/libGLESv2.dylib> scripts/link-gles-mac.sh <work folder>
set -eu
[ $# -eq 1 ] && [ -n "${ANGLE:-}" ] || { sed -n '3p' "$0"; exit 2; }
root=$(cd "$(dirname "$0")/.." && pwd); work=$1; cd "$root/recomp"; sh "$root/scripts/link-mac.sh" "$work" >/dev/null
clang -O1 -g -w -Iruntime -Igfx -I"$ANGLE" -c runtime/gles.c -o "$work/gles_mac.o"
clang -O1 "$work"/gen/*.o "$work"/gen-d3dx/*.o $(ls "$work"/rt_*.o | grep -v -e rt_device.o -e rt_gles.o) "$work/gles_mac.o" -L"$ANGLE/lib" -lEGL -lGLESv2 -Wl,-rpath,"$ANGLE/lib" -lc++ -framework Cocoa -framework QuartzCore -framework AudioToolbox -Wl,-stack_size,0x10000000 -o "$work/ra3-gles"
echo "Built $work/ra3-gles"
