# Evaluation

Everything here is reproducible from the repository. `data/labels/zones.csv`
(one hand-checked bed zone per camera view) is committed, so `track_all.sh`
runs first; clips with no bed in view have an empty zone row and use the
detector's own box. `tools/make_zones.py` is only for drafting zones for new
footage: it reads auto-zone tracks, and its output is checked by hand before it
goes into `zones.csv`. The committed tracks are exactly what `track_all.sh`
produces today (regenerated after the empty-zone fix; 152 of 160 clips have
identical keypoint rows to the earlier tracks, and the summary numbers did not
move).

```sh
tools/track_all.sh                       # video -> keypoint tracks (data/tracks/, committed), JOBS=2 to parallelise
build/bw-eval -W                         # threshold sweep, dev split only (diagnostic, see below)
build/bw-eval -c config/thresholds.conf -o eval/results.json
build/bw-eval -x S3-ADL-03               # per-frame timeline for one clip
```

## Data

GMDCSA24 (Alam, Sufian, Dutta, Leo, Hameed, *Data in Brief* 2024; Zenodo
10.5281/zenodo.12921216), **MIT licence**. 160 phone-camera clips (3 to 70 s)
of four people in real bedrooms: lying, sitting on and getting off the bed,
falls, and everyday activity, by day and with the lights off. The dataset gives
each clip timed classes (Sitting, Standing, Falling...). Faces are visible in
the raw video, so no frame of it is in this repository or on the board; only
keypoints derived from it are committed (`data/tracks/`, MIT, attributed here).

Labels (`data/labels/gmdcsa24.csv`) add what the dataset does not have:
which clips are bed exits, when the patient is settled in bed, and the highest
in-bed posture reached (lying / sat up / legs over the side), read by eye from
contact sheets. `exit_t` is the dataset's own Standing onset.

Split by person: subjects 1 and 2 are **dev** (thresholds swept there),
subjects 3 and 4 are **test**.

**Disclosure.** The posture *rules* were revised four times during
development. Two of those revisions came after looking at test-split failures
(S3-ADL-12, S3-Fall-18, S4-Fall-15, S4-ADL-08): arming from sitting on the
edge, and "standing means the hips left their seated height". Thresholds were
only ever swept on dev. The test split is therefore not a clean blind test of
the rules; treat its numbers as a second opinion, not a guarantee.

## Results (frozen thresholds, `eval/results.json`)

Lead time = labelled standing onset minus the time the call would have gone
out. Positive = before the patient was on their feet.

Counting rules, all in `tools/eval_main.cpp`:

- An exit counts as called by whichever comes first, the exit rule at that
  setting or a floor call. Floor-call detections are listed separately.
- "At arming" = the call went out within 0.2 s of the bed arming, meaning the
  patient was already on the edge when watching began.
- In in-bed clips, a call is judged on the first call **after** the patient is
  settled (`in_bed_from`). Calls made while the patient is still getting into
  bed are counted separately; on a ward they would be nuisance calls too.

| test split (S3, S4) | calls when sits up | calls when legs over edge | calls when stands |
|---|---|---|---|
| bed exits called | 4 of 4 | 4 of 4 | 4 of 4 (3 by the exit rule, 1 as a floor call) |
| called before standing | 4 | 4 | 0 |
| of those, at arming (already on the edge) | 3 | 3 | 0 |
| median lead | 3.38 s | 3.38 s | **-0.84 s** (range -1.52 to -0.72) |
| posture-wrong calls, 25 in-bed clips (3.8 min) | 0 | 2 | 0 |
| calls in those clips (incl. intended ones) | 22 | 17 | 0 |
| clips with a call while getting into bed | 1 | 1 | 0 |
| calls on people never in bed (24 clips) | 0 | 1 | 0 |

| dev split (S1, S2) | sits up | legs over edge | stands |
|---|---|---|---|
| bed exits called | 4 of 4 | 4 of 4 (1 as a floor call) | 4 of 4 (1 as a floor call) |
| called before standing | 4 | 3 | 0 |
| median lead | 3.75 s | 0.33 s | -0.80 s |
| posture-wrong calls, 13 in-bed clips (1.7 min) | 0 | 3 | 2 |
| clips with a call while getting into bed | 2 | 2 | 0 |

The dev "legs over edge" posture-wrong count went from 1 to 3 when calls
before `in_bed_from` stopped hiding the next call in the same clip
(S2-ADL-03, S2-ADL-14). On test the posture-wrong count stays 2; the one
getting-into-bed call (S4-ADL-10) is the row above it.

Falls (any clip in a room with a bed): 15 of 29 called "on the floor" on test,
19 of 24 on dev, median 1.5 s after the labelled falling onset.

"Can't find the patient" (armed, last seen in bed, nobody detected for 5 s):
it appeared in 2 test in-bed clips for 1.9 s in total (S3-Fall-17 near its
end, S4-ADL-10 after the patient lies down), both shorter than the 2 s the
aggregator needs before it calls. No dev clip. The clips are 3 to 70 s long,
so this says nothing about how often it would call over a night.

