# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.16)

# ESP-Mosaico USB Device is a standalone ESP-IDF project. An esp-mosaico-vibe
# checkout supplies the framework (Recovery component, System Update packaging,
# GSP tools, ESP-Iris, and the BSP) and is only read, never modified. Point
# ESP_MOSAICO_VIBE at another checkout with -DESP_MOSAICO_VIBE=... or via the
# environment; the default matches the workspace layout (demo/usb-device -> src/esp-mosaico-vibe).
if(NOT ESP_MOSAICO_VIBE AND DEFINED ENV{ESP_MOSAICO_VIBE})
    set(ESP_MOSAICO_VIBE "$ENV{ESP_MOSAICO_VIBE}")
endif()
if(NOT ESP_MOSAICO_VIBE)
    set(ESP_MOSAICO_VIBE "${CMAKE_CURRENT_LIST_DIR}/../../src/esp-mosaico-vibe")
endif()
get_filename_component(ESP_MOSAICO_VIBE "${ESP_MOSAICO_VIBE}" ABSOLUTE)
set(MOSAICO_UTILS_ROOT "${ESP_MOSAICO_VIBE}/submodule/esp-mosaico-utils")
set(MOSAICO_BSP_ROOT "${ESP_MOSAICO_VIBE}/submodule/esp-mosaico-bsp")
if(NOT EXISTS "${MOSAICO_UTILS_ROOT}/mosaico-tools/cmake/system_update.cmake" OR
   NOT EXISTS "${MOSAICO_UTILS_ROOT}/mosaico-tools/cmake/mosaico_idf_project.cmake" OR
   NOT EXISTS "${MOSAICO_BSP_ROOT}/components/esp-mosaico-bsp/idf_component.yml" OR
   NOT EXISTS "${MOSAICO_UTILS_ROOT}/ESP-Iris/components/esp_iris/idf_component.yml")
    message(FATAL_ERROR
        "ESP_MOSAICO_VIBE must point at an esp-mosaico-vibe checkout with its submodules: ${ESP_MOSAICO_VIBE}")
endif()
set(ESP_MOSAICO_VIBE "${ESP_MOSAICO_VIBE}" CACHE PATH "esp-mosaico-vibe checkout, used read-only" FORCE)
# main/idf_component.yml (override_path) reads it from the environment.
set(ENV{ESP_MOSAICO_VIBE} "${ESP_MOSAICO_VIBE}")

set(usbd_iris_control_default "uart")
if(DEFINED ENV{PORT_IRIS_CONTROL})
    set(usbd_iris_control_default "$ENV{PORT_IRIS_CONTROL}")
endif()
set(PORT_IRIS_CONTROL "${usbd_iris_control_default}" CACHE STRING "ESP-Iris development control transport: tcp or uart")
set_property(CACHE PORT_IRIS_CONTROL PROPERTY STRINGS tcp uart)
if(NOT PORT_IRIS_CONTROL MATCHES "^(tcp|uart)$")
    message(FATAL_ERROR "PORT_IRIS_CONTROL must be tcp or uart (got '${PORT_IRIS_CONTROL}')")
endif()

if(NOT SDKCONFIG)
    set(SDKCONFIG "${CMAKE_BINARY_DIR}/sdkconfig")
endif()
if(NOT SDKCONFIG_DEFAULTS)
    set(SDKCONFIG_DEFAULTS "sdkconfig.defaults;sdkconfig.application.defaults")
