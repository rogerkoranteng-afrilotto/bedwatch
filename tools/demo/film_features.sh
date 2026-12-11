#!/bin/bash
# Film the two selling features in one session on a fresh quick-start VM (policy on, -P 20):
#   7-padrace: the eight exit clips through bw-track on the guest, then bw-eval -R (before the
#              ward starts: four eyes and bw-track together do not fit a 1 GB guest);
#   6-pause:   the ward starts, bed 1 is paused for one minute from a second board before its
#              eye is up, nobody touches anything, the bed re-arms by itself.
#   BW_VM_DIR=... BW_VM_PORT=... BW_VNC=62 tools/demo/film_features.sh
set -euo pipefail
cd "$(dirname "$0")/../.."
. tools/qemu/vm/ward-env.sh
export BW_VNC=${BW_VNC:-42}; V=$((5900 + BW_VNC)); R=submission/raw; D=tools/demo; Q=tools/qemu/vm
tools/demo/fresh_vm.sh
$D/termrec.py $D/steps/7-padrace.txt $R/7-padrace.cast
$Q/rsu.sh 'sh /data/bedwatch/qsti_sensor.sh >/dev/null 2>&1; sh /data/bedwatch/qsti_start_ward.sh'
$Q/rsu.sh 'sh /data/bedwatch/qsti_board.sh >/tmp/board.out 2>&1 &'
sleep 3
$D/vncrec.py $V 100 $R/6-board-pause.mp4 10 & vb=$!
$D/termrec.py $D/steps/6-pause.txt $R/6-pause.cast; wait $vb
$Q/rsu.sh 'slog2info | grep -E "bw_callmux|bw_board" | cut -c8-19,62-' > $R/6-pause-slog2.txt
$Q/rsu.sh 'cat /tmp/race/pad-race.txt' > $R/7-pad-race.txt
echo "filmed; VM still up on ssh $BW_VM_PORT"
