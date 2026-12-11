Latency under load on the QNX 8.0 QEMU quick-start image, 2026-11-14 18:37 (target clock), ward on the
BGRA clips (run4, same boot as `run4-longrun-bgra`), current priorities (eyes 12f, aggregator 70f,
relay 72f/73f). `on -p 45r sh qsti_latency_load.sh 10 4 30`: one process with four spinning
threads at 10r (below the eyes), 30 s of tracelogger at 40r; on the host `traceprinter -f ... -o`
then `tools/latency_report.py`. `hog10-usrevents.txt.gz` keeps the USREVENT lines.

| reports | frame to pose (median / p99 / max) | eye to aggregator MsgSend (median / max) | longest report gap | deadlines fired | sent but not received |
|---|---|---|---|---|---|
| 983 | 34.3 / 437.6 / 1381.3 ms | 0.02 / 7.03 ms | 1389.9 ms | 3 (beds 4, 2, 3; 1000.6-1000.8 ms after the last report) | 0 |

This is worse than the 13 Nov capture (1652 reports, max 196.7 ms, no deadline). The host was not
quiet: `uptime` on the host read load average 42.6 at 18:39 with 7 QEMU VMs running (other projects'
VMs plus this one), so the guest's 4 vCPUs were themselves being preempted by the host. A guest-side
priority scheme cannot fix that; on real hardware this capture should be repeated. When a report ran
late the aggregator fired that bed's deadline at 1000.6-1000.8 ms (its fail-safe path, MONITOR
SILENT; the board was not captured during this window). No report was lost in the IPC path.
