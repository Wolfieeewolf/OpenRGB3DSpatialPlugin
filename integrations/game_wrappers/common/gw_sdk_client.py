#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""
Shared OpenRGB SDK client for game-wrapper GW01 push/poll (Minecraft-shaped).

Connects to :6742, finds "OpenRGB 3D Spatial LED Control", speaks plugin packets:
  11  kSdkGwGetFrame  — poll snapshot
  12  kSdkGwPushFrame — push concatenated raw GW01 datagrams
"""

from __future__ import annotations

import socket
import struct
from typing import List, Optional, Tuple

ORGB_MAGIC = b"ORGB"
NET_REQUEST_PROTOCOL_VERSION = 40
NET_SET_CLIENT_NAME = 50
NET_PLUGIN_LIST = 200
NET_PLUGIN_SPECIFIC = 201

SDK_GW_GET_FRAME = 11
SDK_GW_PUSH_FRAME = 12
SDK_GW_END_SESSION = 13
SDK_GW_EMPTY = 0
SDK_GW_UNCHANGED = 1
SDK_GW_FRAME = 2
SDK_GW_PUSH_OK = 0

PLUGIN_NAME_SUBSTR = "3D Spatial"


def _u32(n: int) -> bytes:
    return struct.pack("<I", n)


def _hdr(dev_id: int, pkt_id: int, size: int) -> bytes:
    return ORGB_MAGIC + struct.pack("<III", dev_id, pkt_id, size)


class OpenRgbSdkClient:
    def __init__(
        self,
        host: str = "127.0.0.1",
        port: int = 6742,
        timeout: float = 5.0,
        client_name: str = "gw_sdk_client",
    ):
        self.sock = socket.create_connection((host, port), timeout=timeout)
        self.sock.settimeout(timeout)
        name = client_name.encode("ascii", "replace")[:31] + b"\x00"
        self._send(_hdr(0, NET_SET_CLIENT_NAME, len(name)), name)
        self._send(_hdr(0, NET_REQUEST_PROTOCOL_VERSION, 4), _u32(4))
        try:
            self.sock.settimeout(0.5)
            self._recv_packet()
        except (socket.timeout, OSError):
            pass
        self.sock.settimeout(timeout)
        self.plugin_index = self.find_plugin_index()

    def close(self) -> None:
        try:
            self.sock.close()
        except OSError:
            pass

    def _send(self, header: bytes, body: bytes = b"") -> None:
        self.sock.sendall(header + body)

    def _recv_exact(self, n: int) -> bytes:
        buf = bytearray()
        while len(buf) < n:
            chunk = self.sock.recv(n - len(buf))
            if not chunk:
                raise ConnectionError("OpenRGB SDK connection closed")
            buf.extend(chunk)
        return bytes(buf)

    def _recv_packet(self) -> Tuple[int, int, bytes]:
        raw = self._recv_exact(16)
        magic, dev, pkt, size = struct.unpack_from("<4sIII", raw)
        if magic != ORGB_MAGIC:
            raise ValueError(f"bad magic {magic!r}")
        body = self._recv_exact(size) if size else b""
        return dev, pkt, body

    def find_plugin_index(self) -> int:
        self._send(_hdr(0, NET_PLUGIN_LIST, 0))
        _, pkt, body = self._recv_packet()
        if pkt != NET_PLUGIN_LIST:
            raise RuntimeError(f"expected plugin list, got pkt={pkt}")
        if len(body) < 6:
            raise RuntimeError("plugin list too short")
        _data_size, num = struct.unpack_from("<IH", body, 0)
        off = 6
        for _ in range(num):
            if off + 2 > len(body):
                break
            (nlen,) = struct.unpack_from("<H", body, off)
            off += 2
            name = body[off : off + nlen].split(b"\x00", 1)[0].decode("utf-8", "replace")
            off += nlen
            (dlen,) = struct.unpack_from("<H", body, off)
            off += 2 + dlen
            (vlen,) = struct.unpack_from("<H", body, off)
            off += 2 + vlen
            idx, _proto = struct.unpack_from("<II", body, off)
            off += 8
            if PLUGIN_NAME_SUBSTR.lower() in name.lower():
                return int(idx)
        raise RuntimeError(
            f'plugin containing "{PLUGIN_NAME_SUBSTR}" not found '
            f"(is OpenRGB 3D Spatial loaded? SDK server on?)"
        )

    def get_gw_frame(self, known_revision: int = 0) -> bytes:
        payload = _u32(SDK_GW_GET_FRAME) + _u32(known_revision)
        self._send(_hdr(self.plugin_index, NET_PLUGIN_SPECIFIC, len(payload)), payload)
        _, pkt, body = self._recv_packet()
        if pkt != NET_PLUGIN_SPECIFIC:
            raise RuntimeError(f"expected plugin-specific reply, got pkt={pkt}")
        if len(body) < 4:
            raise RuntimeError("empty plugin reply")
        (reply_id,) = struct.unpack_from("<I", body, 0)
        if reply_id != SDK_GW_GET_FRAME:
            raise RuntimeError(f"unexpected plugin pkt id {reply_id}")
        return body[4:]

    def push_gw_frames(self, gw01_blob: bytes) -> Tuple[int, int]:
        """Push concatenated raw GW01 datagrams. Returns (status, frames_accepted)."""
        if not gw01_blob:
            raise ValueError("empty GW01 blob")
        payload = _u32(SDK_GW_PUSH_FRAME) + gw01_blob
        self._send(_hdr(self.plugin_index, NET_PLUGIN_SPECIFIC, len(payload)), payload)
        _, pkt, body = self._recv_packet()
        if pkt != NET_PLUGIN_SPECIFIC:
            raise RuntimeError(f"expected plugin-specific reply, got pkt={pkt}")
        if len(body) < 12:
            raise RuntimeError("short push reply")
        reply_id, status, accepted = struct.unpack_from("<III", body, 0)
        if reply_id != SDK_GW_PUSH_FRAME:
            raise RuntimeError(f"unexpected plugin pkt id {reply_id}")
        return int(status), int(accepted)

    def end_session(self, source: str = "") -> None:
        """pkt 13 — clear Spatial GW01 snapshot for this source (or any if empty)."""
        src = (source or "").encode("ascii", "replace")[:23]
        src = src + b"\x00" * (24 - len(src))
        payload = _u32(SDK_GW_END_SESSION) + src
        self._send(_hdr(self.plugin_index, NET_PLUGIN_SPECIFIC, len(payload)), payload)
        _, pkt, body = self._recv_packet()
        if pkt != NET_PLUGIN_SPECIFIC:
            raise RuntimeError(f"expected plugin-specific reply, got pkt={pkt}")
        if len(body) < 8:
            raise RuntimeError("short end-session reply")
        reply_id, status = struct.unpack_from("<II", body, 0)
        if reply_id != SDK_GW_END_SESSION:
            raise RuntimeError(f"unexpected plugin pkt id {reply_id}")
        if status != 0:
            raise RuntimeError(f"end_session status={status}")


def pack_device_grid(
    source: str,
    rgb: bytes,
    rows: int,
    cols: int,
    *,
    device_id: int = 0,
    sequence: int = 1,
    timestamp_ms: Optional[int] = None,
) -> bytes:
    """Build one GW01 DeviceGrid (frame_type=2) datagram. rgb = rows*cols*3 bytes."""
    import time

    cells = int(rows) * int(cols)
    if len(rgb) != cells * 3:
        raise ValueError(f"rgb length {len(rgb)} != {cells * 3}")
    if timestamp_ms is None:
        timestamp_ms = int(time.time() * 1000) & 0xFFFFFFFFFFFFFFFF
    src = (source or "").encode("ascii", "replace")[:23]
    src = src + b"\x00" * (24 - len(src))
    hdr = (
        b"GW01"
        + struct.pack("<IQB", int(sequence) & 0xFFFFFFFF, int(timestamp_ms), 2)
        + src
        + struct.pack("BBBB", int(device_id) & 0xFF, int(rows) & 0xFF, int(cols) & 0xFF, 1)
    )
    if len(hdr) != 45:
        raise RuntimeError(f"bad GW01 header size {len(hdr)}")
    return hdr + rgb


def pack_semantic_cue(
    source: str,
    *,
    game: str = "",
    winner: str = "",
    winner_kind: int = 0,
    winner_priority: int = 0,
    wash_rgb: Tuple[int, int, int] = (0, 0, 0),
    has_wash: bool = True,
    actives: Optional[List[dict]] = None,
    sequence: int = 1,
    timestamp_ms: Optional[int] = None,
) -> bytes:
    """Build one GW01 SemanticCue (frame_type=4) datagram.

    actives: list of {name, kind, priority} (kind 1=state 2=event), max 16.
    """
    import time

    if timestamp_ms is None:
        timestamp_ms = int(time.time() * 1000) & 0xFFFFFFFFFFFFFFFF
    src = (source or "").encode("ascii", "replace")[:23]
    src = src + b"\x00" * (24 - len(src))
    game_b = (game or "").encode("ascii", "replace")[:31]
    game_b = game_b + b"\x00" * (32 - len(game_b))
    win_b = (winner or "").encode("ascii", "replace")[:47]
    win_b = win_b + b"\x00" * (48 - len(win_b))
    items = list(actives or [])[:16]
    flags = 1 if has_wash else 0
    wr, wg, wb = (int(wash_rgb[0]) & 0xFF, int(wash_rgb[1]) & 0xFF, int(wash_rgb[2]) & 0xFF)
    hdr = (
        b"GW01"
        + struct.pack("<IQB", int(sequence) & 0xFFFFFFFF, int(timestamp_ms), 4)
        + src
        + struct.pack(
            "BBBB",
            int(winner_kind) & 0xFF,
            int(winner_priority) & 0xFF,
            len(items) & 0xFF,
            flags,
        )
        + game_b
        + win_b
        + struct.pack("BBBB", wr, wg, wb, 0)
    )
    if len(hdr) != 129:
        raise RuntimeError(f"bad SemanticCue header size {len(hdr)}")
    body = bytearray()
    for a in items:
        name = (str(a.get("name", "")) or "").encode("ascii", "replace")[:39]
        name = name + b"\x00" * (40 - len(name))
        body += name + struct.pack(
            "BBBB",
            int(a.get("kind", 0)) & 0xFF,
            int(a.get("priority", 0)) & 0xFF,
            0,
            0,
        )
    return hdr + bytes(body)


def parse_get_reply(data: bytes) -> dict:
    if len(data) < 44:
        raise ValueError(f"reply header short ({len(data)})")
    status, revision, age_ms, sequence, frame_count = struct.unpack_from("<IIIII", data, 0)
    source = data[20:44].split(b"\x00", 1)[0].decode("utf-8", "replace")
    frames: List[dict] = []
    off = 44
    if status == SDK_GW_FRAME:
        for _ in range(frame_count):
            if off + 45 > len(data) or data[off : off + 4] != b"GW01":
                break
            seq, ts, ftype = struct.unpack_from("<IQB", data, off + 4)
            src = data[off + 17 : off + 41].split(b"\x00", 1)[0].decode("utf-8", "replace")
            if ftype == 4:
                if off + 129 > len(data):
                    break
                winner_kind, winner_priority, active_count, flags = struct.unpack_from(
                    "<BBBB", data, off + 41
                )
                game = data[off + 45 : off + 77].split(b"\x00", 1)[0].decode("utf-8", "replace")
                winner = data[off + 77 : off + 125].split(b"\x00", 1)[0].decode("utf-8", "replace")
                wash = tuple(data[off + 125 : off + 128])
                payload_n = int(active_count) * 44
                frames.append(
                    {
                        "frame_type": ftype,
                        "sequence": seq,
                        "source": src,
                        "winner_kind": winner_kind,
                        "winner_priority": winner_priority,
                        "active_count": active_count,
                        "flags": flags,
                        "game": game,
                        "winner": winner,
                        "wash_rgb": wash,
                        "payload_bytes": payload_n,
                    }
                )
                off = off + 129 + payload_n
                continue
            device_id, rows, cols, flags = struct.unpack_from("<BBBB", data, off + 41)
            payload_start = off + 45
            if ftype == 3:
                need = 27
                if len(data) - payload_start >= 36:
                    need = 36
                rgb_n = need
            else:
                rgb_n = int(rows) * int(cols) * 3
            frames.append(
                {
                    "frame_type": ftype,
                    "device_id": device_id,
                    "rows": rows,
                    "cols": cols,
                    "sequence": seq,
                    "source": src,
                    "rgb_bytes": rgb_n,
                }
            )
            off = payload_start + rgb_n
    return {
        "status": status,
        "revision": revision,
        "age_ms": age_ms,
        "sequence": sequence,
        "frame_count": frame_count,
        "source": source,
        "frames": frames,
    }


def status_name(s: int) -> str:
    return {SDK_GW_EMPTY: "empty", SDK_GW_UNCHANGED: "unchanged", SDK_GW_FRAME: "frame"}.get(
        s, str(s)
    )
