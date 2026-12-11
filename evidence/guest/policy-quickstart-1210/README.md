# Quick start under the policy (2026-12-10)

VM: fresh QSTI overlay booted with the `-P 20` IFS (`tools/qemu/vm/ward_ifs_cap20.sh`), then
`tools/qemu/vm/install_fresh.sh` and `tools/qemu/qsti_start_ward.sh` from the tree at that point
(commit dbf2f30 and earlier). No separate secpol step: the quick start itself pushes
`secpol-qsti.bin` (since renamed ward-policy.bin) and starts SLM in `bw_slm_t` with the typed config.

- `pidin-and-status.txt`: procnto `-P 20`; eyes in `bw_eye_sealed_t` at 22f, bw-callmux (uid 1201) and
  bw-nursecall (uid 1200) non-root in their own types, bw-board at 21r in `bw_board_t`; calls
  bed 1 OUT OF BED and bed 3 ON THE FLOOR, beds 2/4 settled (same as the host replay).
- `seal-check.txt`: `tools/qemu/qsti_seal_check.sh` on this VM. "sealed (pid N)" for all four eyes;
  a sealed eye is refused writing and reading the QNX6 vault (EPERM) while an unsealed `bw_eye_t`
  can write it; the board uid may read relay status but not write ctl; eyes may not read it.
- `qnxuser-after-lockdown.txt`: after `qsti_close_doors.sh`, qnxuser: sudo and su refused, `on -p 20f`
  and `63f` refused, 19f allowed, HAM detach refused, /dev/nursecall/status refused, /etc/shadow refused.
- `board-under-policy.png`: the board in bw_board_t. `board-as-qnxuser-refused.png`: bw-board run by
  qnxuser gets no snapshot ("not connected to the nurse-call aggregator").
