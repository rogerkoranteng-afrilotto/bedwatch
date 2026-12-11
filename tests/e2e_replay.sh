#!/usr/bin/env bash
# End-to-end replay on the host adapter: the whole ward (relay, aggregator, four
# eyes on real GMDCSA24 clips) as separate processes, then fault injection.
#
#   tests/e2e_replay.sh <build dir>
#
# Checks:
#   1. bed 1 (patient lying, sits up, stands) closes its contact: getting out / out of bed
#   2. bed 2's eye frozen (SIGSTOP = a hung process): contact closes as MONITOR SILENT
#      within its 1 s deadline, and opens again when the eye resumes after a short stall
#   3. bed 2's eye killed: the supervisor restarts it and the aggregator logs the new pid
#   4. every running eye logged its own seal, and none holds a file open for writing
#   5. the aggregator frozen: /dev/nursecall's watchdog closes every contact (fail-safe)
#   6. the aggregator killed while bed 1 calls: the restarted one adopts the relay's call
#   7. the aggregator killed while bed 2 shows MONITOR SILENT and bed 2's eye then
#      resumes (review N4): board and relay agree, and "Clear call" opens the contact
#   8. the relay hung (stopped with requests pending): a bed that goes silent is
#      still decided at once, the board shows a relay fault, and once the relay
#      answers every contact follows the board again
#   9. a relay whose controller never starts fails safe after its boot grace
#
# Exits 77 (CTest: skipped) when the dataset or models are missing.
set -uo pipefail
BUILD="$(cd "${1:-build}" && pwd)"
cd "$(dirname "$0")/.."
if [[ ! -f "data/raw/gmdcsa24/Subject 3/ADL/03.mp4" || ! -f models/yolox_tiny.onnx ]]; then
  echo "e2e: SKIP (needs data/raw/gmdcsa24 and models/; see BUILDING.md)"; exit 77
