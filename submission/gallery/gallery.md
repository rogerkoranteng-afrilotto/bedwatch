# BedWatch gallery (upload in this order; all 1500x1000 PNG, 3:2)

Every image is a real frame or real log lines from the QNX 8.0 guest (8 from the codelab's own run), except 4, a labelled diagram of the code, and 7,
a chart drawn from the guest's own `bw-eval -R` output. Times are guest UTC. Rebuild: `tools/demo/make_brand.py` (logo, used by the thumbnail), then `tools/demo/make_gallery.py`.

| # | File | Caption | Source |
|---|---|---|---|
| thumb | `thumbnail.png` (1500x1000) | (thumbnail) The board with two calls on it, the BedWatch mark, the line "The nurse hears while he's still sitting up." and the 11:25:11 stamp. | board, `submission/raw/1-board.mp4` at 11.0 s; mark from `submission/brand/` |
| 1 | `1-board-bed3-sits-up.png` | 11:25:11. Bed 3 is sitting up and his call is already on the nurse-station board, drawn on QNX Screen. | `submission/raw/1-board.mp4` at 11.0 s |
| 2 | `2-bed2-monitor-silent.png` | 11:38:07. Bed 2's camera process is frozen while a login spins every CPU. One second later the bed is a call; HAM and SLM bring the camera back sealed. | `submission/raw/3-board-attack.mp4` at 29.5 s; `submission/raw/4b-restart.cast` |
| 3 | `3-privacy-pair.png` | Left, the clip bed 3's file camera plays. Right, everything the board receives for that bed: a posture and a figure. | GMDCSA24 (MIT) `Subject 3/Fall/18.mp4`; `submission/raw/1-board.mp4` |
| 4 | `4-diagram-processes.png` | Diagram: the processes, their priorities and uids, and how they talk. | `system/slm/bedwatch.slm.xml`, `src/qnx/*.cpp` |
| 5 | `5-hung-camera-timeline.png` | A hung camera, from the slog2 timestamps: under load the call still comes at 1 s; HAM's kill waits for the CPUs. On a quiet guest the camera is back 1.8 s after the call. | `evidence/guest/film-1210/slog2-ward.txt`, `evidence/guest/quiet-guest-1210/fault-and-clear.txt` |
| 6 | `6-paused-bed-rearms.png` | 16:47:56. Bed 1 is paused for care, on the list with its clock. A minute later it re-arms by itself and calls at once: the patient is still out of bed. | `submission/raw/6-board-pause.mp4` at 22 s and 86 s; `evidence/guest/features-1210/pause-bed1.txt` |
| 7 | `7-pad-race-chart.png` | Pressure pad vs BedWatch on the eight exit clips, scored on the QNX guest. On the four test-split clips (thresholds tuned on the other two people) BedWatch called first every time, a median 3.43 s ahead. | `evidence/guest/features-1210/pad-race-qnx.txt`; Shorr 2012, `results/shorr-2012-pmid23165660.txt` |
| 8 | `8-codelab-stalled-reader.png` | Codelab (docs/codelab/, 11 steps): a recorded clip as a QNX file camera, HAM and SLM restart. Step 8's run: the reader is stopped, HAM kills it, SLM starts a new one, and its first frame arrives 74 ms after the kill. | `docs/codelab/outputs/08-stall-reader.txt` |
