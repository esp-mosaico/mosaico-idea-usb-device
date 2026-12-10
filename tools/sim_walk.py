#!/usr/bin/env python3
"""Native 480x480 PORT journeys, driven through the production pointer/AI API.

Resolve every control from pv_actions + the current production hit list. Fake
backend fixtures describe unavailable host/radio states; no test mutates private
UI state. Results and native frames stay in ignored build-test/.

Run all journeys by default, or select affected paths with --journey and --lang.
Successful assertions are summarized per journey; --verbose prints each check.
"""
import argparse
import ctypes
import json
import os
import pathlib
import sys
import traceback

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parent.parent
LIB = pathlib.Path(os.environ.get("PORT_PREVIEW_LIB", str(ROOT / "build-host" / ("libusbd_preview.dylib" if sys.platform == "darwin" else "libusbd_preview.so"))))
OUT = pathlib.Path(os.environ.get("PORT_WALK_OUT", str(ROOT / "build-test" / "essential-firmware" / "walk")))
MODES = ("display", "audio", "camera", "input", "network", "storage")
DEFAULT_KEYS = list(range(9))
RESULTS, FRAMES, JOURNEYS = [], [], []
VERBOSE = False


class JourneyError(RuntimeError):
    pass


def check(name, condition, detail=None):
    result = {"name": name, "pass": bool(condition)}
    if detail is not None:
        result["detail"] = detail
    RESULTS.append(result)
    if VERBOSE or not condition:
        print(("PASS " if condition else "FAIL ") + name, flush=True)


