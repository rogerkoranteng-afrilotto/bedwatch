bedwatch's security policy enforced on the QNX 8.0 quick-start image (QEMU
x86_64), 2026-11-13 23:44-23:53.

The quick-start image boots without a policy (OPT_SECPOL=no). The policy is
pushed at run time: `secpol-qsti.bin` (now `ward-policy.bin`; the committed copy is `ward-policy-1114.bin`) = `system/secpol/image-types.secpol` +
`bedwatch.secpol` + `qsti-runtime.secpol` (`tools/qemu/make_qsti_secpol.sh`),
pushed by `tools/qemu/qsti_secpol_start.sh` (procmgr link to
/proc/boot/secpol.bin, `secpolpush`), then our SLM instance runs in `bw_slm_t`
and starts every component in its type and uid
(`make_slm_qsti.py --secpol`: no root servers, no `-U` on the eyes).

Measured (`seal-check.txt`, from `tools/qemu/qsti_seal_check.sh`):

- Types and uids (`pidin -f a_n`): bw-nursecall `bw_nursecall_t` 1200:1200,
  bw-callmux `bw_callmux_t` 1201:1200, HAM `bw_ham_t` 0:521, every eye
  `bw_eye_sealed_t` 1202:521 (each switched itself from `bw_eye_t` after
  loading models and opening its camera; slog2 "sealed (pid ...)"). The two
  resource managers registered /dev/nursecall/* and the callmux name as
  non-root, with `pathspace` from the policy; on this image without a policy
  they had to run as root.
- `/dev/nursecall/status`: readable from `bw_board_t`; refused ("Operation
  not permitted") from `bw_eye_t` and from `bw_eye_sealed_t`.
  `/dev/nursecall/ctl` from `bw_board_t` uid 1203: "Permission denied"
  (owner 1201, mode 0600).
- Storage seal, against a QNX6 volume served by devb-loopback in type
  `qnx6fs_t` (`tools/qemu/vault/vault.build`): `bw_eye_t` wrote
  `incoming/from-eye`; `bw_eye_sealed_t` was refused writing and reading
  ("Operation not permitted").
- Under the policy, the ward ran: four eyes "eye up", HAM 4 entities; an eye
  stopped with SIGSTOP was killed by HAM, restarted by SLM and back, sealed
  again, 0.7 s after the kill; `bw-board -s` in `bw_board_t` drew the live
  ward (`board-under-policy.png`).

Limits, all specific to pushing a policy onto a running image that has none:
- Processes the image started before the push have no type (`default`). The
  QNX docs say such processes are only partly controlled, and they were not
  refused: an untyped root shell could read /dev/nursecall/status. In a
  secure image every process is typed.
- The image's own filesystem (/data) is untyped, and a `default` channel
  accepts every connection, so on this image the sealed eye could still reach
  /data. The seal was checked against the typed test volume instead.
- Abilities found on the target: SLM needs `child_newapp` to start components
  (EPERM without it); untyped services need `allow_attach default */...` (any
  file type) after the push or block drivers cannot register. devb-loopback
  needed a broad ability list (not narrowed; it is QNX's driver, used only as
  the test volume).
- secpolmonitor from SDP 8.0 Build 141 does not run on this image's kernel
  (TraceEvent _NTO_TRACE_WAITBUFFER_CPU: Not supported), so rules were found by
  trial.

2026-11-14: `ward-policy.bin` recompiled with `tools/qemu/make_qsti_secpol.sh` from the current
policy (relay 1-73, aggregator 1-70, eyes 1-20). Two compiles are byte-identical (md5
84876ba0d8d41bc728ef74cecfe57aae, 2160 bytes) and match `/data/bedwatch/etc/ward-policy.bin` on the
target, the file the policy run pushed. The earlier committed copy (priorities 1-55) was stale.
The two `ham` processes seen after the policy run are HAM and its guardian (`ham -g`, child of
HAM); they appear on a fresh boot without the policy too. `/proc/ham/.info` names both
(`evidence/guest/run4-longrun-bgra/ham-guardian.txt`).