fi
export BW_RUNDIR="$(mktemp -d /tmp/bw-e2e.XXXXXX)"
export BW_TRACE=1
LOG="$BW_RUNDIR/ward.log"
"$BUILD/bw-ward" -w config/ward.conf -m models -l > "$LOG" 2>&1 &
WARD=$!
fail=0
cleanup() { kill -CONT $(cat "$BW_RUNDIR"/pids/* 2>/dev/null) 2>/dev/null; kill "$WARD" 2>/dev/null; wait "$WARD" 2>/dev/null; }
trap cleanup EXIT

contact() {  # bed -> "closed:kind"
  "$BUILD/bw-ncctl" contacts 2>/dev/null | tr ' ' '\n' | awk -F: -v b="$1" '$1==b {print $2":"$3}'
}
failsafe() { "$BUILD/bw-ncctl" contacts 2>/dev/null | sed -n 's/.*failsafe:\([01]\).*/\1/p'; }
wait_for() {  # seconds, description, command...
  local secs=$1 what=$2; shift 2
  for ((i = 0; i < secs * 10; i++)); do
    if "$@"; then echo "  ok   $what ($((i / 10)).$((i % 10)) s)"; return 0; fi
    sleep 0.1
  done
  echo "  FAIL $what"; fail=1; return 1
}
kind_is() { local c; c=$(contact "$1"); [[ "${c%%:*}" == 1 && " $2 " == *" ${c##*:} "* ]]; }
open_or() { local c; c=$(contact "$1"); [[ "${c%%:*}" == 0 || "${c##*:}" != 3 ]]; }
pid() { cat "$BW_RUNDIR/pids/$1"; }
board_call() { "$BUILD/bw-ncctl" board 2>/dev/null | awk -F: -v b="$1" '$1==b {print $2}'; }
# Every bed's contact shows what the board shows (relay not in fail-safe).
agree() {
  local c b k
  [[ "$(failsafe)" == 0 ]] || return 1
  for b in 1 2 3 4; do
    c=$(contact "$b"); k=$(board_call "$b")
    [[ -n "$k" && "${c##*:}" == "$k" ]] || return 1
  done
}

echo "e2e: ward up in $BW_RUNDIR"
wait_for 20 "bed 1 exit calls (getting out / out of bed)" kind_is 1 "4 5"

E2=$(pid eye2)
kill -STOP "$E2"
T0=$(date +%s.%N)
wait_for 4 "bed 2 hung eye -> MONITOR SILENT" kind_is 2 "3"
echo "       after $(echo "$(date +%s.%N) - $T0" | bc | cut -c1-4) s (deadline 1.0 s)"
kill -CONT "$E2"
wait_for 5 "bed 2 resumes -> monitor-lost cleared" open_or 2

kill -KILL "$(pid eye2)"
wait_for 15 "bed 2 eye restarted by the supervisor" bash -c "E=\$(cat '$BW_RUNDIR/pids/eye2'); [[ \$E != $E2 ]] && grep -q \"bed 2 eye up (pid \$E\" '$LOG'"
# If the bed was armed and the outage was long, MONITOR SILENT stays until a nurse clears it.
sleep 1
if [[ "$(contact 2)" == "1:3" ]]; then
  echo "  ok   bed 2 MONITOR SILENT held after the restart (armed bed); clearing it"
  "$BUILD/bw-ncctl" reset 2
fi

before=$fail
for p in "$BW_RUNDIR"/pids/eye*; do
  e=$(cat "$p")
  grep -q "sealed (pid $e)" "$LOG" || { echo "  FAIL $(basename "$p") (pid $e) never sealed"; fail=1; }
  # Any regular file open for writing (O_WRONLY or O_RDWR in fdinfo flags)?
  # Allowed, and opened before the seal: stdout/stderr (the log; slog2 on QNX)
  # and this eye's own trace CSV (BW_TRACE=1; tracelogger events on QNX).
  for fd in /proc/"$e"/fd/*; do
    n=${fd##*/}
    t=$(readlink "$fd" 2>/dev/null) || continue
    [[ -f "$t" ]] || continue
    [[ "$n" == 1 || "$n" == 2 ]] && continue
    [[ "$t" == "$BW_RUNDIR/trace-bw-$(basename "$p")-$e.csv" ]] && continue
    fl=$(awk '/^flags:/ {print $2}' "/proc/$e/fdinfo/${fd##*/}" 2>/dev/null)
    if (( (8#${fl:-0} & 3) != 0 )); then echo "  FAIL $(basename "$p") holds $t open for writing"; fail=1; fi
  done
done
[[ $fail == "$before" ]] && echo "  ok   every running eye sealed itself; none holds a file open for writing beyond its log and trace"

CM=$(pid callmux)
kill -STOP "$CM"
wait_for 3 "aggregator frozen -> relay fail-safe, all contacts closed" bash -c "[[ \$('$BUILD/bw-ncctl' contacts | sed -n 's/.*failsafe:\([01]\).*/\1/p') == 1 ]]"
kill -CONT "$CM"
wait_for 3 "aggregator back -> fail-safe cleared" bash -c "[[ \$('$BUILD/bw-ncctl' contacts | sed -n 's/.*failsafe:\([01]\).*/\1/p') == 0 ]]"
# The stall made every eye time out and reconnect; that is not a restart.
R=$("$BUILD/bw-ncctl" board | awk -F: '$1 != 2 && $3 != 0' | wc -l)
[[ "$R" == 0 ]] && echo "  ok   no restart counted for beds whose eye only reconnected" || { echo "  FAIL a reconnect was counted as a restart"; "$BUILD/bw-ncctl" board; fail=1; }

# Kill the aggregator while bed 1's call is latched: the new one must keep it.
wait_for 20 "bed 1 calling before the aggregator is killed" kind_is 1 "4 5"
kill -KILL "$CM"
wait_for 10 "aggregator restarted and adopted bed 1's call from the relay" bash -c "grep -q 'bed 1: relay was calling' '$LOG'"
wait_for 5 "bed 1 still calling after the restart" kind_is 1 "4 5"
wait_for 5 "after the restart every contact matches the board" agree

# Review N4: kill the aggregator while bed 2 shows MONITOR SILENT, then let the
# eye resume. The old build left the contact closed for ever behind a quiet board.
E2=$(pid eye2)
kill -STOP "$E2"
wait_for 4 "bed 2 hung eye -> MONITOR SILENT (before the restart)" kind_is 2 "3"
CM=$(pid callmux)
N=$(grep -c "relay was calling" "$LOG")
kill -KILL "$CM"
kill -CONT "$E2"
wait_for 10 "aggregator restarted and took over bed 2's MONITOR SILENT" bash -c "(( \$(grep -c 'relay was calling' '$LOG') > $N )) && grep -q 'bed 2: relay was calling MONITOR SILENT' '$LOG'"
wait_for 6 "board and relay agree: bed 2 MONITOR SILENT on both, held for a nurse" bash -c "[[ \$('$BUILD/bw-ncctl' board | awk -F: '\$1==2 {print \$2}') == 3 ]] && [[ \$('$BUILD/bw-ncctl' contacts | tr ' ' '\n' | awk -F: '\$1==2 {print \$2\":\"\$3}') == 1:3 ]]"
"$BUILD/bw-ncctl" reset 2
wait_for 3 "Clear call on bed 2 opens its contact" bash -c "[[ \$('$BUILD/bw-ncctl' contacts | tr ' ' '\n' | awk -F: '\$1==2 {print \$2}') == 0 ]]"
wait_for 5 "every contact matches the board" agree

# Review Q1: a relay that stops answering must not stall any bed's decision.
NC=$(pid nursecall); E3=$(pid eye3)
kill -STOP "$NC"
sleep 0.5
kill -STOP "$E3"
T0=$(date +%s.%N)
# (bed 3 may already be latched on a more urgent call; the decision is "offline".)
wait_for 4 "relay hung: bed 3's silent eye still decided (board: monitor offline)" bash -c "[[ \$('$BUILD/bw-ncctl' board | awk -F: '\$1==3 {print \$5}') == 0 ]]"
echo "       after $(echo "$(date +%s.%N) - $T0" | bc | cut -c1-4) s with the relay hung (deadline 1.0 s)"
wait_for 3 "board shows the relay is not answering" bash -c "[[ \$('$BUILD/bw-ncctl' relayfault) == 1 ]]"
kill -CONT "$E3"
kill -CONT "$NC"
wait_for 6 "relay answering again: fault cleared" bash -c "[[ \$('$BUILD/bw-ncctl' relayfault) == 0 ]]"
for b in 1 2 3 4; do [[ $(board_call $b) != 0 ]] && "$BUILD/bw-ncctl" reset $b; done
wait_for 6 "every contact matches the board after the hang" agree

# A relay alone, no controller ever: it must fail safe after its boot grace.
R2="$(mktemp -d /tmp/bw-e2e-relay.XXXXXX)"
BW_RUNDIR="$R2" "$BUILD/bw-nursecall" -n 2 -w 500 -g 1000 > "$R2/relay.log" 2>&1 &
RP=$!
wait_for 4 "relay with no controller -> fail-safe after the 1 s boot grace" bash -c "[[ \$(BW_RUNDIR='$R2' '$BUILD/bw-ncctl' contacts | sed -n 's/.*failsafe:\([01]\).*/\1/p') == 1 ]]"
kill "$RP" 2>/dev/null; wait "$RP" 2>/dev/null

"$BUILD/bw-ncctl" status
[[ $fail == 0 ]] && echo "e2e: PASS" || { echo "e2e: FAIL (log: $LOG)"; tail -30 "$LOG"; }
exit $fail
