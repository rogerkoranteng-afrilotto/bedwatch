#!/usr/bin/python3
"""Render an asciinema v2 cast recorded by termrec.py to a 1920x1080 video.
Nothing is invented: text and order come from the cast. Long idle gaps (waiting on the VM)
are shortened to --maxgap seconds; the cast's own wall-clock start is printed in the title bar.
   castvideo.py in.cast out.mp4 [--maxgap 1.0] [--hold 2.5] [--until T] [--title "..."] [--font F]
--ward draws it in BedWatch's own colours with a header (--kicker, --line). --seg FROM:TO:SPEED[hHOLD][:CAPTION] (repeatable)
plays only those stretches of the cast, each at a constant speed-up shown in a badge; between them the screen still
takes in every line (so what's on it is the real scrollback) and the next stretch opens on a "N s cut" banner.
--lit RE boxes matching lines in amber."""
import argparse, json, re, subprocess, datetime, os
from PIL import Image, ImageDraw, ImageFont

ap = argparse.ArgumentParser()
ap.add_argument("cast"); ap.add_argument("out")
ap.add_argument("--maxgap", type=float, default=1.0); ap.add_argument("--hold", type=float, default=2.5)
ap.add_argument("--until", type=float, default=1e9); ap.add_argument("--title", default="")
ap.add_argument("--font", default=os.path.join(os.path.dirname(__file__), "../../assets/fonts/RedHatMono-Medium.ttf"))
ap.add_argument("--size", type=int, default=25); ap.add_argument("--fps", type=int, default=30)
ap.add_argument("--ward", action="store_true"); ap.add_argument("--kicker", default=""); ap.add_argument("--line", default="")
ap.add_argument("--seg", action="append", default=[]); ap.add_argument("--lit", action="append", default=[])
a = ap.parse_args()

W, H = 1920, 1080
BG, PANEL, FG, DIM = (24, 20, 30), (33, 28, 40), (226, 222, 230), (140, 132, 150)
font = ImageFont.truetype(a.font, a.size); bold = font
cw = font.getbbox("M")[2]; lh = int(a.size * 1.42)
X0, Y0 = 70, 150; cols = (W - 2 * X0) // cw; rows = (H - Y0 - 60) // lh
if a.ward:   # BedWatch: indigo night, moon text, sodium amber for commands and proof lines (as wardlog.py)
    INDIGO, INDIGO_HI, MOON, DUSK, SODIUM, NIGHT = (22, 24, 52), (34, 37, 78), (226, 228, 246), (132, 138, 184), (255, 176, 64), (14, 15, 34)
    BG, PANEL, FG, DIM = INDIGO, INDIGO_HI, MOON, DUSK
    FD = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../assets/fonts")
    kickf = ImageFont.truetype(os.path.join(FD, "RedHatDisplay-Black.ttf"), 34)
    capf = ImageFont.truetype(os.path.join(FD, "RedHatText-Medium.ttf"), 40)
    smallf = ImageFont.truetype(os.path.join(FD, "RedHatMono-Medium.ttf"), 28)
    X0, Y0 = 90, 210; cols = (W - X0 - 90) // cw; rows = (H - Y0 - 40) // lh
lit = [re.compile(k) for k in a.lit]
state = {"speed": 1.0, "cap": a.line, "banner": "", "banner_until": -1.0}

