#!/usr/bin/env python3
"""PORT Display end-to-end checks on the selected board; no firmware writes.

A touch held on the board's live DISPLAY page is a held left button on the Mac.
Checks that it is let go when touch control is switched off (the app's menu), when
the app quits, and when the board drops off USB (an Iris restart, which the Mac
sees as a pulled cable); and that the ESP-Mosaico display and its picture come back after
each, and after DISPLAY -> AUDIO -> DISPLAY. The board is driven over Wi-Fi Iris,
PORT Display through System Events (its status-bar menu), and the Mac is read with
tools/macstate.m. The Boot key (right button) and a real Mac sleep need hands.

  display_live.py --device-id ID --endpoint tcp:IP:19772      (PORT Display quit, board on HOME)
"""
import argparse
import io
import json
import os
import pathlib
import struct
import subprocess
import sys
import threading
import time
import urllib.request
import uuid

from PIL import Image, ImageChops

import audit
from device_regression import BACK, CONFIRM, expected_firmware_identity, has_sheet, usb_nodes, usb_product_names

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT = ROOT / "build-test/display-live"
APP = pathlib.Path.home() / "Applications/PORT Display.app"
BUNDLE = "com.espressif.mosaico.port-display"
HELPER = ROOT / "build-mac/macstate"
VID, PID = 0x303A, 0x2986
HOLD = (240, 240)  # The middle of the live picture and the ESP-Mosaico display.
LANE = {"Display": 102, "Audio": 184, "Input": 348}
TOUCH_ITEMS = ("用 PORT 触摸控制 Mac", "Touch on PORT Controls the Mac")
APP_LOG = ("PORT connected", "PORT disconnected", "touch ", "capture", "right button", "WindowServer", "Accessibility")


def helper():
    src = ROOT / "tools/macstate.m"
    if not HELPER.exists() or HELPER.stat().st_mtime < src.stat().st_mtime:
        HELPER.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(["clang", "-O2", "-Wall", "-Werror", "-fobjc-arc", "-framework", "AppKit", str(src), "-o",
                        str(HELPER)], check=True)
    return HELPER.exists()


def mac(*args):
    return json.loads(subprocess.check_output([str(HELPER), *args], text=True))


def held():
    b = mac("buttons")
    return b["left"] or b["hid_left"]


def port_displays():
    # Stable hardware IDs work with both ESP-Mosaico Display and legacy PORT names.
    return [d for d in mac("displays") if d["vendor"] == VID and d["model"] == PID]


def until(fn, timeout, step=0.2):
    end = time.monotonic() + timeout
    while True:
        v = fn()
        if v or time.monotonic() > end:
            return v
        time.sleep(step)


def app_running():
    return subprocess.run(["pgrep", "-f", "Contents/MacOS/PORT Display"], capture_output=True).returncode == 0


def touch_on():
    p = subprocess.run(["defaults", "read", BUNDLE, "touch"], capture_output=True, text=True)
    return p.returncode != 0 or p.stdout.strip() == "1"  # unset is the registered default, on


def toggle_touch():
    """The menu item a user would pick, through the app's own status-bar menu."""
    items = ", ".join(f'"{t}"' for t in TOUCH_ITEMS)
    script = f'''tell application "System Events" to tell process "PORT Display"
click menu bar item 1 of menu bar 1
delay 0.5
set m to menu 1 of menu bar item 1 of menu bar 1
repeat with t in {{{items}}}
if exists menu item (t as text) of m then
click menu item (t as text) of m
return t as text
end if
end repeat
key code 53
return ""
end tell'''
    p = subprocess.run(["osascript", "-e", script], capture_output=True, text=True, timeout=30)
    if p.returncode != 0:
        return ""
    return p.stdout.strip()


