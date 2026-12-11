#!/bin/bash
# Film the whole ward run in one session on a fresh quick-start VM (policy on, -P 20).
#   BW_VM_DIR=... BW_VM_PORT=... BW_VNC=62 tools/demo/film_night.sh
# BW_FILM_FROM=3 continues on the running VM from the attack (the ward keeps its state).
# Writes submission/raw/{1-start,2-lockdown,3-attack,4b-restart,5-clear,5b-after}.cast and the
# board clips {1-board,3-board-attack,5-board-clear}.mp4 with their UTC .times.txt.
set -euo pipefail
cd "$(dirname "$0")/../.."
. tools/qemu/vm/ward-env.sh
export BW_VNC=${BW_VNC:-42}; V=$((5900 + BW_VNC)); R=submission/raw; D=tools/demo
[ "${BW_FILM_FROM:-1}" = 1 ] && {
tools/demo/fresh_vm.sh
$D/vncrec.py $V 75 $R/1-board.mp4 10 & vb=$!
$D/termrec.py $D/steps/1-start.txt $R/1-start.cast; wait $vb
$D/termrec.py $D/steps/2-lockdown.txt $R/2-lockdown.cast
}
$D/vncrec.py $V 45 $R/3-board-attack.mp4 10 & vb=$!
$D/termrec.py $D/steps/3-attack.txt $R/3-attack.cast; wait $vb
# the hung eye comes back after HAM's kill and SLM's restart (model load); wait for it off camera
for i in $(seq 60); do
    tools/qemu/vm/rsu.sh "slog2info | grep bw_callmux | grep 'bed 2 eye up' | wc -l" | grep -q '^ *[2-9]' && break; sleep 2
done
$D/termrec.py $D/steps/4b-restart.txt $R/4b-restart.cast
$D/vncrec.py $V 40 $R/5-board-clear.mp4 10 & vb=$!
$D/termrec.py $D/steps/5-clear.txt $R/5-clear.cast; wait $vb
$D/termrec.py $D/steps/5b-after.txt $R/5b-after.cast
echo "filmed; VM still up on ssh $BW_VM_PORT"
