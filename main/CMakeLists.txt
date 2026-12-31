# The Waveshare BSP is downloaded during configuration. Patch it before
# that component is compiled.
execute_process(
    COMMAND python3 "${CMAKE_CURRENT_LIST_DIR}/../tools/patch_websocket_stack.py"
    RESULT_VARIABLE groky_ws_patch
)
if(NOT groky_ws_patch EQUAL 0)
    message(FATAL_ERROR "websocket stack patch failed")
endif()

execute_process(
    COMMAND python3 "${CMAKE_CURRENT_LIST_DIR}/../tools/patch_hosted_mempool.py"
    RESULT_VARIABLE groky_hosted_patch
)
if(NOT groky_hosted_patch EQUAL 0)
    message(FATAL_ERROR "esp_hosted mempool patch failed")
endif()

execute_process(
    COMMAND python3 "${CMAKE_CURRENT_LIST_DIR}/../tools/patch_bsp_display.py"
    RESULT_VARIABLE groky_bsp_patch
)
if(NOT groky_bsp_patch EQUAL 0)
    message(FATAL_ERROR "BSP display patch failed")
endif()

execute_process(
    COMMAND python3 "${CMAKE_CURRENT_LIST_DIR}/../tools/patch_lvgl_partial_buf.py"
    RESULT_VARIABLE groky_lvgl_patch
)
if(NOT groky_lvgl_patch EQUAL 0)
    message(FATAL_ERROR "LVGL partial buffer patch failed")
endif()

# The face is the vector face. No A8 pack is baked and no
# face_catalog.c is generated, so the build never reads assets/face.

set(groky_wake_gen "${CMAKE_CURRENT_BINARY_DIR}/wake_gen")
if(NOT CMAKE_SCRIPT_MODE_FILE)
    file(GLOB groky_wake_files CONFIGURE_DEPENDS
         "${CMAKE_CURRENT_LIST_DIR}/../assets/wake/*.tflite"
         "${CMAKE_CURRENT_LIST_DIR}/../assets/wake/*.json")
endif()
execute_process(
    COMMAND python3 "${CMAKE_CURRENT_LIST_DIR}/../tools/pack_wake_models.py"
            --wake-dir "${CMAKE_CURRENT_LIST_DIR}/../assets/wake"
            --out-dir "${groky_wake_gen}"
    RESULT_VARIABLE groky_wake_rc
    OUTPUT_VARIABLE groky_wake_out
    ERROR_VARIABLE groky_wake_err
)
if(NOT groky_wake_rc EQUAL 0)
    message(FATAL_ERROR "wake model pack failed:\n${groky_wake_out}${groky_wake_err}")
endif()
include("${groky_wake_gen}/wake_embed.cmake")

