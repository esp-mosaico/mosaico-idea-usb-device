set(usbd_net_priv_reqs
    esp_wifi esp_netif esp_event mdns esp_iris
    esp_mosaico_app_recovery esp_hw_support nvs_flash esp_timer heap log freertos)
set(usbd_net_has_usbx 0)
if(CMAKE_BUILD_EARLY_EXPANSION)
    if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/../usbx/CMakeLists.txt")
        list(APPEND usbd_net_priv_reqs usbx)
    endif()
else()
    idf_build_get_property(build_components BUILD_COMPONENTS)
    if(usbx IN_LIST build_components)
        list(APPEND usbd_net_priv_reqs usbx)
        set(usbd_net_has_usbx 1)
    endif()
endif()

idf_component_register(
    SRCS "usbd_net.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_common usbd_types
    PRIV_REQUIRES ${usbd_net_priv_reqs}
)
if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE USBD_NET_HAS_USBX=${usbd_net_has_usbx})
endif()
