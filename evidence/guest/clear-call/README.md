Clear call on the QNX 8.0 QEMU quick-start image, 2026-11-14 19:16-19:17 (target clock, UTC).
Ward under SLM (`qsti_sensor.sh`, `qsti_start_ward.sh`), new bw-callmux (relay driver thread 71f,
deciding thread 70f, checked with `pidin -p bw-callmux`).

1. Starvation: as uid 1000 (no abilities) `on -p 63f /data/bedwatch/bin/bw-hog 8 4`.
   slog2: beds 2 and 4 "silent for 1000 ms" -> MONITOR SILENT at 19:16:44.9; all four eyes back
   at 19:16:53. Both calls stay latched (`status-before.txt`, 23 s).
2. Clear: `tools/qemu/qsti_clear_call.sh 2` starts `bw-board -C 2` as a QNX Screen window,
   uid 1203 (bw-callmux `-B 1203`), group screen, with `XDG_RUNTIME_DIR=/tmp/not-mine`.
   The board now replaces an unset/foreign XDG_RUNTIME_DIR with its own `/tmp/bw-board-<uid>`
   (0700); `board.out` is empty and the window opened (run 4: "XDG_RUNTIME_DIR is invalid").
   Input path: a test hook, not a keyboard. `-C <bed>` pushes SDL key events "2" then "r" into
   the board's own SDL queue once it is connected; the board's keyboard handler turns them into
   the same `MSG_STAFF_ACTION` / `StaffAction::Reset` the "Clear call" button sends, through the
   same `CallmuxLink::staff()` and bw-callmux's uid check. Not QEMU/USB input injection (the VM
   has no usb-kbd/tablet; run 4's monitor sendkey reached nothing).
3. Result (`slog2.txt`): 19:17:09.179 bw_board "test hook: Clear call on bed 2", same ms
   bw_callmux "bed 2 -> settled". `status-after.txt`: bed 2 `open settled`; bed 4, not cleared,
   still `CLOSED MONITOR SILENT`.
4. `board-after-clear.png`: Screen `screenshot` of the display 1 s later (bmp -> png on host):
   bed 2 selected, "Lying · watching · monitor restarted 1x", no call; MONITOR SILENT left only
   for bed 4.