idf_component_register(
    SRCS
        "app_main.c"
        "reset_reason.c"
        "health_json.c"
        "wake_hist.c"
        "crash_store.c"
        "version_json.c"
        "groky_nvs_copy.c"
        "event_bus.c"
        "state_machine.c"
        "ui_eyes.c"
        "audio_pipeline.c"
        "wake_word.c"
        "wifi_mgr.c"
        "wifi_scan_list.c"
        "wifi_join.c"
        "wifi_link.c"
        "voice_client.c"
        "voice_uplink.c"
        "voice_timing.c"
        "play_jitter.c"
        "voice_link.c"
        "voice_warm.c"
        "voice_warm_esp.c"
        "voice_prefs.c"
        "voice_turn.c"
        "voice_endpoint.c"
        "preroll.c"
        "convo.c"
        "still_working.c"
        "voice_persona.c"
        "handoff_pace.c"
        "handoff_ack.c"
        "barge.c"
        "afe_pcm.c"
        "aec_ref.c"
        "play_pcm.c"
        "uplink_gain.c"
        "speak_server.c"
        "ota_update.c"
        "ota_stage.c"
        "ota_flags.c"
        "ota_pipe.c"
        "ota_quiet.c"
        "ota_quiet_esp.c"
        "ota_view.c"
        "face.c"
        "internal_call.c"
        "storage.c"
        "moods.c"
        "sounds.c"
        "commands.c"
        "command_gate.c"
        "face_player.c"
        "face_ready.c"
        "face_dots.c"
        "face_dots_esp.c"
        "alarm_store.c"
        "bot_style.c"
        "tool_plan.c"
        "groky_alerts.c"
        "face_vec_shape.c"
        "face_vec_rig.c"
        "face_vec_raster.c"
        "face_vec_view.c"
        "face_present.c"
        "face_ppa_esp.c"
        "face_level.c"
        "ux_pace.c"
        "touch_gesture.c"
        "ux_dimmer.c"
        "rim_clock.c"
        "rim_cue.c"
        "rim_ring.c"
        "earcon_synth.c"
        "earcon.c"
        "url_form.c"
        "settings_model.c"
        "ux_status.c"
        "ux_prefs.c"
        "face_rim.c"
        "face_ux.c"
        "face_gesture.c"
        "play_ring.c"
        "dma_budget.c"
        "dma_reserve.c"
        "face_theme.c"
        "usb_console.c"
        "console_input.c"
        "settings_ui.c"
        "mww_decide.c"
        "mww_manifest.c"
        "tailnet_login.c"
        "tailnet_retry.c"
        "tailnet.c"
        "tailnet_ui.c"
        "key_setup.c"
        "key_store.c"
        "local_mode.c"
        "local_mode_esp.c"
        "local_timers.c"
        "local_notes.c"
        "local_notes_esp.c"
        "local_settings.c"
        "local_bots.c"
        "tz_setting.c"
        "tz_setting_esp.c"
        "tz_table.c"
        "flash_prof.c"
        "cpu_watch.c"
        "cpu_watch_esp.c"
        "grokbot_turns.c"
        "push_policy.c"
        "push_esp.c"
        "ota_policy.c"
        "ota_health_esp.c"
        "face_cue.c"
        "face_overlay.c"
        "bot_registry.c"
        "bot_avatar.c"
        "bot_face_anim.c"
        "face_render.c"
        "dpi_scanout.c"
        "bot_store.c"
        "bot_picker_ui.c"
    INCLUDE_DIRS "."
    LDFRAGMENTS "ppa_isr.lf"
    EMBED_FILES
        "../assets/sounds/wake.adpcm"
        "../assets/sounds/done.adpcm"
        "../assets/sounds/error.adpcm"
        "../assets/sounds/timer.adpcm"
        "../assets/sounds/offline.adpcm"
        "../assets/sounds/setup.adpcm"
        "../assets/sounds/updating.adpcm"
        ${GROKY_WAKE_TFLITE_FILES}
    EMBED_TXTFILES
        ${GROKY_WAKE_JSON_FILES}
    REQUIRES
        nvs_flash
        esp_wifi
        esp_event
        esp_netif
        esp_http_server
        esp_http_client
        esp_https_ota
        esp_websocket_client
        tcp_transport
        lwip
        app_update
        esp_timer
        spi_flash
        driver
        json
        esp-tls
        mbedtls
        heap
        espcoredump
        esp_lcd
        esp_mm
        esp_driver_ppa
        joltwallet__littlefs
        console
        espressif__esp-tflite-micro
        esphome__esp-micro-speech-features
        microlink
)

if(NOT DEFINED GROKY_GIT_SHA OR GROKY_GIT_SHA STREQUAL "")
    set(GROKY_GIT_SHA "unknown")
endif()
target_compile_definitions(${COMPONENT_LIB} PRIVATE "GROKY_GIT_SHA=\"${GROKY_GIT_SHA}\"")

target_sources(${COMPONENT_LIB} PRIVATE "micro_wake.cc" "${groky_wake_gen}/wake_models_gen.c")
target_include_directories(${COMPONENT_LIB} PRIVATE "${groky_wake_gen}")
idf_component_get_property(mww_frontend_lib esphome__esp-micro-speech-features COMPONENT_LIB)
target_compile_definitions(${mww_frontend_lib} PRIVATE USE_ESP32)

# audio loop stall split: count explicit flash reads, writes and erases.
target_link_libraries(${COMPONENT_LIB} INTERFACE
    "-Wl,--wrap=esp_flash_read"
    "-Wl,--wrap=esp_flash_write"
    "-Wl,--wrap=esp_flash_erase_region"
    "-Wl,--wrap=lwip_getaddrinfo"
    "-Wl,--wrap=lwip_connect"
    "-Wl,--wrap=mbedtls_ssl_handshake"
    "-Wl,--wrap=esp_panic_handler"
    "-Wl,--wrap=esp_restart")
