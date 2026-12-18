"""Analyse Metamorphabet's own sound files and write rumble/fan rules for the amBX bridge.

Reads the game's _assets/xml/sounds.xml (event -> sound files), decodes each file with
ffmpeg, and measures:
  - loudness curve (50 ms steps)        -> the rumble / fan follows the sound's own shape
  - attack and decay                    -> impulse (tap, thud) or sustained (wind, engine)
  - bass share (energy below ~150 Hz)   -> thud / quake / road versus hit / boing
  - noisiness (zero crossings)          -> air sounds (wind, whoosh, rain, rustle) -> fan
Writes an .fx include with one rule per event. Hand-written rules in metamorphabet.fx come
first and win; this file fills in everything else.

Usage: python analyse_sounds.py <Metamorphabet folder> <out.fx> [--report report.csv]
The output is generated from the user's own game files and is not committed.
"""
import array
import math
import os
import re
import subprocess
import sys
import xml.etree.ElementTree as ET

SR = 8000
STEP = 0.05  # curve resolution, seconds


def decode(path, lowpass=None):
    af = ["-af", f"lowpass=f={lowpass},lowpass=f={lowpass}"] if lowpass else []
    cmd = ["ffmpeg", "-v", "quiet", "-i", path, *af, "-ac", "1", "-ar", str(SR), "-f", "s16le", "-"]
    out = subprocess.run(cmd, capture_output=True).stdout
    a = array.array("h")
    a.frombytes(out[: len(out) // 2 * 2])
    return a


def rms_frames(a, n):
    out = []
    for i in range(0, len(a), n):
        seg = a[i : i + n]
        if not seg:
            break
        out.append(math.sqrt(sum(x * x for x in seg) / len(seg)) / 32768.0)
    return out


def features(path):
    full = decode(path)
    if len(full) < SR * 0.02:
        return None
    low = decode(path, 150)
    hop = int(SR * STEP)
    env = rms_frames(full, hop)
    lenv = rms_frames(low, hop)
    peak = max(env) or 1e-9
    pk_i = env.index(peak)
    # attack: frames from 10% to peak
    start = next((i for i, v in enumerate(env) if v >= 0.1 * peak), 0)
    attack = (pk_i - start) * STEP
    # decay: from peak to below 20%
    end = next((i for i in range(pk_i, len(env)) if env[i] < 0.2 * peak), len(env))
    decay = (end - pk_i) * STEP
    sustain = sum(1 for v in env if v > 0.5 * peak) * STEP
    e_full = sum(v * v for v in env) or 1e-12
    e_low = sum(v * v for v in lenv)
    bass = math.sqrt(e_low / e_full)
    zc = sum(1 for i in range(1, len(full)) if (full[i - 1] < 0) != (full[i] < 0))
    zcr = zc / len(full)  # 0..1 ; noise ~0.3-0.5 at 8 kHz, tonal/low lower
    # trim trailing silence from the curve
    last = max((i for i, v in enumerate(env) if v > 0.05 * peak), default=0)
    curve = [round(min(1.0, v / peak), 2) for v in env[: last + 1]]
    return dict(dur=len(full) / SR, peak=peak, attack=attack, decay=decay, sustain=sustain,
                bass=bass, zcr=zcr, curve=curve)


def classify(ev, f):
    """Return (kind, wave, level). kind: fan | rumble | both."""
    name = ev.lower()
    loud = min(1.0, f["peak"] / 0.35)
    airy = f["zcr"] > 0.22 and f["bass"] < 0.35
    impulse = f["attack"] <= 0.1 and (f["sustain"] <= 0.35 or f["dur"] <= 0.6)
    words = set(re.split(r"[._]", name))
    air_words = {"wind", "whoosh", "swoosh", "flap", "flutter", "fan", "blow", "rain", "rustle",
                 "ruffle", "swarm", "fly", "flying", "upwards", "poof", "suck", "vacuum", "breath",
                 "snore", "waves", "splash", "launch", "swoop", "zoom", "zooming", "spin", "whistle",
                 "inflate", "deflate", "feathers", "wings", "bg"}
    if words & air_words or (airy and not impulse):
        lvl = 0.35 + 0.6 * loud
        if impulse:
            return ("fan", None, lvl, "air burst")
        both = f["bass"] > 0.3
        return ("both" if both else "fan", "amBX_road" if both else None, lvl, "air")
    if impulse:
        if f["bass"] > 0.45:
            return ("rumble", "amBX_thud", 0.35 + 0.6 * loud, "low impact")
        if f["zcr"] > 0.18:
            return ("rumble", "amBX_hit", 0.25 + 0.45 * loud, "sharp tap")
        return ("rumble", "amBX_boing", 0.25 + 0.5 * loud, "tonal bounce")
    # sustained
    if f["bass"] > 0.5 and loud > 0.6 and f["dur"] < 3:
        return ("both", "amBX_quake", 0.5 + 0.5 * loud, "big low")
    if f["bass"] > 0.4:
        return ("rumble", "amBX_road", 0.25 + 0.5 * loud, "low sustained")
    if f["zcr"] > 0.15:
        return ("rumble", "amBX_rattle", 0.15 + 0.35 * loud, "textured")
    return ("rumble", "amBX_boing", 0.15 + 0.3 * loud, "tonal")


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        return 1
    game, out = sys.argv[1], sys.argv[2]
    report = sys.argv[sys.argv.index("--report") + 1] if "--report" in sys.argv else None
    sdir = os.path.join(game, "_assets", "sounds")
    root = ET.parse(os.path.join(game, "_assets", "xml", "sounds.xml")).getroot()
    rolling = set()
    ev_xml = ET.parse(os.path.join(game, "_assets", "xml", "events.xml")).getroot()
    for e in ev_xml.iter("event"):
        if e.get("isRolling") == "true":
            rolling.add(e.get("name"))

    events = {}
    for g in root.iter("group"):
        ev = g.get("eventLink") or g.get("name")
        if g.get("type") in ("rolling",) or "rolling" in (g.get("name") or ""):
            rolling.add(ev)
        for m in g.iter("model"):
            p = m.get("path")
            if p:
                events.setdefault(ev, []).append(p)

    cache = {}
    rows = []
    lines = ["# Generated by analyse_sounds.py from the game's own sound files. Do not edit;",
             "# put overrides in metamorphabet.fx (it is read first and wins).", ""]
    for i, (ev, files) in enumerate(sorted(events.items())):
        feats = []
        for p in files[:4]:
            fp = os.path.join(sdir, p)
            if not os.path.exists(fp):
                continue
            if fp not in cache:
                cache[fp] = features(fp)
            if cache[fp]:
                feats.append(cache[fp])
        if not feats:
            continue
        # representative: the loudest variation for levels, the first for the curve
        f = dict(feats[0])
        f["peak"] = max(x["peak"] for x in feats)
        for k in ("attack", "decay", "sustain", "bass", "zcr", "dur"):
            f[k] = sum(x[k] for x in feats) / len(feats)
        kind, wave, lvl, why = classify(ev, f)
        is_roll = ev in rolling or ev.endswith(".rolling") or ev.endswith(".loop")
        lvl = round(min(1.0, lvl), 2)
        rows.append((ev, is_roll, kind, wave or "", lvl, why, f))
        if is_roll:
            lines.append(f"roll {ev}    # {why}")
            if kind in ("fan", "both"):
                lines.append(f"  fan     level={round(lvl*0.4,2)}+{round(lvl*0.6,2)}v")
            if kind in ("rumble", "both"):
                lines.append(f"  rumble  wave={wave or 'amBX_road'} level={round(lvl*0.3,2)}+{round(lvl*0.6,2)}v")
        else:
            curve = ",".join(str(v) for v in f["curve"][:80]) or "1"
            lines.append(f"on {ev}    # {why}, {f['dur']:.2f}s")
            if kind in ("fan", "both"):
                lines.append(f"  fan     level={lvl} curve={curve}")
            if kind in ("rumble", "both"):
                lines.append(f"  rumble  wave={wave or 'amBX_road'} level={lvl} curve={curve}")
        lines.append("")
        if (i + 1) % 50 == 0:
            print(f"{i+1}/{len(events)} events", flush=True)
    with open(out, "w", encoding="utf-8") as fh:
        fh.write("\n".join(lines))
    if report:
        with open(report, "w", encoding="utf-8") as fh:
            fh.write("event,rolling,kind,wave,level,why,dur,attack,decay,sustain,bass,zcr,peak\n")
            for ev, r, k, w, l, why, f in rows:
                fh.write(f"{ev},{int(r)},{k},{w},{l},{why},{f['dur']:.2f},{f['attack']:.2f},{f['decay']:.2f},"
                         f"{f['sustain']:.2f},{f['bass']:.2f},{f['zcr']:.3f},{f['peak']:.3f}\n")
    print(f"wrote {len(rows)} rules to {out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
