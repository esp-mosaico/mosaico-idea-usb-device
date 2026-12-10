#!/usr/bin/env python3
"""PORT host simulator: the device UI core (build-host/libusbd_preview) driven
from Python. The framebuffer is exactly what the board's GSP canvas shows.

  port_sim.py serve [--port 8790] [--lang zh|en]
      Browser preview at http://127.0.0.1:8790/ plus a device-like API:
        GET /screenshot.png[?raw=1]  480x480 PNG (corners masked like the panel unless raw)
        GET /tap?x=&y=[&hold=ms]     GET /drag?x0=&y0=&x1=&y1=[&ms=]
        GET /input?x=&y=&k=down|move|up   GET /key?k=ai
        GET /state  GET /scenario?name=&lang=  GET /set?key=value  GET /lang?l=zh|en
Build the library first: tools/build_host.sh. Needs Pillow and numpy.
"""
import argparse
import ctypes
import io
import json
import pathlib
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

import numpy as np
from PIL import Image, ImageDraw

ROOT = pathlib.Path(__file__).resolve().parent.parent
LIB = ROOT / "build-host" / ("libusbd_preview.dylib" if sys.platform == "darwin" else "libusbd_preview.so")
FRAMES = ["home", "home-switching", "home-nohost", "sheet-switch", "display-guide", "display-live", "audio",
          "audio-muted", "camera", "camera-draw", "input-trackpad", "input-keys", "network", "network-nowifi",
          "settings", "language", "wifi", "wifi-none", "wifi-password", "wifi-password-sym", "wifi-password-joining"]


def panel_mask():
    m = Image.new("L", (1920, 1920), 0)
    ImageDraw.Draw(m).rounded_rectangle((0, 0, 1919, 1919), radius=240, fill=255)
    return m.resize((480, 480), Image.LANCZOS)


class Port:
    def __init__(self, lang="zh"):
        self.lib = ctypes.CDLL(str(LIB))
        L = self.lib
        L.pv_create.argtypes = [ctypes.c_int]
        L.pv_tick.argtypes = [ctypes.c_uint32]
        L.pv_pointer.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_uint32]
        L.pv_key_ai.argtypes = [ctypes.c_uint32]
        L.pv_fb.restype = ctypes.POINTER(ctypes.c_uint16)
        L.pv_scenario.argtypes = [ctypes.c_char_p, ctypes.c_uint32]
        L.pv_set.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_uint32]
        L.pv_state.argtypes = [ctypes.c_char_p, ctypes.c_int]
        self.t0 = time.monotonic()
        self.lock = threading.RLock()
        self.mask = panel_mask()
        self.create(lang)

    def now(self):
        return int((time.monotonic() - self.t0) * 1000) + 1000

    def create(self, lang):
        with self.lock:
            self.lang = lang
            self.lib.pv_create(1 if lang == "zh" else 0)
            self.lib.pv_tick(self.now())
            self.lib.pv_render()

    def step(self):
        with self.lock:
            self.lib.pv_tick(self.now())
            self.lib.pv_render()

    def pointer(self, x, y, pressed):
        with self.lock:
            self.lib.pv_pointer(int(x), int(y), 1 if pressed else 0, self.now())
            self.lib.pv_render()

    def key_ai(self):
        with self.lock:
            self.lib.pv_key_ai(self.now())
            self.lib.pv_render()

    def scenario(self, name):
        with self.lock:
            ok = self.lib.pv_scenario(name.encode(), self.now()) == 0
            self.lib.pv_render()
            return ok

    def set(self, key, value):
        with self.lock:
            return self.lib.pv_set(key.encode(), value.encode(), self.now()) == 0

    def state(self):
        buf = ctypes.create_string_buffer(16384)
        with self.lock:
            self.lib.pv_state(buf, len(buf))
        st = json.loads(buf.value.decode())
        st["lang"] = self.lang
        return st

    def image(self, raw=False):
        with self.lock:
            fb = np.ctypeslib.as_array(self.lib.pv_fb(), shape=(480 * 480,)).copy()
        r = ((fb >> 11) & 31).astype(np.uint8)
        g = ((fb >> 5) & 63).astype(np.uint8)
        b = (fb & 31).astype(np.uint8)
        rgb = np.dstack(((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2))).reshape(480, 480, 3)
        im = Image.fromarray(rgb, "RGB")
        if not raw:
            im = Image.composite(im, Image.new("RGB", (480, 480)), self.mask)
        return im


