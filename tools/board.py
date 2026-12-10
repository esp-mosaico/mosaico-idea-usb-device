#!/usr/bin/env python3
"""Drive PORT on a real board through the workspace's mosaico.py (Gateway).

  board.py --device-id ID shot NAME          -> build-test/board/NAME.png (+ .json)
  board.py --device-id ID tap X Y [NAME]     pointer RPC down+up, then optional shot
  board.py --device-id ID status

Taps use the app's pointer RPC (service 0x1001 method 1, '<BBhhHI' with
phase 0 = down, 2 = up, screen pixels), the same contract as Cloudling.
A tap stays pressed between its two RPCs (~1.5 s over Wi-Fi), so a shortcut
key tapped this way is held long enough for the PC to auto-repeat it.
"""
import argparse
import json
import os
import pathlib
import struct
import subprocess
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
VIBE = pathlib.Path(os.environ.get("ESP_MOSAICO_VIBE", ROOT.parent.parent / "src" / "esp-mosaico-vibe"))
IDF_PY_ENV = pathlib.Path.home() / ".espressif/python_env/idf6.2_py3.14_env/bin"
PY = IDF_PY_ENV / "python" if IDF_PY_ENV.is_dir() else pathlib.Path(sys.executable)
OUT = ROOT / "build-test" / "board"


ENDPOINT = os.environ.get("PORT_ENDPOINT")  # e.g. tcp:192.168.1.102:19772 (PORT owns USB)


def mosaico(*args, timeout=120):
    extra = ["--endpoint", ENDPOINT] if ENDPOINT and args and args[0] in ("rpc", "screenshot", "device-status") else []
    cmd = [str(PY), str(VIBE / "mosaico.py"), "--workspace", str(ROOT), "iris", *args, *extra]
    p = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True, timeout=timeout)
    return p.returncode, p.stdout, p.stderr


def pointer(dev, phase, x, y, attempts=3):
    """A Wi-Fi latency spike can outlast the RPC deadline; resending the same
    down or up sample at the same point is harmless, so retry."""
    payload = struct.pack("<BBhhHI", phase, 0, int(x), int(y), 0, 0).hex()
    for attempt in range(1, attempts + 1):
        rc, out, err = mosaico("rpc", "--project", ".", "--device-id", dev, "--payload-hex", payload, "4097", "1")
        if not rc:
            return
        print(f"pointer rpc attempt {attempt}/{attempts} failed ({rc})", file=sys.stderr)
    raise SystemExit(f"pointer rpc failed ({rc}): {err.strip()[-300:]}")


def shot(dev, name, attempts=3):
    """Over Wi-Fi a frame is ~120 sequential chunk reads; on a busy 2.4 GHz
    network that takes 17-60+ s, past mosaico's fixed 60 s cap, so retry."""
    OUT.mkdir(parents=True, exist_ok=True)
    png = OUT / f"{name}.png"
    for attempt in range(1, attempts + 1):
        rc, out, err = mosaico("screenshot", "--project", ".", "--device-id", dev, "--json", str(png))
        (OUT / f"{name}.json").write_text(out or err)
        if not rc:
            print(png)
            return
        print(f"screenshot attempt {attempt}/{attempts} failed ({rc}): {err.strip()[-160:]}", file=sys.stderr)
    raise SystemExit(f"screenshot failed after {attempts} attempts")


def main():
    global ENDPOINT
    ap = argparse.ArgumentParser()
    ap.add_argument("--device-id", required=True)
    ap.add_argument("--endpoint", help="explicit Iris endpoint, e.g. tcp:IP:19772")
    sub = ap.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("shot")
    s.add_argument("name")
    t = sub.add_parser("tap")
    t.add_argument("x", type=int)
    t.add_argument("y", type=int)
    t.add_argument("name", nargs="?")
    t.add_argument("--settle", type=float, default=0.8)
    sub.add_parser("status")
    a = ap.parse_args()
    ENDPOINT = a.endpoint or ENDPOINT
    if a.cmd == "shot":
        shot(a.device_id, a.name)
    elif a.cmd == "tap":
        pointer(a.device_id, 0, a.x, a.y)
        try:
            pointer(a.device_id, 2, a.x, a.y)
        except BaseException:
            try:
                pointer(a.device_id, 2, a.x, a.y, attempts=1)
            except BaseException:
                pass
            raise
        time.sleep(a.settle)
        if a.name:
            shot(a.device_id, a.name)
    else:
        rc, out, err = mosaico("device-status", "--project", ".", "--device-id", a.device_id, "--json")
        if rc:
            raise SystemExit(err.strip() or out.strip() or f"device-status failed ({rc})")
        d = json.loads(out)["device"]
        print(json.dumps({k: d.get(k) for k in ("device_id", "boot_id_text", "firmware_mode", "project_name",
                                                 "app_version", "firmware_sha256", "state")}, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
