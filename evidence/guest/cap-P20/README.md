Priority cap on a rebuilt quick-start image, 2026-11-14 19:20-19:24 (host load avg ~10, see attack.txt).

Image: the QSTI IFS rebuilt with `procnto ... -P 20` (`tools/qemu/vm/ward_ifs_cap20.sh`, boot with
`tools/qemu/vm/boot-ifs.sh`). `pidin -p 1 arg` on the target shows `-P 20`. No security policy is
pushed: the QSTI ships none (no secpolgenerate either), and this run did not push one.

As uid 1000 from an ssh login (untyped, no abilities granted):
- `on -p 63f` and `on -p 20f`: "Operation not permitted". 10f and 19f are allowed.
  (In run 4, on the stock image, the same user ran a 63f spinner.)
- `on -p 19f bw-hog 8 4` (four spinning threads, cap - 1): it ran (19:23:26.6 start); beds 2 and 4
  "silent for 1000 ms" -> MONITOR SILENT at 19:23:27.6, contacts CLOSED (`slog2.txt`). That is the
  eyes (12f) being starved and the fail-safe path working: bw-callmux (70f, relay driver 71f) and
  bw-nursecall (72f/73f) sit above the cap and were not touched. ssh did not answer during the hog;
  it answered again at 19:23:34, as the hog ended.
- Ward under SLM ran normally on this image (beds 1 and 3 called as before).

Limits, stated plainly: the eyes run at 12f, below the cap, so a user-level spinner at 13-19 still
silences them; what the cap buys is that it can no longer reach the decision, relay or watchdog
threads, and the bed then calls MONITOR SILENT instead of going quiet. Raising the eyes above the cap
(21+) would need the priority ability for bw_eye_sealed_t in a pushed policy. Not done: a secure
policy pushed at boot (the lesson from other images is that a permissive/generate policy lets users
past the cap; this image has no policy at all, and the cap held), and running the attacker in a
named unprivileged secpol type.

Update (run 5b, `evidence/guest/lockdown/`): the eyes now run at 22f with the SLM priority ability and the
camera service at 30r; the same 19f attack leaves all four beds reporting. The install is root-owned.
