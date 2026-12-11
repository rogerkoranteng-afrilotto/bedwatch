Board after review3 3.2, on the QNX 8.0 QEMU quick-start image, 2026-11-14, ward running on the
BGRA clips (run4). Both written on the target by `bw-board -s` (uid 1203, group screen), live data.

- `board-headless.png` (18:33:43): bed 3 under its ON THE FLOOR call, patient out of shot, reads
  "Now: can't see the patient" in the can't-see colour. Before this change the same card read
  "Now: nobody in view"; an unarmed bed with nobody found read "Bed empty · not yet settled in bed".
- `board-stall.png` (18:34:01): the board process was stopped with SIGSTOP 2 s in and continued
  (shell `date` 18:33:54 -> 18:34:05; the sleeps ran long in the VM). On resume it measured its own
  15 s gap and drew the amber banner "This screen froze for 15 s ...". It stays for 2 minutes. A
  board stuck behind higher-priority work cannot draw, so this is how it says, once it runs again,
  that what it showed was out of date; the seconds on the clock make a frozen screen visible.
  While it runs but the aggregator's snapshot clock does not move, it says "BOARD NOT UPDATING".
  Host tests: tests/test_board.cpp.
