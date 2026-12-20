# SPDX-License-Identifier: GPL-2.0-or-later
"""Compare Philips' engine with our amBX code for the same game input.

Engine side: ambx_device_client --verbose log (what Philips' engine told each
device, with the time). Our side: ambx_replay's trace of the same recording
(plus its .sync file, which ties the replay clock to the recording clock).

    python ambx_compare.py <engine.log> <ours.trace> [--step 20] [--from S] [--to S]

Reports, per device: mean and worst difference, how much of the time they match,
and the time shift that fits best (a lag in our output shows up there).
Times are seconds from the start of the recording. Values are 0..1.
"""
import datetime
import re
import sys

COMPASS = ["nw", "n", "ne", "w", "c", "e", "sw", "s", "se"]
EPOCH_DIFF = 116444736000000000  # FILETIME ticks from 1601 to 1970


def ft_to_local(ft):
    return datetime.datetime.fromtimestamp((ft - EPOCH_DIFF) / 1e7)


def parse_duration(t):
    m = re.match(r"\s*\+?\s*(\d+):(\d+):(\d+(?:\.\d+)?)", t or "")
    if not m:
        return 0.0
    return int(m.group(1)) * 3600 + int(m.group(2)) * 60 + float(m.group(3))


CMD = re.compile(r"^(\d\d):(\d\d):(\d\d\.\d+) cmd #\d+ code=(\d+) dev=openrgb_(light|fan|rumble)_([a-z]+) "
                 r"asset='([^']*)' effect='([^']*)' param='([^']*)'")


def engine_events(path, day, t0):
    """[(t, kind, cell, code, asset, effect, param)] in seconds from t0."""
    out = []
    for line in open(path, encoding="utf-8", errors="replace"):
        m = CMD.match(line)
        if not m:
            continue
        hh, mm, ss, code, kind, loc, asset, effect, param = m.groups()
        if loc not in COMPASS:
            continue
        when = datetime.datetime.combine(day, datetime.time(int(hh), int(mm))) + datetime.timedelta(seconds=float(ss))
        out.append(((when - t0).total_seconds(), kind, COMPASS.index(loc), int(code), asset, effect, param))
    return out


class Fade:
    def __init__(self, n):
        self.cur = [0.0] * n
        self.frm = [0.0] * n
        self.to = [0.0] * n
        self.start = 0.0
        self.dur = 0.0

    def at(self, t):
        if self.dur <= 0 or t >= self.start + self.dur:
            return list(self.to)
        u = max(0.0, (t - self.start) / self.dur)
        return [a + (b - a) * u for a, b in zip(self.frm, self.to)]

    def set(self, t, value, dur):
        self.frm = self.at(t)
        self.to = list(value)
        self.start = t
        self.dur = dur


def engine_timeline(events):
    """Per device, a function of time, the way ambx_device_client renders it."""
    lights = [Fade(3) for _ in range(9)]
    fans = [Fade(1) for _ in range(9)]
    rumble = [None] * 9
    changes = []  # (t, apply) in order
    for t, kind, cell, code, asset, effect, param in events:
        changes.append((t, kind, cell, code, asset, effect, param))
    return lights, fans, rumble, changes


def nums(text):
    return [float(x) for x in re.findall(r"\d+(?:\.\d+)?", text)]


def simulate_engine(changes, times):
    lights = [Fade(3) for _ in range(9)]
    fans = [Fade(1) for _ in range(9)]
    rumble = [(None, 0.0)] * 9
    out = []
    i = 0
    for t in times:
        while i < len(changes) and changes[i][0] <= t:
            ct, kind, cell, code, asset, effect, param = changes[i]
            dur = parse_duration(param) if "fade" in effect.lower() else 0.0
            if kind == "light":
                if code == 0:
                    lights[cell] = Fade(3)
                else:
                    v = nums(asset)
                    if len(v) >= 3:
                        lights[cell].set(ct, [min(x, 100.0) / 100.0 for x in v[:3]], dur)  # devices clip at 100
            elif kind == "fan":
                if code == 0:
                    fans[cell] = Fade(1)
                else:
                    v = nums(asset)
                    if v:
                        fans[cell].set(ct, [min(v[0], 100.0) / 100.0], dur)
            else:
                if code == 0:
                    rumble[cell] = (None, 0.0)
                else:
                    w = asset.split()
                    rumble[cell] = (w[0] if w else "?", float(w[1]) / 100.0 if len(w) > 1 else 0.0)
            i += 1
        out.append(([l.at(t) for l in lights], [f.at(t)[0] for f in fans], list(rumble)))
    return out


def read_trace(path):
    sync = {}
    for line in open(path + ".sync"):
        k, _, v = line.strip().partition(" ")
        sync[k] = v
    rec0 = int(sync["recording_start"])
    run0 = int(sync["replay_start"])
    rows = []
    for line in open(path):
        parts = line.split()
        if len(parts) < 2:
            continue
        t = (int(parts[0]) - run0) / 1e7  # seconds from the recording's start
        li = parts.index("L")
        fi = parts.index("F")
        ri = parts.index("R")
        light = []
        for p in parts[li + 1:fi]:
            light.append(None if p == "-" else [float(x) for x in p.split(",")])
        fans = [None if p == "-" else float(p) for p in parts[fi + 1:ri]]
        rum = []
        for p in parts[ri + 1:]:
            if p == "-":
                rum.append((None, 0.0))
            else:
                w, inten, _speed = p.rsplit(":", 2)
                rum.append((w, float(inten)))
        rows.append((t, light, fans, rum))
    return rec0, rows


