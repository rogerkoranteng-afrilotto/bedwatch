`on -p 45r sh tools/qemu/qsti_latency_load.sh 20 4 20`: a hog with four
spinning threads at 20r, above the eyes (12f), on all four vCPUs from 1 s to
18 s of a 20 s trace (thread events: about 10,600-11,100 dispatches per hog
thread). Everything at 20 and below stops, including the eyes, HAM (10r), sshd
and the filesystem's helpers.

- The aggregator (50f) fired each bed's deadline 1000.5-1000.7 ms after that
  bed's last report, then again every 1000.97-1001.03 ms while the load lasted
  (72 deadline events). Bed 2, the one armed bed without a latched call, went
  MONITOR SILENT; the other three already had calls closed.
- When the hog ended, HAM ran again, saw the missed heartbeats and SIGKILLed
  all four eyes (23:43:17.08); SLM restarted them and all four were back
  1.2 s later (`slog2.txt`).
- The 88 frames inside the trace come from before the load and after it.
