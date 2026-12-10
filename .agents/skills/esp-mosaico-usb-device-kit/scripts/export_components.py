#!/usr/bin/env python3
"""Portable component exporter for the open-source esp-mosaico-usb-device-kit skill.

Resolves the acyclic component dependency closure from a cloned `usb-device`
repository, copies the selected ESP-IDF components (plus any required build-time
CMake/Python patch helpers) into a target project, and prints the matching
PRIV_REQUIRES, CMakeLists.txt, idf_component.yml, and sdkconfig.defaults snippets.

Zero external Python dependencies (standard library only).
"""
from __future__ import annotations

import argparse
import json
import os
import shutil
import sys
from pathlib import Path

COMPONENTS: dict[str, dict] = {
    "usbd_types": {
        "tier": 0,
        "deps": [],
        "summary": "Header-only shared value types (zero ESP-IDF/UI dependency)",
        "kconfig": [],
        "yml_pins": [],
        "extra_files": [],
        "cmake_includes": [],
    },
    "usbx": {
        "tier": 1,
        "deps": [],
        "summary": "Single-port runtime-switchable HS USB Device stack (Display/Audio/Camera/HID/NCM/MSC + S31 DWC2 patches)",
        "kconfig": [
            "CONFIG_CODEC_ES8311_SUPPORT=y",
            "# CONFIG_ESP_IRIS_TRANSPORT_USB is not set",
            "# CONFIG_ESP_IRIS_TRANSPORT_USB_SERIAL_JTAG is not set",
            "CONFIG_ESP_IRIS_TRANSPORT_UART=y",
        ],
        "yml_pins": [
            'espressif/tinyusb: "*"  # Keep compatible with usbx/CMakeLists.txt SHA-256 patch gates',
        ],
        "extra_files": [],
        "cmake_includes": [],
    },
    "usbd_jpeg": {
        "tier": 1,
        "deps": [],
        "summary": "Serialized ESP32-S31 hardware JPEG encoder (RGB565 & UYVY) + DMA-aligned PSRAM allocator",
        "kconfig": [
            "CONFIG_SPIRAM=y",
            "CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY=y",
        ],
        "yml_pins": [],
        "extra_files": [],
        "cmake_includes": [],
    },
    "usbd_storage": {
        "tier": 1,
        "deps": [],
        "summary": "Safe zero-format 32 MiB FAT16 disk on retained /nand SPI-NAND + Dhara GC/ECC/slice optimizations",
        "kconfig": [
            "CONFIG_NAND_FLASH_ENABLE_BDL=y",
            "CONFIG_LITTLEFS_OBJ_NAME_LEN=255",
            "CONFIG_LITTLEFS_CACHE_SIZE=4096",
            "CONFIG_LITTLEFS_LOOKAHEAD_SIZE=8192",
            "CONFIG_LITTLEFS_MALLOC_STRATEGY_SPIRAM=y",
            "# CONFIG_LITTLEFS_USE_MTIME is not set",
        ],
        "yml_pins": [
            'espressif/dhara: "==1.1.0"',
            'espressif/spi_nand_flash: "==1.4.4"',
        ],
        "extra_files": [],
        "cmake_includes": [],
    },
    "usbd_camera": {
        "tier": 1,
        "deps": [],
        "summary": "DVP OV3640/SC101IOT capture helpers, PSRAM-wrapped software JPEG preview decoder, factory vision & BMI270 IMU",
        "kconfig": [
            "CONFIG_MOSAICO_MODULE_CAMERA=y",
            "CONFIG_CAMERA_SC101IOT_DVP_YUV422_640X480_15FPS=y",
            "CONFIG_CAMERA_SC101IOT_DVP_YUV422_1280X720_15FPS=y",
            "CONFIG_CAMERA_SC101IOT_DVP_YUV422_1280X720_25FPS=y",
            "CONFIG_CAMERA_SC101IOT_DVP_DEFAULT_FMT_YUV422_640X480_15FPS=y",
            "CONFIG_CAMERA_SC101IOT_POWER_ON_DELAY_US=12000",
            "CONFIG_CAMERA_OV3640=y",
            "CONFIG_CAMERA_OV3640_AUTO_DETECT_DVP_INTERFACE_SENSOR=y",
            "CONFIG_CAMERA_OV3640_DVP_YUV422_UYVY_640X480_30FPS=y",
            "CONFIG_CAMERA_OV3640_DVP_JPEG_2048X1536_15FPS=y",
            "CONFIG_CAMERA_OV3640_DVP_DEFAULT_FMT_YUV422_UYVY_640X480_30FPS=y",
            "CONFIG_ESP_VIDEO_ENABLE_DVP_VIDEO_DEVICE=y",
            "CONFIG_I2C_ISR_IRAM_SAFE=y",
            "CONFIG_FREERTOS_SUPPORT_STATIC_ALLOCATION=y",
            "CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM=y",
        ],
        "yml_pins": [],
        "extra_files": [
            "tools/factory-camera-dependencies.json",
            "tools/cmake/camera_dependencies.cmake",
            "tools/cmake/camera_power.cmake",
            "tools/cmake/camera_dma.cmake",
            "tools/cmake/camera_native.cmake",
            "tools/cmake/camera_stream_buffers.cmake",
            "tools/cmake/module_descriptor.cmake",
            "tools/cmake/restart_dma.cmake",
            "tools/cmake/i2c_lifecycle.cmake",
            "tools/patch_camera_power.py",
            "tools/patch_camera_dma.py",
            "tools/patch_camera_native.py",
            "tools/patch_camera_stream_buffers.py",
            "tools/patch_module_descriptor.py",
            "tools/patch_restart_dma.py",
            "tools/patch_i2c_lifecycle.py",
        ],
        "cmake_includes": [
            'include("${CMAKE_CURRENT_LIST_DIR}/tools/cmake/camera_dependencies.cmake")',
            'include("${CMAKE_CURRENT_LIST_DIR}/tools/cmake/camera_power.cmake")',
            'include("${CMAKE_CURRENT_LIST_DIR}/tools/cmake/camera_dma.cmake")',
            'include("${CMAKE_CURRENT_LIST_DIR}/tools/cmake/camera_native.cmake")',
            'include("${CMAKE_CURRENT_LIST_DIR}/tools/cmake/camera_stream_buffers.cmake")',
            'include("${CMAKE_CURRENT_LIST_DIR}/tools/cmake/module_descriptor.cmake")',
            'include("${CMAKE_CURRENT_LIST_DIR}/tools/cmake/restart_dma.cmake")',
            'include("${CMAKE_CURRENT_LIST_DIR}/tools/cmake/i2c_lifecycle.cmake")',
        ],
    },
    "app_display": {
        "tier": 1,
        "deps": [],
        "summary": "CO5300 480x480 QSPI OLED + touch + GSP display adapter",
        "kconfig": [
            "CONFIG_BSP_CO5300_ENABLE_TE=y",
            "CONFIG_ESP_GSP_RENDER_TASK_STACK_SIZE=20480",
        ],
        "yml_pins": [],
        "extra_files": [],
        "cmake_includes": [],
    },
    "usbd_board": {
        "tier": 1,
        "deps": ["usbd_types"],
        "summary": "AI & Boot keys, 10 ms haptic motor, brightness, Vibe Mode shared defaults, wear-checked NVS blobs",
        "kconfig": [
            "CONFIG_FACTORY_RECOVERY_BOOT_GPIO=7",
            "CONFIG_FACTORY_RECOVERY_BOOT_DEBOUNCE_MS=50",
        ],
        "yml_pins": [],
        "extra_files": [],
        "cmake_includes": [],
    },
    "usbd_net": {
        "tier": 1,
        "deps": ["usbd_types"],
        "summary": "Non-blocking Wi-Fi STA + Vibe Mode fallback + mDNS/SNTP (+ auto-enabled CDC-NCM bridge when usbx is present)",
        "kconfig": [
            "CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP=y",
            "CONFIG_ESP_WIFI_STATIC_RX_BUFFER_NUM=4",
            "CONFIG_ESP_WIFI_RX_BA_WIN=6",
            "CONFIG_ESP_WIFI_STATIC_TX_BUFFER_NUM=16",
            "CONFIG_ESP_WIFI_NVS_ENABLED=n",
        ],
        "yml_pins": [],
        "extra_files": [],
        "cmake_includes": [],
    },
    "usbd_screen": {
        "tier": 1,
        "deps": ["usbd_jpeg"],
        "summary": "Callback-driven hardware-JPEG ESP-Iris screenshot backend (zero UI/GSP/camera coupling)",
        "kconfig": [
            "CONFIG_ESP_IRIS_MEDIA_BUFFER_PSRAM=y",
        ],
        "yml_pins": [],
        "extra_files": [],
        "cmake_includes": [],
    },
    "usbd_ui": {
        "tier": 2,
        "deps": ["usbd_types"],
        "summary": "Pure-C 480x480 RGB565 UI + vendored VUI Wi-Fi renderer + zero-hardware host simulator",
        "kconfig": [],
        "yml_pins": [],
        "extra_files": [
            "tools/prepare_vui_capacity.py",
            "tools/build_host.sh",
        ],
        "cmake_includes": [],
    },
    "usbd_cam": {
        "tier": 2,
        "deps": ["usbd_types", "usbd_ui", "usbd_camera", "usbd_jpeg", "usbx"],
        "summary": "Dual-stream UVC camera service (CAM 1 sensor + CAM 2 Sign), single capture owner & async preview worker",
        "kconfig": [],
        "yml_pins": [],
        "extra_files": [],
        "cmake_includes": [],
    },
}

