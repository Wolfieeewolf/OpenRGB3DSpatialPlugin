#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Start test: runs a real OpenRGB with the built plugin and pretend RGB devices, plays the part of
a game wrapper, and checks the pretend devices light up.

  start_test.py --plugin libOpenRGB3DSpatialPlugin.so --out shots -- OpenRGB.AppImage

Everything lives in a throwaway config folder; needs a display (xvfb-run on Linux).
"""

import argparse
import json
import os
import shutil
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import time

PORT = 6742   # the port games use
PLUGIN = "OpenRGB 3D Spatial LED Control"
PROFILE = "Start test"
GAME = "DOOMx64vk.exe"   # any game with Razer lighting
KEY_ROWS, KEY_COLS = 6, 22

CLEAN_EXITS = (0, -signal.SIGTERM, 128 + signal.SIGTERM)

PKT_COUNT, PKT_DATA, PKT_VERSION, PKT_NAME = 0, 1, 40, 50
PKT_PLUGIN_LIST, PKT_PLUGIN = 200, 201
GW_GET, GW_PUSH, GW_END = 11, 12, 13


def device(name, kind, zone):
    return {"DeviceName": name, "DeviceType": kind, "DeviceDescription": "Start test device",
            "DeviceLocation": "test:" + kind, "DeviceVersion": "1", "DeviceSerial": kind,
            "DeviceZones": [zone]}


def strip_zone(count):
    return {"name": "Strip", "type": "linear", "leds_min": count, "leds_max": count, "leds_count": count}


# OpenRGB reads a custom device's matrix_width as its rows and matrix_height as its columns.
KEYS = {"name": "Keys", "type": "matrix", "leds_min": KEY_ROWS * KEY_COLS, "leds_max": KEY_ROWS * KEY_COLS,
        "leds_count": KEY_ROWS * KEY_COLS, "matrix_height": KEY_COLS, "matrix_width": KEY_ROWS,
        "matrix_map": [[r * KEY_COLS + c for c in range(KEY_COLS)] for r in range(KEY_ROWS)]}
DEVICES = [device("Test Keyboard", "keyboard", KEYS), device("Test Mouse", "mouse", strip_zone(5)),
           device("Test Strip", "led_strip", strip_zone(30))]


def vec(x, y, z):
    return {"x": x, "y": y, "z": z}


def placed(dev, x, y, z):
    return {"name": dev["DeviceName"], "location": dev["DeviceLocation"], "type": "physical",
            "led_spacing_mm": vec(19, 19, 19), "granularity": 0, "item_idx": 0, "display_color": 0xFFFFFF,
            "led_mappings": [{"zone_index": 0, "led_index": i} for i in range(dev["DeviceZones"][0]["leds_count"])],
            "transform": {"position": vec(x, y, z), "rotation": vec(0, 0, 0), "scale": vec(1, 1, 1)}}


def spatial_profile():
    layout = {"format": "OpenRGB3DSpatialLayout", "version": 7,
              "grid": {"dimensions": {"x": 10, "y": 10, "z": 10}, "snap_enabled": False, "scale_mm": 10.0},
              "room": {"width": 3000.0, "depth": 3000.0, "height": 2500.0},
              "controllers": [placed(DEVICES[0], 0, 75, 0), placed(DEVICES[1], 40, 75, 0),
                              placed(DEVICES[2], 0, 200, 60)],
              "reference_points": [], "display_planes": [], "zones": {"zones": []}}
    layer = {"id": 1, "name": "Game wrapper capture", "effect_type": "GameWrapperCapture", "enabled": True,
             "zone_index": -1, "blend_mode": 0, "effect_settings": {}}
    # Not playing: the game has to start the lights by itself.
    effects = {"version": 9, "stack": [layer], "selected_stack_index": 0, "playing": False}
    return {"profile_version": 1, "layout": layout, "effects": effects}


def write_config(folder, plugin_files):
    plugins = os.path.join(folder, "plugins")
    os.makedirs(plugins)
    os.makedirs(os.path.join(folder, "profiles"))
    for path in plugin_files:
        target = os.path.join(plugins, os.path.basename(path.rstrip("/")))
        if os.path.isdir(path):
            shutil.copytree(path, target, symlinks=True)
        else:
            shutil.copy(path, target)
    settings = {"DebugDevices": {"CustomDevices": DEVICES},
                "ProfileManager": {"open_profile": {"enabled": True, "name": PROFILE}}}
    with open(os.path.join(folder, "OpenRGB.json"), "w", encoding="utf-8") as f:
        json.dump(settings, f)
    profile = {"profile_name": PROFILE, "profile_version": 6, "controllers": [],
               "plugins": {PLUGIN: spatial_profile()}}
    with open(os.path.join(folder, "profiles", PROFILE + ".json"), "w", encoding="utf-8") as f:
        json.dump(profile, f)


class Client:
    """The little of OpenRGB's SDK the test needs, as an old (protocol 4) client: devices go by index
    and each device's data ends with its colours."""

    def __init__(self):
        self.sock = socket.create_connection(("127.0.0.1", PORT), timeout=10)
        self.send(0, PKT_NAME, b"start_test\0")
        self.ask(0, PKT_VERSION, struct.pack("<I", 4))
        self.plugin = self.find_plugin()

    def send(self, dev, pkt, body=b""):
        self.sock.sendall(b"ORGB" + struct.pack("<III", dev, pkt, len(body)) + body)

    def exactly(self, count):
        data = b""
        while len(data) < count:
            part = self.sock.recv(count - len(data))
            if not part:
                raise ConnectionError("OpenRGB closed the connection")
            data += part
        return data

    def ask(self, dev, pkt, body=b""):
        self.send(dev, pkt, body)
        while True:   # other news (device list changed) can arrive in between
            magic, _, got, size = struct.unpack("<4sIII", self.exactly(16))
            if magic != b"ORGB":
                raise ConnectionError("not an OpenRGB reply")
            reply = self.exactly(size)
            if got == pkt:
                return reply

    def find_plugin(self):
        data = self.ask(0, PKT_PLUGIN_LIST)
        count = struct.unpack_from("<H", data, 4)[0]
        pos = 6
        for _ in range(count):
            texts = []
            for _ in range(3):
                size = struct.unpack_from("<H", data, pos)[0]
                texts.append(data[pos + 2:pos + 2 + size].rstrip(b"\0").decode("utf-8", "replace"))
                pos += 2 + size
            index = struct.unpack_from("<I", data, pos)[0]
            pos += 8
            if texts[0] == PLUGIN:
                return index
        return None

    def device_count(self):
        return struct.unpack_from("<I", self.ask(0, PKT_COUNT))[0]

    def colours(self, index, leds):
        data = self.ask(index, PKT_DATA, struct.pack("<I", 4))
        if struct.unpack_from("<H", data, len(data) - 2 - 4 * leds)[0] != leds:
            raise ValueError("device %d does not end with %d colours" % (index, leds))
        tail = data[-4 * leds:]
        return [tuple(tail[i:i + 3]) for i in range(0, len(tail), 4)]

    def wrapper(self, command, body):
        reply = self.ask(self.plugin, PKT_PLUGIN, struct.pack("<I", command) + body)
        return struct.unpack_from("<II", reply)


