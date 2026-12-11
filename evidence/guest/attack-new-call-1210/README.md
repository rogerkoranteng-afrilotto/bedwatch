# A new call raised during the unprivileged attack (2026-12-10)

Same VM as ../policy-quickstart-1210 (policy pushed, -P 20, qnxuser locked down).
Root side: `on -p 74f sh tools/qemu/qsti_attack_new_call.sh` (qsti_board.sh beside it in /tmp).
User side, at once: `ssh qnxuser@vm 'on -p 19f /data/bedwatch/bin/bw-hog 14 4'` (10:49:59-10:50:13 guest time).

- 10:50:00 bed 2's eye stopped (SIGSTOP) while four FIFO-19 spinners held every CPU.
- 10:50:01 `/dev/nursecall/status`: bed 2 CLOSED MONITOR SILENT; slog "bed 2 silent for 1000 ms" at 10:50:01.480.
  The sampler saw the contact closed on its 10th 100 ms poll.
- 10:50:01-10:50:05 a second bw-board (bw_board_t, uid 1203, 21r) fetched a live snapshot during the attack:
  `board-during-attack.png` (10:50:04 clock, "3 of 4 beds watched", MONITOR SILENT on bed 2).
- 10:50:17 the restarted bed 2 eye reported "eye up" (HAM SIGKILL + SLM restart), 4 s after the hog ended.
- Beds 1 and 3 stayed latched throughout (latched since 08:51; the ages are real).
- Not part of the attack: at 10:00:02.716, an hour before it, bw-nursecall's watchdog went FAIL-SAFE
  (all four contacts closed) for 101 ms and then cleared, with the host at load ~28 from other VMs and
  agents. The aggregator's beat arrived late; the relay failed closed, as designed.
