#!/usr/bin/env bash
# Host latency run: the ward on looping real clips for N seconds, calls reset as
# soon as they are raised so they keep re-occurring, optional CPU hogs.
# Host numbers only. The QNX equivalent is in BUILDING.md (tracelogger).
#   tools/measure_latency_host.sh [seconds] [hogs] [out.json]
set -uo pipefail
cd "$(dirname "$0")/.."
SECS="${1:-60}"; HOGS="${2:-0}"; OUT="${3:-eval/latency-host.json}"
export BW_RUNDIR="$(mktemp -d /tmp/bw-lat.XXXXXX)" BW_TRACE=1
build/bw-ward -w config/ward.conf -m models -l > "$BW_RUNDIR/ward.log" 2>&1 &
W=$!
pids=()
for ((i = 0; i < HOGS; i++)); do (while :; do :; done) & pids+=($!); done
end=$((SECONDS + SECS))
while ((SECONDS < end)); do
  for b in 1 2 3 4; do
    c=$(build/bw-ncctl contacts 2>/dev/null | tr ' ' '\n' | awk -F: -v b=$b '$1==b {print $2}')
    [[ "$c" == 1 ]] && build/bw-ncctl reset $b
  done
  sleep 0.5
done
kill "${pids[@]}" 2>/dev/null
kill $W; wait $W 2>/dev/null
python3 tools/call_latency.py --csv "$BW_RUNDIR"/trace-*.csv --out "$OUT" \
  --label "host Linux, $(nproc) cores, 4 eyes + $HOGS busy-loop processes, ${SECS} s, not QNX"
