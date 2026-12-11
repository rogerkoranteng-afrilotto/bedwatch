#!/usr/bin/env python3
"""Film one QEMU VM's own display over VNC (no desktop capture, so it is safe next to other VMs).
Minimal RFB 3.8 client, raw encoding, no auth (QEMU -vnc 127.0.0.1:N without a password).
   vncrec.py <port> <seconds> <out.mp4> [fps]       e.g. vncrec.py 5942 60 raw/board.mp4 10
   vncrec.py <port> png <out.png>                    one still
Writes <out>.times.txt: UTC wall-clock time of the first and last frame, so every clip is dated."""
import socket, struct, sys, threading, time, subprocess, datetime, os

def rx(s, n):
    b = bytearray()
    while len(b) < n:
        c = s.recv(n - len(b))
        if not c: raise EOFError("vnc closed")
        b += c
    return bytes(b)

class Vnc:
    def __init__(self, port):
        s = self.s = socket.create_connection(("127.0.0.1", port))
        rx(s, 12); s.sendall(b"RFB 003.008\n")
        n = rx(s, 1)[0]; types = rx(s, n)
        if 1 not in types: raise SystemExit("VNC wants auth: %r" % types)
        s.sendall(b"\x01"); assert struct.unpack(">I", rx(s, 4))[0] == 0
        s.sendall(b"\x01")
        self.w, self.h = struct.unpack(">HH", rx(s, 4)); rx(s, 16)
        rx(s, struct.unpack(">I", rx(s, 4))[0])
        # 32 bpp, depth 24, little endian, true colour, B,G,R,X in memory
        s.sendall(struct.pack(">B3xBBBBHHHBBB3x", 0, 32, 24, 0, 1, 255, 255, 255, 16, 8, 0))
        s.sendall(struct.pack(">BxHii", 2, 2, 0, -223))
        self.fb = bytearray(self.w * self.h * 4); self.lock = threading.Lock(); self.frames = 0
        self.request(False)

    def request(self, inc):
        self.s.sendall(struct.pack(">BBHHHH", 3, 1 if inc else 0, 0, 0, self.w, self.h))

    def pump(self):
        s = self.s
        while True:
            t = rx(s, 1)[0]
            if t == 0:
                nr = struct.unpack(">xH", rx(s, 3))[0]
                for _ in range(nr):
                    x, y, w, h, enc = struct.unpack(">HHHHi", rx(s, 12))
                    if enc == 0:
                        data = rx(s, w * h * 4)
                        with self.lock:
                            for r in range(h):
                                o = ((y + r) * self.w + x) * 4
                                self.fb[o:o + w * 4] = data[r * w * 4:(r + 1) * w * 4]
                    elif enc == -223:
                        with self.lock:
                            self.w, self.h = w, h; self.fb = bytearray(w * h * 4)
                self.frames += 1
                self.request(True)
            elif t == 1:
                _, n = struct.unpack(">xHH", rx(s, 5)); rx(s, n * 6)
            elif t == 2: pass
            elif t == 3: rx(s, struct.unpack(">3xI", rx(s, 7))[0])
            else: raise SystemExit("unknown RFB msg %d" % t)

FFMPEG = os.environ.get("BW_FFMPEG", "/usr/bin/ffmpeg")   # needs h264_nvenc

def utc(): return datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%S.%fZ")

def main():
    port = int(sys.argv[1]); v = Vnc(port)
    threading.Thread(target=v.pump, daemon=True).start()
    if sys.argv[2] == "png":
        time.sleep(1.5)
        with v.lock: fb, w, h = bytes(v.fb), v.w, v.h
        subprocess.run([FFMPEG, "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "bgr0", "-s", f"{w}x{h}",
                        "-i", "-", sys.argv[3]], input=fb, check=True)
        open(sys.argv[3] + ".times.txt", "w").write(f"still {utc()} {w}x{h}\n"); return
    secs, out = float(sys.argv[2]), sys.argv[3]; fps = int(sys.argv[4]) if len(sys.argv) > 4 else 10
    time.sleep(1.0)
    w, h = v.w, v.h
    ff = subprocess.Popen([FFMPEG, "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "bgr0", "-s", f"{w}x{h}",
                           "-r", str(fps), "-i", "-", "-c:v", "h264_nvenc", "-preset", "p7", "-cq", "16",
                           "-pix_fmt", "yuv420p", out], stdin=subprocess.PIPE)
    t0 = time.monotonic(); start = utc(); n = 0
    while time.monotonic() - t0 < secs:
        with v.lock:
            fb = bytes(v.fb) if (v.w, v.h) == (w, h) else None
        if fb: ff.stdin.write(fb); n += 1
        nxt = t0 + n / fps
        time.sleep(max(0, nxt - time.monotonic()))
    ff.stdin.close(); ff.wait()
    open(out + ".times.txt", "w").write(f"start {start}\nend   {utc()}\nframes {n} at {fps} fps, {w}x{h}, vnc updates {v.frames}\n")

if __name__ == "__main__": main()
