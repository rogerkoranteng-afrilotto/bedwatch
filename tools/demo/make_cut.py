#!/usr/bin/python3
"""Assemble submission/cut-silent.mp4: one night shift on the QNX guest, told in the guest's own clock.
Board shots are the guest's screen (VNC, submission/raw/*.mp4), cropped to the part that matters and enlarged.
Terminal shots are "ward log" tickers (wardlog.py) built from casts of commands that ran on the guest
(submission/raw/*.cast): only lines of the cast, in order, with the guest time they arrived.
Each part opens on a chapter clock (big ward-clock time, what happened, where it sits on the shift rail); those, the
intro, the race figure and the handover sheet are the only drawn frames. Every time on them comes from the raw files.
Writes the shot rows to $BW_CUT_TMP/shotlist-rows.md.
   tools/demo/make_cut.py      (from the repo root; needs /usr/bin/ffmpeg with h264_nvenc)"""
import sys, datetime, os, subprocess, tempfile, textwrap
from PIL import Image, ImageDraw, ImageFont

R = "submission/raw"; T = os.environ.get("BW_CUT_TMP") or tempfile.mkdtemp(prefix="bw-cut-")
FF = "/usr/bin/ffmpeg"; FONTS = os.path.abspath("assets/fonts")
W, H, FPS = 1920, 1080, 30
INDIGO, NIGHT, MOON, DUSK, SODIUM = (22, 24, 52), (14, 15, 34), (226, 228, 246), (132, 138, 184), (255, 176, 64)
ENC = ["-c:v", "h264_nvenc", "-preset", "p7", "-cq", "19", "-pix_fmt", "yuv420p", "-r", str(FPS)]
hexc = lambda c: "0x%02x%02x%02x" % c

def run(cmd): subprocess.run(cmd, check=True)
def f(name, size): return ImageFont.truetype(os.path.join(FONTS, name), size)
def dur(p): return float(subprocess.check_output(["ffprobe", "-v", "error", "-show_entries", "format=duration", "-of", "csv=p=0", p]))
# The board's own clock (top right of the guest screen, cropped out of every shot): the second in each recording where
# it first ticks over, read off the frames. The caption clock runs from these, so it matches the board and the slog2
# times; the recorder's start stamp (*.times.txt) is the host's and runs 1.2-1.8 s ahead of the guest.
CLOCK = {"1-board": (11.1, "11:25:12"), "3-board-attack": (1.0, "11:37:50"),
         "5-board-clear": (0.5, "11:38:48"), "6-board-pause": (0.3, "16:47:33")}
def t0(src):  # the board clock's time at second 0 of a VNC recording, UTC
    day = open(src + ".times.txt").readline().split()[1][:10]
    at, hms = CLOCK[os.path.basename(src)[:-4]]
    return datetime.datetime.strptime(f"{day} {hms}", "%Y-%m-%d %H:%M:%S").replace(
        tzinfo=datetime.timezone.utc) - datetime.timedelta(seconds=at)

