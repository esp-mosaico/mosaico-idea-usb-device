#!/usr/bin/env python3
"""Use PORT as a small second screen from macOS (DISPLAY mode).

macOS has no driver for Espressif's USB extend-screen protocol, so this tool
captures a square of the Mac screen with ffmpeg and sends it to the board as
udisp frames over the vendor bulk endpoint (libusb). With --touch, touches on
the board come back and are posted as mouse clicks and drags on that square.

  tools/port_mirror.py --pattern                 # animated test card, no permissions needed
  tools/port_mirror.py                           # mirror the 480-pt square at the main screen's top-left
  tools/port_mirror.py --at 200,120 --size 600 --touch

Needs Homebrew libusb and ffmpeg, plus numpy. Capturing the screen needs Screen
Recording permission for the terminal app; --touch needs Accessibility.
Stop with Ctrl-C (the board then returns to its waiting page).
"""
import argparse
import ctypes
import ctypes.util
import re
import signal
import struct
import subprocess
import sys
import threading
import time

import numpy as np

VID, PID = 0x303A, 0x2986
EP_OUT, EP_IN = 0x01, 0x81
W = H = 480
FRAME = W * H * 2
TYPE_RGB565, TYPE_END = 0, 0xFF


def header(kind, cmd=0, frame_id=0, total=0, w=W, h=H):
    return struct.pack("<HBBHHHHI", 0, kind, cmd, 0, 0, w, h, (frame_id & 0x3FF) | (total << 10))


# ---- libusb ------------------------------------------------------------------
class Usb:
    def __init__(self):
        path = ctypes.util.find_library("usb-1.0") or "/opt/homebrew/lib/libusb-1.0.dylib"
        self.L = L = ctypes.CDLL(path)
        L.libusb_init.argtypes = [ctypes.POINTER(ctypes.c_void_p)]
        L.libusb_open_device_with_vid_pid.restype = ctypes.c_void_p
        L.libusb_open_device_with_vid_pid.argtypes = [ctypes.c_void_p, ctypes.c_uint16, ctypes.c_uint16]
        L.libusb_claim_interface.argtypes = [ctypes.c_void_p, ctypes.c_int]
        L.libusb_release_interface.argtypes = [ctypes.c_void_p, ctypes.c_int]
        L.libusb_close.argtypes = [ctypes.c_void_p]
        L.libusb_bulk_transfer.argtypes = [ctypes.c_void_p, ctypes.c_ubyte, ctypes.c_void_p, ctypes.c_int,
                                           ctypes.POINTER(ctypes.c_int), ctypes.c_uint]
        L.libusb_error_name.restype = ctypes.c_char_p
        self.ctx = ctypes.c_void_p()
        if L.libusb_init(ctypes.byref(self.ctx)):
            sys.exit("libusb_init failed")
        self.h = None

    def open(self, wait_s):
        end = time.time() + wait_s
        while True:
            self.h = self.L.libusb_open_device_with_vid_pid(self.ctx, VID, PID)
            if self.h:
                break
            if time.time() > end:
                sys.exit("PORT is not in DISPLAY mode on this Mac's USB (VID 303A PID 2986 not found)")
            time.sleep(0.5)
        rc = self.L.libusb_claim_interface(self.h, 0)
        if rc:
            self.L.libusb_close(self.h)
            self.h = None
            sys.exit(f"claim vendor interface: {self.L.libusb_error_name(rc).decode()}")

    def write(self, data, timeout_ms=2000):
        view = memoryview(data)
        total = len(view)
        sent = 0
        for _ in range(5):
            if sent >= total:
                break
            chunk = view[sent:]
            if chunk.readonly:
                buf = (ctypes.c_ubyte * len(chunk)).from_buffer_copy(chunk)
            else:
                buf = (ctypes.c_ubyte * len(chunk)).from_buffer(chunk)
            n = ctypes.c_int()
            rc = self.L.libusb_bulk_transfer(self.h, EP_OUT, buf, len(chunk), ctypes.byref(n), timeout_ms)
            sent += n.value
            if rc and rc != -7:  # LIBUSB_ERROR_TIMEOUT
                raise IOError(self.L.libusb_error_name(rc).decode())
        if sent < total:
            raise IOError("LIBUSB_ERROR_TIMEOUT")
        return sent

    def read(self, size, timeout_ms):
        buf = (ctypes.c_ubyte * size)()
        n = ctypes.c_int()
        rc = self.L.libusb_bulk_transfer(self.h, EP_IN, buf, size, ctypes.byref(n), timeout_ms)
        if rc == -7:  # LIBUSB_ERROR_TIMEOUT
            return b""
        if rc:
            raise IOError(self.L.libusb_error_name(rc).decode())
        return bytes(buf[: n.value])

    def close(self):
        if self.h:
            self.L.libusb_release_interface(self.h, 0)
            self.L.libusb_close(self.h)
            self.h = None