PAGE = """<!doctype html><meta charset="utf-8"><title>PORT simulator</title>
<style>body{background:#111;color:#aaa;font:14px -apple-system,sans-serif;display:grid;place-items:center;min-height:100vh;margin:0}
canvas{border-radius:60px;cursor:pointer;touch-action:none}p{margin:12px 0 0}</style>
<canvas id=c width=480 height=480></canvas><p>Click or drag on the screen · press A for the AI key</p>
<script>
const c=document.getElementById('c'),x=c.getContext('2d');let down=false,busy=false;
function pos(e){const r=c.getBoundingClientRect();return [Math.round(e.clientX-r.left),Math.round(e.clientY-r.top)]}
function send(k,e){const [px,py]=pos(e);fetch(`/input?x=${px}&y=${py}&k=${k}`)}
c.onpointerdown=e=>{down=true;c.setPointerCapture(e.pointerId);send('down',e)};
c.onpointermove=e=>{if(down)send('move',e)};
c.onpointerup=e=>{down=false;send('up',e)};
addEventListener('keydown',e=>{if(e.key==='a')fetch('/key?k=ai')});
async function loop(){if(!busy){busy=true;try{const b=await (await fetch('/screenshot.png?raw=1&t='+Date.now())).blob();
const i=await createImageBitmap(b);x.drawImage(i,0,0)}catch(e){}busy=false}setTimeout(loop,50)}loop();
</script>"""


def serve(port_num, lang):
    port = Port(lang)
    stop = threading.Event()

    def ticker():
        while not stop.is_set():
            port.step()
            time.sleep(0.016)

    threading.Thread(target=ticker, daemon=True).start()

    class H(BaseHTTPRequestHandler):
        def log_message(self, *a):
            pass

        def reply(self, body, ctype="application/json", code=200):
            if isinstance(body, (dict, list)):
                body = json.dumps(body).encode()
            elif isinstance(body, str):
                body = body.encode()
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            u = urlparse(self.path)
            q = {k: v[-1] for k, v in parse_qs(u.query).items()}
            num = lambda k, d=0: int(float(q.get(k, d)))
            if u.path == "/":
                return self.reply(PAGE, "text/html; charset=utf-8")
            if u.path == "/screenshot.png":
                buf = io.BytesIO()
                port.image(raw=q.get("raw") == "1").save(buf, "PNG")
                self.send_response(200)
                self.send_header("Content-Type", "image/png")
                self.send_header("X-Page", port.state()["page"])
                self.send_header("Cache-Control", "no-store")
                self.end_headers()
                return self.wfile.write(buf.getvalue())
            if u.path == "/input":
                k = q.get("k", "down")
                port.pointer(num("x"), num("y"), k != "up")
                return self.reply({"ok": True})
            if u.path == "/tap":
                port.pointer(num("x"), num("y"), True)
                time.sleep(num("hold", 60) / 1000)
                port.pointer(num("x"), num("y"), False)
                return self.reply(port.state())
            if u.path == "/drag":
                x0, y0, x1, y1, ms = num("x0"), num("y0"), num("x1"), num("y1"), max(num("ms", 300), 40)
                steps = max(2, ms // 16)
                port.pointer(x0, y0, True)
                for i in range(1, steps + 1):
                    time.sleep(ms / steps / 1000)
                    port.pointer(x0 + (x1 - x0) * i // steps, y0 + (y1 - y0) * i // steps, True)
                port.pointer(x1, y1, False)
                return self.reply(port.state())
            if u.path == "/key":
                port.key_ai()
                return self.reply(port.state())
            if u.path == "/state":
                return self.reply(port.state())
            if u.path == "/lang":
                port.create(q.get("l", "zh"))
                return self.reply(port.state())
            if u.path == "/scenario":
                if "lang" in q:
                    port.create(q["lang"])
                ok = port.scenario(q.get("name", "home"))
                return self.reply({"ok": ok, **port.state()})
            if u.path == "/set":
                res = {k: port.set(k, v) for k, v in q.items()}
                return self.reply(res)
            return self.reply({"error": "not found"}, code=404)

    srv = ThreadingHTTPServer(("127.0.0.1", port_num), H)
    print(f"PORT simulator on http://127.0.0.1:{port_num}/", flush=True)
    try:
        srv.serve_forever()
    finally:
        stop.set()


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("serve")
    s.add_argument("--port", type=int, default=8790)
    s.add_argument("--lang", default="zh")
    a = ap.parse_args()
    serve(a.port, a.lang)
    return 0


if __name__ == "__main__":
    sys.exit(main())
