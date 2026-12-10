#!/usr/bin/env python3
"""Bounded regression on one explicitly identified PORT board; no firmware writes.

Before running, quit PORT Display and return the board to HOME with the AI key.
Results and native board frames are saved locally. This is a fixed test runner,
not a remote command server; it does not change network or OS permissions.
"""
import argparse
import hashlib
import io
import json
import os
import pathlib
import plistlib
import signal
import subprocess
import sys
import time

from PIL import Image

import audit
import net_check

ROOT = pathlib.Path(__file__).resolve().parent.parent
MODES = [("Display", 102), ("Audio", 184), ("Camera", 266), ("Input", 348), ("Network", 430)]
BACK, CANCEL, CONFIRM = (62, 24), (130, 411), (350, 411)


def expected_firmware_identity(root):
    build = root / "build"
    project = json.loads((build / "project_description.json").read_text())
    if project["project_name"] != "usb_device" or not project["project_version"]:
        raise ValueError("build/project_description.json does not describe a versioned usb_device build")
    return project["project_version"], hashlib.sha256((build / "usb_device.elf").read_bytes()).hexdigest()


def usb_nodes():
    data = plistlib.loads(subprocess.check_output(["ioreg", "-p", "IOUSB", "-a", "-l", "-w0"]))
    found = []

    def visit(n):
        if "USB Product Name" in n:
            found.append(n)
        for child in n.get("IORegistryEntryChildren", []):
            visit(child)
    for n in data if isinstance(data, list) else [data]:
        visit(n)
    return found


def usb_product_names(mode):
    return (f"ESP-Mosaico {mode}", f"PORT {mode}")


def has_sheet(im):
    # Four interior points of the solid orange confirmation button. The HOME
    # lanes have no such filled button. JPEG tolerances cover the board backend.
    for point in ((280, 395), (430, 395), (280, 430), (430, 430)):
        r, g, b = im.getpixel(point)[:3]
        if not (r > 200 and 35 < g < 130 and b < 55):
            return False
    return True