# ---- macOS screen geometry and mouse events (CoreGraphics) --------------------
class CGPoint(ctypes.Structure):
    _fields_ = [("x", ctypes.c_double), ("y", ctypes.c_double)]


CG = ctypes.CDLL("/System/Library/Frameworks/CoreGraphics.framework/CoreGraphics")
CG.CGMainDisplayID.restype = ctypes.c_uint32
CG.CGDisplayPixelsWide.argtypes = [ctypes.c_uint32]
CG.CGDisplayPixelsWide.restype = ctypes.c_size_t
CG.CGDisplayPixelsHigh.argtypes = [ctypes.c_uint32]
CG.CGDisplayPixelsHigh.restype = ctypes.c_size_t
CG.CGEventCreateMouseEvent.restype = ctypes.c_void_p
CG.CGEventCreateMouseEvent.argtypes = [ctypes.c_void_p, ctypes.c_uint32, CGPoint, ctypes.c_uint32]
CG.CGEventPost.argtypes = [ctypes.c_uint32, ctypes.c_void_p]
CF = ctypes.CDLL("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation")
CF.CFRelease.argtypes = [ctypes.c_void_p]
EV_DOWN, EV_UP, EV_DRAG = 1, 2, 6


def post_mouse(kind, x, y):
    ev = CG.CGEventCreateMouseEvent(None, kind, CGPoint(x, y), 0)
    if ev:
        CG.CGEventPost(0, ev)
        CF.CFRelease(ev)


def touch_loop(usb, at, size, stop):
    """Board touches (8-byte 'T' packets on vendor IN) -> mouse on the square."""
    was_down = False
    last_x, last_y = float(at[0]), float(at[1])
    try:
        while not stop.is_set():
            try:
                p = usb.read(512, 100)
            except IOError:
                return
            for off in range(0, len(p) - 7, 8):
                if p[off] != ord("T"):
                    continue
                down = bool(p[off + 1])
                bx, by = struct.unpack_from("<HH", p, off + 2)
                x, y = at[0] + (bx + 0.5) * size / W, at[1] + (by + 0.5) * size / H
                post_mouse(EV_DRAG if down and was_down else EV_DOWN if down else EV_UP, x, y)
                if down != was_down:
                    print(f"touch {'down' if down else 'up'} at board ({bx},{by}) -> screen ({x:.0f},{y:.0f})", flush=True)
                was_down = down
                last_x, last_y = x, y
    finally:
        if was_down:
            post_mouse(EV_UP, last_x, last_y)


# ---- frame sources ---------------------------------------------------------------
def rgb565(r, g, b):
    return ((r.astype(np.uint16) >> 3) << 11) | ((g.astype(np.uint16) >> 2) << 5) | (b.astype(np.uint16) >> 3)


