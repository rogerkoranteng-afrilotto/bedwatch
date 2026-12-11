#!/bin/sh
# Unprivileged-priority attack check, root side. Run detached as root:
#   on -p 74r sh qsti_lowpriv_attack.sh <seconds> </dev/null >/dev/shmem/atk.out 2>&1 &
# then, within 2 s, as an ordinary user (uid 1000, no abilities):
#   on -p 63f /data/bedwatch/bin/bw-hog 8 4 &
# QNX lets unprivileged processes take SCHED_FIFO up to 63 by default. This
# records a trace at 74r (above everything bedwatch runs) to /dev/shmem/atk.kev.
S=${1:-16}
tracelogger -s $S -n 0 -w -k 64 -b 512 -F 1 -F 2 -F 6 -F 7 -f /dev/shmem/atk.kev </dev/null >/dev/null 2>&1
ls -l /dev/shmem/atk.kev; cat /dev/nursecall/status
