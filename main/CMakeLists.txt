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
    INCLUDE_DIRS "."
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
)

if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/jp_fonts.bin")
        esptool_py_flash_to_partition(flash "fonts" "${CMAKE_CURRENT_SOURCE_DIR}/jp_fonts.bin")
    endif()
endif()
