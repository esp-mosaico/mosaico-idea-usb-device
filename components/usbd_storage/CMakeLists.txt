idf_component_register(
    SRCS "usbd_storage.c" "usbd_storage_nand.c" "usbd_storage_image.c" "usbd_storage_blockdev.c"
         "usbd_storage_metadata.c"
         "usbd_storage_allocator.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "."
    REQUIRES esp_common
    PRIV_REQUIRES esp-mosaico-bsp esp_driver_gpio esp_driver_spi esp_blockdev
                  espressif__spi_nand_flash joltwallet__littlefs fatfs heap log freertos esp_timer
                  nvs_flash mbedtls)

# Observe only the owned NAND device; unrelated SPI devices pass through.
target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=spi_device_transmit")

# Metadata caching uses the pinned driver's private handle and mutation points.
# Refuse an unreviewed ABI/call-graph change rather than serve stale NAND data.
idf_component_get_property(usbd_nand_dir espressif__spi_nand_flash COMPONENT_DIR)
set(usbd_nand_files priv_include/nand.h priv_include/nand_impl.h
                    include/nand_device_types.h src/nand_impl.c)
set(usbd_nand_hashes
    ccfb9c5d38285978c6d58708d7c48cc968fd997b1e77fb05d88eb02c661d6625
    c21947d3ced0f6a95418249f73747435dd94406ce3dd1b4bd9471f5230ff3a0c
    47d301a4b465a9720d98aced256f604b87b35efd3326cd9dd85c888b6cc971b4
    a6f0c575c9a0f184fc24c66aaa604f3bb7b5cb88666aaf7636efec57e12cdb3e)
foreach(index RANGE 0 3)
    list(GET usbd_nand_files ${index} source)
    list(GET usbd_nand_hashes ${index} expected)
    file(SHA256 "${usbd_nand_dir}/${source}" actual)
    if(NOT actual STREQUAL expected)
        message(FATAL_ERROR "Review PORT NAND metadata cache for changed ${source}")
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${usbd_nand_dir}/${source}")
endforeach()
target_include_directories(${COMPONENT_LIB} PRIVATE "${usbd_nand_dir}/priv_include")
foreach(symbol nand_read nand_prog nand_erase_block nand_erase_chip nand_copy nand_mark_bad)
    target_link_options(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=${symbol}")
endforeach()

include("${CMAKE_CURRENT_LIST_DIR}/cmake/usbd_storage_gc.cmake")
usbd_storage_enable_gc_progress()

include("${CMAKE_CURRENT_LIST_DIR}/cmake/usbd_storage_slice.cmake")
usbd_storage_enable_slice_reads()

include("${CMAKE_CURRENT_LIST_DIR}/cmake/usbd_storage_allocator.cmake")
usbd_storage_enable_allocator_checkpoint()
