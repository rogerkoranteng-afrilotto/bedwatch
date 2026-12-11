#!/bin/sh
# Clear call on the target, root side (ward already running under SLM).
#   sh qsti_clear_call.sh <bed> <outdir>
# 1. records /dev/nursecall/status (bed latched, e.g. MONITOR SILENT after a
#    FIFO-63 attack by uid 1000),
# 2. starts a second bw-board as a QNX Screen window through qsti_board.sh
#    (type bw_board_t, uid 1203: the -B uid bw-callmux accepts staff actions
#    from, group screen (36)),
# 3. -C <bed>: once the board is connected it pushes SDL key events "<bed>" then
#    "r" into its own queue, so the keyboard handler sends the same
#    MSG_STAFF_ACTION / StaffAction::Reset the "Clear call" button sends,
#    through bw-callmux's uid check,
# 4. records the status again, a Screen screenshot and the slog2 lines.
BED=${1:-2}; O=${2:-/tmp/bw-clear}; B=/data/bedwatch   # not under log/, which stays root 755
mkdir -p $O; chmod 777 $O
{ date; cat /dev/nursecall/status; } > $O/status-before.txt
# A small window: a second full-size board next to the ward's own and four eyes
# ran a 1 GB guest out of memory (2026-12-10: three eyes aborted, SLM restarted them).
sh $B/qsti_board.sh -C $BED -W 480 -H 300 >$O/board.out 2>&1 &
sleep ${BW_CLEAR_WAIT:-8}   # the board needs a few seconds to connect on a loaded 1 GB guest (4 s once missed it)
{ date; cat /dev/nursecall/status; } > $O/status-after.txt
screenshot -file=$O/board-after-clear.bmp >/dev/null 2>&1
# Stop this board only (the one started with -C); the ward's own board keeps running.
for p in $(pidin -f an | awk '/bw-board/ {print $1}' | sort -u); do
    pidin -p $p arg | grep -q -- "-C $BED" && kill $p
done
slog2info | grep -E "bw_board|bw_callmux" | tail -40 > $O/slog2.txt
ls -l $O
