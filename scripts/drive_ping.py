#!/usr/bin/env python3
"""Drive test: ping one node again and again through a node on USB, and keep every result.

    python3 scripts/drive_ping.py <port of a node at home> <id of the node in the car>
                                  [--every 30] [--out drive.csv] [--note "north road"]

The node on the port sends `ping <id>` (firmware 0.25.0 or newer on it, on the target and on
every node between them) and prints the route out and the route back, hop by hop, with the
signal each hop was received at. One line a ping goes to the CSV file, also for a ping that
got no answer. Stop with Ctrl-C; the file is complete at any time.

Use a node the desktop app does not hold: only one program can have a port.
The node must not be in RNode mode while this runs (the tool pauses it).

Columns: time, seq, answered, ms, hops_out, hops_back, weakest_dbm, weakest_snr, way_out,
way_back, note. A way is "ID8/dBm/SNR" for each node that received the ping, in order, with
"b" after a hop that arrived as a blind frame (a hop that works one way).
"""
import argparse, csv, datetime, os, re, sys, time

LINE = re.compile(r"^\[ping\] ([0-9A-Fa-f]{32}) seq=(\d+) (?:ms=(\d+) out=(\S+) back=(\S+)|no answer)\s*$")
SENT = re.compile(r"^ping seq=(\d+) sent")
COLS = ["time", "seq", "answered", "ms", "hops_out", "hops_back", "weakest_dbm", "weakest_snr", "way_out", "way_back", "note"]


def hops(way):
    """[(id8, dBm, snr, blind)] of a way as the node prints it; [] for "-"."""
    out = []
    for h in ([] if way == "-" else way.split(",")):
        blind = h.endswith("b")
        i, r, s = h.rstrip("b").split("/")
        out.append((i.upper(), int(r), int(s), blind))
    return out


def parse(line, target):
    """A result line for `target` as a row (without time and note), or None."""
    m = LINE.match(line.strip())
    if not m or m.group(1).upper() != target.upper():
        return None
    if m.group(3) is None:
        return {"seq": int(m.group(2)), "answered": 0, "ms": "", "hops_out": "", "hops_back": "",
                "weakest_dbm": "", "weakest_snr": "", "way_out": "", "way_back": ""}
    o, b = hops(m.group(4)), hops(m.group(5))
    every = o + b
    return {"seq": int(m.group(2)), "answered": 1, "ms": int(m.group(3)), "hops_out": len(o), "hops_back": len(b),
            "weakest_dbm": min((h[1] for h in every), default=""), "weakest_snr": min((h[2] for h in every), default=""),
            "way_out": m.group(4), "way_back": m.group(5)}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("port"); ap.add_argument("target")
    ap.add_argument("--every", type=float, default=30, help="seconds between pings (not below 5)")
    ap.add_argument("--out", default="drive-%s.csv" % datetime.datetime.now().strftime("%Y%m%d-%H%M"))
    ap.add_argument("--note", default="")
    a = ap.parse_args()
    if not re.fullmatch(r"[0-9A-Fa-f]{32}", a.target):
        sys.exit("the target is a node id: 32 hex characters")
    every = max(5.0, a.every)

    import serial
    s = serial.Serial(a.port, 115200, timeout=0.2); s.dtr = True; time.sleep(0.4)
    s.write(b"\xc0\xff\xc0\n"); time.sleep(0.5); s.reset_input_buffer()

    new = not os.path.exists(a.out)
    f = open(a.out, "a", newline="")
    w = csv.DictWriter(f, COLS)
    if new:
        w.writeheader()
    print("pinging %s every %g s; results to %s" % (a.target.upper(), every, a.out))

    def keep(row):
        row["time"] = datetime.datetime.now().isoformat(timespec="seconds"); row["note"] = a.note
        w.writerow(row); f.flush()
        print("%s  %s" % (row["time"][11:], "%d ms, %s hops out, %s back, weakest %s dBm" % (row["ms"], row["hops_out"], row["hops_back"], row["weakest_dbm"])
                          if row["answered"] else "no answer"))

    sent = got = 0
    next_at = time.time()
    try:
        while True:
            if time.time() >= next_at:
                next_at += every
                s.write(("ping %s\n" % a.target).encode()); sent += 1
            line = s.readline().decode(errors="replace")
            row = parse(line, a.target) if line else None
            if row:
                got += row["answered"]; keep(row)
            elif line.startswith("ping: wait") or line.startswith("usage: ping"):
                print("the node says: " + line.strip())
            elif "unknown" in line.lower() and "ping" in line.lower():
                sys.exit("the node on %s does not know `ping`: it needs firmware 0.25.0 or newer" % a.port)
    except KeyboardInterrupt:
        print("\n%d pings sent, %d answered. Results in %s" % (sent, got, a.out))


if __name__ == "__main__":
    main()
