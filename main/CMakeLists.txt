# SPDX-License-Identifier: Apache-2.0
idf_component_register(SRCS "main.c" "usbd_gsp.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES app_display usbd_board usbd_cam usbd_camera usbd_jpeg usbd_net usbd_screen
                  usbd_storage usbd_types usbd_ui usbx esp-gsp esp_iris
                  esp_mosaico_app_recovery esp_mosaico_gsp_bundle esp_mosaico_gsp_iris
                  nvs_flash esp_timer esp_app_format heap log freertos)

# esp_mosaico_gsp_iris wraps esp_display_presenter_submit_buffer for its screen
# mirror. USB Device serves screenshots itself (usbd_screen.c) and never starts
# the mirror, so nothing else pulls in the wrapper; an idle wrapper passes through.
target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,-u,__wrap_esp_display_presenter_submit_buffer")
include("${MOSAICO_UTILS_ROOT}/mosaico-tools/cmake/gsp_bundle.cmake")
mosaico_gsp_add_ui_bundle(${COMPONENT_LIB} "../ui/main.json")
