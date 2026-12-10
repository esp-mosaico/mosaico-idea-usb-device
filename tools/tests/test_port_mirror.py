"""Check mirror exit status and USB cleanup without a display or USB device."""

import ctypes
import ctypes.util
import importlib
import struct
import sys
import threading
import unittest
from unittest.mock import Mock, patch


class MirrorTransferTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if "port_mirror" in sys.modules:
            cls.mirror = sys.modules["port_mirror"]
        else:
            with patch.object(ctypes, "CDLL", return_value=Mock()):
                cls.mirror = importlib.import_module("port_mirror")

    def test_frame_write_error_is_reported_after_cleanup(self):
        mirror = self.mirror
        for fail in (False, True):
            device = Mock()
            device.write.side_effect = [OSError("interrupted") if fail else 32, 16]
            with self.subTest(fail=fail), patch.object(mirror, "Usb", return_value=device), \
                 patch.object(mirror, "pattern_frames", return_value=iter([bytes(16)])), \
                 patch.object(mirror.signal, "signal"), patch.object(sys, "argv", ["mirror", "--pattern", "--fps", "0"]):
                if fail:
                    with self.assertRaises(SystemExit) as error:
                        mirror.main()
                    self.assertEqual(error.exception.code, 1)
                else:
                    mirror.main()
                self.assertEqual(device.write.call_count, 2)
                device.close.assert_called_once()

    def test_touch_loop_releases_button_on_error_and_handles_coalesced_packets(self):
        mirror = self.mirror
        pkt_down = struct.pack("<BBHHH", ord("T"), 1, 100, 200, 0)
        pkt_drag = struct.pack("<BBHHH", ord("T"), 1, 120, 220, 0)
        device = Mock()
        device.read.side_effect = [pkt_down + pkt_drag, IOError("disconnected")]
        events = []
        stop = threading.Event()
        with patch.object(mirror, "post_mouse", side_effect=lambda kind, x, y: events.append((kind, round(x), round(y)))):
            mirror.touch_loop(device, (0, 0), 480, stop)
        self.assertEqual(device.read.call_args_list[0].args[0], 512)
        self.assertEqual([e[0] for e in events], [mirror.EV_DOWN, mirror.EV_DRAG, mirror.EV_UP])
        self.assertEqual(events[-1][1:], events[-2][1:])

    def test_touch_thread_is_joined_before_usb_close(self):
        mirror = self.mirror
        order = []
        device = Mock()
        device.write.return_value = 16
        device.close.side_effect = lambda: order.append("close")

        def fake_touch(usb, at, size, stop):
            stop.wait(timeout=1.0)
            order.append("touch_exit")

        with patch.object(mirror, "Usb", return_value=device), \
             patch.object(mirror, "touch_loop", side_effect=fake_touch), \
             patch.object(mirror, "pattern_frames", return_value=iter([bytes(16)])), \
             patch.object(mirror.signal, "signal"), \
             patch.object(sys, "argv", ["mirror", "--pattern", "--fps", "0", "--touch"]):
            mirror.main()
        self.assertEqual(order, ["touch_exit", "close"])