endif()
list(APPEND SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.iris.${PORT_IRIS_CONTROL}.defaults")
include("${MOSAICO_UTILS_ROOT}/mosaico-tools/cmake/gsp_compiler.cmake")
list(APPEND EXTRA_COMPONENT_DIRS
    "${MOSAICO_UTILS_ROOT}/mosaico-tools/components/esp_mosaico_app_recovery"
    "${MOSAICO_UTILS_ROOT}/mosaico-tools/components/esp_mosaico_gsp_bundle"
    "${MOSAICO_UTILS_ROOT}/mosaico-tools/components/esp_mosaico_gsp_iris")
# USB Device owns OTG USB; both control choices disable Iris USB/USJ at runtime.
# This declares the SDK profile. The pinned IDF's early requirements process
# still uses full dependencies; see docs/iris-control.md for the unused wrapper.
set(ESP_IRIS_BUILD_PROFILE "${PORT_IRIS_CONTROL}" CACHE STRING "ESP-Iris dependency profile" FORCE)
include("${MOSAICO_UTILS_ROOT}/mosaico-tools/cmake/mosaico_idf_project.cmake")
list(APPEND SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.bootloader.defaults")
project(usb_device VERSION 0.1.0)
if(PORT_IRIS_CONTROL STREQUAL "uart")
    if(NOT CONFIG_ESP_IRIS_TRANSPORT_UART OR CONFIG_ESP_IRIS_TRANSPORT_TCP OR
       CONFIG_ESP_IRIS_TRANSPORT_USB OR CONFIG_ESP_IRIS_TRANSPORT_USB_SERIAL_JTAG OR
       CONFIG_ESP_IRIS_CONSOLE_EXTERNAL_INPUT OR NOT CONFIG_ESP_CONSOLE_UART_DEFAULT OR
       NOT CONFIG_ESP_IRIS_UART_NUM EQUAL 0 OR NOT CONFIG_ESP_IRIS_UART_BAUDRATE EQUAL 115200 OR
       NOT CONFIG_ESP_CONSOLE_UART_BAUDRATE EQUAL 115200 OR
       NOT CONFIG_ESP_IRIS_UART_TX_GPIO EQUAL -1 OR NOT CONFIG_ESP_IRIS_UART_RX_GPIO EQUAL -1)
        message(FATAL_ERROR "UART control requires its UART-only defaults. Run tools/build.sh to refresh retained settings.")
    endif()
elseif(NOT CONFIG_ESP_IRIS_TRANSPORT_TCP OR CONFIG_ESP_IRIS_TRANSPORT_UART OR
       CONFIG_ESP_IRIS_TRANSPORT_USB OR CONFIG_ESP_IRIS_TRANSPORT_USB_SERIAL_JTAG)
    message(FATAL_ERROR "TCP control requires its TCP-only defaults. Run PORT_IRIS_CONTROL=tcp tools/build.sh to refresh retained settings.")
endif()
if(CONFIG_ESP_IRIS_MAX_RPC_HANDLERS LESS 16)
    message(FATAL_ERROR "USB Device requires 16 native/framework RPC slots. Run tools/build.sh to refresh owned settings.")
endif()
if(NOT CONFIG_CAMERA_SC101IOT_DVP_YUV422_640X480_15FPS OR
   NOT CONFIG_CAMERA_SC101IOT_DVP_DEFAULT_FMT_YUV422_640X480_15FPS OR
   NOT CONFIG_CAMERA_OV3640_DVP_YUV422_UYVY_640X480_30FPS OR
   NOT CONFIG_CAMERA_OV3640_DVP_DEFAULT_FMT_YUV422_UYVY_640X480_30FPS OR
   NOT CONFIG_CAMERA_OV3640_DVP_JPEG_2048X1536_15FPS OR
   NOT CONFIG_CAMERA_SC101IOT_DVP_YUV422_1280X720_15FPS OR
   NOT CONFIG_CAMERA_SC101IOT_DVP_YUV422_1280X720_25FPS OR
   NOT CONFIG_I2C_ISR_IRAM_SAFE OR
   NOT CONFIG_FREERTOS_SUPPORT_STATIC_ALLOCATION OR
   NOT CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM)
    message(FATAL_ERROR "USB Device requires factory camera defaults, native HD formats, and PSRAM task settings. Run tools/build.sh to refresh owned settings.")
endif()
# Reuse the factory camera backports in generated private build sources only.
include("${CMAKE_CURRENT_LIST_DIR}/tools/cmake/camera_dependencies.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/tools/cmake/camera_power.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/tools/cmake/camera_dma.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/tools/cmake/camera_native.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/tools/cmake/camera_stream_buffers.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/tools/cmake/module_descriptor.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/tools/cmake/restart_dma.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/tools/cmake/i2c_lifecycle.cmake")
include("${MOSAICO_UTILS_ROOT}/mosaico-tools/cmake/system_update.cmake")

# Register UI resources for native `idf.py flash` as well as System Update bundles.
esptool_py_flash_to_partition(flash "ui_apps" "${CMAKE_BINARY_DIR}/ui_apps.bin")
add_dependencies(flash gsp-ui-apps-image)
