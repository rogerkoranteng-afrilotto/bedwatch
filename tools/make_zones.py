#!/usr/bin/env python3
"""Group GMDCSA24 clips by camera view and give each view one bed zone.

A ward camera is set up once: the bed zone is a property of the camera, not of
each clip. Clips are grouped by how alike their first frames look (32x18 grey,
correlation), and each group gets the median of the detector's per-clip bed
boxes, ignoring boxes much smaller than the group's largest (a person standing
in front of the bed cuts the detection short). The result was checked by eye
on contact sheets; overrides at the bottom are the ones that needed a hand.

Writes data/labels/zones.csv: clip,x0,y0,x1,y1,view  (fractions of the frame).
Reads frames only to compare views; writes no pixels.
"""
import csv, glob, os, sys
import cv2
import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DATA = os.environ.get("GMDCSA24", os.path.join(ROOT, "data/raw/gmdcsa24"))

def first_frame_signature(path):
    cap = cv2.VideoCapture(path)
    ok, im = cap.read()
    cap.release()
    g = cv2.cvtColor(cv2.resize(im, (32, 18), interpolation=cv2.INTER_AREA), cv2.COLOR_BGR2GRAY).astype(np.float32)
    g -= g.mean()
    return g / (np.linalg.norm(g) + 1e-6), im.shape[1], im.shape[0]

def track_box(cid):
    for line in open(os.path.join(ROOT, "data/tracks", cid + ".csv")):
        if line.startswith("# bed_px:"):
            v = list(map(float, line.split(":")[1].split()))
            return v if v[2] > v[0] else None
    return None

clips = []
for s in (1, 2, 3, 4):
    for kind in ("ADL", "Fall"):
        for f in sorted(glob.glob(f"{DATA}/Subject {s}/{kind}/*.mp4")):
            cid = f"S{s}-{kind}-{os.path.basename(f)[:2]}"
            sig, w, h = first_frame_signature(f)
            clips.append({"id": cid, "sig": sig, "w": w, "h": h, "box": track_box(cid)})

views = []  # list of lists of clip indices
for i, c in enumerate(clips):
    best, best_r = None, 0.0
    for v in views:
        r = float(np.mean([np.sum(c["sig"] * clips[j]["sig"]) for j in v]))
        if r > best_r:
            best, best_r = v, r
    if best is not None and best_r > 0.80:
        best.append(i)
    else:
        views.append([i])

rows = []
for vi, v in enumerate(views):
    boxes = [clips[j]["box"] for j in v if clips[j]["box"]]
    zone = None
    if len(boxes) * 2 >= len(v):  # most clips of this view see a bed
        areas = [(b[2] - b[0]) * (b[3] - b[1]) for b in boxes]
        keep = [b for b, a in zip(boxes, areas) if a >= 0.7 * max(areas)]
        zone = np.median(np.array(keep), axis=0)
    names = " ".join(clips[j]["id"] for j in v)
    print(f"view {vi:2d}: {len(v):3d} clips, {len(boxes)} with a bed box, zone {None if zone is None else np.round(zone).tolist()}  {names}", file=sys.stderr)
    for j in v:
        c = clips[j]
        if zone is None:
            rows.append([c["id"], "", "", "", "", vi])
        else:
            rows.append([c["id"]] + [round(float(x), 4) for x in (zone[0] / c["w"], zone[1] / c["h"], zone[2] / c["w"], zone[3] / c["h"])] + [vi])

# Subject 4's bed sits at the left edge of the frame and the detector rarely
# finds it; these zones were set by hand on a 10x10 grid over one frame per view.
HAND = {
    "S4-ADL": (0.08, 0.45, 0.54, 0.80),
    "S4-ADL-13": (0.10, 0.45, 0.54, 0.80), "S4-ADL-14": (0.10, 0.45, 0.54, 0.80),
    "S4-ADL-15": (0.10, 0.45, 0.54, 0.80), "S4-ADL-16": (0.10, 0.45, 0.54, 0.80),
    "S4-ADL-17": (0.10, 0.45, 0.54, 0.80),
    "S4-ADL-18": (0.04, 0.42, 0.58, 0.82), "S4-ADL-20": (0.04, 0.42, 0.58, 0.82),
    "S4-ADL-19": (0.08, 0.45, 0.60, 0.82), "S4-Fall-02": (0.08, 0.45, 0.60, 0.82),
    "S4-Fall-01": (0.04, 0.45, 0.60, 0.88),
    "S4-Fall-03": (0.24, 0.42, 0.62, 0.86),
    "S4-Fall": (0.15, 0.45, 0.58, 0.80),
}
for r in rows:
    if not r[0].startswith("S4"):
        continue
    z = HAND.get(r[0]) or HAND[r[0][:6] if r[0].startswith("S4-ADL") else "S4-Fall"]
    r[1:5] = list(z)

with open(os.path.join(ROOT, "data/labels/zones.csv"), "w", newline="") as f:
    w = csv.writer(f)
    w.writerow(["clip", "x0", "y0", "x1", "y1", "view"])
    for r in sorted(rows):
        w.writerow(r)
