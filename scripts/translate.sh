#!/bin/sh
# Translates your own copy of the game to C. Does nothing when the result is already there.
# usage: scripts/translate.sh <your ra3_1.12.game> <your d3dx9_35.dll> <work folder outside the repository>
set -eu
[ $# -eq 3 ] || { sed -n '2,3p' "$0"; exit 2; }
root=$(cd "$(dirname "$0")/.." && pwd); game=$1; dll=$2; mkdir -p "$3"; work=$(cd "$3" && pwd)
case "$work/" in "$root/"*) echo "Choose a work folder outside the repository: it will hold code derived from your game." >&2; exit 2;; esac
export CARGO_TARGET_DIR="$work/cargo-target"
stamp=$( (cat "$game" "$dll"; cd "$root/recomp"; cat Cargo.lock src/*.rs) | shasum -a 256 | cut -d' ' -f1)
[ -f "$work/gen/table.c" ] && [ "$(cat "$work/translated.txt" 2>/dev/null)" = "$stamp" ] && { echo "Already translated"; exit 0; }
(cd "$root/recomp" && cargo build --release --quiet)
"$CARGO_TARGET_DIR/release/recomp" "$game" "$work/gen" 64 | tail -2
"$CARGO_TARGET_DIR/release/recomp" "$dll" "$work/gen-d3dx" 24 d3dx 0x2000000 | tail -2
echo "$stamp" > "$work/translated.txt"
