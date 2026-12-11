#!/bin/sh
# Pause one bed for care from a second board, then let the clock run out, root side
# (ward already running under SLM).
#   sh qsti_pause_bed.sh <bed> <minutes> <outdir>
# 1. records /dev/nursecall/status,
# 2. starts a small second bw-board (qsti_board.sh: type bw_board_t, uid 1203) with
#    -p <minutes> -K <bed>:p: once connected it pushes the SDL keys "<bed>" then "p",
#    the same StaffAction::Pause the "Pause <n> min for care" button sends, and is
#    stopped again (the ward's own board shows the pause),
# 3. records the status and the slog2 pause line, then waits for the pause to run
#    out with nobody touching anything, and records the re-arm and what followed.
BED=${1:-1}; MIN=${2:-1}; O=${3:-/tmp/bw-pause}; B=/data/bedwatch
mkdir -p $O; chmod 777 $O
{ date; cat /dev/nursecall/status; } > $O/status-before.txt
sh $B/qsti_board.sh -p $MIN -K $BED:p -W 480 -H 300 >$O/board.out 2>&1 &
sleep ${BW_PAUSE_WAIT:-8}
for p in $(pidin -f an | awk '/bw-board/ {print $1}' | sort -u); do
    pidin -p $p arg | grep -q -- "-K $BED:p" && kill $p
done
{ date; cat /dev/nursecall/status; } > $O/status-paused.txt
slog2info | grep bw_callmux | grep -E "bed $BED (paused|re-armed)" > $O/slog2-paused.txt
cat $O/slog2-paused.txt
# Nobody touches the board from here: the pause runs out on its own.
sleep $((MIN * 60 + 4))
{ date; cat /dev/nursecall/status; } > $O/status-after.txt
slog2info | grep bw_callmux | grep -E "bed $BED " | tail -12 > $O/slog2-after.txt
cat $O/slog2-after.txt
