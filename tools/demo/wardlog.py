#!/usr/bin/python3
"""Turn a cast recorded by termrec.py into a "ward log" shot: only the lines that prove the beat,
in big type, newest on top, the proof line lit in sodium amber.
Nothing is invented: every line shown is a line of the cast, in the order it arrived. A line may be
shortened by --trim (regex -> replacement, e.g. dropping slog2's buffer and severity columns), and
idle gaps are capped at --maxgap. The clock in the corner is the guest-side wall time the line
arrived at (cast start + its offset), so the real timing stays visible.
   wardlog.py in.cast out.mp4 --kicker K --line "caption" --keep RE [--keep RE] [--lit RE] [--trim RE=>REPL]
              [--hold 3] [--maxgap 0.8] [--size 40] [--from T] [--until T]"""
import argparse, datetime, json, os, re, subprocess
from PIL import Image, ImageDraw, ImageFont

ap = argparse.ArgumentParser()
ap.add_argument("cast"); ap.add_argument("out")
ap.add_argument("--kicker", default="WARD LOG"); ap.add_argument("--where", default="ward 4 east"); ap.add_argument("--line", default="")
ap.add_argument("--keep", action="append", default=[]); ap.add_argument("--lit", action="append", default=[])
ap.add_argument("--trim", action="append", default=[])
ap.add_argument("--cmd", action="append", default=[], help="also show commands matching RE (as '$ cmd')")
ap.add_argument("--hold", type=float, default=3.0); ap.add_argument("--maxgap", type=float, default=0.8)
ap.add_argument("--mingap", type=float, default=0.45)
ap.add_argument("--size", type=int, default=40); ap.add_argument("--fps", type=int, default=30)
ap.add_argument("--from", dest="t_from", type=float, default=0.0); ap.add_argument("--until", type=float, default=1e9)
ap.add_argument("--outwho", default="", help="account to show for output lines (a host script that runs on the guest)")
a = ap.parse_args()

HERE = os.path.dirname(os.path.abspath(__file__)); FONTS = os.path.join(HERE, "../../assets/fonts")
W, H = 1920, 1080
INDIGO, INDIGO_HI, MOON, DUSK, SODIUM, NIGHT = (22, 24, 52), (34, 37, 78), (226, 228, 246), (132, 138, 184), (255, 176, 64), (14, 15, 34)
mono = ImageFont.truetype(os.path.join(FONTS, "RedHatMono-Medium.ttf"), a.size)
small = ImageFont.truetype(os.path.join(FONTS, "RedHatMono-Medium.ttf"), 28)
kick = ImageFont.truetype(os.path.join(FONTS, "RedHatDisplay-Black.ttf"), 34)
cap = ImageFont.truetype(os.path.join(FONTS, "RedHatText-Medium.ttf"), 40)
LH = int(a.size * 1.55); TOP = 230; ROWS = (H - TOP - 50) // LH

hdr, *ev = [json.loads(l) for l in open(a.cast)]
t0 = datetime.datetime.fromtimestamp(hdr["timestamp"], datetime.timezone.utc)
strip = lambda s: re.sub(r"\x1b\[[0-9;]*m", "", s)
keep = [re.compile(k) for k in a.keep]; lit = [re.compile(k) for k in a.lit]
cmds = [re.compile(k) for k in a.cmd]
trims = [(re.compile(t.split("=>")[0]), t.split("=>")[1] if "=>" in t else "") for t in a.trim]

# cast -> (t, who, text) per output line; who = the account of the command that printed it
lines, who, buf = [], "", ""
for t, _, s in ev:
    buf += s
    while "\n" in buf:
        ln, buf = buf.split("\n", 1); ln = strip(ln).rstrip("\r")
        m = re.match(r"(root@qnxqemu:~# |qnxuser@qnxqemu:~\$ |host:bedwatch\$ )(.*)", ln)
        if m:
            who = {"r": "root", "q": "login", "h": "host"}[m.group(1)[0]]
            if a.t_from <= t <= a.until and any(c.search(m.group(2)) for c in cmds):
                c = m.group(2).strip()
                for rx, rp in trims: c = rx.sub(rp, c)
                lines.append((t, who, "$ " + c, None))
            continue
        if ln.startswith("# ") or not ln.strip(): continue
        if a.t_from <= t <= a.until and any(k.search(ln) for k in keep):
            for rx, rp in trims: ln = rx.sub(rp, ln)
            lines.append((t, a.outwho or who, ln.strip(), any(l.search(ln) for l in lit)))

def frame(shown, clock):
    im = Image.new("RGB", (W, H), INDIGO); d = ImageDraw.Draw(im)
    d.rectangle((0, 0, W, 170), fill=NIGHT)
    d.text((90, 40), a.kicker.upper(), font=kick, fill=SODIUM)
    d.text((90, 92), a.line, font=cap, fill=MOON)
    ck = "ward clock " + clock.strftime("%H:%M:%S"); d.text((W - 90 - d.textlength(ck, font=small), 48), ck, font=small, fill=SODIUM)
    sub = a.where + ", " + t0.strftime("%d %b %Y"); d.text((W - 90 - d.textlength(sub, font=small), 92), sub, font=small, fill=DUSK)
    for r, (t, w, ln, hl) in enumerate(reversed(shown[-ROWS:])):   # newest on top
        y = TOP + r * LH; tw = d.textlength(ln, font=mono); x = max(W - 90 - tw, 250)
        if hl is None:   # a command: no box, sodium text
            d.text((x, y), ln, font=mono, fill=SODIUM); d.text((90, y + 8), w, font=small, fill=DUSK); continue
        if hl: d.rounded_rectangle((x - 18, y - 10, W - 72, y + a.size + 12), 10, fill=SODIUM)
        elif r == 0: d.rounded_rectangle((x - 18, y - 10, W - 72, y + a.size + 12), 10, fill=INDIGO_HI)
        d.text((x, y), ln, font=mono, fill=NIGHT if hl else (MOON if r < 4 else DUSK))
        d.text((90, y + 8), w, font=small, fill=DUSK)
    return im.tobytes()

ff = subprocess.Popen(["/usr/bin/ffmpeg", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{W}x{H}",
                       "-r", str(a.fps), "-i", "-", "-c:v", "h264_nvenc", "-preset", "p7", "-cq", "18", "-pix_fmt", "yuv420p", a.out],
                      stdin=subprocess.PIPE)
n, t_out, last = 0, 0.0, None
def advance(to, fr):
    global n
    while n < round(to * a.fps): ff.stdin.write(fr); n += 1
cur = frame([], t0 + datetime.timedelta(seconds=lines[0][0] if lines else 0))
advance(0.6, cur)
t_out = 0.6
for i, (t, w, ln, hl) in enumerate(lines):
    if last is not None: t_out += min(max(t - last, a.mingap), a.maxgap)
    last = t; advance(t_out, cur)
    cur = frame(lines[: i + 1], t0 + datetime.timedelta(seconds=t))
advance(t_out + a.hold, cur)
ff.stdin.close(); ff.wait()
print(f"{a.out}: {n / a.fps:.1f} s, {len(lines)} lines")
