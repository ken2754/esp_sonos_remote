idf_component_register(
    SRCS
        "main.c"
        "app_config.c"
        "wifi_mgr.c"
        "wifi_portal.c"
        "input_mgr.c"
        "sh1106.c"
        "oled_gfx.c"
        "jp_font.c"
        "ui_renderer.c"
        "sonos_ssdp.c"
        "sonos_soap.c"
        "sonos_xml.c"
        "app_controller.c"
        "echonet_lite.cpp"
        "matter_controller.cpp"
    INCLUDE_DIRS "."
    PRIV_INCLUDE_DIRS "." "${ESP_MATTER_PATH}/examples/common/utils"
    LDFRAGMENTS "linker.lf"
    REQUIRES
        driver
        esp_wifi
        esp_http_client
        esp_http_server
        nvs_flash
        esp_netif
        esp_event
        lwip
        esp_partition
        esp_timer
        esp_matter
        esp_matter_console
        esp_matter_controller
        chip
        console
)

target_compile_options(${COMPONENT_LIB} PRIVATE "-DCHIP_HAVE_CONFIG_H")

if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/jp_fonts.bin")
        esptool_py_flash_to_partition(flash "fonts" "${CMAKE_CURRENT_SOURCE_DIR}/jp_fonts.bin")
    endif()
endif()
