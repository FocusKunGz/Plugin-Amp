#!/bin/bash
# run.sh <random_use|fake_rm> <firmware> [vst3|app]: one test, in a home and rig folder of its own (never the user's).
# <firmware> = a folder made from the user's own update file:  build/headless/vst3/kaos_probe --import <kaos.bin> <folder>
#              gives <folder>/Firmware/<version> (with Rigs, Segments, X, F)
# RIGS=<folder> takes other rigs than the factory's; COUNT = how many (12). FIRST SEEDS LIMIT LEN STEPS ALL SKIP: see random_use.cpp.
set -e -o pipefail
T=$1; FW=$(realpath "$2"); B=$(realpath "$(dirname "$0")/../../../..")/build/headless/${3:-vst3}
W=$(mktemp -d "$B/run-$T-XXXXXX"); mkdir -p "$W"/{rigs,home,tmp}; trap 'rm -rf "$W"' EXIT
find "${RIGS:-$FW/Rigs}" -maxdepth 1 -name '*.k[ir][pi][rg]' | sort | head -n "${COUNT:-12}" | while read -r f; do cp "$f" "$W/rigs/"; done
RIG=$(ls "$W"/rigs/* | head -1)
HOME=$W/home XDG_CONFIG_HOME=$W/home TMPDIR=$W/tmp "$B/$T" "$FW/Segments" "$FW" "$RIG" 2> "$W/err" | grep -avE "I/O|bus|chans|IPLUG|^$" || { r=$?; tail -5 "$W/err"; exit $r; }
