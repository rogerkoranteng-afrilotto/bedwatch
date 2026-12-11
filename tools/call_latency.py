#!/usr/bin/env python3
"""Alert latency from bedwatch trace events.

Reads either
  * host CSV traces ($BW_RUNDIR/trace-*.csv, written when BW_TRACE=1), or
  * traceprinter text from a QNX tracelogger capture:
        tracelogger -s 60 -n 0 -w -f /tmp/bw.kev
        traceprinter -f /tmp/bw.kev -p "%t " -o bw.txt      (user events 700..707)
and pairs events by (bed, capture time), which every event carries.

Reports, in milliseconds:
  frame -> pose done                               (inference alone)
  capture -> report received by the aggregator     (every frame: inference + IPC)
  capture -> nurse-call contact closed              (every call: the alert path)
  report sent -> received                           (message passing alone)
  command -> contact closed                         (aggregator -> resource manager)
  gap between consecutive reports received, per bed  (what the 1 s deadline is measured against)

  tools/call_latency.py --csv "$BW_RUNDIR"/trace-*.csv --out eval/latency-host.json --label "host, 8 CPU hogs"
  tools/call_latency.py --kev bw.txt --out eval/latency-qnx.json --label "QNX 8.0 QEMU"
"""
import argparse, glob, json, re, statistics, sys

FRAME, POSE, SENT, RX, CMD, ASSERTED, DEADLINE, FAILSAFE = range(700, 708)

def read_csv(paths):
    ev = []
    for p in paths:
        for line in open(p):
            parts = line.rstrip("\n").split(",", 6)
            if len(parts) < 6:
                continue
            t, eid, proc, bed, seq, cap = parts[:6]
            ev.append((int(t), int(eid), int(bed), int(seq), int(cap)))
    return ev

KEV = re.compile(r"^\s*([0-9.]+)\s.*USREVENT\s*:\s*EVENT:(\d+)\s+STR:\"\S+ b=(\d+) s=(\d+) c=(\d+)")
# QNX 8.0 traceprinter default layout: t:0x<cycles> CPU:nn USREVENT :EVENT:701 STR:"bw-eye3 b=3 s=1101 c=..."
KEV_HEX = re.compile(r"^t:0x([0-9a-fA-F]+)\s.*USREVENT\s*:EVENT:(\d+)\s+STR:\"\S+ b=(\d+) s=(\d+) c=(\d+)")
CPS = re.compile(r"TRACE_CYCLES_PER_SEC::\s*(\d+)")
# traceprinter sometimes prints a string event only as its raw words
# (", d0:0x6c6c6163 d1:..."); the text is the words' bytes, little-endian.
KEV_RAW = re.compile(r"^t:0x([0-9a-fA-F]+)\s.*USREVENT\s*:EVENT:(\d+)\s*,\s*((?:d\d+:0x[0-9a-fA-F]+\s*)+)")
STRFIELDS = re.compile(r"\S+ b=(\d+) s=(\d+) c=(\d+)")

def raw_words_text(words):
    b = b"".join(int(w.split(":0x")[1], 16).to_bytes(4, "little") for w in words.split())
    return b.split(b"\0", 1)[0].decode("ascii", "replace")

def read_kev(path):
    # Either traceprinter -p "%t " (microseconds since the start of the trace) or
    # the default layout (hex clock cycles; TRACE_CYCLES_PER_SEC in the header).
    # Capture times inside the strings are CLOCK_MONOTONIC ns, so we pair by them
    # but take every interval from the trace timestamps.
    ev, cps = [], None
    for line in open(path, errors="replace"):
        if cps is None:
            m = CPS.search(line)
            if m:
                cps = int(m.group(1))
                continue
        m = KEV_RAW.match(line)
        if m and cps:
            f = STRFIELDS.match(raw_words_text(m.group(3)))
            if f:
                t = int(m.group(1), 16) * 1e9 / cps
                ev.append((int(t), int(m.group(2)), int(f.group(1)), int(f.group(2)), int(f.group(3))))
            continue
        m = KEV_HEX.match(line)
        if m and cps:
            t = int(m.group(1), 16) * 1e9 / cps
            ev.append((int(t), int(m.group(2)), int(m.group(3)), int(m.group(4)), int(m.group(5))))
            continue
        m = KEV.match(line)
        if m:
            ev.append((int(float(m.group(1)) * 1000), int(m.group(2)), int(m.group(3)), int(m.group(4)), int(m.group(5))))
    return ev

