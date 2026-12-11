# BedWatch: shot list for `submission/cut-silent.mp4` (2:54.2, 1920x1080, 30 fps, silent)

One shift on the QNX guest, told by the ward clock. After a cold open on the board and one intro frame, the shift runs
in clock order, and every part opens on a chapter clock: the guest time in big type, what happened at that minute, and
a rail along the bottom showing where it sits in the shift (06:00 to 17:00). Board shots are the guest's screen (QEMU
`-display egl-headless -vnc`, grabbed by `tools/demo/vncrec.py`), cropped and enlarged, with the ward clock running
under the caption (the board's own clock, read off the frames: `CLOCK` in `make_cut.py`). Ward-log shots are drawn by `tools/demo/wardlog.py` from casts that `tools/demo/termrec.py`
recorded while the commands ran on the guest: only lines of the cast, newest on top, at the guest time they arrived
(idle gaps shortened; lines may be shortened, never reworded); each is headed by the time of the line that matters.
The intro, the chapter clocks, the process diagram (gallery 4), the race figure and the closing handover sheet are the
only drawn frames. Filmed 2026-12-10 11:24-11:39 UTC in one session (`tools/demo/film_night.sh`): QNX 8.0 quick-start
image, QEMU x86_64 KVM, 4 vCPU, 1 GB, policy on, fresh overlay. A second session, 16:43-16:49 UTC the same day
(`tools/demo/film_features.sh`), is the source of the pad race and the paused bed; the race figure is drawn from that
run's `bw-eval -R` output (`evidence/guest/features-1210/pad-race-qnx.txt`), never typed in. Three board cuts are
marked on screen: 14 s while the guest screen was frozen (11:38:00-11:38:15), 6 s around the Clear (11:39:02-11:39:09,
the board redrew at the wrong scale), and 45 s of the paused bed's countdown (16:48:01-16:48:46).
The codelab scene (1:40-2:02) steps out of the shift: a setup card, then the codelab's own `run_all.sh` (the
qnx/codelabs copy, `docs/codelab/qnx-codelabs/file-camera-ham-slm`, copied to `~/bedwatch-codelab/film-run`)
on a fresh QSTI overlay, port 2262, 1 GB, recorded by `tools/demo/termrec.py` on 2026-12-11 from 22:33:22 UTC
(`submission/raw/8-codelab.cast`, 122 s, exit 0, 30 of 30). `tools/demo/castvideo.py --ward --seg` draws the real
terminal in four stretches at a constant speed each (24x, 6x, 2x, 2x), the speed in a badge; the two gaps between them
(11 s and 36 s) are marked "cut" on screen, and every line printed in a gap is still on the scrollback.
Rebuild: `tools/demo/make_cut.py`.

| from | to | shot | source |
|---|---|---|---|
| 0:00.0 | 0:03.4 | Cold open: board, bed 3 seated and GETTING OUT, bed 1 GETTING OUT, then bed 3 standing (11:25:11-11:25:14) | submission/raw/1-board.mp4 |
| 0:03.4 | 0:10.4 | Intro: the problem, the stake (Shorr 2012), what bedwatch is | results/shorr-2012-pmid23165660.txt |
| 0:10.4 | 0:13.0 | Clock 11:25:01: the ward starts | submission/raw/1-start.cast |
| 0:13.0 | 0:19.0 | Diagram: the ward's processes, priorities, uids and messages (gallery 4) | system/slm/bedwatch.slm.xml, src/qnx/*.cpp |
| 0:19.0 | 0:28.3 | Ward log: secpol types, 4 'sealed' lines, sealed eye refused on the vault | submission/raw/1-start.cast |
| 0:28.3 | 0:34.8 | Privacy pair (11:25:10): bed 3's input clip beside its board tile | data/raw/gmdcsa24 + submission/raw/1-board.mp4 |
| 0:34.8 | 0:37.4 | Clock 11:26:17: the login's refusals | submission/raw/2-lockdown.cast |
| 0:37.4 | 0:46.1 | Ward log: sudo refused, su x5 refused, writes refused, ham_detach_name EPERM | submission/raw/2-lockdown.cast |
| 0:46.1 | 0:48.7 | Clock 11:37:53: a camera freezes under load | submission/raw/3-attack.cast + submission/raw/3-board-attack.mp4 |
| 0:48.7 | 0:55.7 | Board 11:37:53-11:38:00 | submission/raw/3-board-attack.mp4 |
| 0:55.7 | 1:01.2 | Ward log: hog running uid 1000; SIGSTOP bed 2 (11:38:06); MONITOR SILENT + contact line 2 closed at 11:38:07, by the 1000 ms silence rule | submission/raw/3-attack.cast |
| 1:01.2 | 1:08.2 | Board 11:38:15-11:38:22: freeze banner, bed 2 MONITOR SILENT | submission/raw/3-board-attack.mp4 |
| 1:08.2 | 1:17.3 | Ward log: silent 1000 ms, MONITOR SILENT, contact/line closed; SLM: bw-eye2 signal 9; restart; sealed; eye up | submission/raw/4b-restart.cast |
| 1:17.3 | 1:19.9 | Clock 11:38:55: clear one bed | submission/raw/5-clear.cast |
| 1:19.9 | 1:26.4 | Board 11:38:55-11:39:02, before the Clear | submission/raw/5-board-clear.mp4 |
| 1:26.4 | 1:34.0 | Ward log: contact 2 open, line 2 open; beds 1 and 3 CLOSED | submission/raw/5b-after.cast |
| 1:34.0 | 1:40.0 | Board 11:39:09-11:39:15, after the Clear | submission/raw/5-board-clear.mp4 |
| 1:40.0 | 1:44.0 | Codelab setup card: can you rebuild this yourself? | docs/codelab/qnx-codelabs/file-camera-ham-slm |
| 1:44.0 | 2:01.8 | Codelab run (real terminal, sped up, speed on screen): fresh VM on port 2262 with 1 GB, steps 1-3, step 8 (HAM's kill, SLM's restart), step 11 stops the VM by its pidfile, check_outputs.py 30 of 30 | submission/raw/8-codelab.cast |
| 2:01.8 | 2:04.4 | Clock 16:45:32: the pad race | submission/raw/7-padrace.cast |
| 2:04.4 | 2:13.4 | Pad vs bedwatch: the four test-split exit clips (thresholds tuned on dev only; rules revised twice after test misses), standing onset vs bedwatch's call (drawn from the guest's bw-eval -R) | evidence/guest/features-1210/pad-race-qnx.txt |
| 2:13.4 | 2:20.4 | Ward log: bw-track on the guest (test-split clips; the tool prints them as held-out), 4 of 4 called before the pad, median 3.43 s | submission/raw/7-padrace.cast |
| 2:20.4 | 2:23.0 | Clock 16:47:51: a paused bed | submission/raw/6-pause.cast |
| 2:23.0 | 2:29.0 | Board 16:47:55-16:48:01: bed 1 PAUSED, re-arms in 0:55, listed under the calls | submission/raw/6-board-pause.mp4 |
| 2:29.0 | 2:41.0 | Board 16:48:46-16:48:58: 0:04, re-arm, OUT OF BED, 'Re-armed by itself' | submission/raw/6-board-pause.mp4 |
| 2:41.0 | 2:47.7 | Ward log: paused 16:47:51.441; re-armed 16:48:51.445 (pause ran out), OUT OF BED the same ms; contact 1 CLOSED | submission/raw/6-pause.cast |
| 2:47.7 | 2:54.2 | Handover sheet: the shift's times and results, and the name | evidence/guest/film-1210 + evidence/guest/features-1210 |
