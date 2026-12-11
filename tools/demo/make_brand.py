#!/usr/bin/python3
"""Write submission/brand/: the bedwatch mark (a bed in moon-white, a patient sitting up on its edge in sodium amber,
the same figure the board draws) on an indigo ward-clock tile, and the wordmark in Red Hat Display Black.
The wordmark is converted to SVG paths with fontTools, so the SVGs need no fonts. PNGs come from headless Chrome.
   tools/demo/make_brand.py     (from the repo root)"""
import os, subprocess
from PIL import Image
from fontTools.ttLib import TTFont
from fontTools.pens.svgPathPen import SVGPathPen

B = "submission/brand"; T = os.path.expanduser("~/ward-vm/assets"); os.makedirs(B, exist_ok=True); os.makedirs(T, exist_ok=True)
INDIGO, NIGHT, MOON, DUSK, SODIUM = "#161834", "#0e0f22", "#e2e4f6", "#848ab8", "#ffb040"

def text_path(s, font, size, x, y, fill):
    """One <path> per glyph, baseline at y, left edge at x; returns (svg, advance width)."""
    ft = TTFont(font); gs = ft.getGlyphSet(); cmap = ft.getBestCmap(); upm = ft["head"].unitsPerEm; k = size / upm
    out, pen_x = [], 0
    for ch in s:
        g = cmap[ord(ch)]; pen = SVGPathPen(gs); gs[g].draw(pen)
        out.append(f'<path transform="translate({x + pen_x * k:.2f} {y}) scale({k:.5f} {-k:.5f})" d="{pen.getCommands()}" fill="{fill}"/>')
        pen_x += ft["hmtx"][g][0]
    return "\n".join(out), pen_x * k

def mark(ox=0, oy=0, s=1.0):
    """The mark in a 1024 box: indigo tile, bed outline + pillow, the patient sitting up on the edge."""
    return f'''<g transform="translate({ox} {oy}) scale({s})">
  <rect x="0" y="0" width="1024" height="1024" rx="216" fill="{INDIGO}"/>
  <g transform="translate(18 -22)">
  <rect x="120" y="500" width="560" height="236" rx="48" fill="none" stroke="{MOON}" stroke-width="44"/>
  <rect x="178" y="556" width="132" height="78" rx="22" fill="{DUSK}"/>
  <circle cx="742" cy="300" r="80" fill="{SODIUM}"/>
  <path d="M742 420 V598 H860 V820" fill="none" stroke="{SODIUM}" stroke-width="60" stroke-linecap="round" stroke-linejoin="round"/>
  </g>
</g>'''

FONT = "assets/fonts/RedHatDisplay-Black.ttf"
svg = f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1024 1024" width="1024" height="1024">\n{mark()}\n</svg>\n'
open(f"{B}/logo.svg", "w").write(svg)

# horizontal lockup 1200x400: tile at left, "bed" moon-white + "watch" amber, one mono line under it
x0 = 360; bed, wb = text_path("bed", FONT, 150, x0, 222, MOON); watch, ww = text_path("watch", FONT, 150, x0 + wb, 222, SODIUM)
tag, _ = text_path("bed-exit calls on QNX 8.0", "assets/fonts/RedHatMono-Medium.ttf", 40, x0 + 6, 300, DUSK)
wide = f'''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1200 400" width="1200" height="400">
<rect width="1200" height="400" fill="{NIGHT}"/>
{mark(56, 56, 288 / 1024)}
{bed}
{watch}
{tag}
</svg>
'''
open(f"{B}/logo-wide.svg", "w").write(wide)

def shoot(svg_path, png, w, h):
    html = f"{T}/{os.path.basename(png)}.html"
    open(html, "w").write(f'<html><body style="margin:0;background:transparent"><img src="file://{os.path.abspath(svg_path)}" width="{w}" height="{h}" style="display:block"></body></html>')
    subprocess.run(["google-chrome", "--headless=new", "--no-sandbox", "--disable-gpu", "--hide-scrollbars", "--allow-file-access-from-files",
                    "--default-background-color=00000000", f"--window-size={w},{h + 400}", f"--screenshot={os.path.abspath(png)}", f"file://{html}"],
                   check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    im = Image.open(png); im.crop((0, 0, w, h)).save(png)   # headless window height includes some chrome: shoot tall, crop

shoot(f"{B}/logo.svg", f"{B}/logo-1024.png", 1024, 1024)
shoot(f"{B}/logo.svg", f"{B}/logo-512.png", 512, 512)
shoot(f"{B}/logo-wide.svg", f"{B}/logo-wide.png", 1200, 400)
shoot(f"{B}/logo.svg", f"{T}/logo-64.png", 64, 64)      # legibility check only, not shipped
print("brand written")
