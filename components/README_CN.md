# 可复用 ESP-IDF 组件目录（`components/`）

* [English Version](./README.md)

**ESP-Mosaico USB 外设** 的全部硬件驱动、USB 设备协议栈、安全 SPI-NAND 存储、相机采集、网络桥接与板级服务均组织在 `components/` 下，构成 **11 个严格无环的 ESP-IDF 组件**。所有 Tier 0 与 Tier 1 组件均 **零依赖 `usbd_ui` 与 `main/`**，并配备独立的 `CMakeLists.txt`、`idf_component.yml` 与 `README.md`。

## 组件依赖图（DAG）

| 层级 | 组件 | 内部依赖 | 公共头文件 | 说明文档 |
| --- | --- | --- | --- | --- |
| 0 | `usbd_types` | 无 | `usbd_types.h` | [README](usbd_types/README.md) |
| 1 | `usbx` | 无 | `usbx_core.h`、`usbx_*.h` | [README](usbx/README.md) |
| 1 | `usbd_jpeg` | 无 | `usbd_jpeg.h` | [README](usbd_jpeg/README.md) |
| 1 | `usbd_storage` | 无 | `usbd_storage.h` | [README](usbd_storage/README.md) |
| 1 | `usbd_camera` | 无 | `factory_*.h`、`usbd_camera_*.h` | [README](usbd_camera/README.md) |
| 1 | `app_display` | 无 | `app_display.h` | [README](app_display/README.md) |
| 1 | `usbd_board` | `usbd_types` | `usbd_board.h` | [README](usbd_board/README.md) |
| 1 | `usbd_net` | `usbd_types`（可选 `usbx`） | `usbd_net.h` | [README](usbd_net/README.md) |
| 1 | `usbd_screen` | `usbd_jpeg` | `usbd_screen.h` | [README](usbd_screen/README.md) |
| 2 | `usbd_ui` | `usbd_types` | `usbd_ui.h`、`usbd_gfx.h` | [README](usbd_ui/README.md) |
| 2 | `usbd_cam` | `usbd_types`、`usbd_ui`、`usbd_camera`、`usbd_jpeg`、`usbx` | `usbd_cam.h` | [README](usbd_cam/README.md) |

## 在其他 ESP-IDF 工程中复用

### 方式一：按需导出最小依赖闭包（推荐）

使用配套依赖解析脚本仅复制所需的无环组件闭包（选择 `usbd_camera` 时会自动附带编译期补丁脚本）：

```sh
python3 .agents/skills/esp-mosaico-usb-device-kit/scripts/export_components.py --list
python3 .agents/skills/esp-mosaico-usb-device-kit/scripts/export_components.py --recipe usb-storage --target /path/to/my-app
```

### 方式二：通过 `EXTRA_COMPONENT_DIRS` 直接引用

在目标工程的根目录 `CMakeLists.txt` 中添加所需组件路径：

```cmake
list(APPEND EXTRA_COMPONENT_DIRS
    "/path/to/mosaico-idea-usb-device/components/usbd_types"
    "/path/to/mosaico-idea-usb-device/components/usbd_jpeg"
    "/path/to/mosaico-idea-usb-device/components/usbd_screen")
```

完整的自定义 API（`usbx_set_identity`、`usbd_storage_configure`、`usbd_board_init_with_config`、`usbd_net_start_with_config`、`usbd_screen_start`）与 ESP32-S31 集成注意事项，请参阅 [`.agents/skills/esp-mosaico-usb-device-kit/SKILL.md`](../.agents/skills/esp-mosaico-usb-device-kit/SKILL.md)。
