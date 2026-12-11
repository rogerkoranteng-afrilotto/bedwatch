#!/usr/bin/env bash
# The eight GMDCSA24 clips where a patient gets out of bed (category exit / exit+fall in
# data/labels/gmdcsa24.csv), in the QNX file-camera layout (tools/make_mov.sh, 640x360, 15 fps).
# Output: out/mov-exit/<clip>.mov. These are what bw-track reads on the QNX guest.
set -euo pipefail
cd "$(dirname "$0")/../.."
D=data/raw/gmdcsa24; O=out/mov-exit; mkdir -p "$O"
awk -F, '$3=="exit" || $3=="exit+fall" {print $1}' data/labels/gmdcsa24.csv | while read -r id; do
  IFS=- read -r s kind n <<<"$id"
  [ -s "$O/$id.mov" ] || tools/make_mov.sh "$D/Subject ${s#S}/$kind/$n.mp4" "$O/$id.mov" >/dev/null
  echo "$O/$id.mov"
done
