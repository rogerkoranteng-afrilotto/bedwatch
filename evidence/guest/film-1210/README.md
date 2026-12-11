# The filmed ward run (2026-12-10, 11:24-11:39 UTC)

One session on a fresh quick-start overlay with the `-P 20` IFS, VM `bedwatch-r1`, 4 vCPU, 1 GB, policy pushed by
`qsti_start_ward.sh`. Filmed with `tools/demo/film_night.sh` (the attack, restart and clear part re-run on the same
VM with `BW_FILM_FROM=3` after the first attempt's root side started too late to see the hog).

- `slog2-ward.txt`: every bedwatch, SLM and HAM slog2 line from 11:24:30 on.
- `attack-and-clear.txt`: the attack script's own output and the Clear call's files.

Bed 2 under the attack: login's hog seen 11:38:02 (uid 1000, 4 x FIFO 19); eye stopped 11:38:06; `bed 2 silent for
1000 ms`, MONITOR SILENT, contact 2 and line 2 closed at 11:38:07.365. HAM's SIGKILL reached SLM at 11:38:15.737, as
the 14 s hog ended: HAM's own threads run at 10r/22r and its check waited for the CPUs. SLM restarted the eye; it
was up and sealed again at 11:38:22.272. The Clear from the board (uid 1203) opened contact 2 at 11:39:02.733;
beds 1 and 3 stayed closed.
