#!/usr/bin/env bash
# Run the pad race on the QNX guest, one clip at a time (the eight raw clips are 1.1 GB; the
# guest keeps one at a time): copy a clip in as qnxuser, bw-track it as root with the eye's
# models, delete it. Then score with bw-eval -R on the guest. Tracks stay in /tmp/race/tracks.
#   tools/padrace/race_on_guest.sh      (VM env as tools/qemu/vm/ward-env.sh; install_fresh.sh done)
set -euo pipefail
cd "$(dirname "$0")/../.."
V=tools/qemu/vm; G=/data/bedwatch
for f in $(tools/padrace/exit_movs.sh); do
  id=$(basename "$f" .mov)
  $V/ward-put.sh "$f" >/dev/null
  $V/rsu.sh "mkdir -p /tmp/race/tracks && cd $G/padrace && LD_LIBRARY_PATH=$G/lib $G/bin/bw-track -m $G/models \
    -z \$(awk -F, '\$1==\"$id\" {print \$2\",\"\$3\",\"\$4\",\"\$5}' zones.csv) ~qnxuser/$id.mov /tmp/race/tracks/$id.csv 2>&1 \
    | grep '^bw-track' | sed 's,[^ ]*/qnxuser/,,'; rm ~qnxuser/$id.mov"
done
