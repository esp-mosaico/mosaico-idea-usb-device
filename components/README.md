# Reusable ESP-IDF Components (`components/`)

* [中文版](./README_CN.md)

All hardware drivers, USB Device classes, safe SPI-NAND storage, camera capture, network bridging, and board services in **ESP-Mosaico USB Device** are organized as an **11-component acyclic ESP-IDF DAG**. Every Tier 0 and Tier 1 component has **zero dependency on `usbd_ui` or `main/`** and carries its own `CMakeLists.txt`, `idf_component.yml`, and `README.md`.

## Component Graph (DAG)

| Tier | Component | Internal Dependencies | Public Header(s) | Documentation |
| --- | --- | --- | --- | --- |
| 0 | `usbd_types` | *(none)* | `usbd_types.h` | [README](usbd_types/README.md) |
| 1 | `usbx` | *(none)* | `usbx_core.h`, `usbx_*.h` | [README](usbx/README.md) |
| 1 | `usbd_jpeg` | *(none)* | `usbd_jpeg.h` | [README](usbd_jpeg/README.md) |
| 1 | `usbd_storage` | *(none)* | `usbd_storage.h` | [README](usbd_storage/README.md) |
| 1 | `usbd_camera` | *(none)* | `factory_*.h`, `usbd_camera_*.h` | [README](usbd_camera/README.md) |
| 1 | `app_display` | *(none)* | `app_display.h` | [README](app_display/README.md) |
| 1 | `usbd_board` | `usbd_types` | `usbd_board.h` | [README](usbd_board/README.md) |
| 1 | `usbd_net` | `usbd_types` *(optional `usbx`)* | `usbd_net.h` | [README](usbd_net/README.md) |
| 1 | `usbd_screen` | `usbd_jpeg` | `usbd_screen.h` | [README](usbd_screen/README.md) |
| 2 | `usbd_ui` | `usbd_types` | `usbd_ui.h`, `usbd_gfx.h` | [README](usbd_ui/README.md) |
| 2 | `usbd_cam` | `usbd_types`, `usbd_ui`, `usbd_camera`, `usbd_jpeg`, `usbx` | `usbd_cam.h` | [README](usbd_cam/README.md) |

## Reusing Components in Another ESP-IDF Project

### Option 1: Portable Recipe Exporter (Recommended)

Use the bundled dependency resolver to copy only the minimal acyclic closure you need (including required build-time patch scripts for `usbd_camera` when selected):

```sh
python3 .agents/skills/esp-mosaico-usb-device-kit/scripts/export_components.py --list
python3 .agents/skills/esp-mosaico-usb-device-kit/scripts/export_components.py --recipe usb-storage --target /path/to/my-app
```

### Option 2: `EXTRA_COMPONENT_DIRS`

Reference individual components directly in your project's top-level `CMakeLists.txt`:

```cmake
list(APPEND EXTRA_COMPONENT_DIRS
    "/path/to/mosaico-idea-usb-device/components/usbd_types"
    "/path/to/mosaico-idea-usb-device/components/usbd_jpeg"
    "/path/to/mosaico-idea-usb-device/components/usbd_screen")
```

For full API customization hooks (`usbx_set_identity`, `usbd_storage_configure`, `usbd_board_init_with_config`, `usbd_net_start_with_config`, `usbd_screen_start`) and ESP32-S31 integration pitfalls, see [`.agents/skills/esp-mosaico-usb-device-kit/SKILL.md`](../.agents/skills/esp-mosaico-usb-device-kit/SKILL.md).
