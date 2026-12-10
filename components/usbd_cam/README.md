# usbd_cam

Tier-2 dual-stream UVC camera service and local preview orchestrator:

- **CAM 1**: owns DVP sensor handles (`OV3640` up to 2048×1536 JPEG, `SC101IOT` up to 1280×720 UYVY → hardware JPEG) on a single capture task, coordinates USB frame loans and teardown recovery, and runs an asynchronous PSRAM preview + optional factory vision/motion/IMU worker.
- **CAM 2**: renders the VGA Sign stream (`CLOCK`, `ON AIR`, `BRB`, `DRAW`) via `usbd_ui` + `usbd_jpeg`.
- Exposes read-only JSON diagnostics (`usbd_cam_diagnostics`, `usbd_cam_capture_recovery_diagnostics`) and `usbd_cam_peek_jpeg` for Iris camera inspection.

See [`../usbd_camera/INTEGRATION.md`](../usbd_camera/INTEGRATION.md) for ownership and build-time CMake patch prerequisites.
