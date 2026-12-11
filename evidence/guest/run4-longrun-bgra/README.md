Long run on the BGRA clips (QNX 8.0 QEMU quick-start image, x86_64 KVM, 4 vCPU), 2026-11-14,
fresh boot, `qsti_sensor.sh` then `qsti_start_ward.sh` (SLM, HAM, no policy), current priorities.
Supersedes run2-longrun (ARGB clips).

- Start 18:31:22 (HAM start time in `/proc/ham/.info`). End-state 18:41:59 (`ward-at-end.txt`):
  10 min 37 s, the same bw-callmux, bw-nursecall and four bw-eye pids as at start, HAM 4 entities,
  HAM failures 0, fail actions 0: no kill and no restart.
- Inside the window: board screenshots (18:33-18:34, `board-r4/`) and the 30 s latency capture with
  a 4-thread 10r hog (18:37, `run4-latency-bgra/`). During that capture, on a host at load average
  ~42 with 7 VMs, the whole guest stalled: the relay's 73 watchdog logged "controller silent:
  FAIL-SAFE, all contacts closed" (18:37:12.6) and the aggregator put beds 4 and 2 in MONITOR SILENT
  (18:37:13.1-13.3), then "controller back" and the eyes reported again (`slog2-calls.txt`). That is
  the fail-safe path working; it is also why this capture's latency is worse than the 13 Nov one.
- `ham-guardian.txt`: the two `ham` processes are HAM (`ham -G 521`) and its guardian (`ham -g`).
- After the end-state (18:43-18:45), with the host's load average rising past 100, the guest stalled
  again and again: the relay's watchdog went to FAIL-SAFE and back seven times and HAM restarted
  eyes 1 and 2 (back at 18:45:41 / 18:45:45, "setup view restored"); `slog2-after-end-host-overload.txt`.
  Outside the 10 min 37 s window, but recorded: on an overloaded host this VM is not a real-time target.
- Clear call by keyboard (item 5): a windowed bw-board was started and QEMU `sendkey 1`, `sendkey r`
  sent; no staff action reached the aggregator (no log line, bed 1 contact stayed CLOSED), and the
  board's log printed "XDG_RUNTIME_DIR is invalid", so the window may not have opened. Still untested.