def grid(channel, rows, cols, rgb, sequence):
    return (b"GW01" + struct.pack("<IQB", sequence, int(time.time() * 1000), 2) + GAME.encode().ljust(24, b"\0")
            + struct.pack("BBBB", channel, rows, cols, 1) + rgb)


def mostly(colours, channel):
    """How many LEDs clearly show this channel (0 red, 1 green, 2 blue)."""
    return sum(1 for c in colours if c[channel] > 60 and c[channel] > 2 * max(c[i] for i in range(3) if i != channel))


class Test:
    def __init__(self, args):
        self.args = args
        self.failed = []
        self.config = tempfile.mkdtemp(prefix="openrgb-start-test-", dir=args.work)
        self.proc = None
        self.client = None

    def check(self, ok, text):
        print(("ok    " if ok else "FAIL  ") + text, flush=True)
        if not ok:
            self.failed.append(text)
        return ok

    def log_text(self):
        text = ""
        for folder, _, names in os.walk(self.config):
            for name in names:
                if name.endswith(".log"):
                    with open(os.path.join(folder, name), encoding="utf-8", errors="replace") as f:
                        text += f.read()
        with open(os.path.join(self.args.out, "openrgb-output.txt"), encoding="utf-8", errors="replace") as f:
            return text + f.read()

    def wait(self, seconds, ready):
        end = time.time() + seconds
        while time.time() < end and self.proc.poll() is None:
            if ready():
                return True
            time.sleep(0.5)
        return False

    def shot(self, name):
        if self.args.screenshot:
            subprocess.call(self.args.screenshot.replace("{}", os.path.join(self.args.out, name + ".png")), shell=True)

    def connect(self):
        try:
            self.client = Client()
            return self.client.plugin is not None and self.client.device_count() >= len(DEVICES)
        except (OSError, struct.error):
            return False

    def command(self, config):
        return self.args.openrgb + ["--config", config, "--gui", "--server", "--server-port", str(PORT),
                                    "--noautoconnect", "--loglevel", "6"]

    def run(self):
        write_config(self.config, self.args.plugin)
        command = self.command(self.config)
        output = open(os.path.join(self.args.out, "openrgb-output.txt"), "wb")
        self.proc = subprocess.Popen(command, stdout=output, stderr=subprocess.STDOUT, start_new_session=True)

        loaded = self.wait(90, lambda: "[OpenRGB3DSpatialPlugin]" in self.log_text() and
                           "loaded: built with Qt" in self.log_text())
        self.check(loaded, "OpenRGB starts and loads the plugin")
        for line in self.log_text().splitlines():
            if "loaded: built with Qt" in line or "cannot be loaded" in line or "Qt mismatch" in line:
                print("      " + line.strip())
        if not loaded:
            return
        self.check("Qt mismatch" not in self.log_text(), "the plugin's Qt suits OpenRGB's Qt")
        if not self.check(self.wait(60, self.connect), "the SDK lists the plugin and the pretend devices"):
            return
        time.sleep(5)
        self.shot("1-started")
        if self.args.show_tab:
            subprocess.call(self.args.show_tab, shell=True)
            time.sleep(3)
            self.shot("2-plugin-tab")
        self.play_game()
        self.quit()

    def play_game(self):
        keys, mouse = KEY_ROWS * KEY_COLS, 5
        before = self.client.colours(0, keys)
        self.check(mostly(before, 0) == 0, "the lights wait for a game")
        half = KEY_COLS // 2
        key_rgb = (b"\xff\0\0" * half + b"\0\0\xff" * (KEY_COLS - half)) * KEY_ROWS
        accepted = 0
        for n in range(150):
            frames = grid(0, KEY_ROWS, KEY_COLS, key_rgb, 2 * n + 1) + grid(1, 9, 7, b"\0\xff\0" * 63, 2 * n + 2)
            accepted += self.client.wrapper(GW_PUSH, frames)[1] == 0
            time.sleep(1 / 30)
            if n == 120:
                self.shot("3-game")
        self.check(accepted == 150, "the plugin takes a wrapper's frames (%d of 150)" % accepted)
        self.check(self.client.wrapper(GW_GET, struct.pack("<I", 0))[1] == 2, "the plugin hands the last frame back")
        after, mouse_after = self.client.colours(0, keys), self.client.colours(1, mouse)
        red, blue, green = mostly(after, 0), mostly(after, 2), mostly(mouse_after, 1)
        self.check(red >= keys // 3 and blue >= keys // 3,
                   "the keyboard shows the game's two colours (%d red, %d blue of %d)" % (red, blue, keys))
        print("      first row: %s" % after[:KEY_COLS])
        self.check(green == mouse, "the mouse shows the game's colour (%d of %d green)" % (green, mouse))
        self.client.wrapper(GW_END, GAME.encode().ljust(24, b"\0"))
        dark = self.wait(15, lambda: max(max(c) for c in self.client.colours(0, keys)) < 10)
        self.check(dark, "the lights go out when the game ends")
        self.shot("4-ended")

    def quit(self):
        self.check(self.proc.poll() is None, "OpenRGB is still running")
        if self.args.close:
            # OpenRGB's Linux SIGTERM handler calls quit() inside the signal, which can crash mid-repaint.
            subprocess.call(self.args.close, shell=True)
        else:
            os.killpg(self.proc.pid, signal.SIGTERM)
        try:
            code = self.proc.wait(30)
        except subprocess.TimeoutExpired:
            code = None
        if not self.check(code in CLEAN_EXITS, "OpenRGB closes cleanly (exit %s)" % code):
            self.quit_without_plugin()

    def quit_without_plugin(self):
        """Says whether OpenRGB on its own closes any better."""
        config = os.path.join(self.config, "no-plugin")
        write_config(config, [])
        with open(os.path.join(self.args.out, "openrgb-without-plugin.txt"), "wb") as output:
            proc = subprocess.Popen(self.command(config), stdout=output, stderr=subprocess.STDOUT,
                                    start_new_session=True)
            time.sleep(15)
            os.killpg(proc.pid, signal.SIGTERM)
            try:
                print("      without the plugin: exit %s" % proc.wait(30))
            except subprocess.TimeoutExpired:
                os.killpg(proc.pid, signal.SIGKILL)
                print("      without the plugin: does not close")

    def finish(self):
        if self.proc and self.proc.poll() is None:
            os.killpg(self.proc.pid, signal.SIGKILL)
        elif self.proc and self.proc.returncode:
            print("OpenRGB exit code: %d" % self.proc.returncode)
        with open(os.path.join(self.args.out, "openrgb-log.txt"), "w", encoding="utf-8") as f:
            f.write(self.log_text())
        shutil.rmtree(self.config, ignore_errors=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--plugin", action="append", required=True, help="the plugin, or a library it needs")
    parser.add_argument("--out", required=True, help="folder for the log and pictures")
    parser.add_argument("--screenshot", help="command that takes a picture; {} is the file")
    parser.add_argument("--show-tab", help="command that brings the plugin's tab to the front")
    parser.add_argument("--close", help="command that closes OpenRGB's window, as a person would")
    parser.add_argument("--work", help="where to make the config folder")
    parser.add_argument("openrgb", nargs="+", help="-- then the command that starts OpenRGB")
    args = parser.parse_args()
    os.makedirs(args.out, exist_ok=True)

    test = Test(args)
    try:
        test.run()
    except (OSError, ValueError, struct.error) as error:
        test.check(False, "%s: %s" % (type(error).__name__, error))
    finally:
        test.finish()
    print("%d failed" % len(test.failed))
    return 1 if test.failed else 0


if __name__ == "__main__":
    sys.exit(main())