RECIPES: dict[str, list[str]] = {
    "usb-device": ["usbx"],
    "usb-camera-custom": ["usbx", "usbd_jpeg"],
    "usb-storage": ["usbx", "usbd_storage"],
    "storage": ["usbd_storage"],
    "jpeg": ["usbd_jpeg"],
    "screen": ["usbd_screen"],
    "board": ["usbd_board"],
    "wifi": ["usbd_net"],
    "net-bridge": ["usbx", "usbd_net"],
    "display": ["app_display"],
    "camera-core": ["usbd_camera", "usbd_jpeg"],
    "camera-full": ["usbd_cam"],
    "platform": ["app_display", "usbd_board", "usbd_net", "usbd_screen"],
    "usb-platform": ["usbx", "app_display", "usbd_board", "usbd_net", "usbd_screen"],
    "ui-sim": ["usbd_ui"],
    "all": list(COMPONENTS.keys()),
}

IGNORE_PATTERNS = shutil.ignore_patterns(
    "__pycache__",
    "*.pyc",
    "*.pyo",
    ".DS_Store",
    "build",
    "build-*",
    "*.o",
    "*.d",
    "*.a",
)


def default_source_repo() -> Path:
    env_repo = os.environ.get("ESP_MOSAICO_USB_DEVICE_REPO")
    if env_repo:
        return Path(env_repo).expanduser().resolve()
    # Script lives at <repo>/.agents/skills/esp-mosaico-usb-device-kit/scripts/export_components.py
    candidate = Path(__file__).resolve().parents[4]
    if (candidate / "components" / "usbx").is_dir():
        return candidate
    return Path.cwd().resolve()


