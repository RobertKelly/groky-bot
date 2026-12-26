execute_process(
    COMMAND python3 "${CMAKE_CURRENT_LIST_DIR}/../../tools/patch_hosted_mempool.py"
    RESULT_VARIABLE groky_hosted_patch
)
if(NOT groky_hosted_patch EQUAL 0)
    message(FATAL_ERROR "esp_hosted mempool patch failed")
endif()

execute_process(
    COMMAND python3 "${CMAKE_CURRENT_LIST_DIR}/../../tools/patch_bsp_display.py"
    RESULT_VARIABLE groky_bsp_patch
)
if(NOT groky_bsp_patch EQUAL 0)
    message(FATAL_ERROR "BSP display patch failed")
endif()

execute_process(
    COMMAND python3 "${CMAKE_CURRENT_LIST_DIR}/../../tools/patch_lvgl_partial_buf.py"
    RESULT_VARIABLE groky_lvgl_patch
)
if(NOT groky_lvgl_patch EQUAL 0)
    message(FATAL_ERROR "LVGL partial buffer patch failed")
endif()

idf_component_register(
    # groky_nvs_copy.c is main's: the recovery app runs the same settings copy.
    SRCS "repair_main.c" "../../main/groky_nvs_copy.c"
    INCLUDE_DIRS "."
    PRIV_INCLUDE_DIRS "../../main"
    REQUIRES
        nvs_flash
        esp_wifi
        esp_event
        esp_netif
        esp_http_server
        esp_http_client
        esp_https_ota
        esp-tls
        app_update
        json
        waveshare__esp32_p4_wifi6_touch_lcd_xc
)
