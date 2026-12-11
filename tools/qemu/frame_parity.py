#!/usr/bin/python3
"""Compare frames dumped on the target (probe/camdump.c, tightly packed B,G,R,A) with the host's
decode of the ORIGINAL clip (ffmpeg, same scale and fps as tools/make_mov.sh, bgra).
  tools/qemu/frame_parity.py <target.raw> <original.mp4> [640x360] [15]
For each target frame it finds the host frame with the smallest difference and prints the frame
index, the count of differing bytes and the max byte difference (0/0 = byte for byte equal)."""
import subprocess
import sys

import numpy as np

raw, clip = sys.argv[1], sys.argv[2]
size = sys.argv[3] if len(sys.argv) > 3 else "640x360"
fps = sys.argv[4] if len(sys.argv) > 4 else "15"
w, h = (int(v) for v in size.split("x"))
fb = w * h * 4
host = subprocess.run(["ffmpeg", "-v", "error", "-i", clip, "-an", "-vf", f"scale={w}:{h},fps={fps}",
                       "-f", "rawvideo", "-pix_fmt", "bgra", "-"], check=True, capture_output=True).stdout
H = np.frombuffer(host, np.uint8).reshape(-1, fb)
T = np.frombuffer(open(raw, "rb").read(), np.uint8).reshape(-1, fb)
print(f"host frames: {len(H)}, target frames: {len(T)}")
worst = 0
for i, t in enumerate(T):
    d = np.abs(H.astype(np.int16) - t.astype(np.int16))
    nz = (d != 0).sum(axis=1)
    j = int(nz.argmin())
    mx = int(d[j].max())
    worst = max(worst, mx)
    alpha = "alpha last (255)" if (t[3::4] == 255).all() else "alpha NOT last"
    print(f"target frame {i}: best host frame {j}, differing bytes {int(nz[j])}/{fb}, max diff {mx}, {alpha}")
sys.exit(0 if worst == 0 else 1)
