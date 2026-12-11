# Contact lines on the target (2026-12-10)

VM: fresh boot of the test VM overlay with the `-P 20` IFS, then `tools/qemu/vm/install_fresh.sh`,
`qsti_sensor.sh`, `qsti_start_ward.sh` (policy pushed) from commit 1a2dff9.
bw-nursecall runs with `-o /dev/bw-contacts/%d`; bw-contacts (uid 1204, `bw_contacts_t`, 72f) serves one
line per bed and accepts writes from uid 1200 only.

- `contact-lines.txt` (`tools/qemu/qsti_contact_lines.sh` as root):
  every line equals the bed's state in `/dev/nursecall/status`. `kill -9` bw-contacts: SLM restarted it
  alone (bw-nursecall and bw-callmux kept their pids and their latched calls); the new driver came up with
  every line closed and bw-nursecall had beds 2 and 4 open again 271 ms after the death (slog 48.446 -> 48.717).
  SIGSTOP of bw-contacts for 3 s: the relay stayed "controller alive" and the lines were correct 0.6 s after CONT.
- `eye-stop-line.txt`: SIGSTOP of bed 4's eye. "bed 4 silent for 1000 ms", contact 4 CLOSED and
  `line 4 -> CLOSED` in the same millisecond (11:06:14.361); HAM + SLM had a new eye up 2.2 s later.
- `priorities.txt`: bw-contacts 72f; bw-nursecall 71/72/73 (handler, line writer, watchdog); bw-callmux 70f with
  its relay driver at 71f (before f4bce96 the policy refused 71 and the driver ran at 70); four eyes sealed.
- `seal-check.txt`: `qsti_seal_check.sh` unchanged by this: sealed eyes refused on the vault, unsealed eye may write.
- As qnxuser: `echo 0 > /dev/bw-contacts/1` -> Operation not permitted (also reading: the policy lets no
  login type connect).
