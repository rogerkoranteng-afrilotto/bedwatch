#!/usr/bin/env python3
"""Diff the per-bed call sequence of a QNX target run against a host run.

    tools/compare_calls.py TARGET_LOG HOST_LOG [--beds 4] [--until-silent]

Both logs carry bw-callmux lines "bed N -> CALL": the target's from slog2info
(evidence/guest/*/slog2*.txt), the host's from bw-ward (evidence/guest/*/host-*.log).
Calls are taken in log order. "settled" (call ended on its own) is kept in the
full sequence but dropped from the "calls" sequence, since a call that ends and
comes back is timing, not detection.

--until-silent stops each bed's sequence, in both logs, at its first MONITOR
SILENT. On the target that is starvation (host overload), not detection; on
the host it is the eye exiting at end of clip (bw-ward without -l). Neither
is a detection result. Without the flag both are compared as logged.

Per bed it prints both sequences and:
  SAME   - identical full sequence
  MATCH  - same calls in the same order and the same final call
  FAIL   - anything else
Exit status 0 if no bed FAILs.
"""
import argparse
import re
import sys

LINE = re.compile(r"bw[-_]callmux.*?\bbed (\d+) -> (.+?)\s*$")


def read(path, until_silent=False):
    seqs, stopped = {}, set()
    with open(path, errors="replace") as f:
        for line in f:
            m = LINE.search(line)
            if not m:
                continue
            bed, call = int(m.group(1)), m.group(2).strip()
            if bed in stopped:
                continue
            if until_silent and call == "MONITOR SILENT":
                stopped.add(bed)
                continue
            s = seqs.setdefault(bed, [])
            if not s or s[-1] != call:
                s.append(call)
    return seqs


def calls_only(seq):
    out = []
    for c in seq:
        if c != "settled" and (not out or out[-1] != c):
            out.append(c)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("target")
    ap.add_argument("host")
    ap.add_argument("--beds", type=int, default=4)
    ap.add_argument("--until-silent", action="store_true")
    a = ap.parse_args()
    tgt = read(a.target, a.until_silent)
    host = read(a.host, a.until_silent)
    fails = 0
    print(f"target: {a.target}\nhost:   {a.host}\n")
    for bed in range(1, a.beds + 1):
        t, h = tgt.get(bed, []), host.get(bed, [])
        tc, hc = calls_only(t), calls_only(h)
        if t == h:
            v = "SAME"
        elif tc == hc and (tc[-1:] == hc[-1:]):
            v = "MATCH"
        else:
            v = "FAIL"
            fails += 1
        print(f"bed {bed}: {v}")
        print(f"  target: {' > '.join(t) or '(no call)'}")
        print(f"  host:   {' > '.join(h) or '(no call)'}")
    print(f"\n{'PASS' if not fails else 'FAIL'}: {a.beds - fails}/{a.beds} beds agree")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
