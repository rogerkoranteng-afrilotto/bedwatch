#!/usr/bin/python3
"""Build submission/gallery/ (3:2 PNGs, laid out at 1800x1200, saved at Devpost's 1500x1000) from the real recordings: board frames from the guest's VNC
clips, ward-log lines from the casts and slog2 files, and one labelled diagram of the code.
   tools/demo/make_gallery.py     (from the repo root)"""
import datetime, json, os, re, subprocess, tempfile
from PIL import Image, ImageDraw, ImageFont

G = "submission/gallery"; R = "submission/raw"; T = tempfile.mkdtemp(prefix="bw-gal-"); os.makedirs(G, exist_ok=True)
FONTS = "assets/fonts"; W, H = 1800, 1200
INDIGO, NIGHT, HI, MOON, DUSK, SODIUM, ICE = (22, 24, 52), (14, 15, 34), (34, 37, 78), (226, 228, 246), (132, 138, 184), (255, 176, 64), (170, 214, 236)
def save(im, name): im.resize((1500, 1000), Image.LANCZOS).save(f"{G}/{name}")
def f(n, s): return ImageFont.truetype(os.path.join(FONTS, n), s)
def grab(src, t, crop=None):
    p = f"{T}/g{abs(hash((src, t)))}.png"
    subprocess.run(["/usr/bin/ffmpeg", "-v", "error", "-y", "-ss", str(t), "-i", src, "-frames:v", "1", p], check=True)
    im = Image.open(p).convert("RGB"); return im.crop(crop) if crop else im
def frame(stamp, title, source):
    im = Image.new("RGB", (W, H), INDIGO); d = ImageDraw.Draw(im)
    d.rectangle((0, 0, W, 120), fill=NIGHT)
    d.text((60, 30), stamp, font=f("RedHatMono-Medium.ttf", 52), fill=SODIUM)
    d.text((60 + d.textlength(stamp, font=f("RedHatMono-Medium.ttf", 52)) + 40, 40), title, font=f("RedHatDisplay-Bold.ttf", 44), fill=MOON)
    d.text((60, H - 66), source, font=f("RedHatText-Regular.ttf", 32), fill=DUSK)
    return im, d
def fit(im, box):
    x0, y0, x1, y1 = box; s = min((x1 - x0) / im.width, (y1 - y0) / im.height)
    return im.resize((int(im.width * s), int(im.height * s)), Image.LANCZOS)
