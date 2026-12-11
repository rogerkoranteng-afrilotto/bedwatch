#!/bin/sh
# BUILDING.md section 3 checks on the QEMU quick-start image, with the ward running
# under its SLM instance (qsti_start_ward.sh). Run as root from /data/bedwatch:
#   sh qsti_section3.sh [outdir]       (default /data/bedwatch/s3)
# Every step prints the time, /dev/nursecall/status and the bedwatch processes;
# board pictures come from `bw-board -s` (the same snapshot the board draws).
# Stopping processes by pid only: never slay slm.
B=/data/bedwatch; O=${1:-$B/s3}; export LD_LIBRARY_PATH=$B/lib
mkdir -p $O && chmod 777 $O
log() { echo "=== $(date +%H:%M:%S) $*"; }
st() { cat /dev/nursecall/status 2>&1; }
procs() { pidin -f an | grep -E "bw-|ham" | sort -u; }
pidof_bin() { pidin -f an | awk -v n="$1" 'index($2, n) > 0 {print $1}' | sort -u | head -1; }
eyepid() { for p in $(pidin -f an | awk '/bw-eye/ {print $1}' | sort -u); do
             pidin -p $p arg | grep -q -- "-b $1 " && echo $p; done; }
shot() { sh $B/qsti_board.sh -s $O/$1.bmp -t ${2:-1.5} >/dev/null 2>&1
         chmod 644 $O/$1.bmp; echo "board snapshot $O/$1.bmp"; }
hamlog() { slog2info | grep -E "ham|sealed|replaced|refus|MONITOR|FAIL-SAFE|relay|camera" | tail -${1:-8}; }

log "0. baseline"; procs; st; ls -l /dev/name/local/bedwatch-callmux; shot s0-baseline

CM=$(pidof_bin bw-callmux); NC=$(pidof_bin bw-nursecall)
log "1. STOP bw-callmux ($CM): relay must go FAIL-SAFE within its 500 ms watchdog"
kill -STOP $CM; sleep 1; st; log "eyes and board still running?"; procs
pidin -p bw-eye -f "aJ" 2>/dev/null | sort -u | head -8; shot s1-callmux-stopped
kill -CONT $CM; sleep 2; log "1b. CONT bw-callmux"; st

log "2. STOP bw-nursecall ($NC): relay hung; callmux keeps deciding, board says relay not answering"
kill -STOP $NC; sleep 2; shot s2-relay-hung 1.5; hamlog 4
kill -CONT $NC; sleep 0.2; log "2b. CONT bw-nursecall (+0.2 s)"; st; shot s2b-relay-back 1.5

E1=$(eyepid 1); log "3. STOP bw-eye bed 1 ($E1): MONITOR SILENT in 1 s, HAM SIGKILL after 2 missed beats, SLM restart"
kill -STOP $E1; sleep 1.2; st; shot s3-eye-stopped 0.5
sleep 3; log "3b. +4 s"; E1b=$(eyepid 1); echo "eye 1 pid before $E1 after ${E1b:-none}"; procs; hamlog 10
sleep 8; log "3c. +12 s"; st

E1=$(eyepid 1); log "4. second hang of the restarted eye ($E1)"
kill -STOP $E1; sleep 4; kill -CONT $E1 2>/dev/null; sleep 6; E1b=$(eyepid 1)
echo "eye 1 pid before $E1 after ${E1b:-none}"; hamlog 10

E2=$(eyepid 2); CM=$(pidof_bin bw-callmux)
log "5. STOP bw-eye bed 2 ($E2), KILL bw-callmux ($CM): restart reconciliation while a bed is silent"
kill -STOP $E2; sleep 1.5; kill -KILL $CM; sleep 3; log "5b. callmux now $(pidof_bin bw-callmux)"; st; shot s5-aggregator-restarted 1.5
kill -CONT $E2 2>/dev/null; sleep 8; log "5c. eye 2 resumed or replaced: $(eyepid 2)"; st; shot s5c-after 1.5

SN=$(pidin -f an | awk '$2 ~ /bin\/sensor$/ {print $1}' | sort -u | head -1)
log "6. frozen cameras: STOP the sensor service ($SN) for 6 s"
kill -STOP $SN; sleep 3; st; shot s6-camera-stalled 0.5; sleep 3; kill -CONT $SN
sleep 6; log "6b. sensor resumed"; st; procs; hamlog 12
log "done"
