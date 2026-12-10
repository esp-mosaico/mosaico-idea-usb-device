# The factory backports are reviewed only for this 64-byte-tail SDK input.
# Check the private header too: its ABI is shared by both replaced DVP sources.
idf_component_get_property(usbd_camera_driver_dir esp_driver_cam COMPONENT_DIR)
set(usbd_camera_pin_manifest "${CMAKE_CURRENT_LIST_DIR}/../factory-camera-dependencies.json")
file(READ "${usbd_camera_pin_manifest}" usbd_camera_pins)
foreach(usbd_camera_input IN ITEMS
        "components/esp_driver_cam/dvp/private_include/esp_cam_ctlr_dvp_dma.h"
        "components/esp_driver_cam/dvp/src/esp_cam_ctlr_dvp_cam.c"
        "components/esp_driver_cam/dvp/src/esp_cam_ctlr_dvp_gdma.c")
    string(REGEX REPLACE "^components/esp_driver_cam/" "" usbd_camera_relative "${usbd_camera_input}")
    set(usbd_camera_original "${usbd_camera_driver_dir}/${usbd_camera_relative}")
    string(JSON usbd_camera_expected GET "${usbd_camera_pins}" idf files "${usbd_camera_input}" required_sha256)
    if(NOT EXISTS "${usbd_camera_original}")
        message(FATAL_ERROR "Pinned camera prerequisite is missing: ${usbd_camera_original}")
    endif()
    file(SHA256 "${usbd_camera_original}" usbd_camera_actual)
    if(NOT usbd_camera_actual STREQUAL usbd_camera_expected)
        message(FATAL_ERROR
            "Camera prerequisite SHA mismatch: ${usbd_camera_original}\n"
            "Expected ${usbd_camera_expected}, found ${usbd_camera_actual}. "
            "Use the pinned factory SDK prerequisite recorded in tools/factory-camera-dependencies.json; "
            "this project does not modify the SDK checkout.")
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${usbd_camera_original}")
endforeach()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${usbd_camera_pin_manifest}")
