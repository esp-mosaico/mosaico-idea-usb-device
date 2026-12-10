#!/usr/bin/env python3
"""Drive PORT on the board through this project's running Gateway (HTTP).

Faster than one mosaico.py process per step, so gestures keep their timing.
The Gateway must already be running for the project (for example while
`mosaico.py iris logs` follows the board).

  audit.py tap X Y [--shot NAME]          down+up at screen pixels
  audit.py swipe X0,Y0 X1,Y1 ... [--shot NAME]
  audit.py shot NAME                       -> build-test/audit/NAME.jpg
  audit.py cam NAME                        CAM 1's live picture (640x480) while it streams
  audit.py usb                             what the Mac enumerates at --location
  audit.py wait-usb TEXT [--timeout S]     seconds until the product name contains TEXT

tap, swipe, shot and cam need the board's Device ID: --device-id ID or PORT_DEVICE.
"""
import argparse
import json
import os
import pathlib
import plistlib
import re
import subprocess
import sys
import time
import urllib.request

ROOT = pathlib.Path(__file__).resolve().parent.parent
VIBE = pathlib.Path(os.environ.get("ESP_MOSAICO_VIBE", ROOT.parent.parent / "src" / "esp-mosaico-vibe"))
IDF_PY_ENV = pathlib.Path.home() / ".espressif/python_env/idf6.2_py3.14_env/bin"
PY = IDF_PY_ENV / "python" if IDF_PY_ENV.is_dir() else pathlib.Path(sys.executable)
OUT = ROOT / "build-test" / "audit"
W = H = 480


def gateway():
    p = subprocess.run([str(PY), str(VIBE / "mosaico.py"), "--workspace", str(ROOT), "iris", "status", "--project", "."],
                       cwd=ROOT, capture_output=True, text=True, timeout=30)
    m = re.search(r"Gateway: running\s+(http://\S+)", p.stdout)
    if not m:
        detail = (p.stderr or p.stdout).strip()
        suffix = f": {detail[-300:]}" if detail else ""
        sys.exit(f"no running Gateway for this project (start `mosaico.py iris logs` first){suffix}")
    return m.group(1)


def post(url, body, timeout=90):
    req = urllib.request.Request(url, data=json.dumps(body).encode(), method="POST",
                                 headers={"Content-Type": "application/json"})
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return r.read(), dict(r.headers)


def norm(x, y):
    return {"x": round(x * 10000 / (W - 1)), "y": round(y * 10000 / (H - 1))}


def gesture(base, dev, pts):
    body = {"begin": norm(*pts[0]), "moves": [norm(*p) for p in pts[1:-1]], "end": norm(*pts[-1])}
    for attempt in range(3):
        try:
            post(f"{base}/v2/devices/{dev}/input", body)
            return
        except Exception as e:  # Wi-Fi latency spikes outlast the RPC deadline
            print(f"input attempt {attempt + 1} failed: {e}", file=sys.stderr)
    sys.exit("input failed")


def shot(base, dev, name, desc=None):
    OUT.mkdir(parents=True, exist_ok=True)
    for attempt in range(3):
        try:
            t0 = time.time()
            data, _ = post(f"{base}/v2/devices/{dev}/screenshot", desc or {}, timeout=120)
            path = OUT / f"{name}.jpg"
            path.write_bytes(data)
            print(f"{path} ({len(data)} bytes, {time.time() - t0:.1f} s)")
            return
        except Exception as e:
            print(f"screenshot attempt {attempt + 1} failed: {e}", file=sys.stderr)
    sys.exit("screenshot failed")


def loc_id(loc):
    bus, rest = loc.split("-", 1)
    v, shift = int(bus) << 24, 20
    for p in rest.split("."):
        v |= int(p) << shift
        shift -= 4
    return v


def usb_names(loc):
    want = loc_id(loc)
    raw = subprocess.run(["ioreg", "-p", "IOUSB", "-a", "-l", "-w0"], capture_output=True).stdout
    if not raw:
        return []
    data = plistlib.loads(raw)
    names = []

    def visit(node):
        if isinstance(node, dict):
            if node.get("locationID") == want and "USB Product Name" in node:
                names.append(node["USB Product Name"])
            for child in node.get("IORegistryEntryChildren", []):
                visit(child)
        elif isinstance(node, list):
            for item in node:
                visit(item)

    visit(data)
    return names


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--device-id", default=os.environ.get("PORT_DEVICE"), help="defaults to $PORT_DEVICE")
    ap.add_argument("--location", default=os.environ.get("PORT_USB", "1-1.2.2.2"))
    sub = ap.add_subparsers(dest="cmd", required=True)
    t = sub.add_parser("tap")
    t.add_argument("x", type=int)
    t.add_argument("y", type=int)
    t.add_argument("--shot")
    s = sub.add_parser("swipe")
    s.add_argument("points", nargs="+")
    s.add_argument("--shot")
    sh = sub.add_parser("shot")
    sh.add_argument("name")
    cm = sub.add_parser("cam")
    cm.add_argument("name")
    sub.add_parser("usb")
    wu = sub.add_parser("wait-usb")
    wu.add_argument("text")
    wu.add_argument("--timeout", type=float, default=15)
    a = ap.parse_args()

    if a.cmd == "usb":
        print(usb_names(a.location) or "(nothing)")
        return 0
    if a.cmd == "wait-usb":
        t0 = time.time()
        while time.time() - t0 < a.timeout:
            if any(a.text in n for n in usb_names(a.location)):
                print(f"{a.text} after {time.time() - t0:.2f} s")
                return 0
            time.sleep(0.1)
        print(f"{a.text} not seen in {a.timeout} s; now {usb_names(a.location)}")
        return 1
    if not a.device_id:
        ap.error("--device-id or PORT_DEVICE is required")
    base = gateway()
    if a.cmd == "cam":
        shot(base, a.device_id, a.name, {"width": 640, "height": 480})
        return 0
    if a.cmd == "tap":
        gesture(base, a.device_id, [(a.x, a.y), (a.x, a.y)])
    elif a.cmd == "swipe":
        gesture(base, a.device_id, [tuple(int(v) for v in p.split(",")) for p in a.points])
    if a.cmd == "shot" or getattr(a, "shot", None):
        if a.cmd != "shot":
            time.sleep(0.8)
        shot(base, a.device_id, a.name if a.cmd == "shot" else a.shot)
    return 0


if __name__ == "__main__":
    sys.exit(main())
