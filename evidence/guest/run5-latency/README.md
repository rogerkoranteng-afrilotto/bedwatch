Latency under load, QNX 8.0 QEMU quick-start image, 2026-11-14 19:18 (target clock), same boot as
`clear-call/` (ward on the BGRA clips; eyes 12f, callmux deciding 70f + relay driver 71f,
bw-nursecall 72f/73f). `on -p 45r sh qsti_latency_load.sh 10 4 30`: four spinning threads at 10r,
30 s of tracelogger at 40r; host `traceprinter -f ... -o`, then `tools/latency_report.py --kev`.

Host load (`uptime` on the host): 8.26 / 8.49 / 15.98 (1/5/15 min) at the start, 10.25 at the end.
Not idle: other VMs were running. The guest still shares host CPUs, so these are QEMU numbers, not
hardware numbers.

| reports | frame to pose (median / p95 / p99 / max) | eye to aggregator MsgSend (median / max) | longest report gap | deadlines fired | sent but not received |
|---|---|---|---|---|---|
| 1744 | 13.9 / 107.1 / 147.1 / 186.8 ms | 0.02 / 0.25 ms | 229.5 ms | 0 | 0 |

Run 4 (`run4-latency-bgra`, host load 42.6): 983 reports, max 1381 ms, 3 deadlines fired.
With the host at ~8 the same test fires no deadline, and the longest gap between two reports from
one bed (229.5 ms) is under a quarter of the 1000 ms deadline. hog20 (above the eyes) not re-run.
