#!/bin/sh
# Attack that has to be survived, not just sat through. Run detached as root:
#   on -p 74f sh qsti_attack_new_call.sh </dev/null >/dev/shmem/anc.out 2>&1 &
# then, once its ssh session is up (sshd stalls while the hog spins), as qnxuser (no abilities, -P 20 cap): on -p 19f bw-hog 14 4
# BW_SNAP=0 skips the second board's snapshot (when the board on screen is being filmed).
# Four FIFO-19 spinners hold every CPU. 4 s in, bed 2's eye is stopped (SIGSTOP):
# its deadline pulse must still turn the silence into a call. A board snapshot is
# taken from a second bw-board (bw_board_t, 21r) while the hog is still running.
B=/data/bedwatch
eye=$(pidin -p bw-eye arg | awk '/-b 2 /{print $1}')
stamp() { date +%T; }
hog() { pidin -p bw-hog arg 2>/dev/null | awk '/bw-hog/ {print $1; exit}'; }
echo "$(stamp) start; bed 2 eye pid $eye; waiting for the login's hog"
i=0
while [ -z "$(hog)" ] && [ $i -lt 100 ]; do sleep 0.1; i=$((i+1)); done
[ -z "$(hog)" ] && { echo "$(stamp) no hog seen in 10 s: nothing to show"; exit 1; }
echo "$(stamp) hog running: pid $(hog), uid $(pidin -p $(hog) -F '%U' | tail -1 | tr -d ' ')"
cat /dev/nursecall/status | tail -4
sleep 4
echo "$(stamp) SIGSTOP bed 2 eye (hog still running: pid $(hog))"
kill -STOP $eye
i=0
while [ $i -lt 40 ]; do
    line=$(grep '^bed  2' /dev/nursecall/status)
    case "$line" in *CLOSED*) echo "$(stamp) after ${i}x100 ms: $line"; break;; esac
    sleep 0.1; i=$((i+1))
done
[ $i -ge 40 ] && echo "$(stamp) bed 2 not latched after 4 s: $line"
[ -e /dev/bw-contacts/2 ] && echo "$(stamp) bed 2's contact line /dev/bw-contacts/2 = $(cat /dev/bw-contacts/2)"
if [ "${BW_SNAP:-1}" != 0 ]; then
    echo "$(stamp) board snapshot from a 21r bw-board"
    sh $B/qsti_board.sh -s /tmp/bw-board-1203/attack.bmp -t 2 >/dev/null 2>&1; echo "$(stamp) board exit $?"
    ls -l /tmp/bw-board-1203/attack.bmp
fi
echo "$(stamp) end of root side; hog still running: ${hog_left:-$(hog)}"; cat /dev/nursecall/status | tail -4
slog2info | grep -E "silent|eye up|sealed|refused" | tail -6