How to read this:

- **n is small.** Eight real bed exits in the whole dataset. A 4 of 4 is an
  encouraging count, not a rate.
- **Only one test exit starts from lying.** S3-ADL-03 goes lying, sitting,
  standing; the edge call goes out at 2.42 s and the patient stands at 7.6 s.
  In the other three (S3-ADL-12, S3-Fall-18, S4-Fall-15) the patient is
  already sitting on the edge when the clip starts, and the "legs over edge"
  call is simply the arming time. The dataset has two exits from lying or
  reclining in total (S3-ADL-03, and S2-ADL-17 on dev).
- **The "stands" setting calls 0.7 to 1.5 s after the dataset's standing
  onset.** That label marks the start of the rise; the eye waits for the hips to
  lift from their seated height and hold for half a second. One of the four
  test "stands" detections (S4-Fall-15) is the floor call, 1.5 s after the
  patient went down; the exit rule itself did not fire.
- **False calls per bed-night cannot be estimated honestly from this data.**
  Two posture-wrong calls in 3.8 minutes of in-bed footage extrapolates to
  about 380 per 12-hour night; zero in 3.8 minutes says little either. A
  meaningful figure needs hours of overnight footage per bed, which no open
  dataset we found provides.
- "Calls in in-bed clips" at the two higher settings are mostly intended:
  people in these clips sit on the edge of the bed a lot, and that is what
  those settings call on.

## Threshold sweep

The first sweep (729 settings, 3 values per parameter) chose the committed
thresholds, and for 4 of the 6 swept parameters the choice sat on the edge of
the grid. `bw-eval -W` now sweeps a wider grid (7,500 settings, up to 5 values
each, reaching past every previous edge; `upright_trunk_deg` stops at 50
because it must stay below `lying_trunk_deg`, 55). What it shows:

- Under the first objective, the best wider-grid point missed 2 of 4 dev exits
  at "stands" and 2 more falls, because that objective did not count either.
  The objective now does.
- With misses counted, the best point moves to other grid edges
  (`stand_drop` 0.9, `upright_trunk_deg` 30, `hold_exit_s` 0.2, `floor_line`
  -0.5) and 20 settings tie for it. Its gain over the committed thresholds is
  4 more dev falls called at the cost of shorter leads.
- `floor_line` alone is bracketed: on dev, -0.5 calls one more fall than -0.3
  with no new floor calls in bed; from -0.6 on, patients lying on the mattress
  start to read as on the floor.

With 4 dev exits the exit thresholds cannot be pinned down by this data, so
the committed thresholds are unchanged from the first sweep, and the test
numbers above are for them. Choosing new ones needs more exit footage, not a
finer grid.

## Frozen-camera check on real footage

The frozen check (identical frames for 3 s, or a repeated sensor timestamp)
was run over every frame of all 160 GMDCSA24 clips at their own frame rate:
it never fired. A real sensor's noise means consecutive frames are never byte
for byte identical; a stuck buffer is.

## What fails, and why

- **Legs hidden by the bed frame.** In S2-ADL-01 the far-side sitter's legs are
  behind the mattress; "legs over the edge" is never seen and the call waits for
  the hips to rise.
- **People standing or crouching right in front of the bed** can read as
  sitting on it (the bed zone in a frontal camera reaches the floor). Five such
  calls across 42 never-in-bed clips at "legs over edge".
- **Falls lose the pose.** The detector often loses a person once they are on
  the floor, so about half the test falls are missed by the floor rule.
- **Subject 4's bed** sits at the frame edge; its zone was set by hand.

## Latency (host only)

`tools/measure_latency_host.sh` runs the ward on looping clips, resets calls as
they are raised, and pairs trace events by bed and frame
(`eval/latency-host-*.json`). Linux desktop, 22 cores, no real-time
scheduling. **These are not QNX numbers.**

| | idle | 16 busy-loop processes |
|---|---|---|
| frame to aggregator (every frame), median / p99 / max | 16.8 / 136 / 269 ms | 47.0 / 536 / 962 ms |
| frame to contact closed (each call), median / max | 14.1 / 127 ms (n 16) | 26.2 / 89 ms (n 8) |
| message pass, eye to aggregator, median | 0.05 ms | 0.04 ms |
| aggregator command to contact, median | 0.04 ms | 0.03 ms |

Under load, the time from a frame's capture to its report reaching the
aggregator reached 962 ms (the maximum in the table above). That is a latency,
not a measured gap between reports; the gap is what the 1000 ms deadline
watches, and `tools/call_latency.py` now reports it (`report_gap`) for the
next run. A latency that close to the deadline suggests that on a
general-purpose OS a busy machine can make a healthy bed look silent; it has
not been measured as a false MONITOR SILENT. The QNX build runs the aggregator at SCHED_FIFO 50 and the relay at 55
on a fixed-priority channel; the same measurement on QNX is the next step
(BUILDING.md, "Latency on QNX"). TODO(QNX): numbers.
