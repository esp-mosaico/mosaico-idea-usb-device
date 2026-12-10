# ESP-Mosaico USB Device（代号 PORT）工程约定

- 版本号在 `sdkconfig.defaults`（`CONFIG_APP_PROJECT_VER`）和 `CMakeLists.txt`，两处一起改。
- 构建 `tools/build.sh`（默认 UART 控制，日志 `build/build.log`）；Wi-Fi 安装和硬件回归需要 TCP 版本：`PORT_IRIS_CONTROL=tcp tools/build.sh` 后 `tools/install.sh DEVICE_ID tcp:IP:19772 USB_LOCATION`。
- 小改动只跑相关的最小检查：UI 改动 `tools/build_host.sh` 后用带 Pillow/numpy 的 Python 跑 `tools/sim_walk.py --journey NAME`（省略选择器才跑全部双语旅程，`--verbose` 展开断言）；PORT Display 改动跑 `tools/port_display/test.sh`。整套硬件回归（`tools/device_regression.sh`、`tools/display_live.py`）只在发版时跑。
- 相机改动可直接跑 `components/usbd_camera/host/tests/test_*.py` 中相关脚本；全部主机检查用 `python3 tools/test_camera.py`。保留已提交的 `dependencies.lock`。
- 测试和安装的输出都在 `build-test/`（git 忽略）。平时不往 README 追加临时测试结果，每个正式版本打一个 SemVer Tag（如 `v0.1.0`）。
- 使用当前用户明确授权的设备和安装方式，操作前核对串口、MAC 与固件身份。不要把历史设备当作唯一目标；已授权的串口烧录不重复询问。只停止自己启动的客户端，不抢占其他 Gateway。
- 硬件访问保持单一 owner，脚本直接通过 CLI 启动。报告/导入错误在本地修复后继续未执行步骤；不重跑已通过的硬件阶段，不盲重试执行状态不明的变更。
- 构建缓存按实际 profile 复用；测试输出使用稳定的 `build-test/` 子目录。诊断结束清理临时版本、重复源码副本和一次性包装器，只保留一份最终摘要及必要数据。不要层层生成新的审计/冻结链。
- `../../src/esp-mosaico-vibe` 只读。`design/` 是界面设计稿和网页原型，和固件分开改。
