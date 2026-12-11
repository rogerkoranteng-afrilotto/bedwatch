#!/bin/sh
# Latency under CPU load on the QEMU target (BUILDING.md section 4), ward running.
#   on -p 45r sh qsti_latency_load.sh <hog priority> <threads> <seconds> [out.kev]
# Records <seconds> of tracelogger (at 40r: above the eyes and any hog, below
# the aggregator's 70f and the relay's 72f/73f watchdog) and, from 1 s in until 2 s before
# the end, runs one process with <threads> spinning threads at round-robin
# <hog priority> (tools/qemu/probe/bw_spin.c). Run the script itself at 45r.
#
# Order matters, all of it learned on the target: with hogs above 10, nothing
# at 10 or below runs (sshd, this shell's helpers, the filesystem's threads),
# so (1) tracelogger is started before the hog, since starting it means an
# exec from disk, which stalled until the hog ended; (2) the trace goes to
# /dev/shmem; (3) the hog ends by itself, since a kill sent afterwards wedged
# the VM once. Kept: user, process and thread events, so the trace shows the
# hog's threads really ran.
P=${1:-10}; N=${2:-4}; S=${3:-30}; F=${4:-/dev/shmem/bw-load.kev}
on -p 40r tracelogger -s $S -n 0 -w -k 64 -b 512 ${BW_TRACE_FILTER:--F 1 -F 2 -F 6 -F 7} -f $F </dev/null >/dev/null 2>&1 &
tl=$!
sleep 1
on -p ${P}r /data/bedwatch/bin/bw-hog $((S-3)) $N </dev/null >/dev/null 2>&1 &
echo "$(date +%T) hog started: $N threads at ${P}r for $((S-3)) s"
wait $tl
echo "$(date +%T) trace done"; ls -l $F; cat /dev/nursecall/status
