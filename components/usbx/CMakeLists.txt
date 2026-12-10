idf_component_register(SRCS "usbx_core.c" "usbx_desc.c" "usbx_audio.c" "usbx_audio_control.c" "usbx_hid.c" "usbx_display.c" "usbx_video.c" "usbx_net.c" "usbx_storage.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "tusb"
    REQUIRES esp_common
    PRIV_REQUIRES esp_timer esp_hw_support esp_mm heap esp-mosaico-bsp esp_driver_i2s log freertos)

# TinyUSB is built with PORT's own tusb_config.h, and its descriptor/class
# callbacks resolve to this component (same pattern as the Mosaico BSP
# usb_extend_screen example).
idf_build_get_property(build_components BUILD_COMPONENTS)
if(tinyusb IN_LIST build_components)
    set(tinyusb_name tinyusb)
else()
    set(tinyusb_name espressif__tinyusb)
endif()
idf_component_get_property(tusb_lib ${tinyusb_name} COMPONENT_LIB)

# TinyUSB's pinned UAC1 sender always emits FS 10.14 feedback. At HS it must
# emit four-byte 16.16 feedback. Generate a checked local source, leaving the
# managed dependency untouched. A dependency change deliberately fails closed.
idf_component_get_property(tusb_dir ${tinyusb_name} COMPONENT_DIR)
set(audio_source "${tusb_dir}/src/class/audio/audio_device.c")
set(audio_patched "${CMAKE_CURRENT_BINARY_DIR}/tinyusb/audio_device.c")
execute_process(COMMAND "${PYTHON}" "${CMAKE_CURRENT_LIST_DIR}/tools/patch_audio_uac1.py"
                "${audio_source}" "${audio_patched}" RESULT_VARIABLE audio_patch_status)
if(NOT audio_patch_status EQUAL 0)
    message(FATAL_ERROR "Cannot apply PORT UAC1 High-Speed feedback correction")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
             "${audio_source}" "${CMAKE_CURRENT_LIST_DIR}/tools/patch_audio_uac1.py")
# Initial UVC GET_CUR must contain a complete descriptor default. The pinned
# class leaves frame/interval unset when a format has multiple frame choices.
set(video_source "${tusb_dir}/src/class/video/video_device.c")
set(video_patched "${CMAKE_CURRENT_BINARY_DIR}/tinyusb/video_device.c")
file(SHA256 "${video_source}" video_source_sha256)
if(NOT video_source_sha256 STREQUAL "a1c2f4e943e2209a2cba46ce373ce8d544740b6604a17dfac35b55bf4b95b32f")
    message(FATAL_ERROR "TinyUSB video source changed: review PORT UVC probe defaults")
endif()
file(READ "${video_source}" video_text)
string(REGEX MATCH "static bool _init_vs_configuration\\(videod_streaming_interface_t \\*stm\\) \\{[^}]*\\}"
       video_init "${video_text}")
if(video_init STREQUAL "")
    message(FATAL_ERROR "TinyUSB UVC probe initialization patch context did not match")
endif()
string(REPLACE "${video_init}" "#include \"usbx_uvc_defaults.inc\"" video_text "${video_text}")
file(CONFIGURE OUTPUT "${video_patched}" CONTENT "${video_text}" @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
             "${video_source}" "${CMAKE_CURRENT_LIST_DIR}/tusb/usbx_uvc_defaults.inc")
set(dwc2_source "${tusb_dir}/src/portable/synopsys/dwc2/dcd_dwc2.c")
set(dwc2_patched "${CMAKE_CURRENT_BINARY_DIR}/tinyusb/dcd_dwc2.c")
set(dwc2_common_source "${tusb_dir}/src/portable/synopsys/dwc2/dwc2_common.c")
set(dwc2_common_patched "${CMAKE_CURRENT_BINARY_DIR}/tinyusb/port_dwc2_common.c")
execute_process(COMMAND "${PYTHON}" "${CMAKE_CURRENT_LIST_DIR}/tools/patch_dwc2_lifecycle.py"
                "${dwc2_source}" "${tusb_dir}/src/portable/synopsys/dwc2/dwc2_common.h"
                "${tusb_dir}/src/portable/synopsys/dwc2/dwc2_esp32.h"
                "${dwc2_common_source}"
                "${CMAKE_CURRENT_BINARY_DIR}/tinyusb" RESULT_VARIABLE dwc2_patch_status)
