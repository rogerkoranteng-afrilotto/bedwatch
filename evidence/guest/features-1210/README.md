# Selling features on the QNX guest (2026-12-10, 16:43-16:49 UTC)

One session on a fresh quick-start overlay: QNX 8.0 QSTI in QEMU x86_64/KVM, 4 vCPU, 1 GB,
IFS with `procnto -P 20`, bedwatch's policy on (`pad-race-guest.txt` has `uname -a` and procnto's arguments).
Filmed and run by `BW_VM_DIR=~/ward-vm/r1 BW_VM_PORT=5555 BW_VNC=62 tools/demo/film_features.sh`.
Casts and board video: `submission/raw/6-pause.cast`, `6-board-pause.mp4`, `7-padrace.cast`.

## 1. A paused bed re-arms by itself (`pause-bed1.txt`)

`sh /data/bedwatch/qsti_pause_bed.sh 1 1 /tmp/bw-pause` (tools/qemu/qsti_pause_bed.sh): a second bw-board
(type bw_board_t, uid 1203) presses "1" then "p" with `-p 1`, the "Pause 1 min for care" button; then nobody
touches anything.

- 16:47:44 bed 1 CLOSED, OUT OF BED (the patient got up at 16:47:42).
- 16:47:51.441 slog2 `bed 1 paused for care, re-arms by itself in 1 min`; contact 1 opens (status 16:47:53).
- During the minute the board lists bed 1 under the calls as PAUSED with its clock, and the room shows
  "re-arms in 0:NN" (`submission/raw/6-board-pause.mp4`).
- 16:48:51.445 slog2 `bed 1 re-armed: pause ran out, nobody pressed anything, calls OUT OF BED now`, and in
  the same millisecond `bed 1 -> OUT OF BED`: the patient was still up, so the bed called at once.
  Pause to re-arm: 60.004 s. Status at 16:48:57: bed 1 CLOSED, OUT OF BED.

## 2. Pressure pad vs bedwatch on the clips (`pad-race-qnx.txt`)

`tools/padrace/race_on_guest.sh` copies each of the eight exit clips (labels category exit / exit+fall) into
the guest as the raw B,G,R,A .mov the file cameras play (`tools/padrace/exit_movs.sh`, 640x360, 15 fps),
runs `bw-track` on the guest with the eye's own models (YOLOX-tiny + RTMPose-t, ONNX Runtime on QNX),
then `bw-eval -R` scores the tracks on the guest:
`bw-eval -l gmdcsa24.csv -z zones.csv -c thresholds.conf -t /tmp/race/tracks -R`.

How the pad's time is set: a bed-exit pressure pad sounds once the weight is off the mattress. We use the
dataset's own standing onset for that moment (`exit_t` in data/labels/gmdcsa24.csv, from GMDCSA24's
per-clip class timings) and give the pad no delay of its own. Real pads hold for a configurable moment before
they sound, so this is the pad at its fastest. bedwatch's time is its first call on the clip at the bed's
setting (exit rule, or a floor call if that came first), the rule behind eval/results.json's lead times.

Held-out clips (S3, S4; thresholds tuned on S1, S2 only), setting "legs over the edge": 4 of 4 called
before the pad, median 3.43 s ahead (0.17 to 5.97 s). All eight exit clips: 7 of 8 before the pad at
"legs over the edge" (median 0.62 s; S2-Fall-15 was called by the floor rule 1.70 s after the pad), 8 of 8 at
"sits up" (median 3.58 s, 0.17 to 6.23 s).

The guest's tracks (`tracks-qnx/`) match the host's run over the same .mov files to within 0.8 px per
keypoint (`tracks-compare.txt`); the host's race over the same files is `pad-race-host-same-movs.txt`, and
over the evaluation's own tracks (from the .mp4 originals) `pad-race-host-mp4-tracks.txt`.

## On-target regression check, same guest after the film (16:51-16:52 UTC)

`check-start.txt`: 4 eyes in `bw_eye_sealed_t` with 4 "sealed (pid N)" lines; the sealed eye refused on the vault
(write and read), the unsealed type allowed. `check-fault-and-clear.txt`: bed 2's eye SIGSTOPped at 16:52:28; at
16:52:29 bed 2 is MONITOR SILENT and its contact line reads 1; SLM logged HAM's SIGKILL at 16:52:29.679 and the new
eye was up at 16:52:33.466; the Clear from the board's uid (`qsti_clear_call.sh 2`) opened bed 2 only.
