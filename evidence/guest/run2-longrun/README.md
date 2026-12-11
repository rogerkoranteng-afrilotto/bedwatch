Long run on the QNX 8.0 quick-start image (QEMU x86_64, 4 vCPU), ward under its
SLM instance with HAM in group 521 / umask 007 (system/bin/bw-ham), eyes as
1202:521 at 12f with ONNX Runtime spinning off and models warmed up before
the HAM attach.

- Start 23:01:01 (slog2: all four eyes "models warmed up in 91-103 ms", then
  attached to HAM: /proc/ham/.info shows 4 entities, 4 conditions, 4 actions).
- End 23:20:04 (`ward-at-end.txt`): the same four eye pids, HAM entities 4,
  HAM failures 0, no "silent" deadline and no refused report in slog2 since
  start. The window includes two load captures at 10r (23:07 and 23:11) made with shell busy loops; later checks showed such loops can end early, so how much load they added is not known
  and a bw-board window on QNX Screen running the whole time.
- The slog2 lines with "Permission denied" in ward-at-end.txt are from the
  previous start (22:54), before the HAM fix.
