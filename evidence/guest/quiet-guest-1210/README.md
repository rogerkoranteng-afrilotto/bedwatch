# On-target check after the file and type renames (2026-12-10, 15:55-15:58 UTC)

VM `bedwatch-r1` (SSH 2262, 1 GB, 4 vCPU, KVM), a NEW quick-start overlay, the `-P 20` IFS (`tools/qemu/vm/ward_ifs_cap20.sh`).
Made with `tools/demo/fresh_vm.sh` (boot, `serial-key.py`, `install_fresh.sh` from this tree), then as root:
`qsti_sensor.sh`, `qsti_start_ward.sh` (lockdown via `qsti_close_doors.sh`, policy via `qsti_secpol_start.sh`).

- `start-ward.txt`: policy pushed; 4 eyes in `bw_eye_sealed_t`, 4 "sealed (pid N)" lines; the sealed eye refused on the
  vault (write and read), the unsealed type allowed; beds 1 and 3 calling, 2 and 4 settled (same as the host).
- `fault-and-clear.txt`: bed 2's eye SIGSTOPped at 15:57:29; MONITOR SILENT and contact line 2 closed within 1.5 s
  (slog2 "silent for 1000 ms" 15:57:30.152); SLM saw HAM's SIGKILL 1.06 s later (15:57:31.211); the new eye was up at
  15:57:31.948, 1.8 s after the call. No other load on the guest. The Clear from the board's uid opened bed 2 only.
- `login-after-lockdown.txt`: qnxuser has no sudo, cannot write the install, and `on -p 20f` is refused.
- `start-ward-after-blob-rename.txt`: the same start on another fresh overlay after the policy blob became `etc/ward-policy.bin`: same types, same seal result, same calls.
