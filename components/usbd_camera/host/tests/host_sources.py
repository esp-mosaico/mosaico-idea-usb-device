"""Rebuild reviewed driver inputs without depending on a retained build tree."""
import importlib.util
import os
from pathlib import Path


ROOT = Path(__file__).resolve().parents[4]


def patcher(name):
    spec = importlib.util.spec_from_file_location(name, ROOT / "tools" / (name + ".py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def camera_stream_inputs():
    sdk = Path(os.environ.get("PORT_IDF_PATH", Path.home() / ".espressif/esp-idf-pinned-7b9"))
    driver = sdk / "components/esp_driver_cam/dvp/src"
    dma = patcher("patch_camera_dma")
    native = patcher("patch_camera_native")
    # These are the same SHA-checked stages as camera_dma.cmake and
    # camera_native.cmake. The SDK and managed package are only read.
    controller = dma.patch_controller((driver / "esp_cam_ctlr_dvp_cam.c").read_bytes()).encode()
    return {
        "dma": dma.patch((driver / "esp_cam_ctlr_dvp_gdma.c").read_bytes()).encode(),
        "controller": native.patch_controller(controller).encode(),
        "buffer": (ROOT / "managed_components/espressif__esp_video/src/esp_video_buffer.c").read_bytes(),
    }
