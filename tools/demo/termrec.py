#!/usr/bin/env python3
"""Record a terminal session against the bedwatch QNX VM as an asciinema v2 cast.
Every command really runs on the guest (ward-login.sh = qnxuser, rsu.sh = root by key);
output lines are stamped with the time they arrived.
   termrec.py <steps.txt> <out.cast>
steps.txt, one per line:
   user: <cmd>     run as qnxuser (uid 1000) over ssh
   root: <cmd>     run as root over ssh (key)
   note: <text>    print "# text" (a comment on screen, nothing runs)
   bg-root: <cmd>  run as root in the background, not shown (e.g. a sampler started off camera)
   bg-user: <cmd>  run as qnxuser in the background, not shown (the attack's hog, while root's side runs)
   wait: <sec>     pause
   host: <cmd>     run on the build host (cwd = where termrec is started)
Env: BW_VM_PORT etc. as tools/qemu/vm/ward-env.sh."""
import json, os, subprocess, sys, time

here = os.path.dirname(os.path.abspath(__file__))
vm = os.path.join(here, "..", "qemu", "vm")
steps = [l.rstrip("\n") for l in open(sys.argv[1]) if l.strip() and not l.startswith("//")]
out = open(sys.argv[2], "w")
out.write(json.dumps({"version": 2, "width": 110, "height": 30, "timestamp": int(time.time()),
                      "env": {"TERM": "xterm-256color"}, "title": os.path.basename(sys.argv[2])}) + "\n")
t0 = time.monotonic()
def emit(s): out.write(json.dumps([round(time.monotonic() - t0, 3), "o", s]) + "\n"); out.flush()
for st in steps:
    kind, _, body = st.partition(":"); body = body.strip()
    if kind == "wait": time.sleep(float(body)); continue
    if kind == "note": emit("\x1b[38;5;180m# " + body + "\x1b[0m\r\n"); time.sleep(0.4); continue
    if kind in ("bg-root", "bg-user"):
        subprocess.Popen([os.path.join(vm, "rsu.sh" if kind == "bg-root" else "ward-login.sh"), body], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                         stdin=subprocess.DEVNULL); continue
    who = {"user": ("ward-login.sh", "qnxuser@qnxqemu:~$ "), "root": ("rsu.sh", "root@qnxqemu:~# "),
           "host": (None, "host:bedwatch$ ")}[kind]
    emit(("\x1b[1;38;5;150m" if kind == "host" else "\x1b[1;38;5;117m") + who[1] + "\x1b[0m" + body + "\r\n")
    argv = ["bash", "-c", body] if kind == "host" else [os.path.join(vm, who[0]), body]
    p = subprocess.Popen(argv, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                         stdin=subprocess.DEVNULL)
    for line in iter(p.stdout.readline, b""):
        emit(line.decode(errors="replace").rstrip("\r\n") + "\r\n")
    p.wait(); time.sleep(0.6)
emit(""); out.close()
