#!/bin/sh
# Record a ROM on both cores and compare the pictures frame by frame.
#
#   tools/refrun.sh <rom> <tag> <frames> [core.so]
#
# Both recorders are built if missing. The recordings land in /tmp/<tag>_our and
# /tmp/<tag>_ref; the reference core must carry the debug hooks described at the
# top of tools/refrec.cpp.
set -e
cd "$(dirname "$0")/.."
ROM="$1"
TAG="${2:-cmp}"
FRAMES="${3:-3600}"
CORE="${4:-${SNES9X_CORE:-/tmp/snes9x/libretro/snes9x_libretro.so}}"

# Binaries live outside the tree so a wiped /tmp costs only the recordings.
BIN="${REFBIN:-/tmp}"
mkdir -p "$BIN"
[ -x "$BIN/record" ] || g++ -std=c++17 -O2 -I src tools/record.cpp -o "$BIN/record"
[ -x "$BIN/refrec" ] || g++ -std=c++17 -O2 tools/refrec.cpp -o "$BIN/refrec" -ldl

mkdir -p "/tmp/${TAG}_our" "/tmp/${TAG}_ref"
rm -f "/tmp/${TAG}_our"/* "/tmp/${TAG}_ref"/*
FRAMES_FROM=0 FRAMES_TO="$FRAMES" "$BIN/record" "$ROM" "/tmp/${TAG}_our" "$FRAMES"
FRAMES_FROM=0 FRAMES_TO="$FRAMES" "$BIN/refrec" "$CORE" "$ROM" "/tmp/${TAG}_ref" "$FRAMES"
python3 tools/refcmp.py "/tmp/${TAG}_our" "/tmp/${TAG}_ref"