def put(canvas, im, box):
    im = fit(im, box); x0, y0, x1, y1 = box
    canvas.paste(im, (x0 + (x1 - x0 - im.width) // 2, y0 + (y1 - y0 - im.height) // 2)); return im
def logpanel(d, lines, box, lit=(), size=34):
    x0, y0, x1, y1 = box; m = f("RedHatMono-Medium.ttf", size); y = y0
    for ln in lines:
        hl = any(re.search(l, ln) for l in lit)
        if hl: d.rounded_rectangle((x0 - 12, y - 8, x1, y + size + 10), 8, fill=SODIUM)
        d.text((x0, y), ln, font=m, fill=NIGHT if hl else MOON); y += int(size * 1.6)

# 1. hero: the board, bed 3 getting out (guest 11:25:13)
im, d = frame("11:25:11", "Bed 3 sits up. His call is on the board.", "The QNX 8.0 guest's screen over VNC, raw/1-board.mp4 at 11.0 s. Time is the board's own clock.")
put(im, grab(f"{R}/1-board.mp4", 11.0, (0, 0, 1280, 700)), (40, 140, W - 40, H - 86)); save(im, "1-board-bed3-sits-up.png")
# thumbnail 1500x1000: the real board frame (below its header rule) over a band with the mark, the name and one line
thumb = grab(f"{R}/1-board.mp4", 11.0, (0, 80, 1100, 637))          # 1100x557 -> 1500x760: calls list, beds 1 and 3
th = Image.new("RGB", (1500, 1000), NIGHT); th.paste(thumb.resize((1500, 760), Image.LANCZOS), (0, 0)); td = ImageDraw.Draw(th)
td.rectangle((0, 760, 1500, 764), fill=SODIUM)
td.rectangle((1500 - 330, 0, 1500, 92), fill=NIGHT); td.text((1500 - 300, 14), "11:25:11", font=f("RedHatMono-Medium.ttf", 60), fill=SODIUM)
mk = Image.open("submission/brand/logo-512.png").convert("RGBA").resize((176, 176), Image.LANCZOS); th.paste(mk, (44, 792), mk)
td.text((250, 790), "Bed", font=f("RedHatDisplay-Black.ttf", 92), fill=MOON)
td.text((250 + td.textlength("Bed", font=f("RedHatDisplay-Black.ttf", 92)), 790), "Watch", font=f("RedHatDisplay-Black.ttf", 92), fill=SODIUM)
td.text((254, 912), "The nurse hears while he's still sitting up.", font=f("RedHatText-Medium.ttf", 40), fill=MOON)
th.save(f"{G}/thumbnail.png")

# 2. bed 2 MONITOR SILENT on the board beside its ward log
im, d = frame("11:38:07", "Bed 2's camera hangs. A second later it's a call.", "Board: raw/3-board-attack.mp4 at 29.5 s. Log: slog2 lines from raw/4b-restart.cast.")
put(im, grab(f"{R}/3-board-attack.mp4", 29.5, (0, 0, 1280, 376)), (40, 150, W - 40, 700))
cast = [json.loads(l) for l in open(f"{R}/4b-restart.cast")][1:]
txt = re.sub(r"\x1b\[[0-9;]*m", "", "".join(e[2] for e in cast)).replace("\r", "")
lines = [re.sub(r"\s+(bedwatch|low|high\*)\s+0\s+", "  ", l).replace("Component ", "") for l in txt.splitlines() if l.startswith("11:38:")]
lines = [re.sub(r"\(pid \d+\) terminated by uncaught ", "terminated by ", l) for l in lines if "STOP" not in l and "watching camera" not in l]
logpanel(d, lines[:8], (90, 730, W - 60, H - 80), lit=[r"MONITOR SILENT", r"signal 9", r"eye up"], size=32)
save(im, "2-bed2-monitor-silent.png")

# 3. privacy pair
im, d = frame("11:25:11", "What the camera sees, and all the board gets", "Left: GMDCSA24 (MIT), Subject 3/Fall/18.mp4 at 2 s. Right: bed 3's tile, raw/1-board.mp4 at 11.0 s.")
put(im, grab("data/raw/gmdcsa24/Subject 3/Fall/18.mp4", 2.0), (40, 260, 880, 1060))
put(im, grab(f"{R}/1-board.mp4", 11.0, (414, 398, 826, 688)), (920, 260, W - 40, 1060))
d.text((40, 200), "The camera. Stays inside the eye process.", font=f("RedHatDisplay-Bold.ttf", 40), fill=DUSK)
d.text((920, 200), "The board. A posture and a figure.", font=f("RedHatDisplay-Bold.ttf", 40), fill=SODIUM)
save(im, "3-privacy-pair.png")

# 4. diagram of the processes (labelled as a diagram)
im, d = frame("diagram", "Who talks to whom, at what priority", "A diagram, drawn from system/slm/bedwatch.slm.xml and the files named in each box.")
def box(x, y, w, h, title, sub, col=HI, mono=26):
    d.rounded_rectangle((x, y, x + w, y + h), 14, fill=col, outline=DUSK, width=2)
    d.text((x + 22, y + 16), title, font=f("RedHatDisplay-Bold.ttf", 38), fill=MOON)
    yy = y + 66
    for s in sub.split("\n"): d.text((x + 22, yy), s, font=f("RedHatMono-Medium.ttf", mono), fill=MOON); yy += 34
def arrow(x0, y0, x1, y1, label):
    d.line((x0, y0, x1, y1), fill=SODIUM, width=5); d.polygon([(x1, y1), (x1 - 16, y1 - 10), (x1 - 16, y1 + 10)] if x1 > x0 else [(x1, y1), (x1 - 10, y1 - 16), (x1 + 10, y1 - 16)], fill=SODIUM)
    d.text(((x0 + x1) // 2 - 80, min(y0, y1) - 40), label, font=f("RedHatMono-Medium.ttf", 28), fill=SODIUM)
for i in range(4): box(60, 175 + i * 192, 420, 176, f"bw-eye {i + 1}", "22f, bw_eye_sealed_t\ncapture_camapi.cpp\neye_link_qnx.cpp")
box(700, 380, 440, 236, "bw-callmux", "70f/71f, uid 1201\ncallmux_qnx.cpp\nname_attach, _msg_info\ndeadline pulse per bed")
box(1300, 180, 440, 200, "bw-nursecall", "71/72/73f, uid 1200\nnursecall_resmgr.cpp\n/dev/nursecall/*")
box(1300, 480, 440, 200, "bw-contacts", "72f, uid 1204\n/dev/bw-contacts/1..4\n(stands in for GPIO)")
box(700, 780, 440, 160, "bw-board", "21r, uid 1203, QNX Screen\nboard_main.cpp")
box(1300, 780, 440, 230, "SLM + HAM", "bedwatch.slm.xml: start,\nrestart, uid, type, prio\nHAM: SIGKILL after 2\nmissed 1 s beats")
for i in range(4): d.line((480, 260 + i * 190, 700, 495), fill=SODIUM, width=4)
d.text((500, 190), "MsgSend reports", font=f("RedHatMono-Medium.ttf", 28), fill=SODIUM)
arrow(1140, 450, 1300, 290, "devctl"); arrow(1520, 380, 1520, 480, "")
d.text((1540, 405), "line writes", font=f("RedHatMono-Medium.ttf", 28), fill=SODIUM)
arrow(920, 780, 920, 616, ""); d.text((940, 650), "MsgSend:\nsnapshot, Clear\n(board uid only)", font=f("RedHatMono-Medium.ttf", 28), fill=SODIUM)
save(im, "4-diagram-processes.png")

# 5. the chain on a time axis: filmed under load vs a quiet guest
im, d = frame("11:38:07", "A hung camera, step by step", "slog2: evidence/guest/film-1210 (under load) and evidence/guest/quiet-guest-1210 (quiet).")
rows = [("Filmed: a login spinning 4 CPUs at FIFO 19", [(-1.0, "last report"), (0.0, "MONITOR SILENT, contact closed"), (8.372, "HAM SIGKILL (as the spinners end)"), (14.907, "new eye up, sealed")]),
        ("Quiet guest, same fault", [(-1.0, "last report"), (0.0, "MONITOR SILENT, contact closed"), (1.059, "HAM SIGKILL"), (1.796, "new eye up, sealed")])]
X0, X1, lo, hi = 160, W - 120, -1.0, 16.0; X = lambda s: X0 + (X1 - X0) * (s - lo) / (hi - lo)
for s in range(0, 17, 2):
    d.line((X(s), 230, X(s), 1050), fill=HI, width=2); d.text((X(s) - 16, 1058), f"{s} s", font=f("RedHatMono-Medium.ttf", 28), fill=DUSK)
d.text((X0, 1092), "0 = the aggregator's \"silent for 1000 ms\" line (slog2, ms resolution)", font=f("RedHatText-Regular.ttf", 30), fill=DUSK)
for r, (name, ev) in enumerate(rows):
    y = 270 + r * 400; d.text((X0, y - 60), name, font=f("RedHatDisplay-Bold.ttf", 38), fill=MOON)
    d.line((X(ev[0][0]), y + 40, X(ev[-1][0]), y + 40), fill=DUSK, width=6)
    for i, (t, lab) in enumerate(ev):   # stems first, so no stem crosses a label drawn later
        c = SODIUM if "SILENT" in lab else ICE
        d.ellipse((X(t) - 14, y + 26, X(t) + 14, y + 54), fill=c); d.line((X(t), y + 54, X(t), y + 80 + i * 66), fill=c, width=2)
    for i, (t, lab) in enumerate(ev):
        c = SODIUM if "SILENT" in lab else ICE; ly = y + 80 + i * 66
        lt = f"{t:+.2f} s  {lab}"; fo = f("RedHatText-Medium.ttf", 30)
        lx = X(t) + 12 if X(t) + 12 + d.textlength(lt, font=fo) < W - 30 else X(t) - 12 - d.textlength(lt, font=fo)
        bb = d.textbbox((lx, ly - 4), lt, font=fo); d.rectangle((bb[0] - 6, bb[1] - 4, bb[2] + 6, bb[3] + 4), fill=INDIGO)
        d.text((lx, ly - 4), lt, font=fo, fill=c)
save(im, "5-hung-camera-timeline.png")
# 6. the paused bed: its clock on the board, then the re-arm nobody pressed
im, d = frame("16:47:56", "Paused for care, with a clock. Then it re-arms itself.", "Board: raw/6-board-pause.mp4 at 22 s and 86 s. Log: slog2, evidence/guest/features-1210/pause-bed1.txt.")
put(im, grab(f"{R}/6-board-pause.mp4", 22.0, (0, 0, 840, 390)), (40, 200, W // 2 - 10, 650))
put(im, grab(f"{R}/6-board-pause.mp4", 86.0, (0, 0, 840, 390)), (W // 2 + 10, 200, W - 40, 650))
d.text((40, 150), "16:47:56  paused, re-arms in 0:57", font=f("RedHatMono-Medium.ttf", 34), fill=SODIUM)
d.text((W // 2 + 10, 150), "16:49:00  re-armed by itself, calling", font=f("RedHatMono-Medium.ttf", 34), fill=SODIUM)
pl = [l for l in open("evidence/guest/features-1210/pause-bed1.txt") if "bw_callmux" in l and re.search(r"bed 1 (paused|re-armed|-> OUT OF BED)", l)]
pl = [re.sub(r"^\w+ \d+ (\S+)\s+bw_callmux\.\d+\s+bedwatch\s+0\s+", r"\1  ", l.strip()) for l in pl]
pl = sorted(dict.fromkeys(pl), key=lambda l: l.split()[0])  # by time; same-ms lines keep the log order
logpanel(d, pl, (90, 730, W - 60, H - 80), lit=[r"re-armed"], size=30)
save(im, "6-paused-bed-rearms.png")

# 7. the pad race, drawn from the guest's bw-eval -R output (a chart, labelled as one)
src = "evidence/guest/features-1210/pad-race-qnx.txt"
im, d = frame("chart", "Pressure pad vs BedWatch, scored on the guest", "bw-eval -R on the guest: evidence/guest/features-1210/pad-race-qnx.txt. Pad = standing onset.")
d.text((60, 160), "Shorr 2012 (Ann Intern Med): 16 nursing units, 27,672 patients. More bed alarms, no fewer falls (risk ratio 1.09).", font=f("RedHatText-Regular.ttf", 30), fill=DUSK)
rows = [l.split() for l in open(src) if re.match(r"S\d-\w+-\d+\s+test\s", l)]
X0, X1, tmax = 420, W - 200, 10.0; X = lambda t: X0 + (X1 - X0) * t / tmax
y = 300
for r in rows:
    clip, split, pad, bw, lead = r[0], r[1], float(r[2].rstrip("s")), float(r[3].rstrip("s")), r[4].rstrip("s")
    d.text((60, y), clip, font=f("RedHatMono-Medium.ttf", 34), fill=MOON if split == "test" else DUSK)
    if split == "test": d.text((300, y + 4), "test split", font=f("RedHatText-Medium.ttf", 26), fill=SODIUM)
    d.line((X0, y + 22, X1, y + 22), fill=HI, width=4)
    a, b = sorted((X(bw), X(pad)))
    d.rounded_rectangle((a, y + 10, b, y + 34), 10, fill=(120, 84, 40) if bw < pad else (70, 74, 120))
    d.ellipse((X(bw) - 14, y + 8, X(bw) + 14, y + 36), fill=SODIUM)
    d.rectangle((X(pad) - 4, y - 2, X(pad) + 4, y + 46), fill=MOON)
    d.text((max(X(bw), X(pad)) + 18, y + 2), lead + " s", font=f("RedHatMono-Medium.ttf", 30), fill=SODIUM if bw < pad else DUSK)
    y += 120
for k in range(0, 11, 2): d.text((X(k) - 10, y), str(k), font=f("RedHatMono-Medium.ttf", 28), fill=DUSK)
d.text((60, y), "seconds into the clip", font=f("RedHatText-Regular.ttf", 28), fill=DUSK)
summ = [l.strip() for l in open(src) if l.startswith("held-out clips, \"legs")]
yy = y + 50
for l in summ:
    d.text((60, yy), re.sub(r" \(min.*", "", l.replace(', "legs over the edge":', ', legs over the edge:').replace("held-out clips", "test-split clips")), font=f("RedHatDisplay-Bold.ttf", 36), fill=SODIUM if l.startswith("held") else MOON); yy += 52
save(im, "7-pad-race-chart.png")
# 8. the codelab: step 8's own output, a stalled reader killed by HAM and restarted by SLM on the same file camera
src = "docs/codelab/outputs/08-stall-reader.txt"
im, d = frame("23:40:21", "Codelab: a stalled camera reader, restarted in 74 ms", f"Codelab step 8 on the QNX 8.0 guest, 10 Dec 2026: {src}")
d.text((60, 160), "docs/codelab/: a recorded clip as a QNX file camera, a 160-line C reader, HAM + SLM restart. 11 steps.",
       font=f("RedHatText-Regular.ttf", 30), fill=DUSK)
raw = [l.rstrip() for l in open(src)]
def when(l):   # each kept line in clock order: camwatch lines, the slog2 line, and the SIGSTOP line (whole second)
    m = re.search(r"(\d\d:\d\d:\d\d(\.\d+)?)", l); return m.group(1) if m else ""
lines = [l for l in raw if l.startswith("reader is pid")]
lines += [re.sub(r"^Dec 10 (\S+)\s+slm\.\d+\s+\S+\s+0\s+slm: Component ", r"\1 slm: ", l).replace(" terminated by uncaught ", " killed by ")
          for l in raw if l.startswith("Dec 10 ") and "slm." in l]
lines += [re.sub(r" ts=\d+ us", "", l).replace(" 640x360", "") for l in raw if re.match(r"23:40:\d\d\.\d+ camwatch", l)]
lines = sorted(lines, key=when)
logpanel(d, lines, (90, 260, W - 60, H - 180), lit=[r"SIGSTOP", r"signal 9", r"frame 0 "], size=30)
d.text((60, H - 140), "Last frame 18.843 · SIGSTOP 19 · HAM's SIGKILL 21.276 · new reader 21.278 · its first frame 21.350",
       font=f("RedHatDisplay-Bold.ttf", 36), fill=SODIUM)
save(im, "8-codelab-stalled-reader.png")
print("gallery written")
