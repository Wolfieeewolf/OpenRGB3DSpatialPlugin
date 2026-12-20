# SPDX-License-Identifier: GPL-2.0-or-later
"""Regression check: does our amBX code still match Philips' engine on every
recorded game session we have?

Each case is a recording (.ambxrec, from record mode) plus the
ambx_device_client --verbose log of what Philips' engine sent the devices
during that same session. The check replays every recording through our code
(ambx_replay, trace only: nothing reaches OpenRGB), scores each device against
Philips (share of time within 3%, as ambx_compare does) and compares the
scores with the saved baseline.

    python ambx_regress.py                 quick check: the first 120 s of each case
    python ambx_regress.py --full          whole recordings (as long as the longest one)
    python ambx_regress.py --seconds 300   the first 300 s
    python ambx_regress.py --only hh2,ovl  some cases
    python ambx_regress.py --update        fold these scores into the baseline (keeps
                                           each device's lowest; run it twice for a new case)
    python ambx_regress.py --reset         save these scores as the baseline, replacing it
    python ambx_regress.py --replay X.exe  test another build's ambx_replay.exe
    python ambx_regress.py --add NAME REC.ambxrec ENGINE.log   copy a session in as a case

Cases live outside the repository, because recordings and engine logs hold
game data: %LOCALAPPDATA%\\OpenRGB\\ambx\\regress\\<case>\\ (recording.ambxrec,
engine.log), with baseline.json beside them. Cases replay at the recorded
pace, all at once, so a run takes as long as its longest case.

A device fails when its score drops more than --tolerance points (default 0.5)
below the baseline. Exit code 0 = no failures, 1 = failures, 2 = setup error.
"""
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import ambx_compare as c  # noqa: E402

ROOT = os.path.join(os.environ.get("LOCALAPPDATA", ""), "OpenRGB", "ambx", "regress")
REPLAY = os.path.normpath(os.path.join(HERE, "..", "ambx_com", "build32", "bin", "Release", "ambx_replay.exe"))
TICKS = 10_000_000  # FILETIME ticks per second


def cases():
    if not os.path.isdir(ROOT):
        return []
    return sorted(d for d in os.listdir(ROOT)
                  if os.path.isfile(os.path.join(ROOT, d, "recording.ambxrec"))
                  and os.path.isfile(os.path.join(ROOT, d, "engine.log")))


def cut(src, dst, seconds):
    """Copy the first `seconds` of a recording."""
    with open(src, "rb") as f:
        d = f.read()
    out = [d[:8]]
    o = 8
    t0 = last = None
    while o + 24 <= len(d):
        t, _kind, _h, _r, n = struct.unpack_from("<QIIII", d, o)
        if t0 is None:
            t0 = t
        if seconds is not None and t - t0 > seconds * TICKS:
            break
        out.append(d[o:o + 24 + n])
        last = t
        o += 24 + n
    with open(dst, "wb") as f:
        f.write(b"".join(out))
    return (last - t0) / TICKS if t0 is not None else 0.0


def length(path):
    with open(path, "rb") as f:
        d = f.read()
    o, first, last = 8, None, None
    while o + 24 <= len(d):
        t, _kind, _h, _r, n = struct.unpack_from("<QIIII", d, o)
        first = t if first is None else first
        last = t
        o += 24 + n
    return (last - first) / TICKS if first is not None else 0.0


def score(engine_log, trace, t_to, step=0.02):
    """{device: match %} at zero shift, as ambx_compare reports it."""
    rec0, rows = c.read_trace(trace)
    t0 = c.ft_to_local(rec0)
    span_end = max([r[0] for r in rows] + [0.0])
    end = min(span_end, t_to) if t_to is not None else span_end
    events = [e for e in c.engine_events(engine_log, t0.date(), t0) if -5.0 <= e[0] <= end + 5.0]
    if not events:
        return {}
    start = max(0.0, min(e[0] for e in events) - 1.0)
    times = [start + k * step for k in range(int((end - start) / step))]
    eng = c.simulate_engine(events, times)
    ours = c.ours_at(rows, times)
    out = {}
    for kind, cell in sorted({(e[1], e[2]) for e in events}):
        name = "%s_%s" % (kind, c.COMPASS[cell])
        good = 0
        for k in range(len(times)):
            if kind == "light":
                d = max(abs(x - y) for x, y in zip(eng[k][0][cell], ours[k][0][9 + cell]))
                good += d <= 0.03
            elif kind == "fan":
                good += abs(eng[k][1][cell] - ours[k][1][cell]) <= 0.03
            else:
                good += (eng[k][2][cell][0] is None) == (ours[k][2][cell][0] is None)
        out[name] = round(100.0 * good / max(1, len(times)), 2)
    return out


