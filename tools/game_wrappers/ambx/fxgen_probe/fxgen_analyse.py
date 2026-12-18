"""Line up fxgen_patterns' step log with ambx_device_client's log and show
what Philips' Gaming FXGen sent each light for each test picture.

    python -I fxgen_analyse.py patterns.csv philips.log [--settle 1.0] [--csv out.csv]

For every step it reports, per light, the colour FXGen had settled on by the
end of the step (last command before the step ended), the fade time it used,
and how many commands it sent. Fan and rumble commands are counted too.
"""
import argparse
import csv
import re
import sys
from datetime import datetime, timedelta

LIGHTS = ["nw", "n", "ne", "w", "c", "e", "sw", "s", "se"]
CMD = re.compile(r"^(\d\d:\d\d:\d\d\.\d{3}) cmd #\d+ code=(\d+) dev=openrgb_(\w+?)_(\w+) "
                 r"asset='([^']*)' effect='([^']*)' param='([^']*)'")


def parse_time(day, hms):
    return datetime.strptime(day + " " + hms, "%Y-%m-%d %H:%M:%S.%f")


def load_steps(path):
    rows = list(csv.DictReader(open(path, newline="")))
    steps = []
    for i, r in enumerate(rows[:-1]):
        start = parse_time(r["date"], r["local_time"])
        end = parse_time(rows[i + 1]["date"], rows[i + 1]["local_time"])
        steps.append((r["name"], start, end))
    return steps, rows[0]["date"]


def load_cmds(path, day):
    cmds = []
    prev = None
    base = datetime.strptime(day, "%Y-%m-%d")
    extra = timedelta(0)
    for line in open(path, errors="replace"):
        m = CMD.match(line)
        if not m:
            continue
        t = parse_time(day, m.group(1)) + extra
        if prev and t < prev - timedelta(hours=12):  # passed midnight
            extra += timedelta(days=1)
            t += timedelta(days=1)
        prev = t
        cmds.append((t, int(m.group(2)), m.group(3), m.group(4), m.group(5).strip(), m.group(6), m.group(7)))
    del base
    return cmds


def fade_seconds(param):
    m = re.match(r"\+(\d+):(\d+):(\d+(?:\.\d+)?)", param)
    if not m:
        return None
    return int(m.group(1)) * 3600 + int(m.group(2)) * 60 + float(m.group(3))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("patterns")
    ap.add_argument("log")
    ap.add_argument("--settle", type=float, default=1.0, help="ignore this many seconds at a step's start")
    ap.add_argument("--csv")
    ap.add_argument("--gaps", action="store_true", help="also show the black gaps")
    a = ap.parse_args()

    steps, day = load_steps(a.patterns)
    cmds = load_cmds(a.log, day)
    if not cmds:
        sys.exit("no commands in " + a.log)

    state = {}
    fades = {}
    ci = 0
    out = []
    print(f"{'step':24s} " + " ".join(f"{l:>11s}" for l in LIGHTS) + "  fade  n  other")
    for name, start, end in steps:
        n = 0
        other = {}
        while ci < len(cmds) and cmds[ci][0] < end:
            t, code, kind, pos, asset, effect, param = cmds[ci]
            ci += 1
            if t < start:
                if kind == "light" and asset:
                    state[pos] = asset
                continue
            if kind == "light":
                if asset:
                    state[pos] = asset
                    n += 1
                    f = fade_seconds(param)
                    if f is not None:
                        fades[f] = fades.get(f, 0) + 1
            elif asset:
                key = f"{kind}_{pos}"
                other[key] = asset
        if name in ("gap", "delay") and not a.gaps:
            continue
        cols = [state.get(l, "-") for l in LIGHTS]
        fade = max(fades, key=fades.get) if fades else ""
        fades = {}
        oth = ",".join(f"{k}={v}" for k, v in sorted(other.items()))
        print(f"{name:24s} " + " ".join(f"{c:>11s}" for c in cols) + f"  {fade!s:4s} {n:3d}  {oth}")
        out.append([name, start.isoformat(), end.isoformat(), n, fade, oth] + cols)

    if a.csv:
        with open(a.csv, "w", newline="") as f:
            w = csv.writer(f)
            w.writerow(["step", "start", "end", "light_cmds", "fade_s", "other"] + LIGHTS)
            w.writerows(out)


if __name__ == "__main__":
    main()
