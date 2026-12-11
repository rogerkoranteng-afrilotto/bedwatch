#!/bin/sh
# The nurse-station board on the quick-start image's Screen, run as root.
#   sh qsti_board.sh [extra bw-board args]     e.g. -C 2 (clear bed 2), -s out.bmp -t 2
# In its policy type (bw_board_t: may reach the aggregator and the relay's status),
# as uid 1203 (the only uid bw-callmux answers board messages from, -B 1203) in
# the screen group (36), at 21r: one above the procnto -P 20 cap, so a login
# spinning at 19 on every CPU cannot freeze the nurse's screen; below the eyes (22).
B=/data/bedwatch
D=/tmp/bw-board-1203; mkdir -p $D && chown 1203 $D && chmod 700 $D
XDG_RUNTIME_DIR=$D exec on -T bw_board_t -u 1203:36 -p ${BW_BOARD_PRIO:-21}r \
    $B/bin/bw-board -w $B/etc/ward.conf -f $B/fonts "$@" </dev/null