def pattern_frames():
    """Gradient card with a sweeping bar and a 10-cell frame counter."""
    yy, xx = np.mgrid[0:H, 0:W]
    base = rgb565(xx * 255 // (W - 1), yy * 255 // (H - 1), np.full_like(xx, 96))
    white, orange, black = 0xFFFF, rgb565(*(np.array([255]), np.array([76]), np.array([1])))[0], 0
    i = 0
    while True:
        f = base.copy()
        x = (i * 8) % (W - 24)
        f[:, x:x + 24] = white
        for b in range(10):
            f[200:280, 40 + b * 40:72 + b * 40] = orange if (i >> b) & 1 else black
        yield f.astype("<u2").tobytes()
        i += 1


def screen_frames(at, size, fps, screen):
    """ffmpeg avfoundation capture of a square (points) of a screen, as RGB565."""
    listing = subprocess.run(["ffmpeg", "-hide_banner", "-f", "avfoundation", "-list_devices", "true", "-i", ""],
                             capture_output=True, text=True).stderr
    m = re.search(r"\[(\d+)\] Capture screen %d" % screen, listing)
    if not m:
        sys.exit(f"no 'Capture screen {screen}' in ffmpeg's avfoundation devices")
    pts_w = CG.CGDisplayPixelsWide(CG.CGMainDisplayID())
    s = f"iw/{pts_w}"  # captured pixels per point (2 on Retina)
    vf = (f"crop=w={size}*{s}:h={size}*{s}:x={at[0]}*{s}:y={at[1]}*{s},"
          f"scale={W}:{H}:flags=area,format=rgb565le")
    cmd = ["ffmpeg", "-hide_banner", "-loglevel", "error", "-f", "avfoundation", "-capture_cursor", "1",
           "-framerate", str(fps), "-i", f"{m.group(1)}:none", "-vf", vf, "-f", "rawvideo", "pipe:1"]
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE)
    try:
        while True:
            buf = proc.stdout.read(FRAME)
            if len(buf) < FRAME:
                sys.exit("screen capture stopped (Screen Recording permission for this terminal?)")
            yield buf
    finally:
        proc.kill()
        proc.wait()
        if proc.stdout:
            proc.stdout.close()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--pattern", action="store_true", help="send an animated test card instead of the screen")
    ap.add_argument("--fps", type=int, default=30, help="frames per second to send (panel shows up to 30)")
    ap.add_argument("--at", default="0,0", help="top-left of the mirrored square, in screen points")
    ap.add_argument("--size", type=int, default=480, help="side of the mirrored square, in screen points")
    ap.add_argument("--screen", type=int, default=0, help="avfoundation 'Capture screen' number")
    ap.add_argument("--touch", action="store_true", help="board touches click and drag on the Mac")
    ap.add_argument("--seconds", type=float, default=0, help="stop after this long (0 = until Ctrl-C)")
    ap.add_argument("--wait", type=float, default=10, help="seconds to wait for the board to appear")
    a = ap.parse_args()
    try:
        at = tuple(int(v) for v in a.at.split(","))
    except ValueError:
        ap.error("--at must be X,Y integers")
    if len(at) != 2:
        ap.error("--at must be X,Y integers")
    if a.size <= 0:
        ap.error("--size must be positive")

    usb = Usb()
    usb.open(a.wait)
    stop = threading.Event()
    signal.signal(signal.SIGINT, lambda *_: stop.set())
    touch_thread = None
    if a.touch:
        usb.write(header(TYPE_END, ord("P"), w=0, h=0))
        touch_thread = threading.Thread(target=touch_loop, args=(usb, at, a.size, stop), daemon=True)
        touch_thread.start()

    frames = pattern_frames() if a.pattern else screen_frames(at, a.size, a.fps, a.screen)
    frame_buf = bytearray(16 + FRAME)
    period = 1.0 / a.fps if a.fps > 0 else 0
    t0 = t_log = time.time()
    sent = sent_log = 0
    nxt = t0
    try:
        for fid, px in enumerate(frames):
            if stop.is_set() or (a.seconds and time.time() - t0 >= a.seconds):
                break
            if len(px) == FRAME:
                struct.pack_into("<HBBHHHHI", frame_buf, 0, 0, TYPE_RGB565, 0, 0, 0, W, H,
                                 (fid & 0x3FF) | (FRAME << 10))
                frame_buf[16:] = px
                usb.write(frame_buf)
            else:
                usb.write(header(TYPE_RGB565, frame_id=fid, total=len(px)) + px)
            sent += 1
            now = time.time()
            if now - t_log >= 2:
                print(f"sent {(sent - sent_log) / (now - t_log):5.1f} fps "
                      f"({(sent - sent_log) * (FRAME + 16) / (now - t_log) / 1e6:.1f} MB/s)", flush=True)
                t_log, sent_log = now, sent
            if a.pattern and period:
                nxt += period
                delay = nxt - time.time()
                if delay > 0:
                    time.sleep(delay)
                else:
                    nxt = time.time()
    except IOError as e:
        print(f"USB write failed: {e}", file=sys.stderr)
        raise SystemExit(1) from e
    finally:
        stop.set()
        if touch_thread:
            touch_thread.join(timeout=1.0)
        elapsed = time.time() - t0
        print(f"sent {sent} frames in {elapsed:.1f} s = {sent / elapsed if elapsed else 0:.1f} fps")
        try:
            usb.write(header(TYPE_END, ord("Q"), w=0, h=0), 500)
        except IOError:
            pass
        usb.close()


if __name__ == "__main__":
    main()