def resolve_closure(requested: list[str]) -> list[str]:
    ordered: list[str] = []
    visiting: set[str] = set()
    visited: set[str] = set()

    def visit(name: str) -> None:
        if name not in COMPONENTS:
            raise ValueError(f"Unknown component: {name}")
        if name in visited:
            return
        if name in visiting:
            raise ValueError(f"Cyclic dependency detected involving: {name}")
        visiting.add(name)
        for dep in COMPONENTS[name]["deps"]:
            visit(dep)
        visiting.remove(name)
        visited.add(name)
        ordered.append(name)

    for item in requested:
        visit(item)
    return ordered


def collect_metadata(closure: list[str]) -> dict:
    kconfig: list[str] = []
    yml_pins: list[str] = []
    extra_files: list[str] = []
    cmake_includes: list[str] = []

    def add_unique(dst: list[str], items: list[str]) -> None:
        for item in items:
            if item not in dst:
                dst.append(item)

    for name in closure:
        meta = COMPONENTS[name]
        add_unique(kconfig, meta["kconfig"])
        add_unique(yml_pins, meta["yml_pins"])
        add_unique(extra_files, meta["extra_files"])
        add_unique(cmake_includes, meta["cmake_includes"])
    return {
        "components": closure,
        "priv_requires": " ".join(closure),
        "kconfig": kconfig,
        "yml_pins": yml_pins,
        "extra_files": extra_files,
        "cmake_includes": cmake_includes,
    }


