# Unchanged factory algorithms plus the PORT-only local JPEG preview adapter.
idf_component_register(
    SRCS "factory_vision.c" "factory_motion_bg.c" "factory_camera_preview.c" "factory_imu.c"
         "usbd_camera_jpeg_preview.c" "usbd_camera_jpeg_allocator.c" "usbd_camera_yuv_pack.c" "usbd_camera_cards.c"
         "usbd_camera_capture_pool.c" "usbd_camera_capture_clock.c" "usbd_camera_capture_recovery.c"
         "usbd_camera_preview_packet.c" "usbd_camera_preview_accel.c"
    INCLUDE_DIRS "."
    REQUIRES mosaico_module_camera
    PRIV_REQUIRES espressif__esp_new_jpeg esp_driver_ppa log heap)
target_link_libraries(${COMPONENT_LIB} PRIVATE m)
option(USBD_CAMERA_PPA "Enable experimental self-checked PPA preview transpose" OFF)
target_compile_definitions(${COMPONENT_LIB} PRIVATE USBD_CAMERA_PPA=$<BOOL:${USBD_CAMERA_PPA}>)

# Only this reviewed software-codec ABI is wrapped. Keep the managed archive
# and every generic/hardware DMA allocator unchanged.
idf_component_get_property(usbd_soft_jpeg_dir espressif__esp_new_jpeg COMPONENT_DIR)
set(usbd_soft_jpeg_archive "${usbd_soft_jpeg_dir}/lib/${CONFIG_IDF_TARGET}/libesp_new_jpeg.a")
file(SHA256 "${usbd_soft_jpeg_archive}" usbd_soft_jpeg_sha)
if(NOT usbd_soft_jpeg_sha STREQUAL "79d92c036c18f9f8a51631ab3bfe17f1b7eef3f22395d0241b28a7a5876ead64")
    message(FATAL_ERROR "Software JPEG allocator ABI changed; review the pinned PORT PSRAM wrappers")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${usbd_soft_jpeg_archive}")
foreach(usbd_soft_jpeg_symbol IN ITEMS
        jpeg_calloc jpeg_calloc_inner jpeg_calloc_align jpeg_calloc_align_inner jpeg_free jpeg_free_align)
    target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${usbd_soft_jpeg_symbol}")
endforeach()
target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,-u,__wrap_jpeg_calloc_inner")
