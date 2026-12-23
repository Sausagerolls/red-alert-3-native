#!/bin/sh
# Starts the native game. usage: scripts/run-mac.sh <work folder> <your ra3_1.12.game> <your game folder> <your d3dx9_35.dll>
set -eu
[ $# -eq 4 ] || { sed -n '2p' "$0"; exit 2; }
exec "$1/ra3-native" "$2" "$3" "$4"