def export_tree(source_repo: Path, target_dir: Path, meta: dict, overwrite: bool, dry_run: bool) -> list[str]:
    copied: list[str] = []
    for name in meta["components"]:
        src = source_repo / "components" / name
        if not src.is_dir():
            raise FileNotFoundError(f"Missing source component directory: {src}")
        dst = target_dir / "components" / name
        if dst.exists() and not overwrite and not dry_run:
            raise FileExistsError(f"Destination exists (pass --overwrite to replace): {dst}")
        copied.append(f"components/{name}/")
        if not dry_run:
            if dst.exists():
                shutil.rmtree(dst)
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copytree(src, dst, ignore=IGNORE_PATTERNS)

    for rel in meta["extra_files"]:
        src = source_repo / rel
        if not src.is_file():
            raise FileNotFoundError(f"Missing required helper file: {src}")
        dst = target_dir / rel
        if dst.exists() and not overwrite and not dry_run:
            raise FileExistsError(f"Destination exists (pass --overwrite to replace): {dst}")
        copied.append(rel)
        if not dry_run:
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(src, dst)
    return copied


def print_list(as_json: bool) -> None:
    if as_json:
        print(json.dumps({"components": COMPONENTS, "recipes": RECIPES}, indent=2))
        return
    print("Components (DAG):")
    for name, meta in COMPONENTS.items():
        deps = ", ".join(meta["deps"]) if meta["deps"] else "(independent)"
        print(f"  [T{meta['tier']}] {name:14s} deps: {deps}")
        print(f"       {meta['summary']}")
    print("\nRecipes:")
    for recipe, items in RECIPES.items():
        closure = resolve_closure(items)
        print(f"  {recipe:18s} -> {' '.join(closure)}")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--list", action="store_true", help="List all components and recipes")
    ap.add_argument("--recipe", choices=sorted(RECIPES.keys()), help="Named component recipe")
    ap.add_argument("--components", nargs="+", help="Explicit component names to export")
    ap.add_argument("--source-repo", type=Path, help="Path to cloned usb-device repo (auto-detected by default)")
    ap.add_argument("--target", type=Path, help="Destination ESP-IDF project root")
    ap.add_argument("--dry-run", action="store_true", help="Print resolved closure and config without writing")
    ap.add_argument("--overwrite", action="store_true", help="Replace existing destination component folders")
    ap.add_argument("--json", action="store_true", help="Emit machine-readable JSON")
    args = ap.parse_args()

    if args.list:
        print_list(args.json)
        return 0

    requested: list[str] = []
    if args.recipe:
        requested.extend(RECIPES[args.recipe])
    if args.components:
        requested.extend(args.components)
    if not requested:
        ap.error("Specify --list, --recipe, or --components")

    source_repo = args.source_repo.expanduser().resolve() if args.source_repo else default_source_repo()
    if not (source_repo / "components").is_dir():
        print(f"error: source repo has no components/ directory: {source_repo} (pass --source-repo)", file=sys.stderr)
        return 2

    closure = resolve_closure(requested)
    meta = collect_metadata(closure)
    dry_run = args.dry_run or args.target is None
    target_dir = args.target.expanduser().resolve() if args.target else Path("<TARGET_PROJECT>")
    copied = export_tree(source_repo, target_dir, meta, overwrite=args.overwrite, dry_run=dry_run)

    payload = {
        "ok": True,
        "dry_run": dry_run,
        "source_repo": str(source_repo),
        "target": str(target_dir),
        "copied": copied,
        **meta,
    }
    if args.json:
        print(json.dumps(payload, indent=2))
        return 0

    mode = "DRY-RUN" if dry_run else "EXPORTED"
    print(f"[{mode}] source={source_repo}")
    print(f"[{mode}] target={target_dir}")
    print("Resolved components (topological order):", " ".join(closure))
    print("Items:", ", ".join(copied))
    print("\n# main/CMakeLists.txt")
    print(f"PRIV_REQUIRES {meta['priv_requires']}")
    if meta["cmake_includes"]:
        print("\n# Top-level CMakeLists.txt (after project(...))")
        for line in meta["cmake_includes"]:
            print(line)
    if meta["yml_pins"]:
        print("\n# main/idf_component.yml")
        for line in meta["yml_pins"]:
            print(f"  {line}")
    if meta["kconfig"]:
        print("\n# sdkconfig.defaults")
        for line in meta["kconfig"]:
            print(line)
    return 0


if __name__ == "__main__":
    sys.exit(main())
