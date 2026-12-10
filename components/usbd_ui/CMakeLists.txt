# Portable PORT UI core (also compiled for the host by tools/build_host.sh).
set(USBD_UI_SRCS
    src/usbd_app.c src/usbd_essential.c src/usbd_fake.c src/usbd_gfx.c src/usbd_icons.c
    src/usbd_input.c src/usbd_pages.c src/usbd_vibe_render.c src/usbd_vibe_wifi.c
    generated/usbd_fonts.c generated/usbd_glyphs.c generated/usbd_help_data.c
    generated/usbd_icons_data.c generated/usbd_strings.c)
# Vendored snapshot of Vibe Mode's lightweight VUI Wi-Fi renderer and asset pack
# (extracted from esp-mosaico-utils be151ae0; esp-mosaico-utils v0.3+ distributes
# Vibe Mode only as a prebuilt recovery firmware bundle).
set(USBD_VIBE_UI "${CMAKE_CURRENT_LIST_DIR}/vendor/vibe_vui")
if(NOT EXISTS "${USBD_VIBE_UI}/light/vui_assets.bin")
    message(FATAL_ERROR "PORT requires the vendored Vibe Wi-Fi UI resources under ${USBD_VIBE_UI}")
endif()
idf_component_register(SRCS ${USBD_UI_SRCS} "${USBD_VIBE_UI}/light/vui_decode.c"
    INCLUDE_DIRS "include" "generated"
    PRIV_INCLUDE_DIRS "src" "${USBD_VIBE_UI}/include" "${USBD_VIBE_UI}/private" "${USBD_VIBE_UI}/light"
        "${CMAKE_CURRENT_BINARY_DIR}"
    REQUIRES usbd_types
    PRIV_REQUIRES esp_rom)
idf_build_get_property(USBD_VUI_PYTHON PYTHON)
set(USBD_VUI_CAPACITY_TOOL "${CMAKE_CURRENT_LIST_DIR}/../../tools/prepare_vui_capacity.py")
set(USBD_TYPES_HEADER "${CMAKE_CURRENT_LIST_DIR}/../usbd_types/include/usbd_types.h")
execute_process(COMMAND "${USBD_VUI_PYTHON}" "${USBD_VUI_CAPACITY_TOOL}"
    --source "${USBD_VIBE_UI}/light/vui.c"
    --assets "${USBD_VIBE_UI}/light/vui_assets.bin"
    --capacity-header "${USBD_TYPES_HEADER}"
    --output "${CMAKE_CURRENT_BINARY_DIR}/usbd_vui_core.inc"
    COMMAND_ERROR_IS_FATAL ANY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${USBD_VIBE_UI}/light/vui.c" "${USBD_VIBE_UI}/light/vui_assets.bin"
    "${USBD_TYPES_HEADER}" "${USBD_VUI_CAPACITY_TOOL}")
# The private copy changes only the row bound to USBD_APS. No factory
# display/network task is linked.
set_source_files_properties("src/usbd_vibe_render.c" PROPERTIES COMPILE_OPTIONS "-O2")
target_add_binary_data(${COMPONENT_LIB} "${USBD_VIBE_UI}/light/vui_assets.bin" BINARY RENAME_TO vui_assets_bin)
target_link_libraries(${COMPONENT_LIB} PRIVATE m)
