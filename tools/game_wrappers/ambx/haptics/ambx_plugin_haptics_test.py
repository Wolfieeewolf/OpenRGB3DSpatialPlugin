"""Test the plugin's amBX fan/rumble output: push GW01 AmbxAux frames into the Spatial
plugin over the SDK (like an amBX game shim), then end the session.

Needs OpenRGB (amBX fan/rumble build) with its SDK server on, and a Game wrapper effect running.
Cells NW0 N1 NE2 / W3 C4 E5 / SW6 S7 SE8: W column = left, E = right, centre = both.
"""
import os, struct, sys, time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "common"))
from gw_sdk_client import OpenRgbSdkClient  # noqa: E402

SRC = "ambx:hapticstest"
seq = 0

def aux(fan=None, rum=None, wave=None, speed=None):
    global seq
    seq += 1
    fan = fan or {}
    rum = rum or {}
    wave = wave or {}
    speed = speed or {}
    src = SRC.encode()[:23].ljust(24, b"\0")
    hdr = b"GW01" + struct.pack("<IQB", seq, int(time.time() * 1000), 3) + src + bytes([0, 1, 9, 1])
    assert len(hdr) == 45
    rgb = b"".join(bytes([int(fan.get(i, 0) * 255), int(rum.get(i, 0) * 255), int(speed.get(i, 1) * 255)]) for i in range(9))
    waves = bytes(wave.get(i, 0) for i in range(9))
    return hdr + rgb + waves

c = OpenRgbSdkClient(client_name="ambx_haptics_test")

def push(blob, label):
    st, n = c.push_gw_frames(blob)
    print(time.strftime("%H:%M:%S"), label, "status", st, "accepted", n)

W, E, C = 3, 5, 4
push(aux(fan={W: 0.5}), "fan west (left)"); time.sleep(2)
push(aux(), "off"); time.sleep(1)
push(aux(fan={E: 0.5}), "fan east (right)"); time.sleep(2)
push(aux(), "off"); time.sleep(1.5)
for _ in range(3):
    push(aux(rum={W: 1.0}, wave={W: 2}), "rumble west thud"); time.sleep(0.35)
    push(aux(), "off"); time.sleep(0.4)
time.sleep(1.0)
for _ in range(3):
    push(aux(rum={E: 1.0}, wave={E: 2}), "rumble east thud"); time.sleep(0.35)
    push(aux(), "off"); time.sleep(0.4)
time.sleep(1.0)
push(aux(rum={C: 0.8}, wave={C: 5}, speed={C: 0.5}), "rumble centre road (both)"); time.sleep(2)
push(aux(fan={C: 0.6}), "fan centre (both)"); time.sleep(2)
c.end_session(SRC)
print(time.strftime("%H:%M:%S"), "session ended (should go still)")
