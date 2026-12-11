#!/usr/bin/env bash
# Run bw-track over every GMDCSA24 clip at 15 Hz (every 2nd frame of ~30 fps video).
# Writes $OUT/S<subject>-<ADL|Fall>-<nn>.csv (default data/tracks). Zones given in
# data/labels/zones.csv (hand-checked) override the detector's automatic bed box;
# clips with an empty zone row (no bed in view) use the detector's box ("auto").
#
# Order from a clean slate: zones.csv is committed, so run this script first.
# tools/make_zones.py is only needed to draft zones for new footage: it reads
# auto-zone tracks, and its output is checked by hand before it goes into zones.csv.
#
#   JOBS=2 FORCE=1 OUT=data/tracks.new tools/track_all.sh
set -euo pipefail
cd "$(dirname "$0")/.."
DATA="${GMDCSA24:-data/raw/gmdcsa24}"
BIN="${BIN:-build/bw-track}"
OUT="${OUT:-data/tracks}"
JOBS="${JOBS:-1}"
mkdir -p "$OUT"

zone_for() {
  # Prints x0,y0,x1,y1 for a clip, or "auto" when the row is missing or empty.
  local z
  z=$(awk -F, -v id="$1" '$1==id {print $2","$3","$4","$5}' data/labels/zones.csv 2>/dev/null || true)
  if [[ -z "$z" || "$z" == ",,," ]]; then echo auto; else echo "$z"; fi
}

running=0
for s in 1 2 3 4; do
  for kind in ADL Fall; do
    for f in "$DATA/Subject $s/$kind/"*.mp4; do
      n=$(basename "$f" .mp4)
      id="S$s-$kind-$n"
      out="$OUT/$id.csv"
      [[ -s "$out" && -z "${FORCE:-}" ]] && continue
      "$BIN" -m models -s 2 -z "$(zone_for "$id")" "$f" "$out" &
      running=$((running + 1))
      if (( running >= JOBS )); then
        wait -n
        running=$((running - 1))
      fi
    done
  done
done
wait
