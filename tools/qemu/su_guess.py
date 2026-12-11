#!/usr/bin/env python3
# Run on the target as the de-privileged login (qnxuser): try `su root -c id`
# through a real pty with each guessable password and print what su answers.
# Before qsti_close_doors.sh, "root" gives uid=0; after it, every line must be
# "su: Authentication error". (A </dev/null test only proves an empty password fails.)
import os, pty, select, sys, time
pws = sys.argv[1:] or ["root", "qnxuser", "qnx", "password", ""]
for pw in pws:
    pid, fd = pty.fork()
    if pid == 0:
        os.execvp("su", ["su", "root", "-c", "id"])
    out, sent, t0 = b"", False, time.time()
    while time.time() - t0 < 8:
        r, _, _ = select.select([fd], [], [], 0.3)
        if r:
            try:
                b = os.read(fd, 1024)
            except OSError:
                break
            if not b:
                break
            out += b
        if not sent and b"assword" in out:
            os.write(fd, pw.encode() + b"\n"); sent = True
    os.waitpid(pid, 0)
    ans = [l for l in out.decode(errors="replace").splitlines() if l.strip() and "assword" not in l]
    print("%-10r %s" % (pw, " | ".join(ans) or "(no answer)"))
