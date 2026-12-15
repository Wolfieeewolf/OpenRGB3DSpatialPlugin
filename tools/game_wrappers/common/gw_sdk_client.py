#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""
Shared OpenRGB SDK client for game-wrapper GW01 push/poll (Minecraft-shaped).

Connects to :6742, finds "OpenRGB 3D Spatial LED Control", speaks plugin packets:
  11  kSdkGwGetFrame  — poll snapshot
  12  kSdkGwPushFrame — push concatenated raw GW01 datagrams
"""

from __future__ import annotations

import socket
import struct
from typing import List, Tuple

ORGB_MAGIC = b"ORGB"
NET_REQUEST_PROTOCOL_VERSION = 40
NET_SET_CLIENT_NAME = 50
NET_PLUGIN_LIST = 200
NET_PLUGIN_SPECIFIC = 201

SDK_GW_GET_FRAME = 11
SDK_GW_PUSH_FRAME = 12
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
