#!/usr/bin/env bash
# The four camera clips the QNX file cameras play (units 2-5 = beds 1-4), from the GMDCSA24 clips
# named in config/ward.conf, in the QSTI file_camera layout (tools/make_mov.sh). Output: out/mov-bgra/.
set -euo pipefail
cd "$(dirname "$0")/.."
D=data/raw/gmdcsa24
tools/make_mov.sh "$D/Subject 3/ADL/03.mp4"  out/mov-bgra/bedwatch-bed1.mov
tools/make_mov.sh "$D/Subject 2/ADL/16.mp4"  out/mov-bgra/bedwatch-bed2.mov
tools/make_mov.sh "$D/Subject 3/Fall/18.mp4" out/mov-bgra/bedwatch-bed3.mov
tools/make_mov.sh "$D/Subject 4/ADL/04.mp4"  out/mov-bgra/bedwatch-bed4.mov
