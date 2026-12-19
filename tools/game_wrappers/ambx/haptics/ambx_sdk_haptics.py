"""Drive the amBX fans and rumble through the OpenRGB SDK server (packet 1130).

Needs the OpenRGB build with the amBX fan/rumble add-ons (keys fan_left, fan_right,
rumble_left, rumble_right), with its SDK server started.

  python ambx_sdk_haptics.py test                 left fan, right fan, 3 left + 3 right rumble bursts
  python ambx_sdk_haptics.py set FL FR RL RR      set levels 0..255 and leave them (device holds them)
  python ambx_sdk_haptics.py hold                 same as: set 128 128 80 80
  python ambx_sdk_haptics.py off                  all zero
Options: --host 127.0.0.1 --port 6742
"""
import argparse, json, socket, struct, sys, time

PKT_CONTROLLER_COUNT = 0
PKT_CONTROLLER_DATA = 1
PKT_SET_DEVICE_SPECIFIC_CONFIG = 1130


def hdr(dev, pid, size):
    return b"ORGB" + struct.pack("<III", dev, pid, size)


def recv_exact(s, n):
    b = b""
    while len(b) < n:
        c = s.recv(n - len(b))
        if not c:
            raise ConnectionError("OpenRGB closed the connection")
        b += c
    return b


def recv_id(s, want):
    while True:
        h = recv_exact(s, 16)
        _, pid, size = struct.unpack("<III", h[4:])
        data = recv_exact(s, size)
        if pid == want:
            return data


def find_ambx(s):
    # Protocol 0 (no version request): controller id = list index.
    s.sendall(hdr(0, PKT_CONTROLLER_COUNT, 0))
    count = struct.unpack("<I", recv_id(s, PKT_CONTROLLER_COUNT)[:4])[0]
    for i in range(count):
        s.sendall(hdr(i, PKT_CONTROLLER_DATA, 0))
        if b"amBX" in recv_id(s, PKT_CONTROLLER_DATA):
            return i
    sys.exit("amBX not found among %d controllers" % count)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("mode", choices=["test", "set", "hold", "off"])
    ap.add_argument("levels", nargs="*", type=int)
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=6742)
    a = ap.parse_args()

    s = socket.create_connection((a.host, a.port), timeout=5)
    idx = find_ambx(s)
    print("amBX at controller index", idx)
    s.settimeout(0.05)

    def send(fl=0, fr=0, rl=0, rr=0):
        js = json.dumps({"fan_left": fl, "fan_right": fr, "rumble_left": rl, "rumble_right": rr}).encode()
        s.sendall(hdr(idx, PKT_SET_DEVICE_SPECIFIC_CONFIG, len(js)) + js)
        print(time.strftime("%H:%M:%S"), js.decode())
        try:  # drain the device-list updates the server sends back
            while s.recv(65536):
                pass
        except OSError:
            pass

    if a.mode == "set":
        if len(a.levels) != 4:
            sys.exit("set needs 4 levels: FL FR RL RR")
        send(*a.levels)
    elif a.mode == "hold":
        send(128, 128, 80, 80)
    elif a.mode == "off":
        send()
    else:
        send(fl=128); time.sleep(2); send(); time.sleep(1)
        send(fr=128); time.sleep(2); send(); time.sleep(1.5)
        for _ in range(3):
            send(rl=255); time.sleep(0.3); send(); time.sleep(0.4)
        time.sleep(1.1)
        for _ in range(3):
            send(rr=255); time.sleep(0.3); send(); time.sleep(0.4)
        send()
    s.close()


if __name__ == "__main__":
    main()
