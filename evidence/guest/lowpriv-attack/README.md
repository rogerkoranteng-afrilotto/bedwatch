Unprivileged-priority attack on the QNX 8.0 quick-start image (QEMU x86_64,
4 vCPU), ward running under SLM with bedwatch's policy pushed. As qnxuser
(uid 1000, no abilities): `on -p 63f /data/bedwatch/bin/bw-hog 8 4`, i.e. four
SCHED_FIFO 63 spinning threads for 8 s. QNX lets unprivileged processes use
priorities up to 63 by default.

| run | bedwatch priorities | what happened (slog2 excerpt) |
|---|---|---|
| 1, 23:54:15 (`atk1-slog.txt`) | relay 55f (watchdog 56), aggregator 50f | Everything froze for the 8 s: no deadline, and the relay's own watchdog could not run either, so no fail-safe while it lasted. At 23:54:23.998, after the spinners ended, the relay logged FAIL-SAFE and cleared it 1 ms later. HAM then killed the four starved eyes. |
| 2, 23:56:51 (`atk2-slog.txt`) | relay 72f (watchdog 73), aggregator 70f | Relay never failed safe (the aggregator kept it alive). Bed 4's deadline fired 23:56:52.821, during the attack, but the aggregator's next step came only at 23:56:59.859: its log call also wrote to stderr, a file on disk, and waited on filesystem threads that were frozen. Bed 2's deadline was 7 s late. |
| 3, 23:58:44 (`atk3-slog.txt`) | as run 2, logging to slog2 only | Both armed beds MONITOR SILENT at 23:58:45.131 and .147, about 1 s in and during the attack; the relay stayed under control (no fail-safe needed); HAM killed the starved eyes when the spinners stopped (23:58:52.2) and all four were back by 23:58:53.6. |

Fixes (commit after run 1 and 2): `kPrio = 70` in `src/qnx/callmux_qnx.cpp`
(relay driver 69), relay handler 72 and watchdog 73 in
`src/qnx/nursecall_resmgr.cpp`, SLM priorities 72f/70f, policy grants
`priority:1-73` / `1-70`; `plat::logf()` (`src/qnx/trace.cpp`) writes stderr
only when slog2 is unavailable. Run 2 also exposed that under the earlier
policy (`priority:1-55`) the relay's watchdog thread had been refused its
priority 56 and was running at the handler's priority.

Not done: capping unprivileged priority with `procnto -P` (the quick-start
image's boot image is prebuilt; this belongs in the Custom Target Image build).
The eyes (12f) are meant to be starvable: the aggregator's deadline is what
catches that. HAM runs at 10 and only acts after such a load ends.