def ours_at(rows, times):
    out = []
    j = 0
    last = None
    for t in times:
        while j < len(rows) and rows[j][0] <= t:
            last = rows[j]
            j += 1
        if last is None:
            out.append(([[0.0] * 3 for _ in range(27)], [0.0] * 9, [(None, 0.0)] * 9))
        else:
            _, light, fans, rum = last
            out.append(([l or [0.0, 0.0, 0.0] for l in light], [f or 0.0 for f in fans], rum))
    return out


def main():
    args = sys.argv[1:]
    step = 0.02
    t_from = None
    t_to = None
    pos = []
    i = 0
    while i < len(args):
        if args[i] == "--step":
            step = float(args[i + 1]) / 1000.0
            i += 2
        elif args[i] == "--from":
            t_from = float(args[i + 1])
            i += 2
        elif args[i] == "--to":
            t_to = float(args[i + 1])
            i += 2
        else:
            pos.append(args[i])
            i += 1
    engine_log, trace = pos
    rec0, rows = read_trace(trace)
    t0 = ft_to_local(rec0)
    events = engine_events(engine_log, t0.date(), t0)
    span_end = max([r[0] for r in rows] + [0.0])
    events = [e for e in events if -5.0 <= e[0] <= span_end + 5.0]
    if not events:
        print("no engine commands in the recording's time range (%s)" % t0)
        return 1
    start = t_from if t_from is not None else max(0.0, min(e[0] for e in events) - 1.0)
    end = t_to if t_to is not None else span_end
    n = int((end - start) / step)
    times = [start + k * step for k in range(n)]
    print("recording starts %s; comparing %.1f..%.1f s, %d engine commands, %d trace lines"
          % (t0.strftime("%H:%M:%S.%f")[:-3], start, end, len(events), len(rows)))

    eng = simulate_engine(events, times)

    def light_err(shift_steps, cell, layer):
        tot = 0.0
        worst = 0.0
        good = 0
        cnt = 0
        for k in range(len(times)):
            ko = k + shift_steps
            if ko < 0 or ko >= len(times):
                continue
            a = eng[k][0][cell]
            b = ours[ko][0][layer * 9 + cell]
            d = max(abs(x - y) for x, y in zip(a, b))
            tot += d
            worst = max(worst, d)
            good += d <= 0.03
            cnt += 1
        return (tot / cnt if cnt else 0.0), worst, (good / cnt if cnt else 0.0)

    def fan_err(shift_steps, cell):
        tot = 0.0
        worst = 0.0
        good = 0
        cnt = 0
        for k in range(len(times)):
            ko = k + shift_steps
            if ko < 0 or ko >= len(times):
                continue
            d = abs(eng[k][1][cell] - ours[ko][1][cell])
            tot += d
            worst = max(worst, d)
            good += d <= 0.03
            cnt += 1
        return (tot / cnt if cnt else 0.0), worst, (good / cnt if cnt else 0.0)

    ours = ours_at(rows, times)
    shifts = range(-int(1.0 / step), int(1.0 / step) + 1, max(1, int(0.02 / step)))
    used = sorted({(e[1], e[2]) for e in events})
    print("\n%-10s %8s %8s %8s   %s" % ("device", "mean", "worst", "match", "best shift (mean there)"))
    for kind, cell in used:
        name = "%s_%s" % (kind, COMPASS[cell])
        if kind == "light":
            m, w, g = light_err(0, cell, 1)
            best = min(shifts, key=lambda s: light_err(s, cell, 1)[0])
            bm = light_err(best, cell, 1)[0]
            layers = [light_err(0, cell, l)[0] for l in range(3)]
            extra = "  layers top/mid/bottom mean %.3f/%.3f/%.3f" % tuple(layers) if max(layers) - min(layers) > 0.01 else ""
        elif kind == "fan":
            m, w, g = fan_err(0, cell)
            best = min(shifts, key=lambda s: fan_err(s, cell)[0])
            bm = fan_err(best, cell)[0]
            extra = ""
        else:
            hit = sum(1 for k in range(len(times)) if (eng[k][2][cell][0] is None) == (ours[k][2][cell][0] is None))
            print("%-10s on/off agree %.0f%% of the time" % (name, 100.0 * hit / max(1, len(times))))
            continue
        print("%-10s %8.3f %8.3f %7.0f%%   %+5d ms (%.3f)%s" % (name, m, w, 100 * g, best * step * 1000, bm, extra))

    # Biggest disagreements, for reading by hand.
    print("\nlargest light differences (time, device, engine rgb, ours rgb):")
    worst = []
    for k in range(0, len(times), max(1, int(0.1 / step))):
        for kind, cell in used:
            if kind != "light":
                continue
            a = eng[k][0][cell]
            b = ours[k][0][9 + cell]
            d = max(abs(x - y) for x, y in zip(a, b))
            worst.append((d, times[k], COMPASS[cell], a, b))
    worst.sort(reverse=True)
    for d, t, c, a, b in worst[:15]:
        print("  %7.2f s %-3s %s  %s" % (t, c, ",".join("%.2f" % x for x in a), ",".join("%.2f" % x for x in b)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