def stats(xs):
    if not xs:
        return None
    xs = sorted(xs)
    pick = lambda q: xs[min(len(xs) - 1, int(q * (len(xs) - 1) + 0.5))]
    return {"n": len(xs), "median_ms": round(statistics.median(xs), 2), "p95_ms": round(pick(0.95), 2),
            "p99_ms": round(pick(0.99), 2), "max_ms": round(xs[-1], 2)}

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--csv", nargs="*")
    ap.add_argument("--kev")
    ap.add_argument("--out")
    ap.add_argument("--label", default="")
    a = ap.parse_args()
    ev = read_kev(a.kev) if a.kev else read_csv([p for g in a.csv for p in glob.glob(g)])
    if not ev:
        sys.exit("no bedwatch events found")
    first = {}
    for t, eid, bed, seq, cap in ev:
        if cap == 0:
            continue
        first.setdefault((eid, bed, cap), t)
    # On the host the capture time is the same clock as t; on QNX use the FRAME event.
    def start(bed, cap):
        return first.get((FRAME, bed, cap), cap if not a.kev else None)
    rx, alert, ipc, relay, infer = [], [], [], [], []
    for (eid, bed, cap), t in first.items():
        s = start(bed, cap)
        if s is None:
            continue
        if eid == POSE:
            infer.append((t - s) / 1e6)
        if eid == RX:
            rx.append((t - s) / 1e6)
            if (SENT, bed, cap) in first:
                ipc.append((t - first[(SENT, bed, cap)]) / 1e6)
        elif eid == ASSERTED:
            alert.append((t - s) / 1e6)
            if (CMD, bed, cap) in first:
                relay.append((t - first[(CMD, bed, cap)]) / 1e6)
    # The deadline is about silence: the time between two reports arriving.
    rx_times = {}
    for (eid, bed, cap), t in first.items():
        if eid == RX:
            rx_times.setdefault(bed, []).append(t)
    gaps = []
    for ts in rx_times.values():
        ts.sort()
        gaps += [(b - a_) / 1e6 for a_, b in zip(ts, ts[1:])]
    # Trace completeness: every report the eye traced as sent must show up as
    # received (MsgSend returned). A missing one means the trace lost events,
    # and the gaps above are then too long.
    sent_keys = {(bed, cap) for (eid, bed, cap) in first if eid == SENT}
    rx_keys = {(bed, cap) for (eid, bed, cap) in first if eid == RX}
    out_lost = {"sent": len(sent_keys), "received": len(rx_keys),
                "sent_but_not_received": len(sent_keys - rx_keys)}
    # Each deadline the aggregator fired: time since that bed's last report.
    # (The deadline event carries no capture time, so take it from ev.)
    dl = []
    last_rx = {}
    for t, eid, bed, seq, cap in sorted(ev):
        if eid == RX:
            last_rx[bed] = t
        elif eid == DEADLINE and bed in last_rx:
            dl.append((t - last_rx[bed]) / 1e6)
    out = {"label": a.label, "source": "tracelogger" if a.kev else "host trace CSV",
           "frame_to_pose_done": stats(infer), "capture_to_aggregator": stats(rx), "capture_to_contact_closed": stats(alert),
           "message_pass": stats(ipc), "command_to_contact": stats(relay),
           "report_gap": stats(gaps),
           "deadline_after_last_report": stats(dl), "trace_check": out_lost}
    print(json.dumps(out, indent=2))
    if a.out:
        json.dump(out, open(a.out, "w"), indent=2)

if __name__ == "__main__":
    main()