if(NOT dwc2_patch_status EQUAL 0)
    message(FATAL_ERROR "Cannot generate PORT pinned DWC2 Slave ISO and IRQ sources")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
             "${dwc2_source}" "${CMAKE_CURRENT_LIST_DIR}/tools/patch_dwc2_iso.py"
             "${CMAKE_CURRENT_LIST_DIR}/tools/patch_dwc2_irq.py"
             "${CMAKE_CURRENT_LIST_DIR}/tools/patch_dwc2_lifecycle.py"
             "${dwc2_common_source}"
             "${tusb_dir}/src/portable/synopsys/dwc2/dwc2_common.h"
             "${tusb_dir}/src/portable/synopsys/dwc2/dwc2_esp32.h"
             "${CMAKE_CURRENT_LIST_DIR}/tusb/usbx_dwc2_iso.h"
             "${CMAKE_CURRENT_LIST_DIR}/tusb/usbx_dwc2_iso.inc")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
             "${CMAKE_CURRENT_LIST_DIR}/tusb/usbx_lifecycle.h"
             "${CMAKE_CURRENT_LIST_DIR}/tusb/usbx_dwc2_lifecycle.inc")
get_target_property(tusb_sources ${tusb_lib} SOURCES)
set(audio_source_found FALSE)
set(video_source_found FALSE)
set(dwc2_source_found FALSE)
set(dwc2_common_source_found FALSE)
set(tusb_kept_sources)
foreach(source IN LISTS tusb_sources)
    get_filename_component(source_absolute "${source}" ABSOLUTE BASE_DIR "${tusb_dir}")
    if(source_absolute STREQUAL audio_source)
        set(audio_source_found TRUE)
    elseif(source_absolute STREQUAL video_source)
        set(video_source_found TRUE)
    elseif(source_absolute STREQUAL dwc2_source)
        set(dwc2_source_found TRUE)
    elseif(source_absolute STREQUAL dwc2_common_source)
        set(dwc2_common_source_found TRUE)
    else()
        list(APPEND tusb_kept_sources "${source}")
    endif()
endforeach()
if(NOT audio_source_found)
    message(FATAL_ERROR "TinyUSB audio source was not present in its target")
endif()
if(NOT video_source_found)
    message(FATAL_ERROR "TinyUSB video source was not present in its target")
endif()
if(NOT dwc2_source_found)
    message(FATAL_ERROR "TinyUSB DWC2 source was not present in its target")
endif()
if(NOT dwc2_common_source_found)
    message(FATAL_ERROR "TinyUSB DWC2 common source was not present in its target")
endif()
set_property(TARGET ${tusb_lib} PROPERTY SOURCES "${tusb_kept_sources}")
target_sources(${tusb_lib} PRIVATE "${audio_patched}" "${video_patched}" "${dwc2_patched}" "${dwc2_common_patched}")
target_include_directories(${tusb_lib} PRIVATE "${tusb_dir}/src/class/audio")
target_include_directories(${tusb_lib} PRIVATE "${tusb_dir}/src/class/video")
target_include_directories(${tusb_lib} PRIVATE "${tusb_dir}/src/portable/synopsys/dwc2")
target_include_directories(${tusb_lib} BEFORE PUBLIC "${CMAKE_CURRENT_LIST_DIR}/tusb")
target_include_directories(${COMPONENT_LIB} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/tusb")
target_link_libraries(${COMPONENT_LIB} PRIVATE ${tusb_lib})
cmake_policy(SET CMP0079 NEW)
target_link_libraries(${tusb_lib} PRIVATE ${COMPONENT_LIB})
# Lifecycle-only timeout waits are task-context and use IDF's monotonic timer.
idf_component_get_property(port_timer_lib esp_timer COMPONENT_LIB)
target_link_libraries(${tusb_lib} PRIVATE ${port_timer_lib})
target_link_libraries(${COMPONENT_LIB} PRIVATE m)