class Run:
    def __init__(self, args):
        self.args = args
        self.device = args.device_id
        self.serial = self.device[-12:].upper()
        OUT.mkdir(parents=True, exist_ok=True)
        self.log = (OUT / "run.txt").open("w", buffering=1)
        self.results, self.follower, self.follower_log, self.base, self.home, self.guide = [], None, None, None, None, None
        self.started = time.strftime("%Y-%m-%d %H:%M:%S")
        self.summary = {"device_id": self.device, "status": "running", "checks": self.results,
                        "by_hand": ["Boot key (right button) held through the same events", "real Mac sleep/wake"]}

    def say(self, line):
        print(line, flush=True)
        self.log.write(line + "\n")

    def save(self):
        (OUT / "result.json").write_text(json.dumps(self.summary, indent=2) + "\n")

    def check(self, name, ok, detail=None, fatal=False):
        self.results.append({"name": name, "pass": bool(ok), "detail": detail})
        self.save()
        self.say(f"{'PASS' if ok else 'FAIL'} {name}: {detail}")
        if not ok and fatal:
            raise RuntimeError(name)

    # ---- board over Wi-Fi Iris ----
    def cli(self, *args, timeout=120):
        cmd = [str(audit.PY), str(audit.VIBE / "mosaico.py"), "--workspace", str(ROOT), "iris", *args]
        p = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True, timeout=timeout)
        if p.returncode:
            raise RuntimeError(f"iris {args[0]}: {(p.stderr or p.stdout).strip()[-600:]}")
        return p.stdout

    def status(self, attempts=4):
        for attempt in range(attempts):
            try:  # Wi-Fi Iris takes one client; the last one may still be letting go
                d = json.loads(self.cli("device-status", "--project", ".", "--device-id", self.device, "--endpoint",
                                        self.args.endpoint, "--json"))["device"]
                break
            except RuntimeError as e:
                if attempt == attempts - 1:
                    raise
                self.say(f"device-status attempt {attempt + 1}: {str(e)[-160:]}")
                time.sleep(4)
        return {k: d.get(k) for k in ("project_name", "app_version", "firmware_sha256", "boot_id_text", "crash_count",
                                      "free_internal", "min_free_internal", "task_stack_free_min_bytes")}

    def gateway(self):
        if self.follower and self.follower.poll() is None and self.base:
            return self.base
        if self.follower_log:
            self.follower_log.close()
        self.follower_log = (OUT / "board-logs.log").open("a")
        self.follower = subprocess.Popen([str(audit.PY), str(audit.VIBE / "mosaico.py"), "--workspace", str(ROOT),
                                          "iris", "logs", "--project", ".", "--device-id", self.device, "--endpoint",
                                          self.args.endpoint, "--timeout", "1800"],
                                         cwd=ROOT, stdout=self.follower_log, stderr=subprocess.STDOUT)
        for _ in range(30):
            if self.follower.poll() is not None:
                raise RuntimeError(f"iris logs exited early ({self.follower.returncode})")
            try:
                self.base = audit.gateway()
                return self.base
            except SystemExit:
                time.sleep(1)
        raise RuntimeError("no project Gateway")

    def post(self, path, body, timeout=90, attempts=4):
        for attempt in range(attempts):
            try:
                req = urllib.request.Request(f"{self.gateway()}{path}", data=json.dumps(body).encode(), method="POST",
                                             headers={"Content-Type": "application/json",
                                                      "X-Operation-ID": str(uuid.uuid4())})
                with urllib.request.urlopen(req, timeout=timeout) as r:
                    return r.read()
            except Exception as e:  # Wi-Fi latency spikes outlast the RPC deadline
                self.say(f"{path.rsplit('/', 1)[-1]} attempt {attempt + 1}: {e}")
                time.sleep(1.5)
        raise RuntimeError(f"{path} failed")

    def pointer(self, phase, x, y):
        # The app's pointer RPC (service 0x1001, method 1): phase 0 down, 2 up, held between.
        self.post(f"/v2/devices/{self.device}/rpc/raw", {"service_id": 0x1001, "method_id": 1, "deadline_ms": 5000,
                                                    "payload_hex": struct.pack("<BBhhHI", phase, 0, x, y, 0, 0).hex()})

    def tap(self, p):
        self.pointer(0, *p)
        self.pointer(2, *p)
        time.sleep(0.8)

    def shot(self, name):
        im = Image.open(io.BytesIO(self.post(f"/v2/devices/{self.device}/screenshot", {}, timeout=120))).convert("RGB")
        im.save(OUT / f"{name}.jpg", quality=92)
        return im

    def usb(self):
        hits = [n for n in usb_nodes() if str(n.get("USB Serial Number", "")).upper() == self.serial]
        return hits[0].get("USB Product Name") if len(hits) == 1 else None

    def wait_usb(self, mode, timeout=15):
        return until(lambda: self.usb() in usb_product_names(mode), timeout, 0.3)

    def select(self, mode):
        self.tap((400, LANE[mode]))
        if not self.wait_usb(mode, 4) and has_sheet(self.shot(f"sheet-to-{mode.lower()}")):
            self.tap(CONFIRM)  # something still streamed: switch anyway
        return self.wait_usb(mode)

    @staticmethod
    def changed(im, ref):
        """Fraction of the frame that differs from a reference page."""
        diff = ImageChops.difference(im.convert("L"), ref.convert("L"))
        return round(sum(diff.histogram()[40:]) / (im.width * im.height), 3)

    def page(self, im):
        """'home', 'guide' (DISPLAY without a picture) or 'picture' (anything else)."""
        far = {k: self.changed(im, ref) for k, ref in (("home", self.home), ("guide", self.guide))}
        near = min(far, key=far.get)
        return (near if far[near] < 0.15 else "picture"), far

    # ---- the Mac side ----
    def open_app(self):
        subprocess.run(["open", "-g", str(APP)], check=True)
        self.check("PORT Display running", until(app_running, 10), fatal=True)

    def quit_app(self):
        subprocess.run(["osascript", "-e", f'tell application id "{BUNDLE}" to quit'], capture_output=True, timeout=20)
        return until(lambda: not app_running(), 8)

    def live(self, when, name):
        d = until(port_displays, 25)
        self.check(f"ESP-Mosaico display on the Mac {when}", bool(d), d[0] if d else None)
        end = time.monotonic() + 20
        while True:
            time.sleep(2)
            seen, far = self.page(self.shot(name))
            if seen == "picture" or time.monotonic() > end:
                break
        self.check(f"board shows the Mac's picture {when}", seen == "picture", {"differs_from": far})

    def to_home(self):
        """The live page is the Mac's to touch (the AI key leaves it); with the app quit
        it is the guide again, whose back button is the board's."""
        self.check("PORT Display quit to leave the live page", self.quit_app(), fatal=True)
        time.sleep(2)
        self.tap(BACK)
        seen, far = self.page(self.shot("home-via-guide"))
        self.check("board on HOME", seen == "home", {"differs_from": far}, fatal=True)

    def hold(self, when):
        self.pointer(0, *HOLD)
        ok = until(held, 6)
        self.check(f"{when}: a held touch is a held left button on the Mac", ok, fatal=True)

    def lift_check(self, why, timeout=4):
        self.check(f"{why} lets go of the left button", until(lambda: not held(), timeout))

    def main(self):
        self.check("macstate helper built", helper(), str(HELPER), fatal=True)
        before = self.status()
        self.summary["status_before"] = before
        version, sha = expected_firmware_identity(ROOT)
        self.check("running firmware identity", before["app_version"] == version and
                   before["firmware_sha256"] == sha and before["project_name"] == "usb_device",
                   {"expected_version": version, "reported_version": before["app_version"]}, fatal=True)
        self.check("PORT Display quit before the run", not app_running() or self.quit_app(), fatal=True)
        time.sleep(2)  # a live DISPLAY page turns back into the guide
        self.check("touch control on", touch_on(), fatal=True)
        self.check("no mouse button held before the run", until(lambda: not held(), 5), fatal=True)

        # HOME and the guide with no host app: what a live picture is told apart from.
        self.tap(BACK)
        self.home = self.shot("home")
        self.check("board in DISPLAY", self.select("Display"), fatal=True)
        time.sleep(2)
        self.guide = self.shot("guide-no-app")
        self.check("no ESP-Mosaico display without the app", not port_displays())

        self.open_app()
        self.live("after opening the app", "live-opened")
        self.hold("control")
        self.pointer(2, *HOLD)
        self.lift_check("the board's touch up")

        self.hold("touch control switched off")
        item = toggle_touch()
        self.check("menu item found", item in TOUCH_ITEMS, item)
        self.lift_check("switching touch control off")
        self.check("touch control is off", until(lambda: not touch_on(), 3))
        self.pointer(2, *HOLD)
        self.pointer(0, *HOLD)
        time.sleep(2)
        self.check("touches are ignored while touch control is off", not held())
        self.pointer(2, *HOLD)
        toggle_touch()
        self.check("touch control back on", until(touch_on, 3), fatal=True)
        self.hold("touch control back on")
        self.pointer(2, *HOLD)
        self.lift_check("the board's touch up")

        self.hold("app quit")
        self.check("PORT Display quits while the button is held", self.quit_app(), fatal=True)
        self.lift_check("quitting PORT Display")
        self.pointer(2, *HOLD)
        self.check("ESP-Mosaico display gone with the app", until(lambda: not port_displays(), 6))
        time.sleep(2)
        seen, far = self.page(self.shot("guide-after-quit"))
        self.check("board back on its guide after the app quit", seen == "guide", {"differs_from": far})
        self.open_app()
        self.live("after reopening the app", "live-reopened")

        self.hold("board dropping off USB")
        restart = threading.Thread(target=self.restart, daemon=True)
        t0 = time.monotonic()
        restart.start()
        self.check("board leaves USB", until(lambda: self.usb() is None, 20), {"s": round(time.monotonic() - t0, 1)})
        self.lift_check("the board dropping off USB")
        self.check("board back on USB in DISPLAY", self.wait_usb("Display", 60), {"s": round(time.monotonic() - t0, 1)})
        restart.join(150)
        after = until(self._status_or_none, 120, 3)
        self.check("board restarted (new boot, no crash)", bool(after) and after["boot_id_text"] != before["boot_id_text"]
                   and after["crash_count"] == 0, after, fatal=True)
        d = until(port_displays, 25)
        self.check("ESP-Mosaico display back after the board returned", bool(d), d[0] if d else None)
        seen, far = self.page(self.shot("after-restart"))
        self.say(f"after the restart the board shows {seen} {far}")
        if seen == "home":  # a tap on the live picture would be a click on the Mac
            self.tap((400, LANE["Display"]))
        self.live("after the board came back", "live-after-restart")

        self.to_home()
        self.open_app()  # streams while the board stays on HOME
        d = until(port_displays, 25)
        self.check("ESP-Mosaico display back with the board on HOME", bool(d), d[0] if d else None)
        time.sleep(4)
        self.tap((400, LANE["Audio"]))
        self.check("streaming DISPLAY asks before AUDIO", has_sheet(self.shot("sheet-to-audio")))
        self.tap(CONFIRM)
        self.check("switched to AUDIO", self.wait_usb("Audio"))
        self.check("ESP-Mosaico display removed in AUDIO", until(lambda: not port_displays(), 10))
        self.tap(BACK)
        self.check("back in DISPLAY", self.select("Display"))
        self.live("after DISPLAY -> AUDIO -> DISPLAY", "live-round-trip")

        self.to_home()  # leave the Mac without the extra display: INPUT, as after the regression
        self.check("left in INPUT", self.select("Input"))
        self.tap(BACK)
        self.open_app()
        end = self.status()
        self.summary["status_after"] = end
        self.check("no crash, same boot since the restart", end["boot_id_text"] == after["boot_id_text"]
                   and end["crash_count"] == 0, end)
        self.summary["status"] = "passed" if all(c["pass"] for c in self.results) else "failed"

    def restart(self):
        try:
            self.post(f"/v2/devices/{self.device}/restart", {"delay_ms": 250}, timeout=150, attempts=1)
            self.summary["restart"] = "acknowledged"
        except Exception as e:  # the USB and boot checks decide
            self.summary["restart"] = str(e)

    def _status_or_none(self):
        try:
            return self.status()
        except Exception:
            return None

    def finish(self):
        try:
            if held():
                self.pointer(2, *HOLD)
        except Exception as e:
            self.say(f"cleanup: {e}")
        try:
            if not app_running():
                subprocess.run(["open", "-g", str(APP)])
        except Exception as e:
            self.say(f"cleanup app: {e}")
        try:
            p = subprocess.run(["/usr/bin/log", "show", "--style", "compact", "--start", self.started,
                                "--predicate", 'process == "PORT Display"'], capture_output=True, text=True)
            lines = [x for x in p.stdout.splitlines() if any(k in x for k in APP_LOG)]
            (OUT / "app-log.txt").write_text("\n".join(lines) + "\n")
            self.summary["app_log"] = {k: sum(k in x for x in lines) for k in ("touch down", "touch up", "PORT connected",
                                                                               "PORT disconnected", "capture started")}
        except Exception as e:
            self.say(f"cleanup log: {e}")
        if self.follower and self.follower.poll() is None:
            self.follower.terminate()
            try:
                self.follower.wait(timeout=5)
            except subprocess.TimeoutExpired:
                self.follower.kill()
                self.follower.wait(timeout=5)
        if self.follower_log:
            self.follower_log.close()
            self.follower_log = None
        self.save()
        self.say(f"Result: {self.summary['status']}; files: {OUT}")
        self.log.close()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--endpoint", required=True, help="the board's Wi-Fi Iris, tcp:IP:19772")
    ap.add_argument("--device-id", default=os.environ.get("PORT_DEVICE"), help="target Device ID or PORT_DEVICE")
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
    return 0 if run.summary["status"] == "passed" else 1


if __name__ == "__main__":
    sys.exit(main())
