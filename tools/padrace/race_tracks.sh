#!/bin/sh
# Pad race over a directory of raw .mov exit clips: bw-track each clip (the eye's own
# models), then bw-eval -R. POSIX sh: the same script runs on the build host and the QNX guest.
#   race_tracks.sh <bin dir> <models> <labels dir> <mov dir> <out dir>
# <labels dir> holds gmdcsa24.csv, zones.csv and thresholds.conf.
set -e
BIN=$1; M=$2; L=$3; MOV=$4; OUT=$5
mkdir -p "$OUT/tracks"
for f in "$MOV"/*.mov; do
  id=$(basename "$f" .mov)
  z=$(awk -F, -v id="$id" '$1==id {print $2","$3","$4","$5}' "$L/zones.csv")
  "$BIN/bw-track" -m "$M" -z "$z" "$f" "$OUT/tracks/$id.csv"
done
"$BIN/bw-eval" -l "$L/gmdcsa24.csv" -z "$L/zones.csv" -c "$L/thresholds.conf" -t "$OUT/tracks" -R
