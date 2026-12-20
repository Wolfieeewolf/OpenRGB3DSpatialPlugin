#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""
Live game-wrapper capture via OpenRGB SDK (TCP :6742).

Polls plugin-specific packet kSdkGwGetFrame (11) on "OpenRGB 3D Spatial LED Control".
Emitters push via packet 12; this tool mirrors the snapshot.

Usage:
  python gw_sdk_tap.py                  # poll forever, print summaries
  python gw_sdk_tap.py --once           # one poll
  python gw_sdk_tap.py --host 127.0.0.1 --port 6742 --hz 10
"""

from __future__ import annotations

import argparse
import sys
import time

from gw_sdk_client import OpenRgbSdkClient, parse_get_reply, status_name


def main() -> int:
    ap = argparse.ArgumentParser(description="Tap GW01 snapshots via OpenRGB SDK")
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=6742)
    ap.add_argument("--hz", type=float, default=5.0, help="poll rate")
    ap.add_argument("--once", action="store_true")
    ap.add_argument("--raw", action="store_true", help="hex-dump reply bodies")
    args = ap.parse_args()

    try:
        client = OpenRgbSdkClient(args.host, args.port, client_name="gw_sdk_tap")
    except OSError as e:
        print(f"connect failed {args.host}:{args.port}: {e}", file=sys.stderr)
        print("Enable OpenRGB SDK server (Settings → SDK Server).", file=sys.stderr)
        return 2

    try:
        print(
            f"plugin_index={client.plugin_index} host={args.host}:{args.port}",
            flush=True,
        )
        known = 0
        interval = 1.0 / args.hz if args.hz > 0 else 0.2
        while True:
            body = client.get_gw_frame(known)
            info = parse_get_reply(body)
            known = info["revision"]
            line = (
                f"status={status_name(info['status'])} rev={info['revision']} "
                f"age_ms={info['age_ms']} seq={info['sequence']} "
                f"frames={info['frame_count']} source={info['source'] or '-'}"
            )
            if info["frames"]:
                bits = []
                for f in info["frames"]:
                    if f["frame_type"] == 3:
                        bits.append(f"AmbxAux({f['rgb_bytes']}B)")
                    else:
                        bits.append(f"dev{f['device_id']} {f['rows']}x{f['cols']}")
                line += " [" + ", ".join(bits) + "]"
            print(line, flush=True)
            if args.raw and info["status"] == 2:
                print(body.hex(), flush=True)
            if args.once:
                return 0 if info["status"] != 0 else 1
            time.sleep(interval)
    except KeyboardInterrupt:
        return 0
    except Exception as e:
        print(f"error: {e}", file=sys.stderr)
        return 3
    finally:
        client.close()


if __name__ == "__main__":
    raise SystemExit(main())