class Sim:
    def __init__(self, lang):
        self.lang = lang
        self.L = ctypes.CDLL(str(LIB))
        for name, args in {
            "pv_create": [ctypes.c_int], "pv_tick": [ctypes.c_uint32],
            "pv_pointer": [ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_uint32],
            "pv_key_ai": [ctypes.c_uint32],
            "pv_set": [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_uint32],
            "pv_state": [ctypes.c_char_p, ctypes.c_int], "pv_stats": [ctypes.c_char_p, ctypes.c_int],
            "pv_actions": [ctypes.c_char_p, ctypes.c_int],
        }.items():
            getattr(self.L, name).argtypes = args
        self.L.pv_fb.restype = ctypes.POINTER(ctypes.c_uint16)
        self.L.pv_reboot.argtypes = []
        if self.L.pv_create(lang == "zh"):
            raise JourneyError("Native app allocation failed")
        self.actions = self._json("pv_actions")
        self.t = 1000
        self.overflow = []
        self.geometry = []
        self.wait(500)

    def _json(self, name):
        b = ctypes.create_string_buffer(32768)
        count = getattr(self.L, name)(b, len(b))
        if count < 0 or count >= len(b):
            raise JourneyError(f"{name}: truncated native JSON ({count})")
        return json.loads(b.value)

    def state(self):
        state = self._json("pv_state")
        for item in state.get("overflow", []):
            if item not in self.overflow:
                self.overflow.append(item)
        for hit in state["hits"]:
            if not (0 <= hit["x"] <= 480 and 0 <= hit["y"] <= 480 and
                    hit["w"] > 0 and hit["h"] > 0 and hit["x"] + hit["w"] <= 480 and
                    hit["y"] + hit["h"] <= 480):
                issue = {"page": state["page"], **hit}
                if issue not in self.geometry:
                    self.geometry.append(issue)
        return state

    def stats(self):
        return self._json("pv_stats")

    def page(self):
        return self.state()["page"]

    def sheet(self):
        return bool(self.state()["sheet"])

    def set(self, key, value, settle=32):
        if self.L.pv_set(key.encode(), str(value).encode(), self.t):
            raise JourneyError(f"Unsupported fake-backend fixture {key}={value}")
        if settle:
            self.wait(settle)

    def wait(self, ms):
        end = self.t + ms
        while self.t < end:
            self.t += min(16, end - self.t)
            self.L.pv_tick(self.t)
            self.L.pv_render()
        self.state()

    def until(self, predicate, timeout=5000, settle=400):
        end = self.t + timeout
        while not predicate():
            if self.t >= end:
                raise JourneyError(f"Native condition timed out on {self.page()}")
            self.wait(32)
        self.wait(settle)

    def hit(self, name, required=True):
        hits = self.state()["hits"]
        if name.startswith("kbd:"):
            act = self.actions["kbd_base"] + int(name[4:])
            found = [h for h in hits if h["act"] == act]
        elif name in self.actions:
            found = [h for h in hits if h["act"] == self.actions[name]]
        else:
            found = [h for h in hits if h.get("name") == name]
        if not found:
            if required:
                visible = {k: v for k, v in self.actions.items() if any(h["act"] == v for h in hits)}
                raise JourneyError(f"Missing control {name!r} on {self.page()}: {visible}")
            return None
        if len(found) != 1:
            raise JourneyError(f"Ambiguous control {name!r}: {found}")
        return found[0]

    def center(self, name):
        h = self.hit(name)
        return h["x"] + h["w"] // 2, h["y"] + h["h"] // 2

    def down(self, x, y):
        self.L.pv_pointer(x, y, 1, self.t)
        self.L.pv_render()

    def move(self, x, y):
        self.L.pv_pointer(x, y, 1, self.t)
        self.L.pv_render()

    def up(self, x, y):
        self.L.pv_pointer(x, y, 0, self.t)
        self.L.pv_render()

    def tap_at(self, x, y, settle=420):
        self.down(x, y)
        self.wait(64)
        self.up(x, y)
        self.wait(settle)

    def tap(self, name, settle=420):
        self.tap_at(*self.center(name), settle=settle)

    def drag(self, start, finish, ms=320, settle=420):
        self.down(*start)
        steps = max(2, ms // 16)
        for i in range(1, steps + 1):
            self.wait(16)
            self.move(start[0] + (finish[0] - start[0]) * i // steps,
                      start[1] + (finish[1] - start[1]) * i // steps)
        self.up(*finish)
        self.wait(settle)

    def drag_controls(self, first, last, **kwargs):
        self.drag(self.center(first), self.center(last), **kwargs)

    def ai(self, settle=420):
        self.L.pv_key_ai(self.t)
        self.L.pv_render()
        self.wait(settle)

    def home(self):
        for _ in range(14):
            if self.page() == "home" and not self.sheet():
                return
            self.ai()
            if self.page() == "input-edit" and self.sheet():
                self.tap("sh_ok")
        raise JourneyError("Back stack did not reach Home")

    def open_mode(self, mode):
        self.home()
        self.tap(f"mode{MODES.index(mode)}")
        if self.sheet():
            self.tap("sh_ok", settle=1400)
        else:
            self.wait(1200)
        self.until(lambda: self.page() == mode)

    def reboot(self):
        if self.L.pv_reboot():
            raise JourneyError("Native UI reboot failed")
        self.wait(500)

    def shot(self, label):
        self.L.pv_render()
        fb = self.pixels().reshape(-1)
        r = (((fb >> 11) << 3) | ((fb >> 11) >> 2)).astype(np.uint8)
        g = ((((fb >> 5) & 63) << 2) | (((fb >> 5) & 63) >> 4)).astype(np.uint8)
        b = (((fb & 31) << 3) | ((fb & 31) >> 2)).astype(np.uint8)
        rgb = np.dstack((r, g, b))
        file = f"{len(FRAMES) + 1:03d}-{self.lang}-{label}.png"
        Image.fromarray(rgb.reshape(480, 480, 3), "RGB").save(OUT / file)
        state = self.state()
        FRAMES.append({"file": file, "lang": self.lang, "label": label, "page": state["page"],
                       "sheet": state["sheet"], "size": [480, 480], "time_ms": self.t})

    def pixels(self):
        return np.ctypeslib.as_array(self.L.pv_fb(), shape=(480 * 480,)).copy().reshape(480, 480)

    def kbd(self, code, settle=100):
        self.tap(f"kbd:{code}", settle)

    def type_text(self, value):
        for ch in value:
            target = f"kbd:{ord(ch)}"
            for _ in range(8):
                if self.hit(target, False):
                    self.tap(target, settle=100)
                    break
                lower = self.hit("kbd:113", False) is not None
                upper = self.hit("kbd:81", False) is not None
                if ch.islower():
                    self.kbd(1 if upper else 2)
                elif ch.isupper():
                    self.kbd(1 if lower else 2)
                else:
                    self.kbd(2 if lower or upper else 1)
            else:
                raise JourneyError(f"Native keyboard cannot reach {ch!r}")

    def clear_password(self, chars):
        for _ in range(chars):
            self.kbd(8)

    def reveal_ap(self, name):
        """Reveal a full native Vibe row without assuming a scroll position."""
        for _ in range(28):
            target = self.hit(name, False)
            if target and target["h"] >= 59:
                return
            ids = {self.actions[f"ap{i}"] for i in range(24)}
            rows = [h for h in self.state()["hits"] if h["act"] in ids]
            if not rows:
                raise JourneyError(f"No Vibe list rows while revealing {name}")
            earlier = target["y"] < 300 if target else self.actions[name] < min(h["act"] for h in rows)
            row = min(rows, key=lambda h: h["y"]) if earlier else max(rows, key=lambda h: h["y"])
            x = row["x"] + row["w"] // 2
            y = max(row["y"] + min(20, row["h"] // 2), 240) if earlier else min(416, row["y"] + row["h"] // 2)
            self.drag((x, y), (x, min(434, y + 170) if earlier else 220), ms=400)
        raise JourneyError(f"Could not reveal Vibe network {name} by scrolling")

    def ok(self, name, condition, detail=None):
        check(f"[{self.lang}] {name}", condition, detail)


def home_and_switches(s):
    s.ok("Home has one current-mode hero and five mode entries",
         s.page() == "home" and all(s.hit(f"mode{i}", False) for i in range(len(MODES))))
    s.shot("home")
    s.tap("mode1")
    s.ok("Current hero opens Audio without changing USB", s.page() == "audio" and s.stats()["mode"] == 1)
    s.shot("audio")
    s.ai()
    s.ok("AI preserves running USB while returning Home", s.page() == "home" and s.stats()["mode"] == 1)
    s.tap("mode2")
    s.ok("Busy Audio asks before switching", s.sheet() and s.stats()["mode"] == 1)
    s.shot("switch-confirm")
    s.tap("sh_cancel")
    s.ok("Cancel keeps Audio", not s.sheet() and s.stats()["mode"] == 1)
    s.tap("mode2")
    s.tap_at(240, 20)
    s.ok("Scrim closes without touching Home below", not s.sheet() and s.stats()["mode"] == 1)
    s.tap("mode2")
    s.ai()
    s.ok("AI closes the switch sheet before navigating", s.page() == "home" and not s.sheet())
    s.tap("mode2")
    s.tap("sh_ok", settle=96)
    linking = s.stats()
    s.ok("Confirmed switch starts USB re-enumeration", linking["mode"] == 2 and linking["link"] == 2)
    before = s.stats()["mode"]
    s.tap_at(240, 240, settle=20)
    s.ai(settle=20)
    s.ok("Duplicate touches and AI cannot interrupt a pending switch", s.stats()["mode"] == before)
    s.until(lambda: s.page() == "camera", settle=0)
    s.ok("Camera opens after the selected identity connects", s.stats()["mode"] == 2 and s.stats()["link"] == 3)
    s.tap("cam_sign", settle=0)
    s.ok("The page guard consumes an immediate post-navigation press", not s.state()["camera_sign"])
    s.wait(420)
    s.shot("camera")
    s.home()
    point = s.center("mode3")
    s.down(*point)
    s.wait(32)
    s.move(point[0] + 30, point[1])
    s.up(point[0] + 30, point[1])
    s.wait(420)
    s.ok("Moving beyond tap slop cancels a mode tap", not s.sheet() and s.stats()["mode"] == 2)


def switch_release_races(s):
    for mode, control in (("display", "frames"), ("display", "playing"), ("audio", "playing"),
                          ("camera", "stream"), ("network", "wifi")):
        s.home()
        s.set("mode", mode)
        s.set("mic", 0)
        s.set("playing", 0)
        s.set("frames", 0)
        s.set("stream", 0)
        s.set(control, 0)
        label = f"{mode}:{control}"
        target = "mode2" if mode == "audio" else "mode1"
        point = s.center(target)
        s.down(*point)
        s.wait(64)
        s.set(control, 1, settle=0)
        s.up(*point)
        s.ok(f"{label} starting at release still requests interruption confirmation", s.sheet() and s.stats()["link"] == 3)
        s.wait(420)
        s.tap("sh_cancel")
        s.ok(f"Cancel preserves the new {label} stream", not s.sheet() and s.stats()["mode"] == MODES.index(mode))
        point = s.center(target)
        s.down(*point)
        s.wait(64)
        s.set(control, 0, settle=0)
        s.up(*point)
        s.ok(f"{label} stopping at release allows switching", not s.sheet() and s.stats()["link"] == 2)
        s.wait(1500)


def input_journey(s):
    s.open_mode("input")
    s.shot("input-trackpad")
    pad = s.hit("pad_surface")
    p = (pad["x"] + 100, pad["y"] + 90)
    s.drag(p, (p[0] + 130, p[1] + 70), ms=300)
    s.ok("Trackpad motion reaches the PC mouse", s.stats()["mouse_moves"] >= 5)
    clicks = s.stats()["clicks"]
    s.tap("pad_surface")
    s.ok("A short trackpad tap clicks", s.stats()["clicks"] == clicks + 1)
    before = s.stats()
    s.set("fingers", 2)
    s.drag(p, (p[0], p[1] + 100), ms=300)
    s.set("fingers", 1)
    after = s.stats()
    s.ok("Two fingers scroll with Mac direction without moving the cursor",
         after["wheel"] < before["wheel"] and after["mouse_moves"] == before["mouse_moves"])
    s.set("fingers", 2)
    right = s.stats()["right_clicks"]
    s.tap("pad_surface")
    s.set("fingers", 1)
    s.ok("Two-finger tap right-clicks", s.stats()["right_clicks"] == right + 1)
    s.down(*p)
    s.wait(32)
    s.move(p[0] + 6, p[1])
    s.set("fingers", 2)
    moves = s.stats()["mouse_moves"]
    s.move(p[0] + 180, p[1] + 90)
    s.set("fingers", 1)
    s.up(p[0] + 180, p[1] + 90)
    s.wait(420)
    s.ok("A second finger re-anchors the cursor without a jump", s.stats()["mouse_moves"] == moves)
    s.down(*p)
    s.wait(520)
    s.move(p[0] + 80, p[1] + 20)
    s.wait(32)
    dragging = s.stats()
    s.up(p[0] + 80, p[1] + 20)
    s.wait(420)
    s.ok("Hold-to-drag keeps button 1 on motion and releases on lift",
         dragging["last_move_buttons"] == 1 and dragging["drag_moves"] > 0 and s.stats()["last_buttons"] == 0)
    s.down(*p)
    s.wait(520)
    s.set("host", 0)
    s.up(*p)
    s.wait(420)
    s.ok("USB loss releases a held trackpad drag", s.stats()["last_buttons"] == 0)
    s.set("host", 1)
    before = s.stats()
    s.down(*s.center("left"))
    s.wait(64)
    s.ai()
    s.ok("AI releases a held mouse button before leaving", s.page() == "home" and s.stats()["last_buttons"] == 0
         and s.stats()["clicks"] == before["clicks"] + 1)
    s.open_mode("input")
    s.tap("tab_keys")
    before = s.stats()
    key = s.center("key0")
    s.down(*key)
    s.wait(64)
    held = s.stats()
    s.shot("keys-held")
    s.up(*key)
    s.wait(420)
    after = s.stats()
    s.ok("A shortcut sends one matching press and release",
         held["keys_down"] == before["keys_down"] + 1 and held["keys_up"] == before["keys_up"]
         and after["keys_up"] == before["keys_up"] + 1 and after["last_key_down"] == 0 and after["last_key_up"] == 0
         and after["haptics"] == before["haptics"] + 2)
    s.down(*key)
    s.wait(32)
    before_up = s.stats()["keys_up"]
    s.set("host", 0)
    s.up(*key)
    s.wait(420)
    s.ok("USB loss releases a held shortcut exactly once", s.stats()["keys_up"] == before_up + 1 and not s.stats()["last_key_is_down"])
    s.set("host", 1)
    s.tap("os")
    s.tap("input_win")
    s.ok("Windows layout is chosen explicitly and saved", s.state()["os_win"] and s.stats()["input_prefs"]["os_win"])
    s.down(*s.center("key0"))
    s.wait(64)
    s.ai()
    s.ok("AI releases a held key with its captured Windows layout", s.page() == "home" and
         s.stats()["last_key_down_mac"] == 0 and s.stats()["last_key_up_mac"] == 0 and not s.stats()["last_key_is_down"])
    s.open_mode("input")
    before = s.stats()
    s.tap("edit")
    s.ok("Editor opens without sending a key", s.page() == "input-edit" and s.stats()["keys_down"] == before["keys_down"])
    s.shot("input-editor")
    s.tap("edit_slot0")
    s.tap("pick1")
    s.tap("save_keys")
    saved = s.stats()["input_prefs"]["keys"]
    s.ok("Choosing an existing action swaps the two slots", saved[:2] == [1, 0] and len(set(saved)) == 9)
    s.tap("edit")
    s.tap("edit_slot0")
    s.tap("category1")
    s.ok("Media category exposes consumer actions", s.hit("pick3", False) is not None and s.hit("pick13", False) is None)
    s.shot("input-picker-media")
    s.tap("category2")
    s.ok("System category exposes the remaining keyboard actions", s.hit("pick17", False) is not None and s.hit("pick13", False) is None)
    s.shot("input-picker-system")
    s.ai()
    s.ai()
    s.ok("Back from a picker with no changes leaves without a discard sheet", s.page() == "input" and not s.sheet())
    s.tap("edit")
    s.tap("edit_slot0")
    s.shot("input-picker")
    s.tap("pick13")
    s.drag_controls("edit_slot0", "edit_slot8", ms=400)
    s.tap("save_keys")
    selected = s.stats()["input_prefs"]["keys"]
    s.ok("New action selection and drag insertion save their order", selected == [0, 2, 3, 4, 5, 6, 7, 8, 13])
    s.tap("edit")
    s.drag(s.center("edit_slot0"), (479, 479), ms=320)
    s.tap("save_keys")
    s.ok("Dropping outside the editor grid preserves the committed order", s.stats()["input_prefs"]["keys"] == selected)
    s.tap("key8")
    s.ok("Configured slot dispatches Find using Windows layout", s.stats()["last_key_down"] == 13 and
         s.stats()["last_key_up"] == 13 and s.stats()["last_key_down_mac"] == 0)
    s.tap("edit")
    s.drag_controls("edit_slot0", "edit_slot1")
    s.ai()
    s.ok("Unsaved Back asks before discarding", s.page() == "input-edit" and s.sheet())
    s.tap("sh_cancel")
    s.ok("Cancel discard retains the draft", s.page() == "input-edit" and not s.sheet())
    s.ai()
    s.tap("sh_ok")
    s.ok("Confirmed discard keeps saved keys", s.page() == "input" and s.stats()["input_prefs"]["keys"] == selected)
    s.tap("edit")
    s.tap("default_keys")
    s.tap("save_keys")
    s.ok("Reset keys preserves layout and active tab", s.stats()["input_prefs"]["keys"] == DEFAULT_KEYS and
         s.stats()["input_prefs"]["os_win"] and s.stats()["input_prefs"]["tab_keys"])
    s.reboot()
    s.open_mode("input")
    s.ok("Reboot restores committed keys, layout and last tab", s.state()["os_win"] and s.state()["tab_keys"] and
         s.stats()["input_prefs"]["keys"] == DEFAULT_KEYS)
    s.tap("tab_pad")
    s.reboot()
    s.open_mode("input")
    s.ok("The last trackpad tab survives reboot", not s.state()["tab_keys"])
    s.tap("tab_keys")
    s.set("host", 0)
    no_keys = all(not s.hit(f"key{i}", False) for i in range(9))
    before = s.stats()
    s.tap("edit")
    s.tap("edit_slot0")
    s.tap("pick13")
    s.tap("save_keys")
    s.ok("Offline keys are disabled while editing remains available", no_keys and s.page() == "input" and
         s.stats()["keys_down"] == before["keys_down"] and s.stats()["input_prefs"]["keys"][0] == 13)
    s.set("input_save_fail", 1)
    s.tap("edit")
    s.tap("default_keys")
    successes = s.stats()["input_saves"]
    s.tap("save_keys")
    s.ok("A failed preference write keeps applied state without claiming persistence",
         s.stats()["input_saves"] == successes and s.stats()["input_prefs"]["keys"][0] == 13)
    s.shot("input-offline")
    s.set("input_save_fail", 0)
    s.set("host", 1)
    s.tap("key0")
    s.ok("A failed save still applies the requested keys for this session", s.stats()["last_key_down"] == 0)
    s.reboot()
    s.open_mode("input")
    s.tap("key0")
    s.ok("Reboot restores the last successful preference commit after a write failure", s.stats()["last_key_down"] == 13)


def camera_journey(s):
    s.open_mode("camera")
    s.set("camera_feed", "real")
    real = s.hit("cam_real")
    sign = s.hit("cam_sign")
    s.ok("Camera tabs share the fixed lower navigation row", real["y"] >= 387 and real["y"] == sign["y"])
    host = s.stats()["cam_streaming"]
    s.ok("The host can use Camera independently of Sign", host == [1, 0])
    s.ok("Entering real Camera defaults to pure Preview through the platform callback",
         s.state()["camera_analysis_mode"] == 0 and s.stats()["camera_controls"][0] >= 1)
    controls = ("cam_motion", "cam_red", "cam_green", "cam_blue")
    s.ok("The large Camera preview keeps all auxiliary detection choices inside More",
         all(not s.hit(name, False) for name in controls) and s.hit("cam_more")["w"] >= 59 and
         s.hit("cam_more")["h"] >= 59)
    s.shot("camera-main-large")
    fb = np.ctypeslib.as_array(s.L.pv_fb(), shape=(480 * 480,)).reshape(480, 480)
    background = fb[70, 24]
    s.ok("Real Camera fills both side margins of its complete preview window",
         fb[180, 29] != background and fb[180, 450] != background)
    s.ok("The filled Camera picture preserves the rounded viewport corners",
         fb[81, 25] == background and fb[81, 454] == background)
    s.tap("cam_more")
    s.ok("More holds four detection choices with at least 59px touch targets",
         s.sheet() and all(s.hit(name)["w"] >= 59 and s.hit(name)["h"] >= 59 for name in controls))
    s.tap("cam_motion")
    s.ok("Motion detection starts only after an explicit choice", s.state()["camera_analysis_mode"] == 1)
    s.tap("cam_motion")
    s.ok("Tapping the active detection choice returns to pure Preview",
         s.state()["camera_analysis_mode"] == 0)
    s.tap("cam_motion", settle=96)
    s.ok("Starting Motion displays the factory learning state",
         s.state()["camera_analysis_mode"] == 1 and s.state()["camera_analysis_status"] == 1)
    s.tap("sh_cancel", settle=96)
    s.shot("camera-motion-learning")
    s.wait(900)
    s.ok("Motion learning can become Ready without a UI mode rewrite", s.state()["camera_analysis_status"] == 0)
    for mode, name in ((2, "cam_red"), (3, "cam_green"), (4, "cam_blue")):
        s.tap("cam_more")
        before = s.stats()["camera_controls"][0]
        s.tap(name)
        s.ok(f"{name} dispatches exactly one recognition choice and keeps host feeds",
             s.state()["camera_analysis_mode"] == mode and s.stats()["camera_controls"][0] == before + 1 and
             s.stats()["cam_streaming"] == host)
        if mode == 2:
            s.set("camera_regions", 2)
        s.tap("sh_cancel")
        if mode == 2:
            s.shot("camera-red-targets")
    s.tap("cam_more")
    s.tap("cam_blue")
    s.ok("The active color choice can also exit detection", s.state()["camera_analysis_mode"] == 0)
    s.tap("cam_motion")
    s.tap("sh_cancel")
    s.set("camera_status", "scene")
    s.ok("Scene-change guidance follows the backend analysis status", s.state()["camera_analysis_status"] == 2)
    s.shot("camera-scene-changed")
    s.set("camera_status", "unavailable")
    s.ok("Unavailable analysis preserves the real camera picture and navigation",
         s.state()["camera_analysis_status"] == 3 and s.state()["camera_live"] and s.hit("cam_sign"))
    s.shot("camera-analysis-unavailable")
    s.set("camera_status", "auto")
    s.tap("cam_more")
    s.ok("More opens a restrained sheet with full-size Flash and Flip controls",
         s.sheet() and all(s.hit(name)["h"] >= 59 for name in ("cam_flash", "cam_flip")))
    flip = s.center("cam_flip")
    before = s.stats()["camera_controls"][1]
    s.down(*flip)
    s.wait(64)
    s.ok("Holding Flip shows press feedback without an early camera command",
         not s.state()["camera_flip"] and s.stats()["camera_controls"][1] == before)
    s.up(*flip)
    s.wait(96)
    s.ok("Releasing Flip dispatches once and keeps the sheet open",
         s.state()["camera_flip"] and s.sheet() and s.stats()["camera_controls"][1] == before + 1)
    s.tap("cam_flash")
    s.ok("Flash changes only through its platform control", s.state()["camera_flash"] and s.stats()["camera_controls"][2] == 1)
    s.shot("camera-more")
    s.ai()
    s.ok("AI closes camera tools before leaving Camera", s.page() == "camera" and not s.sheet())
    s.tap("cam_more")
    s.tap("cam_flip")
    s.tap("cam_flash")
    s.ok("Both camera tools toggle off without changing Sign or USB feeds",
         not s.state()["camera_flip"] and not s.state()["camera_flash"] and s.stats()["sign"] == 1 and
         s.stats()["cam_streaming"] == host)
    before = s.stats()["camera_controls"][2]
    flash = s.center("cam_flash")
    s.down(*flash)
    s.wait(64)
    s.set("camera_error", 1, settle=0)
    s.up(*flash)
    s.wait(96)
    s.ok("A camera failure at release blocks the stale Flash command",
         s.stats()["camera_controls"][2] == before and not s.state()["camera_flash"])
    s.ok("Camera failure disables sheet controls while Done remains available",
         all(not s.hit(name, False) for name in (*controls, "cam_flash", "cam_flip")) and s.hit("sh_cancel"))
    s.shot("camera-more-unavailable")
    s.tap("sh_cancel")
    s.ok("Detected-but-failed Camera shows retry state rather than a missing-module fallback",
         s.state()["camera_module"] and s.state()["camera_error"] and not s.state()["camera_live"] and
         not s.hit("cam_motion", False) and len([h for h in s.state()["hits"] if h["act"] == s.actions["cam_sign"]]) == 1)
    s.shot("camera-reconnecting")
    s.tap("help")
    s.ok("Reconnecting Camera retains the question-mark Help path", s.page() == "help" and s.state()["help_topic"] == 2)
    s.ai()
    s.set("camera_error", 0)
    s.wait(900)
    s.tap("cam_more")
    s.ok("Automatic camera recovery restores controls without changing USB mode or host feeds",
         not s.state()["camera_error"] and s.state()["camera_live"] and s.hit("cam_motion") and
         s.stats()["mode"] == 2 and s.stats()["cam_streaming"] == host)
    s.tap("sh_cancel")
    s.shot("camera-recovered")
    s.set("camera_picture", 0)
    s.ok("Waiting for a first frame is separate from camera error or absence",
         s.state()["camera_module"] and not s.state()["camera_error"] and not s.state()["camera_live"])
    s.shot("camera-waiting")
    s.set("camera_picture", 1)
    s.tap("cam_sign")
    s.ok("Choosing Sign changes the local preview without changing host feeds", s.state()["camera_sign"] and s.stats()["cam_streaming"] == host)
    s.shot("camera-sign")
    s.tap("sign0")
    s.ok("Clock preset activates without changing the local tab", s.stats()["sign"] == 0 and s.state()["camera_sign"])
    s.tap("sign3")
    s.ok("Draw preset opens the live pen surface", s.page() == "draw" and s.stats()["sign"] == 3)
    rect = s.hit("draw_surface")
    p = (rect["x"] + 60, rect["y"] + 70)
    before = s.stats()["sign_changes"]
    s.drag(p, (p[0] + 180, p[1] + 90), ms=400)
    s.ok("Strokes notify the real sign backend", s.stats()["sign_changes"] > before)
    s.shot("drawing")
    s.tap("clear")
    s.ok("Clear drawing asks before removing strokes", s.sheet())
    s.tap("sh_cancel")
    s.tap("clear")
    s.tap("sh_ok")
    s.ok("Confirmed clear notifies the sign backend", not s.sheet() and s.stats()["sign_changes"] > before + 1)
    s.tap("done")
    s.ok("Done returns to Sign with the bottom tabs", s.page() == "camera" and s.state()["camera_sign"])
    s.tap("cam_real")
    s.ok("Returning from Sign defaults to pure Preview while preserving host feed selection",
         s.state()["camera_analysis_mode"] == 0 and s.stats()["cam_streaming"] == host)
    s.set("module", 0)
    s.ok("A truly missing module disables recognition choices and keeps Help available",
         not s.state()["camera_module"] and not s.hit("cam_motion", False) and s.hit("help"))
    fallbacks = [h for h in s.state()["hits"] if h["act"] == s.actions["cam_sign"]]
    s.ok("No-module view retains a Sign fallback and bottom navigation",
         len(fallbacks) == 2 and min(h["y"] for h in fallbacks) < 300 and max(h["y"] for h in fallbacks) >= 387)
    s.shot("camera-no-module")
    s.tap("cam_more")
    s.ok("Missing-module More disables detection and camera tools but retains Done",
         all(not s.hit(name, False) for name in (*controls, "cam_flash", "cam_flip")) and s.hit("sh_cancel"))
    s.ai()
    s.ok("Back dismisses missing-module More before navigating away",
         s.page() == "camera" and not s.sheet() and not s.state()["camera_module"])
    fallback = min(fallbacks, key=lambda h: h["y"])
    s.tap_at(fallback["x"] + fallback["w"] // 2, fallback["y"] + fallback["h"] // 2)
    s.ok("No-module fallback opens the local Sign preview", s.state()["camera_sign"])
    s.set("module", 1)
    s.tap("help")
    s.ok("Camera question mark opens the camera symptom", s.page() == "help" and s.state()["help_topic"] == 2)
    s.ai()
    s.ok("AI returns from camera help to its caller", s.page() == "camera")
    mode = s.stats()["mode"]
    s.drag((10, 220), (200, 220), ms=240)
    s.ok("Camera left-edge Back takes precedence over a preview swipe", s.page() == "home" and s.stats()["mode"] == mode)


def settings_journey(s):
    s.home()
    s.tap("gear")
    s.shot("settings")
    before = s.stats()["brightness"]
    s.tap("bri_plus")
    s.ok("Brightness buttons adjust the real platform value", s.stats()["brightness"] == min(100, before + 5))
    slider = s.hit("bri_slider")
    s.drag((slider["x"] + 12, slider["y"] + slider["h"] // 2),
           (slider["x"] + slider["w"] - 12, slider["y"] + slider["h"] // 2))
    s.ok("Brightness drag commits at release", s.stats()["brightness"] >= 95)
    s.tap("lang_row")
    s.shot("language")
    s.tap("lang_en" if s.lang == "zh" else "lang_zh")
    s.ok("Language selection persists", s.stats()["lang_saved"] == (0 if s.lang == "zh" else 1))
    s.tap("lang_zh" if s.lang == "zh" else "lang_en")
    s.ai()
    s.tap("support")
    s.tap("about")
    s.tap("usb_off")
    s.ok("USB pause requires confirmation", s.sheet() and s.stats()["link"] == 3)
    s.tap("sh_ok")
    s.ok("Confirmed pause detaches USB", s.stats()["link"] == 0)
    s.tap("usb_off", settle=1500)
    s.ok("Resume restores the selected mode", s.stats()["link"] == 3)
    s.home()
    s.tap("gear")
    s.tap("support")
    s.tap("about")
    s.tap("vibe")
    s.ok("Vibe Mode entry remains guarded", s.sheet())
    s.ai()
    s.shot("about")
    s.tap("usb_off")
    s.tap("sh_ok")
    s.home()
    s.tap("status_help")
    s.ok("Paused USB appears as an actionable troubleshooting step", s.page() == "help" and s.stats()["link"] == 0 and s.hit("help_link", False) is not None)
    s.tap("help_link", settle=1500)
    s.ok("The paused-USB guide resumes the real USB function explicitly", s.stats()["link"] == 3)


def display_journey(s):
    s.set("frames", 0)
    s.open_mode("display")
    s.ok("No host picture offers connection instructions", s.hit("display_guide", False) is not None)
    s.shot("display-waiting")
    s.tap("display_guide")
    s.tap("guide_win")
    s.ok("Platform choice stays in a connection sheet", s.sheet())
    s.ai()
    s.ok("AI closes guide before leaving Display", s.page() == "display" and not s.sheet())
    s.set("frames", 1)
    s.wait(400)
    s.shot("display-live-hint")
    before = s.stats()
    s.tap_at(240, 240)
    s.drag((100, 170), (300, 250), ms=208)
    after = s.stats()
    s.ok("Full display forwards touches and balanced lifts", after["pc_touches"] > before["pc_touches"] + 5 and
         after["pc_lifts"] == before["pc_lifts"] + 2 and s.page() == "display")
    s.drag((10, 240), (220, 240), ms=240)
    s.ok("Full computer surface does not treat edge drags as Back", s.page() == "display")
    s.down(200, 220)
    s.wait(32)
    s.set("frames", 0)
    lifts = s.stats()["pc_lifts"]
    s.up(200, 220)
    s.wait(420)
    s.ok("A display contact releases even if its video stream stops", s.stats()["pc_lifts"] == lifts + 1)
    s.ai()
    s.ok("AI exits full-screen Display while keeping its USB function", s.page() == "home" and s.stats()["mode"] == 0)


def help_journey(s):
    for topic in range(6):
        s.home()
        if topic:
            s.set("mode", MODES[(0, 0, 2, 1, 3, 4)[topic]])
        s.tap("gear")
        s.tap("support")
        before = s.stats()
        s.tap(f"help_topic{topic}")
        s.shot(f"help-{topic}-step1")
        s.tap("help_next")
        s.shot(f"help-{topic}-step2")
        s.tap("help_next")
        s.shot(f"help-{topic}-step3")
        s.tap("help_next")
        s.ok(f"Symptom {topic} has three manual steps and an unresolved outcome",
             s.page() == "help" and s.state()["help_step"] == 2 and s.state()["help_outcome"])
        s.shot(f"help-{topic}-unresolved")
        s.tap("help_finish")
        after = s.stats()
        s.ok(f"Symptom {topic} returns without fabricating device recovery",
             s.page() == "support" and all(after[k] == before[k] for k in ("mode", "link", "wifi_connected", "wifi_joins")))
    s.tap("help_topic0")
    s.tap("help_next")
    s.tap("help_link")
    s.ok("USB guide can open device information", s.page() == "about")
    s.ai()
    s.ok("Related device settings return to the same guide step", s.page() == "help" and s.state()["help_step"] == 1)
    s.ai()
    s.ok("AI first returns to the previous guide step", s.page() == "help" and s.state()["help_step"] == 0)
    s.ai()
    s.ok("AI leaves the first guide step for its caller", s.page() == "support")
    for topic, mode in ((1, "display"), (2, "camera"), (3, "audio"), (4, "input")):
        s.set("mode", mode)
        s.tap(f"help_topic{topic}")
        s.tap("help_link")
        if topic == 1:
            target = s.page() == "help" and s.sheet()
        else:
            target = s.page() == mode
        s.ai()
        s.ok(f"Symptom {topic} links to its control and Back restores the guide",
             target and s.page() == "help" and s.state()["help_step"] == 0)
        if topic == 3:
            s.tap("help_next")
            s.tap("help_next")
            s.tap("help_link")
            opened = s.sheet()
            s.ai()
            s.ok("Audio format details close back to their guide step", opened and s.page() == "help" and s.state()["help_step"] == 2)
        s.tap("help_finish")
    s.set("mode", "audio")
    s.tap("help_topic1")
    s.tap("help_link")
    s.ok("Wrong-mode troubleshooting uses the busy switch confirmation", s.sheet() and s.stats()["mode"] == 1)
    s.ai()
    s.ai()
    s.set("mode", "input")
    s.tap("help_topic4")
    s.tap("help_next")
    s.tap("help_link")
    s.tap("input_win")
    s.ok("Input layout can change without losing the guide step", s.page() == "help" and s.state()["help_step"] == 1 and s.state()["os_win"])
    s.tap("help_finish")
    s.set("mode", "network")
    s.tap("help_topic5")
    s.tap("help_link")
    s.ok("Network symptom opens the shared Wi-Fi component", s.page() == "wifi")
    s.ai()
    s.ok("Wi-Fi Back returns to the network symptom", s.page() == "help" and s.state()["help_topic"] == 5 and s.state()["help_step"] == 0)


def wifi_journey(s):
    s.home()
    s.tap("gear")
    before = s.stats()
    s.tap("wifi")
    s.ok("Settings Wi-Fi opens and scans with the Vibe component", s.page() == "wifi" and s.stats()["wifi_scans"] == before["wifi_scans"] + 1)
    s.wait(1400)
    s.shot("wifi-list")
    s.tap("wifi-current")
    s.ok("Current network opens its detail page", s.page() == "wifi-detail")
    s.ai()
    current = s.hit("wifi-current")
    s.tap_at(current["x"] + current["w"] - 28, current["y"] + 22)
    s.ok("The full connection card opens details without an inline destructive action",
         s.page() == "wifi-detail" and not s.sheet() and not s.stats()["wifi_forgets"])
    s.tap("forget")
    s.ok("Forgetting a network is confirmed", s.sheet() and not s.stats()["wifi_forgets"])
    s.tap("sh_cancel")
    s.ai()
    s.wait(1400)
    scans = s.stats()["wifi_scans"]
    s.tap("rescan")
    s.ok("Refresh triggers a new platform scan", s.stats()["wifi_scans"] == scans + 1)
    s.wait(1400)
    s.tap("ap0")
    s.ok("A secured network opens Vibe password entry", s.page() == "wifi-password")
    point = s.center("kbd:113")
    s.down(*point)
    s.wait(64)
    s.shot("wifi-key-held")
    s.move(point[0], 170)
    s.up(point[0], 170)
    s.wait(120)
    s.type_text("abcdefg")
    joins = s.stats()["wifi_joins"]
    s.kbd(13, settle=120)
    s.ok("Sliding off a key types nothing and seven characters cannot join", s.stats()["wifi_joins"] == joins)
    s.type_text("h")
    s.tap("eye", settle=120)
    s.set("join_result", "password")
    s.kbd(13, settle=120)
    s.ok("Eight-character GO starts one join", s.stats()["wifi_joins"] == joins + 1 and s.stats()["join"] == 1)
    s.shot("wifi-connecting")
    s.tap_at(240, 250, settle=120)
    s.ok("Input is blocked during connection", s.stats()["wifi_joins"] == joins + 1)
    s.wait(1700)
    s.ok("Wrong password keeps entry editable and preserves the previous network",
         s.page() == "wifi-password" and s.stats()["join_fail"] == 1 and s.stats()["ssid"] == "Mosaico Lab")
    s.shot("wifi-password-error")
    s.clear_password(8)
    s.type_text("demo1234")
    s.set("join_result", "auto")
    s.kbd(13, settle=2200)
    s.ok("Successful Settings join returns to the list", s.page() == "wifi" and s.stats()["ssid"] == "Studio-2.4G" and s.stats()["wifi_connected"])
    s.shot("wifi-joined")
    s.tap("ap1", settle=120)
    s.ok("Open network joins without a password page", s.page() == "wifi" and s.stats()["join"] == 1)
    s.wait(1800)
    s.ok("Open-network success updates the current network", s.stats()["ssid"] == "Guest")
    visible_before = {h["act"] for h in s.state()["hits"] if h["act"] in [s.actions[f"ap{i}"] for i in range(24)]}
    rows = [h for h in s.state()["hits"] if h["act"] in visible_before]
    if not rows:
        raise JourneyError("No scrollable Vibe network rows")
    r = max(rows, key=lambda h: h["y"])
    start = (r["x"] + r["w"] // 2, min(r["y"] + r["h"] // 2, 416))
    s.drag(start, (start[0], start[1] - 160), ms=400)
    visible_after = {h["act"] for h in s.state()["hits"] if h["act"] in [s.actions[f"ap{i}"] for i in range(24)]}
    s.ok("Vibe list scroll reaches later networks", visible_after != visible_before)
    s.ai()
    s.ok("Wi-Fi Back returns to Settings", s.page() == "settings")
    s.ok("Leaving Wi-Fi releases its renderer after the callback", not s.L.pv_wifi_resources())
    s.tap("wifi")
    s.wait(1400)
    s.ok("Reopening Wi-Fi recreates the original renderer", bool(s.L.pv_wifi_resources()))
    s.tap("wifi-current")
    s.set("wifi_lost", 1)
    s.set("join_result", "password")
    s.tap("rescan", settle=1800)
    s.ok("Saved-profile reconnect uses the stored profile then allows expired-password editing",
         s.stats()["wifi_reconnects"] == 1 and s.page() == "wifi-password" and s.stats()["join_fail"] == 1)
    s.ai()
    s.set("join_result", "missing")
    if s.page() != "wifi-detail":
        s.tap("wifi-current")
    s.tap("rescan", settle=1800)
    s.ok("Missing saved network has a recoverable failure", s.page() == "wifi-password" and s.stats()["join_fail"] == 2)
    s.ai()
    if s.page() == "wifi-detail":
        s.ai()
    s.set("join_result", "success")
    s.reveal_ap("ap0")
    s.tap("ap0")
    if s.page() == "wifi-password":
        s.type_text("demo1234")
        s.kbd(13, settle=64)
    cancels = s.stats()["wifi_cancels"]
    s.ai()
    s.wait(1900)
    s.ok("Back cancels an in-progress join and prevents delayed success", s.stats()["wifi_cancels"] > cancels and s.stats()["join"] == 0)
    s.home()
    s.set("wifi", 1)
    s.tap("gear")
    s.tap("wifi")
    s.wait(1400)
    s.tap("wifi-current")
    s.tap("forget")
    s.tap("sh_ok")
    s.ok("Confirmed forget clears the saved profile and returns to the list",
         s.page() == "wifi" and s.stats()["wifi_forgets"] == 1 and not s.stats()["wifi_saved"])
    s.shot("wifi-unconfigured")


def dense_wifi_journey(s):
    ids = {s.actions[f"ap{i}"] for i in range(24)}

    def rows():
        return [h for h in s.state()["hits"] if h["act"] in ids]

    for count in (0, 1, 16, 17, 24):
        s.home()
        s.set("wifi", 0)
        s.set("wifi_network_count", count)
        s.tap("gear")
        s.tap("wifi")
        s.wait(1400)
        s.ok(f"A scan with {count} networks displays the expected native rows",
             bool(rows()) == bool(count))
        if count in (0, 17, 24):
            s.shot(f"wifi-dense-{count}")
        if not count:
            s.ok("An empty scan keeps Refresh available", s.hit("rescan", False) is not None)
            continue
        last = f"ap{count - 1}"
        s.reveal_ap(last)
        s.ok(f"Network {count} remains reachable with a full touch target", s.hit(last)["h"] >= 59)
        if count == 24:
            s.shot("wifi-dense-last")
        s.tap(last)
        s.ok(f"Network {count} opens the original Vibe keyboard", s.page() == "wifi-password")
        s.type_text("demo1234")
        s.kbd(13, settle=2200)
        expected = "Mosaico Lab" if count == 1 else f"Network {count:02d}"
        s.ok(f"The last network out of {count} joins the selected SSID",
             s.page() == "wifi" and s.stats()["ssid"] == expected and s.stats()["wifi_connected"])
        s.set("wifi_network_count", 0)
        s.tap("rescan")
        s.wait(1400)
        s.ok(f"An empty rescan after {count} networks clears stale rows", not rows())
        s.set("wifi_network_count", count)
        s.tap("rescan")
        s.wait(1400)
        s.ai()
        s.tap("wifi")
        s.wait(1400)
        s.ok(f"Reopening the cached {count}-network list remains usable", bool(rows()) == (count > 1))


def network_journey(s):
    s.set("wifi", 0)
    s.open_mode("network")
    s.shot("network-setup")
    s.tap("wifi")
    s.ai()
    s.ok("Wi-Fi opened from Network returns to Network", s.page() == "network")
    s.tap("wifi")
    s.wait(1400)
    s.set("join_result", "success")
    s.tap("ap0")
    if s.page() == "wifi-password":
        s.type_text("demo1234")
        s.kbd(13, settle=2200)
    else:
        s.wait(2200)
    s.ok("Network-origin join finishes on the sharing page", s.page() == "network" and s.stats()["wifi_connected"])
    s.tap("rate_details")
    s.ok("Compact network rate row opens secondary details", s.sheet())
    s.ai()
    s.set("wifi_lost", 1)
    s.ok("Network loss keeps recovery controls without opening a fabricated success", s.page() == "network" and not s.stats()["wifi_connected"] and s.hit("wifi", False) is not None)
    s.shot("network-lost")
    s.set("wifi_lost", 0)
    s.shot("network")


def storage_journey(s):
    modes = [s.hit(f"mode{i}") for i in range(len(MODES))]
    footer = sorted((h for h in modes if h["y"] == 356), key=lambda h: h["x"])
    s.ok("Six functions have one hero and five separated 80×100 touch targets",
         len(footer) == 5 and all(h["w"] == 80 and h["h"] == 100 for h in footer) and
         all(left["x"] + left["w"] + 8 == right["x"] for left, right in zip(footer, footer[1:])))
    s.shot("storage-home-picker")
    s.open_mode("storage")
    s.ok("The drive controls open through the production mode picker", s.page() == "storage" and s.stats()["mode"] == 5)
    s.ok("Connected media has no local eject or reconnect action", not s.hit("storage_reconnect", False))
    s.shot("storage-connected")
    before = s.pixels()
    s.set("storage_blocks", 65536)
    s.set("storage_read_bytes", 1048576)
    s.set("storage_written_bytes", 524288)
    s.wait(600)
    after = s.pixels()
    s.ok("Actual media capacity changes the rendered capacity", np.any(before[138:251, 44:350] != after[138:251, 44:350]))
    s.ok("Host byte counters refresh on the drive page", np.any(before[315:347, 40:440] != after[315:347, 40:440]))
    s.shot("storage-capacity-and-traffic")
    s.set("storage_ready", 0)
    s.set("storage_blocks", 0)
    preparing = s.pixels()
    s.shot("storage-preparing")
    s.set("storage_error", 1)
    s.ok("Unavailable media has a distinct native state", np.any(preparing[96:124, 44:436] != s.pixels()[96:124, 44:436]))
    s.ok("Preparation and errors do not invent a host eject", not s.stats()["storage_ejected"] and not s.hit("storage_reconnect", False))
    s.shot("storage-unavailable")
    s.set("storage_error", 0)
    s.set("storage_ready", 1)
    s.set("storage_blocks", 65536)
    s.set("host", 0)
    s.shot("storage-no-computer")
    s.set("host", 1)
    s.home()
    s.ok("Returning Home preserves the connected drive", s.stats()["mode"] == 5 and s.stats()["link"] == 3)
    s.shot("storage-home-active")
    s.tap("mode1")
    s.ok("Active drive switching asks for an explicit choice", s.sheet() and s.hit("sh_ok", False) and s.stats()["mode"] == 5)
    s.shot("storage-switch-warning")
    s.tap("sh_cancel")
    s.ok("Cancel leaves the host filesystem attached", s.stats()["mode"] == 5 and not s.stats()["storage_ejected"])
    s.set("storage_prevent_removal", 1)
    s.tap("mode1")
    s.ok("Host removal lock removes the switch confirmation", s.sheet() and not s.hit("sh_ok", False))
    s.shot("storage-switch-locked")
    s.set("storage_prevent_removal", 0)
    s.ok("A host unlock restores the explicit switch choice", s.hit("sh_ok", False) is not None)
    point = s.center("sh_ok")
    s.down(*point)
    s.set("storage_prevent_removal", 1, settle=0)
    s.up(*point)
    s.wait(420)
    s.ok("A host lock arriving at release prevents the switch", s.stats()["mode"] == 5 and s.sheet() and not s.hit("sh_ok", False))
    s.tap("sh_cancel")
    s.tap("gear")
    s.tap("support")
    s.tap("about")
    for action in ("usb_off", "vibe"):
        s.tap(action)
        s.ok(f"Host removal lock blocks {action}", s.sheet() and not s.hit("sh_ok", False) and s.stats()["link"] == 3)
        s.tap("sh_cancel")
    s.set("storage_prevent_removal", 0)
    s.tap("usb_off")
    s.ok("Unlocked attached media keeps an explicit pause confirmation", s.hit("sh_ok", False) is not None)
    s.shot("storage-pause-warning")
    s.tap("sh_cancel")
    s.home()
    s.tap("mode5")
    s.set("storage_ejected", 1)
    s.set("storage_prevent_removal", 1)
    s.ok("An eject flag does not override the host removal lock", not s.hit("storage_reconnect", False))
    s.set("storage_prevent_removal", 0)
    s.ok("A host eject enables reconnect", s.hit("storage_reconnect", False) is not None)
    s.shot("storage-safely-ejected")
    s.tap("storage_reconnect", settle=96)
    s.ok("Reconnect re-enters the same USB identity", s.stats()["mode"] == 5 and s.stats()["link"] == 2 and not s.stats()["storage_ejected"])
    s.until(lambda: s.stats()["link"] == 3)
    s.ok("Reconnected media returns to attached controls", s.page() == "storage" and not s.hit("storage_reconnect", False))
    s.home()
    s.tap("mode1")
    s.tap("sh_ok", settle=96)
    s.ok("The explicit choice can switch an unlocked attached drive", s.stats()["mode"] == 1 and s.stats()["link"] == 2)
    s.until(lambda: s.page() == "audio")
    s.open_mode("storage")
    s.set("storage_ejected", 1)
    s.home()
    s.tap("mode1", settle=96)
    s.ok("A safely ejected drive can switch without another warning", not s.sheet() and s.stats()["mode"] == 1 and s.stats()["link"] == 2)
    s.until(lambda: s.page() == "audio")


def run_journey(lang, name, function):
    s = None
    first = len(RESULTS)
    try:
        s = Sim(lang)
        function(s)
    except Exception as error:
        check(f"[{lang}] {name} completes its real-input path", False, {"error": str(error), "trace": traceback.format_exc()})
        if s:
            s.shot(name + "-failure")
    finally:
        if s:
            s.state()
            check(f"[{lang}] {name}: native text fits its boxes", not s.overflow, s.overflow or None)
            check(f"[{lang}] {name}: touch rectangles remain within 480×480", not s.geometry, s.geometry or None)
        checks = RESULTS[first:]
        passed = sum(r["pass"] for r in checks)
        JOURNEYS.append({"name": name, "lang": lang, "checks": len(checks),
                         "pass": bool(checks) and passed == len(checks)})
        print(f"{'PASS' if JOURNEYS[-1]['pass'] else 'FAIL'} [{lang}] {name}: {passed}/{len(checks)} checks", flush=True)


def main():
    global VERBOSE
    paths = (("home-switches", home_and_switches), ("release-races", switch_release_races),
             ("input", input_journey), ("camera", camera_journey), ("settings", settings_journey),
             ("display", display_journey), ("symptoms", help_journey), ("wifi", wifi_journey),
             ("wifi-dense", dense_wifi_journey), ("network", network_journey), ("storage", storage_journey))
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--journey", action="append", choices=[name for name, _ in paths],
                        help="run only this journey (repeat for several; default: all)")
    parser.add_argument("--lang", action="append", choices=("zh", "en"),
                        help="run only this language (repeat for both; default: both)")
    parser.add_argument("--verbose", action="store_true", help="print every assertion")
    args = parser.parse_args()
    VERBOSE = args.verbose
    OUT.mkdir(parents=True, exist_ok=True)
    for lang in dict.fromkeys(args.lang or ("zh", "en")):
        for name, journey in paths:
            if args.journey is None or name in args.journey:
                run_journey(lang, name, journey)
    bad = [r for r in RESULTS if not r["pass"]]
    report = {"checks": RESULTS, "journeys": JOURNEYS, "frames": FRAMES,
              "boundary": "Native C UI over fake host/radio backend; real pointer/AI paths and RGB565 framebuffer. Not a hardware-touch or radio test."}
    (OUT / "qa.json").write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n")
    print(f"\n{len(RESULTS) - len(bad)}/{len(RESULTS)} native checks pass; {len(FRAMES)} frames in {OUT.relative_to(ROOT)}")
    return int(not RESULTS or bool(bad))


if __name__ == "__main__":
    sys.exit(main())