def add(name, rec, log):
    d = os.path.join(ROOT, name)
    os.makedirs(d, exist_ok=True)
    shutil.copyfile(rec, os.path.join(d, "recording.ambxrec"))
    shutil.copyfile(log, os.path.join(d, "engine.log"))
    print("added %s (%.0f s) in %s" % (name, length(os.path.join(d, "recording.ambxrec")), d))
    return 0


def main():
    a = sys.argv[1:]
    if a[:1] == ["--add"] and len(a) == 4:
        return add(a[1], a[2], a[3])
    seconds, only, update, reset, tol = 120.0, None, False, False, 0.5
    i = 0
    while i < len(a):
        if a[i] == "--full":
            seconds = None
        elif a[i] == "--seconds":
            seconds = float(a[i + 1])
            i += 1
        elif a[i] == "--only":
            only = set(a[i + 1].split(","))
            i += 1
        elif a[i] == "--update":
            update = True
        elif a[i] == "--reset":
            update = reset = True
        elif a[i] == "--replay":
            global REPLAY
            REPLAY = a[i + 1]
            i += 1
        elif a[i] == "--tolerance":
            tol = float(a[i + 1])
            i += 1
        else:
            print(__doc__)
            return 2
        i += 1
    if not os.path.isfile(REPLAY):
        print("ambx_replay.exe not built: %s" % REPLAY)
        return 2
    names = [n for n in cases() if only is None or n in only]
    if not names:
        print("no cases in %s (add one with --add NAME REC.ambxrec ENGINE.log)" % ROOT)
        return 2

    key = "full" if seconds is None else "%ds" % seconds
    base_path = os.path.join(ROOT, "baseline.json")
    baseline = json.load(open(base_path)) if os.path.isfile(base_path) else {}
    work = tempfile.mkdtemp(prefix="ambx_regress_")
    env = dict(os.environ, OPENRGB_AMBX_TRACE_ONLY="1")
    procs = {}
    longest = 0.0
    for n in names:
        rec = os.path.join(work, n + ".ambxrec")
        span = cut(os.path.join(ROOT, n, "recording.ambxrec"), rec, seconds)
        longest = max(longest, span)
        trace = os.path.join(work, n + ".trace")
        procs[n] = subprocess.Popen([REPLAY, rec, "--trace", trace], env=env,
                                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    print("replaying %d case(s) (%s), about %.0f s..." % (len(names), key, longest + 3))
    t_start = time.time()
    for n, p in procs.items():
        p.wait()
    print("done in %.0f s\n" % (time.time() - t_start))

    results, fails = {}, []
    for n in names:
        trace = os.path.join(work, n + ".trace")
        if procs[n].returncode != 0 or not os.path.isfile(trace):
            print("%-8s replay failed (exit %s)" % (n, procs[n].returncode))
            fails.append((n, "replay", None, None))
            continue
        s = score(os.path.join(ROOT, n, "engine.log"), trace, seconds)
        results[n] = s
        old = baseline.get(key, {}).get(n, {})
        lights = [v for k, v in s.items() if k.startswith("light")]
        others = [v for k, v in s.items() if not k.startswith("light")]
        line = "%-8s lights %5.1f%% (worst %5.1f%%)" % (n, sum(lights) / max(1, len(lights)), min(lights or [0]))
        if others:
            line += "  fans/rumble worst %5.1f%%" % min(others)
        print(line)
        for dev, v in sorted(s.items()):
            if dev in old and v < old[dev] - tol:
                fails.append((n, dev, old[dev], v))
                print("    WORSE %-10s %5.1f%% -> %5.1f%%" % (dev, old[dev], v))
            elif dev in old and v > old[dev] + tol:
                print("    better %-9s %5.1f%% -> %5.1f%%" % (dev, old[dev], v))
        if not old:
            print("    (no baseline yet for %s)" % key)

    if update:
        # Keep each device's lowest score across --update runs: replays wobble a
        # little (movie demos follow the video clock), and two updates in a row
        # leave a floor that already allows for it. --reset starts afresh.
        b = baseline.setdefault(key, {})
        for n, s in results.items():
            prev = {} if reset else b.get(n, {})
            b[n] = {dev: min(v, prev.get(dev, v)) for dev, v in s.items()}
        with open(base_path, "w") as f:
            json.dump(baseline, f, indent=1, sort_keys=True)
        print("\nbaseline %s saved for %s" % (key, ", ".join(sorted(results))))
    shutil.rmtree(work, ignore_errors=True)
    print("\n%s" % ("FAIL: %d device(s) worse" % len(fails) if fails else "OK"))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