def x256(n):
    if n < 16: return [(0,0,0),(205,0,0),(0,205,0),(205,205,0),(0,0,238),(205,0,205),(0,205,205),(229,229,229)][n % 8]
    if n >= 232: v = 8 + (n - 232) * 10; return (v, v, v)
    n -= 16; s = [0, 95, 135, 175, 215, 255]; return (s[n // 36], s[(n // 6) % 6], s[n % 6])

lines = f = None
hdr, *ev = [json.loads(l) for l in open(a.cast)]
ev = [e for e in ev if e[0] <= a.until]
start = datetime.datetime.fromtimestamp(hdr["timestamp"], datetime.timezone.utc).strftime("%Y-%m-%d %H:%M:%S UTC")

# screen model: list of lines, each a list of (text, colour)
screen = [[]]; cont = [False]   # cont: the line is a wrap of the one above
HOME = os.path.expanduser("~") + "/"
def feed(s):
    if a.ward: s = s.replace(HOME, "~/")   # home dir shown as ~, as docs/codelab/run_all.sh prints it
    col = FG
    for tok in re.split(r"(\x1b\[[0-9;]*m)", s):
        if tok.startswith("\x1b["):
            codes = tok[2:-1].split(";")
            col = x256(int(codes[codes.index("5") + 1])) if "38" in codes else FG
            if a.ward and col != FG: col = SODIUM
            continue
        for ch in tok.replace("\r", "").expandtabs(8):
            if ch == "\n": screen.append([]); cont.append(False); continue
            if sum(len(t) for t, _ in screen[-1]) >= cols: screen.append([]); cont.append(True)
            if screen[-1] and screen[-1][-1][1] == col: screen[-1][-1] = (screen[-1][-1][0] + ch, col)
            else: screen[-1].append((ch, col))
    return col

def draw_ward(now=0.0):
    im = Image.new("RGB", (W, H), BG); d = ImageDraw.Draw(im)
    d.rectangle((0, 0, W, 170), fill=NIGHT)
    d.text((90, 40), a.kicker.upper(), font=kickf, fill=SODIUM)
    d.text((90, 92), state["cap"], font=capf, fill=MOON)
    sp = state["speed"]; badge = "real time" if sp == 1 else f"{sp:g}x speed"
    bw = d.textlength(badge, font=smallf)
    d.rounded_rectangle((W - 90 - bw - 24, 36, W - 90, 84), 10, fill=SODIUM)
    d.text((W - 90 - bw - 12, 44), badge, font=smallf, fill=NIGHT)
    sub = "recorded " + start; d.text((W - 90 - d.textlength(sub, font=smallf), 100), sub, font=smallf, fill=DUSK)
    d.rounded_rectangle((50, 190, W - 50, H - 24), 16, fill=PANEL)
    first = len(screen) - len(screen[-rows:])
    def cmdline(i):   # a "$ " command, or a wrap of one
        while i > 0 and cont[i]: i -= 1
        return "".join(t for t, _ in screen[i]).startswith("$ ")
    for r, ln in enumerate(screen[-rows:]):
        y = Y0 + r * lh; text = "".join(t for t, _ in ln); is_cmd = cmdline(first + r)
        if text.strip() and any(l.search(text) for l in lit):
            d.rounded_rectangle((X0 - 12, y - 4, X0 + cw * len(text) + 12, y + lh - 2), 8, fill=SODIUM)
            d.text((X0, y), text, font=font, fill=NIGHT); continue
        x = X0
        for t, c in ln:
            d.text((x, y), t, font=font, fill=SODIUM if is_cmd else c); x += cw * len(t)
    if state["banner"] and now < state["banner_until"]:
        bt = state["banner"]; tw = d.textlength(bt, font=smallf)
        d.rounded_rectangle((W - 90 - tw - 24, H - 100, W - 90, H - 52), 10, fill=SODIUM)
        d.text((W - 90 - tw - 12, H - 92), bt, font=smallf, fill=NIGHT)
    return im.tobytes()

def draw(now=0.0):
    if a.ward: return draw_ward(now)
    im = Image.new("RGB", (W, H), BG); d = ImageDraw.Draw(im)
    d.rounded_rectangle((40, 40, W - 40, H - 30), 18, fill=PANEL)
    for i, c in enumerate([(232, 92, 92), (236, 190, 90), (120, 200, 140)]):
        d.ellipse((70 + i * 30, 70, 88 + i * 30, 88), fill=c)
    d.text((180, 66), a.title, font=font, fill=FG)
    tw = d.textlength("recorded " + start, font=font); d.text((W - 70 - tw, 66), "recorded " + start, font=font, fill=DIM)
    d.line((60, 118, W - 60, 118), fill=(55, 48, 64), width=2)
    vis = screen[-rows:]
    for r, ln in enumerate(vis):
        x = X0
        for t, c in ln:
            d.text((x, Y0 + r * lh), t, font=font, fill=c); x += cw * len(t)
    return im.tobytes()

ff = subprocess.Popen(["/usr/bin/ffmpeg", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{W}x{H}",
                       "-r", str(a.fps), "-i", "-", "-c:v", "h264_nvenc", "-preset", "p7", "-cq", "18", "-pix_fmt", "yuv420p", a.out],
                      stdin=subprocess.PIPE)
t_out, last_t, frame = 0.0, 0.0, draw()
nframes = 0
def advance(to):
    global nframes, frame
    while nframes < round(to * a.fps):
        if a.ward and state["banner"] and nframes == round(state["banner_until"] * a.fps): frame = draw(nframes / a.fps)
        ff.stdin.write(frame); nframes += 1
if not a.seg:
    for t, _, s in ev:
        gap = min(t - last_t, a.maxgap); last_t = t
        t_out += gap; advance(t_out)
        feed(s); frame = draw()
else:   # stretches at constant speed; lines between stretches still reach the screen, off camera
    segs = []
    for sg in a.seg:
        p = sg.split(":", 3); sp, _, hd = p[2].partition("h")   # SPEED or SPEEDhHOLD (hold the stretch's last screen)
        segs.append((float(p[0]), float(p[1]), float(sp), p[3] if len(p) > 3 else a.line, float(hd or 0)))
    i, prev_end = 0, None
    for k, (s0, s1, sp, capt, hd) in enumerate(segs):
        while i < len(ev) and ev[i][0] < s0: feed(ev[i][2]); i += 1
        state.update(speed=sp, cap=capt)
        if prev_end is not None and s0 - prev_end >= 0.5:
            cut = s0 - prev_end
            state.update(banner=(f"{cut / 60:.0f} min cut" if cut >= 90 else f"{cut:.0f} s cut"), banner_until=t_out + 2.2)
        else: state.update(banner="")
        frame = draw(t_out); last_t = s0
        while i < len(ev) and ev[i][0] <= s1:
            t = ev[i][0]; t_out += (t - last_t) / sp; last_t = t; advance(t_out)
            feed(ev[i][2]); frame = draw(t_out); i += 1
        t_out += (s1 - last_t) / sp + hd; advance(t_out); prev_end = s1
advance(t_out + a.hold)
ff.stdin.close(); ff.wait()
print(f"{a.out}: {nframes / a.fps:.1f} s")
