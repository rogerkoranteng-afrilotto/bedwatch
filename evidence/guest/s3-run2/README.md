BUILDING.md section 3 checks on the QNX 8.0 quick-start image (QEMU x86_64), ward
under SLM, 2026-11-13 23:25, `tools/qemu/qsti_section3.sh` (log: `s3.log`,
slog2 excerpt: `s3-slog.txt`, board snapshots: `s*.png`, written on the target
by `bw-board -s` from the live aggregator). Second run, after the two fixes the
first run found (`../s3-run1-before-fixes/`).

| check | result |
|---|---|
| STOP bw-callmux | relay FAIL-SAFE ("controller silent, all contacts closed") 23:25:41.243, under 1 s after the stop; all four eyes' sends timed out ("aggregator went away") 0.35-0.40 s later; no eye killed; board shows "NOT CONNECTED TO THE NURSE-CALL AGGREGATOR" and the relay's FAIL-SAFE (`s1-callmux-stopped.png`). After CONT, bed 4 (armed, settled) carries a latched MONITOR SILENT: it really was unwatched for 7 s. |
| STOP bw-nursecall (relay hung) | callmux: "relay not answering: decisions continue, board shows a relay fault"; board header says so (`s2-relay-hung.png`). After CONT: "relay answering: every contact follows the board again" 0.16 s later. Note: the relay's own watchdog, frozen with it, fails safe once on resuming (all contacts closed for a moment, 23:25:52.616) before the aggregator re-drives every contact. |
| STOP an eye (bed 1) | HAM SIGKILL, SLM restart, new eye "eye up" 3.6 s after the stop (bed 1 already had a latched call, so the relay line does not change). |
| hang the restarted eye again | killed again (23:26:10.224) and back 0.7 s later: hang detection works on a restarted eye. |
| STOP eye 2 + KILL bw-callmux | SLM restarts only bw-callmux; eyes 1, 3, 4 keep their pids. New callmux: "relay was calling MONITOR SILENT at the restart; taken over (stays until cleared)" for bed 2 and the two OUT OF BED calls latched; board and relay agree (`s5-aggregator-restarted.png`, `s5c-after.png`). |
| STOP the Sensor Framework service 6 s (all cameras frozen) | every bed "CAN'T SEE THE BED: no camera", header "0 of 4 beds watched" (`s6-camera-stalled.png`); no eye killed (camera waits are bounded, heartbeats continue). |
| relay with no controller (`never-started.txt`) | "waiting for controller (boot grace)", then 6 s later "FAIL-SAFE: controller never started, all contacts closed". |

Not checked on the target: "Clear call" from the board (needs a pointer on the
Screen window), and the eye reconnecting with name_close()/name_open() at once.