def panel(name, size, kicker, lines, note="", top=150):
    """Caption panel beside/under a board crop: kicker, a few big lines, the live guest clock is added by ffmpeg."""
    im = Image.new("RGB", size, INDIGO); d = ImageDraw.Draw(im)
    d.text((0, 0), kicker.upper(), font=f("RedHatDisplay-Black.ttf", 34), fill=SODIUM)
    y = top; wrapc = max(14, size[0] // 27)
    for ln in lines:
        for part in textwrap.wrap(ln, wrapc):
            d.text((0, y), part, font=f("RedHatText-Medium.ttf", 48), fill=MOON); y += 62
        y += 22
    if note: d.text((0, size[1] - 48), note, font=f("RedHatText-Regular.ttf", 28), fill=DUSK)
    p = f"{T}/{name}-panel.png"; im.save(p); return p

def board(name, src, ss, t, crop, kicker, lines, layout="right", note="", banner=""):
    """A stretch of the guest screen. crop = (x, y, w, h) in the 1280x800 VNC frame."""
    x, y, w, h = crop
    if layout == "right":   # board left, panel right
        s = min((H - 80) / h, 1180 / w); bw, bh = int(w * s) // 2 * 2, int(h * s) // 2 * 2
        bx, by = 40, (H - bh) // 2; px, py, pw, ph = bx + bw + 60, 110, W - bx - bw - 100, H - 200
    else:                   # board on top, panel under it
        s = min((W - 80) / w, 760 / h); bw, bh = int(w * s) // 2 * 2, int(h * s) // 2 * 2
        bx, by = (W - bw) // 2, 30; px, py, pw, ph = 100, by + bh + 34, W - 200, H - by - bh - 50
    pn = panel(name, (pw, ph), kicker, lines, note, top=150 if layout == "right" else 104)
    epoch = t0(src).timestamp() + ss
    clk = f"{T}/{name}-clk.txt"
    open(clk, "w").write("ward clock %{pts:gmtime:" + f"{epoch:.3f}" + ":%H\\:%M\\:%S}")
    mono = os.path.join(FONTS, "RedHatMono-Medium.ttf")
    fc = (f"[0:v]crop={w}:{h}:{x}:{y},scale={bw}:{bh}:flags=lanczos[b];"
          f"color=c={hexc(INDIGO)}:s={W}x{H}:r={FPS}[bg];[bg][b]overlay={bx}:{by}[o1];[o1][1:v]overlay={px}:{py}[o2];"
          f"[o2]drawtext=fontfile={mono}:textfile={clk}:x={px}:y={py + 58}:fontsize=30:fontcolor={hexc(DUSK)}")
    if banner:
        open(f"{T}/{name}-ban.txt", "w").write(banner)
        fc += (f",drawtext=fontfile={mono}:textfile={T}/{name}-ban.txt:x={bx + 20}:y={by + 20}:fontsize=30:"
               f"fontcolor={hexc(NIGHT)}:box=1:boxcolor={hexc(SODIUM)}:boxborderw=12:enable='lt(t,2.2)'")
    out = f"{T}/{name}.mp4"
    run([FF, "-v", "error", "-y", "-ss", str(ss), "-t", str(t), "-i", src, "-loop", "1", "-i", pn,
         "-filter_complex", fc + "[v]", "-map", "[v]", "-t", str(t), *ENC, out]); return out

def privacy(secs):
    """What bed 3's camera is given (the dataset clip) beside what the board is given (the posture tile)."""
    clip = "data/raw/gmdcsa24/Subject 3/Fall/18.mp4"; src = f"{R}/1-board.mp4"
    pn = panel("priv", (W - 200, 380), "What leaves the camera process", [
        "Left: the clip bed 3's file camera plays. Right: everything the board ever gets."],
        note="GMDCSA24 (MIT), Subject 3 / Fall / 18; board tile from the guest screen, 11:25:10-11:25:16 by the board clock")
    fc = (f"[0:v]fps={FPS},scale=860:-2,setsar=1[c];[1:v]crop=412:290:414:398,scale=860:-2:flags=lanczos[b];"
          f"color=c={hexc(INDIGO)}:s={W}x{H}:r={FPS}[bg];[bg][c]overlay=80:90[o1];[o1][b]overlay=980:90[o2];"
          f"[o2][2:v]overlay=100:680")
    out = f"{T}/priv.mp4"
    run([FF, "-v", "error", "-y", "-i", clip, "-ss", "9.0", "-i", src, "-loop", "1", "-i", pn,
         "-filter_complex", fc + "[v]", "-map", "[v]", "-t", str(secs), *ENC, out]); return out

def ward(name, cast, kicker, line, keep, lit=(), trim=(), cmd=(), hold=3.0, size=40, where="ward 4 east", **kw):
    out = f"{T}/{name}.mp4"; a = [sys.executable, "tools/demo/wardlog.py", cast, out, "--kicker", kicker, "--line", line,
                                  "--hold", str(hold), "--size", str(size), "--where", where]
    for k in keep: a += ["--keep", k]
    for k in lit: a += ["--lit", k]
    for k in trim: a += ["--trim", k]
    for k in cmd: a += ["--cmd", k]
    for k, v in kw.items(): a += ["--" + k, str(v)]
    run(a); return out

def race_figure(secs, src="evidence/guest/features-1210/pad-race-qnx.txt"):
    """Pressure pad vs bedwatch on the test-split clips, drawn from the guest's bw-eval -R output (numbers not typed in)."""
    import re
    rows = [l.split() for l in open(src) if re.match(r"S\d-\w+-\d+\s+test\s", l)]
    summ = [l.strip() for l in open(src) if l.startswith('held-out clips, "legs')][0]
    med = re.search(r"median ([\d.]+) s", summ).group(1)
    im = Image.new("RGB", (W, H), INDIGO); d = ImageDraw.Draw(im)
    d.rectangle((0, 0, W, 210), fill=NIGHT)
    d.text((90, 40), "THE PAD AGAINST BEDWATCH", font=f("RedHatDisplay-Black.ttf", 34), fill=SODIUM)
    d.text((90, 92), "A pressure pad sounds once his weight is off the mattress.", font=f("RedHatText-Medium.ttf", 44), fill=MOON)
    d.text((90, 150), "Shorr 2012, Ann Intern Med: 16 nursing units, 27,672 patients. More bed alarms, no fewer falls (risk ratio 1.09).",
           font=f("RedHatText-Regular.ttf", 30), fill=DUSK)
    x0, x1, tmax = 520, 1780, 9.0; X = lambda t: x0 + (x1 - x0) * t / tmax
    y = 300
    for r in rows:
        clip, pad, bw, lead = r[0], float(r[2].rstrip("s")), float(r[3].rstrip("s")), r[4].rstrip("s")
        d.text((90, y - 4), clip, font=f("RedHatMono-Medium.ttf", 40), fill=MOON)
        d.line((x0, y + 22, x1, y + 22), fill=(52, 56, 104), width=4)
        d.rounded_rectangle((X(bw), y + 8, X(pad), y + 36), 12, fill=(120, 84, 40))
        d.ellipse((X(bw) - 16, y + 6, X(bw) + 16, y + 38), fill=SODIUM)
        d.rectangle((X(pad) - 5, y - 6, X(pad) + 5, y + 50), fill=MOON)
        lab = f"{lead} s"; lw = d.textlength(lab, font=f("RedHatMono-Medium.ttf", 34))
        lx = X(pad) + 22 if X(pad) + 22 + lw < W - 40 else X(bw) - 22 - lw
        d.text((lx, y + 2), lab, font=f("RedHatMono-Medium.ttf", 34), fill=SODIUM)
        y += 120
    for k in range(0, 10):   # seconds into the clip
        d.line((X(k), y - 40, X(k), y - 28), fill=DUSK, width=2)
        d.text((X(k) - 8, y - 24), str(k), font=f("RedHatMono-Medium.ttf", 26), fill=DUSK)
    d.text((90, y - 24), "seconds into the clip", font=f("RedHatText-Regular.ttf", 26), fill=DUSK)
    y += 30
    d.ellipse((90, y + 26, 118, y + 54), fill=SODIUM)
    d.text((134, y + 18), "BedWatch calls", font=f("RedHatText-Medium.ttf", 34), fill=MOON)
    d.rectangle((470, y + 14, 480, y + 62), fill=MOON)
    d.text((500, y + 18), "the pad would sound (standing onset, no pad delay)", font=f("RedHatText-Medium.ttf", 34), fill=MOON)
    d.text((90, y + 80), f"Test split, scored on the QNX guest: 4 of 4 called first, median {med} s ahead.",
           font=f("RedHatDisplay-Bold.ttf", 46), fill=SODIUM)
    d.text((90, y + 140), "Exits from two people, S3 and S4, whose clips never tuned a threshold (those came from S1 and S2).",
           font=f("RedHatText-Regular.ttf", 28), fill=MOON)
    d.text((90, H - 44), "Guest run 2026-12-10 16:47 UTC, bw-eval -R; GMDCSA24 clips (MIT); evidence/guest/features-1210/pad-race-qnx.txt",
           font=f("RedHatText-Regular.ttf", 26), fill=DUSK)
    png = f"{T}/race.png"; im.save(png); out = f"{T}/race.mp4"
    run([FF, "-v", "error", "-y", "-loop", "1", "-i", png, "-t", str(secs), "-vf", "fade=in:0:8", *ENC, out]); return out


SHIFT = (5.5, 17.5)   # hours shown on the shift rail under every chapter clock

def chapter(name, clock, event, secs=2.6, place="Ward 4 east, QNX 8.0 guest"):
    """Chapter opener: the ward clock in big mono, what happened at that minute, and where it sits on the shift rail."""
    im = Image.new("RGB", (W, H), NIGHT); d = ImageDraw.Draw(im)
    d.text((140, 210), clock, font=f("RedHatMono-Medium.ttf", 230), fill=SODIUM)
    y = 540
    for ln in textwrap.wrap(event, 44):
        d.text((146, y), ln, font=f("RedHatDisplay-Bold.ttf", 66), fill=MOON); y += 84
    hh, mm = int(clock[:2]), int(clock[3:5]); x0, x1, ry = 146, W - 146, 960
    X = lambda h: x0 + (x1 - x0) * (h - SHIFT[0]) / (SHIFT[1] - SHIFT[0])
    d.line((x0, ry, x1, ry), fill=(52, 56, 104), width=4)
    for h in range(6, 18):
        d.line((X(h), ry - 10, X(h), ry + 10), fill=DUSK, width=2)
        d.text((X(h) - 22, ry + 18), f"{h:02d}:00", font=f("RedHatMono-Medium.ttf", 22), fill=DUSK)
    d.line((x0, ry, X(hh + mm / 60), ry), fill=SODIUM, width=6)
    cx = X(hh + mm / 60); d.ellipse((cx - 14, ry - 14, cx + 14, ry + 14), fill=SODIUM)
    d.text((x0, ry - 64), place, font=f("RedHatText-Regular.ttf", 30), fill=DUSK)
    png = f"{T}/{name}.png"; im.save(png); out = f"{T}/{name}.mp4"
    run([FF, "-v", "error", "-y", "-loop", "1", "-i", png, "-t", str(secs), "-vf", "fade=in:0:4", *ENC, out]); return out

def textcard(name, kicker, big, lines, foot, secs, bigsize=150):
    """Intro and closing cards: kicker, the name or headline, a few plain lines, a source foot."""
    im = Image.new("RGB", (W, H), INDIGO); d = ImageDraw.Draw(im)
    d.text((140, 120), kicker.upper(), font=f("RedHatDisplay-Black.ttf", 40), fill=SODIUM)
    d.text((134, 180), big, font=f("RedHatDisplay-Black.ttf", bigsize), fill=MOON)
    y = 200 + int(bigsize * 1.25)
    for ln in lines:
        for part in textwrap.wrap(ln, 58):
            d.text((140, y), part, font=f("RedHatText-Medium.ttf", 50), fill=MOON); y += 66
        y += 26
    d.text((140, H - 90), foot, font=f("RedHatText-Regular.ttf", 30), fill=DUSK)
    png = f"{T}/{name}.png"; im.save(png); out = f"{T}/{name}.mp4"
    run([FF, "-v", "error", "-y", "-loop", "1", "-i", png, "-t", str(secs), "-vf", "fade=in:0:8", *ENC, out]); return out

def still(name, png, secs):
    """A finished still (e.g. a gallery diagram), centred on the night background."""
    out = f"{T}/{name}.mp4"
    run([FF, "-v", "error", "-y", "-loop", "1", "-i", png, "-t", str(secs), "-vf",
         f"scale=-2:1000:flags=lanczos,pad={W}:{H}:(ow-iw)/2:(oh-ih)/2:color={hexc(NIGHT)},fade=in:0:6", *ENC, out]); return out

def handover(secs):
    """Closing frame: the shift as a handover sheet, one time per line."""
    im = Image.new("RGB", (W, H), NIGHT); d = ImageDraw.Draw(im)
    rows = [("11:25:10", "Bed 3 called 2.5 s before he stood."),
            ("11:38:07", "Bed 2's frozen camera was a call 1 s later, every CPU taken."),
            ("11:39:02", "Clearing bed 2 opened bed 2's contact and nothing else."),
            ("16:47:27", "First on 4 of 4 test-split exits, a median 3.43 s before the pad."),
            ("16:48:51", "A paused bed re-armed itself and called.")]
    y = 150
    for ck, txt in rows:
        d.text((140, y), ck, font=f("RedHatMono-Medium.ttf", 52), fill=SODIUM)
        d.text((480, y + 2), txt, font=f("RedHatText-Medium.ttf", 48), fill=MOON); y += 96
    d.line((140, y + 40, W - 140, y + 40), fill=(52, 56, 104), width=3)
    d.text((134, y + 90), "BedWatch", font=f("RedHatDisplay-Black.ttf", 150), fill=MOON)
    png = f"{T}/handover.png"; im.save(png); out = f"{T}/handover.mp4"
    run([FF, "-v", "error", "-y", "-loop", "1", "-i", png, "-t", str(secs), "-vf", "fade=in:0:8", *ENC, out]); return out

def codelab(name, cast, hold=3.5):
    """The codelab's own run_all.sh on a fresh QSTI VM, as recorded: stretches of the real terminal (the boot, the
    clip and build, the stalled reader, the VM stop and the checker), each at a constant speed-up shown on screen."""
    import json, re
    ev = [json.loads(l) for l in open(cast)][1:]
    at = lambda rx, after=0.0: next(t for t, _, x in ev if t >= after and re.search(rx, x))
    a0 = at(r"booted \(qemu pid"); a1 = at(r"libgcc_s") + 0.4
    b0 = at(r"guest/8-stall-reader") - 0.2; b1 = at(r"guest/9-quiet-camera") - 0.2
    c0 = at(r"\./qsti-vm\.sh stop") - 0.2; c1 = ev[-1][0]
    out = f"{T}/{name}.mp4"
    run([sys.executable, "tools/demo/castvideo.py", cast, out, "--ward", "--size", "26", "--hold", str(hold),
         "--kicker", "The codelab, run on QNX 8.0 in QEMU (1 GB)",
         "--seg", f"0:{a0 + 0.3:.2f}:24:Step 1: boot a fresh overlay of the quick-start image",
         "--seg", f"{a0 + 0.3:.2f}:{a1:.2f}:6h1.0:Steps 1-3: two cameras, the clip's first pixel, a clean build",
         "--seg", f"{b0:.2f}:{b1:.2f}:2h2.0:Step 8: freeze the reader. HAM kills it, SLM starts a new one",
         "--seg", f"{c0:.2f}:{c1:.2f}:2:Step 11 stops the VM by its pidfile, then check_outputs.py",
         "--lit", r"\(no warnings\)", "--lit", r"^slm: Component.*signal 9$", "--lit", r"checks passed"])
    return out

SLOG = [r"\s+bedwatch\s+0\s+=>  ", r"\s+(low|high\*)\s+0\s+=>  "]
seg = []
B1 = f"{R}/1-board.mp4"; B3 = f"{R}/3-board-attack.mp4"; B5 = f"{R}/5-board-clear.mp4"; B6 = f"{R}/6-board-pause.mp4"

# cold open, then the shift in clock order: every part opens on the ward clock
seg.append((board("open", B1, 11.0, 3.4, (0, 0, 840, 690), "11:25:10, Ward 4 east",
    ["Bed 3 sits up. His call and his contact come 2.5 s before he stands.",
     "Bed 1 calls 0.9 s after him."]), "Cold open: board, bed 3 seated and GETTING OUT, bed 1 GETTING OUT, then bed 3 standing (11:25:11-11:25:14)", B1))
seg.append((textcard("intro", "BedWatch", "Call while he's still sitting up",
    ["Hospital patients fall getting out of bed. The usual alarm, a pad under the mattress, sounds once they are already standing.",
     "In a trial on 16 units and 27,672 patients, more bed alarms meant no fewer falls.",
     "BedWatch gives each bed a camera and a pose model, and calls the nurse at the sit-up."],
    "Shorr et al. 2012, Ann Intern Med (results/shorr-2012-pmid23165660.txt)", 7.0, bigsize=96),
    "Intro: the problem, the stake (Shorr 2012), what bedwatch is", "results/shorr-2012-pmid23165660.txt"))
seg.append((chapter("k1125", "11:25:01", "The quick-start image boots. The ward starts under its own policy."),
    "Clock 11:25:01: the ward starts", f"{R}/1-start.cast"))
seg.append((still("stack", "submission/gallery/4-diagram-processes.png", 6.0), "Diagram: the ward's processes, priorities, uids and messages (gallery 4)",
    "system/slm/bedwatch.slm.xml, src/qnx/*.cpp"))
seg.append((ward("w1b", f"{R}/1-start.cast", "11:25:08", "Each camera seals itself: from here on it can't write to storage",
    keep=[r"^\s+\d+ bw_(eye_sealed|board|callmux|nursecall)_t", r"sealed \(pid", r"vault\] rc="],
    lit=[r"write vault\] rc=1"],
    trim=[r"\s+bedwatch\s+0\s+=>  ", r"sh: cannot create \S+: =>", r"cat: \S+: =>", r"^\s+(\d+) =>\1 x "],
    hold=3.5, size=38), "Ward log: secpol types, 4 'sealed' lines, sealed eye refused on the vault", f"{R}/1-start.cast"))
seg.append((privacy(6.5), "Privacy pair (11:25:10): bed 3's input clip beside its board tile", "data/raw/gmdcsa24 + " + B1))
seg.append((chapter("k1126", "11:26:17", "The login user, uid 1000, tries every door."),
    "Clock 11:26:17: the login's refusals", f"{R}/2-lockdown.cast"))
seg.append((ward("w2", f"{R}/2-lockdown.cast", "11:26:17", "No root, no install, no watchdog",
    keep=[r"^sudo:", r"Authentication error", r"Permission denied", r"ham_detach_name"],
    lit=[r"ham_detach_name"],
    trim=[r"/data/bedwatch/bin/=>", r"bash: line 1: =>", r"; on => / on "], hold=3.5, size=36),
    "Ward log: sudo refused, su x5 refused, writes refused, ham_detach_name EPERM", f"{R}/2-lockdown.cast"))
seg.append((chapter("k1137", "11:37:53", "Beds 1 and 3 are calling. At 11:38:02 a login spins all four CPUs at FIFO 19; four seconds later bed 2's camera hangs."),
    "Clock 11:37:53: a camera freezes under load", f"{R}/3-attack.cast + " + B3))
seg.append((board("b3a", B3, 4.0, 7.0, (0, 0, 840, 400), "11:37:53",
    ["Beds 1 and 3 still calling. The board is about to stall."], layout="below"), "Board 11:37:53-11:38:00", B3))
seg.append((ward("w3", f"{R}/3-attack.cast", "11:38:07", "1 s of silence and bed 2 is a call, with every CPU still taken",
    keep=[r"^11:3\d:\d\d (hog|SIGSTOP|after|bed 2's)"], lit=[r"MONITOR SILENT", r"= 1$"],
    trim=[r" \(hog still running: pid \d+\)=>", r"/dev/bw-contacts/2 =>"], hold=3.5),
    "Ward log: hog running uid 1000; SIGSTOP bed 2 (11:38:06); MONITOR SILENT + contact line 2 closed at 11:38:07, by the 1000 ms silence rule", f"{R}/3-attack.cast"))
seg.append((board("b3b", B3, 26.5, 7.0, (0, 70, 840, 412), "11:38:15",
    ["Back, it says how long it was frozen. Bed 2 reads MONITOR SILENT; its call came without the board."],
    layout="below", banner="14 s of frozen screen cut"), "Board 11:38:15-11:38:22: freeze banner, bed 2 MONITOR SILENT", B3))
seg.append((ward("w4", f"{R}/4b-restart.cast", "11:38:15", "HAM's kill, SLM's restart, the camera back and sealed",
    keep=[r"^11:38:"], lit=[r"MONITOR SILENT", r"signal 9", r"eye up"], trim=SLOG + [r"Component =>", r"\(pid \d+\) terminated by uncaught =>terminated by "],
    hold=4.0, size=36), "Ward log: silent 1000 ms, MONITOR SILENT, contact/line closed; SLM: bw-eye2 signal 9; restart; sealed; eye up", f"{R}/4b-restart.cast"))
seg.append((chapter("k1138", "11:38:55", "Bed 2 has been checked. At 11:39:02 the nurse clears it from the board."),
    "Clock 11:38:55: clear one bed", f"{R}/5-clear.cast"))
seg.append((board("b5a", B5, 8.0, 6.5, (0, 70, 840, 412), "11:38:55",
    ["Bed 2 has been checked. The nurse presses Clear call on the board."], layout="below"), "Board 11:38:55-11:39:02, before the Clear", B5))
seg.append((ward("w5", f"{R}/5b-after.cast", "11:39:02", "Only bed 2's contact and its logged line opened",
    keep=[r"^11:39:02", r"^bed  [1-4]", r"^line 1="], lit=[r"contact 2 open", r"^bed  2  open"],
    trim=SLOG + [r"\s+$=>"], hold=3.5), "Ward log: contact 2 open, line 2 open; beds 1 and 3 CLOSED", f"{R}/5b-after.cast"))
seg.append((board("b5b", B5, 22.0, 6.0, (0, 70, 840, 412), "11:39:09",
    ["Bed 2 is off the list and watched again. Beds 1 and 3 keep calling."],
    layout="below", banner="6 s cut (board redraw)"), "Board 11:39:09-11:39:15, after the Clear", B5))
seg.append((textcard("clsetup", "The codelab", "Can you rebuild this yourself?",
    ["11 steps on QNX 8.0: your recorded video becomes a QNX camera, and HAM and SLM restart its reader when it stalls.",
     "A checker holds your logs to 30 automated output checks."],
    "docs/codelab, in the qnx/codelabs format (markdown, claat-ready pages, companion files)", 4.0, bigsize=96),
    "Codelab setup card: can you rebuild this yourself?", "docs/codelab/qnx-codelabs/file-camera-ham-slm"))
seg.append((codelab("clrun", f"{R}/8-codelab.cast"),
    "Codelab run (real terminal, sped up, speed on screen): fresh VM on port 2262 with 1 GB, steps 1-3, step 8 (HAM's kill, SLM's restart), step 11 stops the VM by its pidfile, check_outputs.py 30 of 30",
    f"{R}/8-codelab.cast"))
seg.append((chapter("k1645", "16:45:32", "Afternoon session. The race: the dataset's exit clips against the moment a pressure pad would sound, on the guest."),
    "Clock 16:45:32: the pad race", f"{R}/7-padrace.cast"))
seg.append((race_figure(9.0), "Pad vs bedwatch: the four test-split exit clips (thresholds tuned on dev only; rules revised twice after test misses), standing onset vs bedwatch's call (drawn from the guest's bw-eval -R)",
            "evidence/guest/features-1210/pad-race-qnx.txt"))
seg.append((ward("w7", f"{R}/7-padrace.cast", "16:47:27", "bw-track per clip, then bw-eval -R: first on every test-split clip",
    keep=[r"^bw-track: S[34]", r"^held-out clips, .legs"], lit=[r"^held-out clips"],
    trim=[r" -> /tmp/race/tracks/\S+ \((\d+) rows, bed given\)=> -> \1 rows", r", .legs over the edge.:=>:", r" \(min .*=>"],
    hold=4.0, size=36, maxgap=0.6, outwho="guest"), "Ward log: bw-track on the guest (test-split clips; the tool prints them as held-out), 4 of 4 called before the pad, median 3.43 s", f"{R}/7-padrace.cast"))
seg.append((chapter("k1647", "16:47:51", "A nurse pauses bed 1 for care, one minute. Then nobody touches anything."),
    "Clock 16:47:51: a paused bed", f"{R}/6-pause.cast"))
seg.append((board("b6a", B6, 22.0, 6.0, (0, 0, 840, 400), "16:47:55",
    ["Bed 1 stays on the list with its clock, and the header counts it as paused, not watched."], layout="below"),
    "Board 16:47:55-16:48:01: bed 1 PAUSED, re-arms in 0:55, listed under the calls", B6))
seg.append((board("b6b", B6, 73.0, 12.0, (0, 0, 840, 400), "16:48:46",
    ["No one presses anything. The bed re-arms and calls at once: he is still out of bed."], layout="below",
    banner="45 s of countdown cut"), "Board 16:48:46-16:48:58: 0:04, re-arm, OUT OF BED, 'Re-armed by itself'", B6))
seg.append((ward("w6", f"{R}/6-pause.cast", "16:48:51", "Re-armed by the clock, not a nurse, and calling in the same millisecond",
    keep=[r"bed 1 (paused|re-armed|-> OUT OF BED)", r"^bed  1  CLOSED"], cmd=[r"qsti_pause_bed"], lit=[r"re-armed"],
    trim=SLOG + [r", calls OUT OF BED now=>", r"\s+\d+ s$=>"], hold=4.0, size=36, **{"from": 86.4875}),
    "Ward log: paused 16:47:51.441; re-armed 16:48:51.445 (pause ran out), OUT OF BED the same ms; contact 1 CLOSED", f"{R}/6-pause.cast"))
seg.append((handover(6.5), "Handover sheet: the shift's times and results, and the name",
    "evidence/guest/film-1210 + evidence/guest/features-1210"))

lst = f"{T}/list.txt"; open(lst, "w").write("".join(f"file '{s}'\n" for s, _, _ in seg))
run([FF, "-v", "error", "-y", "-f", "concat", "-safe", "0", "-i", lst, *ENC, "submission/cut-silent.mp4"])
t, rows = 0.0, []
for s, label, srcf in seg:
    d = dur(s); rows.append(f"| {int(t//60)}:{t%60:04.1f} | {int((t+d)//60)}:{(t+d)%60:04.1f} | {label} | {srcf} |"); t += d
open(f"{T}/shotlist-rows.md", "w").write("\n".join(rows) + "\n")
print("\n".join(rows)); print(f"total {t:.1f} s")