class Run:
    def __init__(self, args):
        self.args = args
        self.device = args.device_id
        # The Device ID ends with the board's MAC, which PORT reports as its USB serial.
        self.serial = self.device[-12:].upper()
        self.out = ROOT / "build-test/device-regression"
        self.out.mkdir(parents=True, exist_ok=True)
        self.log = (self.out / "run.txt").open("w", buffering=1)
        self.results, self.children, self.base = [], [], None
        self.summary = {"device_id": self.device, "status": "running", "checks": self.results,
                        "manual_pending": ["physical Mac sleep/wake", "finger/Boot held during disconnect or touch disable",
                                           "PORT Display 1.3 virtual-display recovery"]}
        self.save()

    def say(self, line):
        print(line, flush=True)
        self.log.write(line + "\n")

    def save(self):
        path = self.out / "result.json"
        tmp = path.with_suffix(".tmp")
        tmp.write_text(json.dumps(self.summary, indent=2) + "\n")
        tmp.replace(path)

    def check(self, name, ok, detail=None, fatal=True):
        self.results.append({"name": name, "pass": bool(ok), "detail": detail})
        self.save()
        self.say(f"{'PASS' if ok else 'FAIL'} {name}: {detail}")
        if not ok and fatal:
            raise RuntimeError(name)

    def cli(self, *args, timeout=120):
        cmd = [str(audit.PY), str(audit.VIBE / "mosaico.py"), "--workspace", str(ROOT), "iris", *args]
        p = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True, timeout=timeout)
        if p.returncode:
            raise RuntimeError(f"iris {args[0]}: {(p.stderr or p.stdout).strip()[-1200:]}")
        return p.stdout

    def status(self, name):
        data = json.loads(self.cli("device-status", "--project", ".", "--device-id", self.device,
                                   "--endpoint", self.args.endpoint, "--json"))
        (self.out / f"{name}.json").write_text(json.dumps(data, indent=2) + "\n")
        d = data["device"]
        if d.get("device_id") != self.device or d.get("stale") or d.get("state") != "idle":
            raise RuntimeError(f"target identity/presence: {d.get('device_id')} {d.get('state')}")
        return d

    def target(self, absent_ok=False):
        hits = [n for n in usb_nodes() if str(n.get("USB Serial Number", "")).upper() == self.serial]
        if absent_ok and not hits:
            return None
        if len(hits) != 1:
            raise RuntimeError(f"expected exactly one USB serial {self.serial}; found {len(hits)}")
        return hits[0]

    def wait_mode(self, mode, timeout=12):
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            node = self.target(absent_ok=True)  # absent while the board re-enumerates
            if node and node.get("USB Product Name") in usb_product_names(mode):
                return True
            time.sleep(0.15)
        return False

    def tap(self, point):
        audit.gesture(self.base, self.device, [point, point])
        time.sleep(0.5)

    def shot(self, name, desc=None):
        data, _ = audit.post(f"{self.base}/v2/devices/{self.device}/screenshot", desc or {}, timeout=120)
        im = Image.open(io.BytesIO(data)).convert("RGB")
        self.check(f"native frame {name}", im.size == ((640, 480) if desc else (480, 480)), im.size)
        (self.out / f"{name}.jpg").write_bytes(data)
        return im

    def spawn(self, name, cmd):
        f = (self.out / f"{name}.log").open("w")
        p = subprocess.Popen(cmd, cwd=ROOT, stdout=f, stderr=subprocess.STDOUT)
        self.children.append((p, f))
        return p

    def stop(self, p):
        if p.poll() is None:
            p.send_signal(signal.SIGINT)
            try:
                p.wait(timeout=8)
            except subprocess.TimeoutExpired:
                p.terminate()
                try:
                    p.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    p.kill()
                    p.wait(timeout=5)

    def select(self, mode, y):
        self.say(f"Selecting {mode}")
        t0 = time.monotonic()
        if mode == "Network":
            # NETWORK can take the link before the RPC reply. Never retry it.
            point = audit.norm(400, y)
            try:
                audit.post(f"{self.base}/v2/devices/{self.device}/input",
                           {"begin": point, "moves": [], "end": point}, timeout=15)
            except Exception as e:
                self.say(f"NETWORK tap reply unavailable; USB identity decides: {e}")
        else:
            self.tap((400, y))
        ok = self.wait_mode(mode)
        if not ok:
            self.shot(f"unexpected-{mode}")
        self.check(f"enumerated {mode}", ok, {"seconds": round(time.monotonic() - t0, 2)})
        time.sleep(1.5)  # page-open and touch guard

    def select_after_stream(self, mode, y, timeout=20):
        # macOS keeps reading a UVC stream for seconds after its client exits, and
        # the board rightly asks first until then; once it stops, the switch is direct.
        self.say(f"Selecting {mode} once the stream has stopped")
        t0 = time.monotonic()
        while True:
            self.tap((400, y))
            if self.wait_mode(mode, 3):
                break
            if not has_sheet(self.shot(f"still-streaming-{mode}")) or time.monotonic() - t0 > timeout:
                self.check(f"enumerated {mode} after the stream", False, {"seconds": round(time.monotonic() - t0, 2)})
            self.tap(CANCEL)
            time.sleep(1.5)
        self.check(f"enumerated {mode} after the stream", True, {"seconds": round(time.monotonic() - t0, 2)})
        time.sleep(1.5)

    def stop_network(self):
        rc = net_check.cmd_dhcp(argparse.Namespace(timeout=30))
        self.check("NETWORK DHCP", rc == 0)
        dev, mac = net_check.port_iface()
        self.check("NETWORK card belongs to target", mac == self.serial.lower(), {"interface": dev, "mac": mac})
        self.check("NETWORK stop datagram", net_check.cmd_stop(None) == 0)
        end = time.monotonic() + 75
        last = None
        while time.monotonic() < end:
            try:
                self.status("after-network")
                self.check("NETWORK restores Iris", True)
                return
            except Exception as e:
                last = str(e)
                time.sleep(2)
        self.check("NETWORK restores Iris", False, last)

    def main(self):
        running = subprocess.run(["pgrep", "-f", "Contents/MacOS/PORT Display"], capture_output=True).returncode == 0
        self.check("PORT Display closed before isolated test", not running,
                   "Quit PORT Display from its menu before running; the runner does not terminate it")
        want_version, want = expected_firmware_identity(ROOT)
        before = self.status("status-before")
        self.summary["runtime_before"] = before
        self.check("running firmware identity", before.get("app_version") == want_version and
                   before.get("firmware_sha256") == want and before.get("project_name") == "usb_device",
                   {"version": before.get("app_version"), "expected_version": want_version,
                    "sha": before.get("firmware_sha256")})
        self.check("healthy retained application", before.get("lifecycle_state") == 2 and
                   before.get("crash_count") == 0 and not before.get("crash_recovery_pending"))
        self.summary["usb_before"] = {k: self.target().get(k) for k in
                                     ("USB Serial Number", "USB Product Name", "locationID")}
        self.spawn("board-logs", [str(audit.PY), str(audit.VIBE / "mosaico.py"), "--workspace", str(ROOT), "iris",
                                  "logs", "--project", ".", "--device-id", self.device, "--endpoint", self.args.endpoint,
                                  "--timeout", "1800"])
        for _ in range(20):
            try:
                self.base = audit.gateway()
                break
            except SystemExit:
                time.sleep(1)
        self.check("project Gateway available", self.base is not None)
        self.shot("home-start")
        self.tap((418, 24))
        self.shot("settings-version")
        self.tap(BACK)

        for r in range(self.args.rounds):
            for mode, y in MODES:
                self.select(mode, y)
                if mode == "Network":
                    self.stop_network()  # PORT STOP returns HOME in the previous mode.
                else:
                    if r == 0:
                        self.shot(f"page-{mode}")
                    self.tap(BACK)
            self.say(f"Completed mode round {r + 1}/{self.args.rounds}")

        # Completed audio loopback: no change to the Mac's default devices.
        from audio_loop import helper
        helper()  # Compile before timing the active-stream confirmation check.
        self.select("Audio", 184)
        cmd = [sys.executable, "tools/audio_loop.py", "--seconds", "6", "--amp", "0.025",
               "--wav", str(self.out / "audio.wav")]
        audio = self.spawn("audio-loop", cmd)
        time.sleep(3)
        self.check("audio host still running", audio.poll() is None)
        self.tap(BACK)
        self.tap((400, 266))
        self.check("active AUDIO asks before switching", has_sheet(self.shot("audio-busy-sheet")))
        self.tap(CANCEL)
        self.check("AUDIO cancel preserves USB mode", self.wait_mode("Audio", 2))
        audio.wait(timeout=45)
        self.check("speaker/microphone loopback", audio.returncode == 0,
                   (self.out / "audio-loop.log").read_text()[-900:], fatal=False)

        # Capture a real UVC stream while selecting another mode from HOME.
        self.select("Camera", 266)
        if self.args.no_cam1:
            self.summary["manual_pending"].append("CAM 1 live picture (no camera module in the left slot)")
        else:
            self.shot("camera-native", {"width": 640, "height": 480})
        capture = self.spawn("camera", ["ffmpeg", "-nostdin", "-hide_banner", "-loglevel", "info", "-y",
                            "-f", "avfoundation", "-framerate", "30", "-video_size", "640x480",
                            "-i", f"{self.args.camera}:none", "-t", "30", "-an", "-f", "framemd5",
                            str(self.out / "camera.md5")])
        time.sleep(3)
        self.check("UVC host still capturing", capture.poll() is None)
        self.tap(BACK)
        self.tap((400, 102))
        self.check("active CAMERA asks before switching", has_sheet(self.shot("camera-busy-sheet")))
        self.tap(CANCEL)
        self.check("CAMERA cancel preserves USB mode", self.wait_mode("Camera", 2))
        capture.wait(timeout=45)
        lines = [x for x in (self.out / "camera.md5").read_text().splitlines() if x and not x.startswith("#")]
        distinct = len({x.rsplit(",", 1)[-1].strip() for x in lines})
        detail = {"frames": len(lines), "distinct": distinct, "duration_requested_s": 30}
        if self.args.no_cam1:  # the no-module card does not change
            self.check("UVC keeps streaming the no-module card", capture.returncode == 0 and len(lines) >= 600, detail)
        else:
            self.check("UVC delivers changing pictures", capture.returncode == 0 and len(lines) >= 600 and distinct >= 360,
                       detail)

        self.select_after_stream("Display", 102)
        self.check("only target owns DISPLAY PID", len([n for n in usb_nodes() if n.get("idVendor") == 0x303A and
                   n.get("idProduct") == 0x2986]) == 1)
        for attempt in range(2):
            mirror = self.spawn(f"display-pattern-{attempt}", [sys.executable, "tools/port_mirror.py", "--pattern",
                                                                "--seconds", "90"])
            time.sleep(6)
            self.check(f"DISPLAY host alive {attempt}", mirror.poll() is None)
            self.shot(f"display-live-{attempt}")
            self.stop(mirror)  # Sends CMD_QUIT; the guide and back target return.
            time.sleep(1.5)
            self.shot(f"display-guide-{attempt}")
        self.tap(BACK)
        mirror = self.spawn("display-busy", [sys.executable, "tools/port_mirror.py", "--pattern", "--seconds", "90"])
        time.sleep(3)
        self.tap((400, 184))
        self.check("active DISPLAY asks before switching", has_sheet(self.shot("display-busy-sheet")))
        self.tap(CANCEL)
        self.check("DISPLAY cancel preserves USB mode", self.wait_mode("Display", 2))
        self.tap((400, 184))
        self.check("DISPLAY confirmation remains available", has_sheet(self.shot("display-switch-sheet")))
        self.tap(CONFIRM)
        self.check("confirmed switch interrupts DISPLAY", self.wait_mode("Audio"))
        self.stop(mirror)
        time.sleep(1.5)
        self.tap(BACK)
        self.select("Input", 348)
        self.tap(BACK)

        after = self.status("status-after")
        self.summary["runtime_after"] = after
        self.check("same boot and SHA after regression", after.get("boot_id_text") == before.get("boot_id_text") and
                   after.get("firmware_sha256") == want and after.get("crash_count") == 0)
        self.check("internal heap remains within 16 KiB of baseline",
                   after.get("free_internal", 0) >= before.get("free_internal", 0) - 16384,
                   {"before": before.get("free_internal"), "after": after.get("free_internal"),
                    "stack_free_min": after.get("task_stack_free_min_bytes")})
        self.shot("home-finish")
        self.summary["status"] = ("automated_passed_manual_pending" if all(c["pass"] for c in self.results)
                                  else "automated_failed_manual_pending")

    def finish(self):
        for p, f in reversed(self.children):
            try:
                self.stop(p)
            except Exception as e:
                self.say(f"Cleanup child note: {e}")
            finally:
                f.close()
        # An interrupted NETWORK check must not leave the board's Iris link
        # taken over. Never send a stop through a different board's card.
        try:
            if self.target().get("USB Product Name") in usb_product_names("Network") and net_check.port_iface()[1] == self.serial.lower():
                self.say(f"NETWORK cleanup result: {net_check.cmd_stop(None)}")
        except Exception as e:
            self.say(f"Cleanup note: {e}")
        self.save()
        self.say(f"Result: {self.summary['status']}; files: {self.out}")
        self.log.close()


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--device-id", default=os.environ.get("PORT_DEVICE"),
                    help="the board's ESP-Iris Device ID (default: $PORT_DEVICE)")
    ap.add_argument("--endpoint", default="tcp:192.168.1.102:19772")
    ap.add_argument("--rounds", type=int, choices=range(1, 11), default=3)
    ap.add_argument("--camera", default="ESP-Mosaico Camera",
                    help="AVFoundation camera name (default: ESP-Mosaico Camera; PORT Camera for older firmware)")
    ap.add_argument("--no-cam1", action="store_true",
                    help="no camera module in the left slot: skip CAM 1's live picture checks")
    ap.add_argument("--home-ready", action="store_true", required=True,
                    help="confirm the board is on HOME and PORT Display is quit")
    args = ap.parse_args()
    if not args.device_id:
        ap.error("--device-id or PORT_DEVICE is required")
    run = Run(args)
    try:
        run.main()
    except (Exception, KeyboardInterrupt) as e:
        run.summary.update(status="failed", error=str(e))
        run.say(f"STOP: {e}")
    finally:
        run.finish()
    return 0 if run.summary["status"] == "automated_passed_manual_pending" else 1


if __name__ == "__main__":
    sys.exit(main())
