#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""
CS2 Game State Integration → GW01 via OpenRGB SDK :6742.

DEV/TEST ONLY. Production path is the in-plugin Cs2GsiListener (Game wrapper capture).
Users should Install CS2 cfg from the effect UI and not run this script.

  python integrations/game_wrappers/gamesense/cs2_gsi_bridge.py
"""
from __future__ import annotations

import argparse
import json
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import Any, Optional, Tuple

_COMMON = Path(__file__).resolve().parents[1] / "common"
if str(_COMMON) not in sys.path:
    sys.path.insert(0, str(_COMMON))

from gw_sdk_client import OpenRgbSdkClient, pack_device_grid  # noqa: E402

SOURCE = "gs:cs2"
# 1×1 event colour — plugin FeedMode::GameSense paints Event destinations (like iCUE Cue).
GRID_ROWS = 1
GRID_COLS = 1
GRID_CELLS = GRID_ROWS * GRID_COLS


def colour_from_gsi(payload: dict) -> Tuple[int, int, int, str]:
    """SteelSeries-ish priority: flash > burn > dead > bomb > freeze > health."""
    player = payload.get("player") or {}
    state = player.get("state") or {}
    round_ = payload.get("round") or {}

    flashed = int(state.get("flashed") or 0)
    if flashed > 0:
        t = min(max(flashed, 0), 255) / 255.0
        v = int(round(255 * t))
        return v, v, v, "FLASHED"

    burning = int(state.get("burning") or 0)
    if burning > 0:
        t = min(max(burning, 0), 255) / 255.0
        return int(round(255 * t)), int(round(80 * t)), 0, "BURNING"

    smoked = int(state.get("smoked") or 0)
    if smoked > 80:
        t = min(smoked, 255) / 255.0
        g = int(round(90 * t))
        return g, g, int(round(110 * t)), "SMOKED"

    health = state.get("health")
    if health is not None and int(health) <= 0:
        return 24, 0, 0, "DEAD"

    bomb = str(round_.get("bomb") or "").lower()
    if bomb == "planted":
        # blink via time bit so planted reads as alarm without a second timer thread
        on = (int(time.time() * 2) & 1) == 0
        return (255, 48, 0, "BOMB") if on else (40, 8, 0, "BOMB")
    if bomb == "exploded":
        return 255, 220, 120, "EXPLODED"
    if bomb == "defused":
        return 40, 160, 255, "DEFUSED"

    phase = str(round_.get("phase") or "").lower()
    if phase == "freezetime":
        return 28, 64, 150, "FREEZE"

    if health is not None:
        h = max(0, min(100, int(health))) / 100.0
        # full = green, empty = red (UPDATE-HEALTH parity)
        r = int(round(255 * (1.0 - h)))
        g = int(round(210 * h))
        b = int(round(24 * h))
        return r, g, b, "HEALTH"

    return 0, 0, 0, "IDLE"


class BridgeState:
    def __init__(self) -> None:
        self.lock = threading.Lock()
        self.client: Optional[OpenRgbSdkClient] = None
        self.sequence = 1
        self.last_rgb: Optional[bytes] = None
        self.last_event = "IDLE"
        self.last_post = 0.0
        self.posts = 0
        self.pushes = 0
        self.errors = 0
        self.session_open = False

    def ensure_client(self) -> OpenRgbSdkClient:
        if self.client is None:
            self.client = OpenRgbSdkClient(client_name="cs2_gsi_bridge")
        return self.client

    def drop_client(self) -> None:
        if self.client is not None:
            try:
                self.client.close()
            except OSError:
                pass
            self.client = None

    def push_colour(self, r: int, g: int, b: int, event: str, force: bool = False) -> None:
        rgb = bytes([r & 0xFF, g & 0xFF, b & 0xFF]) * GRID_CELLS
        with self.lock:
            self.last_event = event
            # Plugin holds last GW01 until EndSession — skip identical colours.
            if not force and self.last_rgb == rgb and self.session_open:
                return
            self.last_rgb = rgb
            try:
                cli = self.ensure_client()
                blob = pack_device_grid(
                    SOURCE, rgb, GRID_ROWS, GRID_COLS, sequence=self.sequence
                )
                self.sequence = (self.sequence + 1) & 0xFFFFFFFF
                cli.push_gw_frames(blob)
                self.session_open = True
                self.pushes += 1
            except Exception as exc:  # noqa: BLE001 — keep listener alive
                self.errors += 1
                self.drop_client()
                if self.errors <= 3 or self.errors % 25 == 0:
                    print(f"[gsi] push failed: {exc}", flush=True)

    def end_session(self) -> None:
        with self.lock:
            if not self.session_open and self.client is None:
                return
            try:
                cli = self.ensure_client()
                cli.end_session(SOURCE)
            except Exception as exc:  # noqa: BLE001
                print(f"[gsi] end_session failed: {exc}", flush=True)
            finally:
                self.session_open = False
                self.last_rgb = None
                self.drop_client()


STATE = BridgeState()


def make_handler(auth_token: str):
    class Handler(BaseHTTPRequestHandler):
        def log_message(self, fmt: str, *args: Any) -> None:
            return

        def do_POST(self) -> None:  # noqa: N802
            length = int(self.headers.get("Content-Length") or 0)
            raw = self.rfile.read(length) if length > 0 else b"{}"
            try:
                payload = json.loads(raw.decode("utf-8", "replace") or "{}")
            except json.JSONDecodeError:
                self.send_response(400)
                self.end_headers()
                return

            if auth_token:
                token = ""
                auth = payload.get("auth")
                if isinstance(auth, dict):
                    token = str(auth.get("token") or "")
                if token != auth_token:
                    self.send_response(401)
                    self.end_headers()
                    return

            r, g, b, event = colour_from_gsi(payload if isinstance(payload, dict) else {})
            STATE.last_post = time.monotonic()
            STATE.posts += 1
            STATE.push_colour(r, g, b, event)

            self.send_response(200)
            self.send_header("Content-Type", "text/plain")
            self.end_headers()
            self.wfile.write(b"ok")

        def do_GET(self) -> None:  # noqa: N802
            body = (
                f"cs2_gsi_bridge ok posts={STATE.posts} pushes={STATE.pushes} "
                f"errors={STATE.errors} event={STATE.last_event}\n"
            ).encode("ascii")
            self.send_response(200)
            self.send_header("Content-Type", "text/plain")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

    return Handler


def idle_watch(idle_s: float, stop: threading.Event) -> None:
    while not stop.wait(1.0):
        last = STATE.last_post
        if last <= 0:
            continue
        if STATE.session_open and (time.monotonic() - last) >= idle_s:
            print("[gsi] idle timeout → EndSession", flush=True)
            STATE.end_session()


def main() -> int:
    ap = argparse.ArgumentParser(description="CS2 GSI → OpenRGB GW01 GameSense bridge")
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=32123)
    ap.add_argument("--auth", default="", help="optional GSI auth token (must match cfg)")
    ap.add_argument(
        "--idle-seconds",
        type=float,
        default=20.0,
        help="EndSession after this many seconds without a GSI POST",
    )
    args = ap.parse_args()

    stop = threading.Event()
    watcher = threading.Thread(
        target=idle_watch, args=(max(5.0, args.idle_seconds), stop), daemon=True
    )
    watcher.start()

    httpd = ThreadingHTTPServer((args.host, args.port), make_handler(args.auth))
    print(
        f"[gsi] listening http://{args.host}:{args.port}/  source={SOURCE}  "
        f"(OpenRGB SDK :6742 + Game wrapper capture)",
        flush=True,
    )
    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        print("\n[gsi] stopping", flush=True)
    finally:
        stop.set()
        httpd.server_close()
        STATE.end_session()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
