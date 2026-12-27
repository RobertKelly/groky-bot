#include "usb_console.h"

#include "console_input.h"
#include "esp_timer.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "bsp/esp-bsp.h"
#include "driver/uart_vfs.h"
#include "driver/usb_serial_jtag.h"
#include "esp_console.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "ambient_light_esp.h"
#include "audio_pipeline.h"
#include "play_jitter.h"
#include "sdkconfig.h"

#include "groky.h"
#include "event_bus.h"
#include "face_player.h"
#include "key_setup.h"
#include "key_store.h"
#include "local_mode.h"
#include "local_mode_esp.h"
#include "ux_prefs.h"
#include "sounds.h"
#include "state_machine.h"
#include "tz_setting_esp.h"
#include "voice_client.h"
#include "voice_prefs.h"
#include "voice_timing.h"
#include "wifi_mgr.h"

static const char *TAG = "console";

static int cmd_face(int argc, char **argv)
{
    /* Vector face only */
    /* The A8 pack and the engine switch are gone: report only. */
    if (argc >= 2 && strcmp(argv[1], "engine") == 0) {
        printf("face engine vector (%d shapes)\n", face_player_shape_count());
        return (argc >= 3 && strcmp(argv[2], "vector") != 0) ? 1 : 0;
    }
    if (argc >= 2 && (strcmp(argv[1], "fullscreen") == 0 || strcmp(argv[1], "full") == 0)) {
        bool on = argc >= 3 ? (strcmp(argv[2], "off") != 0 && strcmp(argv[2], "0") != 0) : !face_player_fullscreen();
        bsp_display_lock(0);
        bool ok = face_player_set_fullscreen(on);
        bsp_display_unlock();
        if (!ok) {
            printf("face fullscreen failed\n");
            return 1;
        }
        printf("face fullscreen %s (shape %s)\n", face_player_fullscreen() ? "on" : "off", face_player_shape());
        return 0;
    }
    if (argc < 2) {
        printf("usage: face <state|sequence|fullscreen [on|off]>\n");
        return 1;
    }
    bsp_display_lock(0);
    bool ok = face_player_set_sequence(argv[1]);
    bsp_display_unlock();
    if (!ok) {
        printf("unknown face '%s'\n", argv[1]);
        return 1;
    }
    printf("face %s\n", face_player_sequence());
    return 0;
}

static int cmd_color(int argc, char **argv)
{
    bool ok = false;
    if (argc >= 2) {
        bsp_display_lock(0);
        ok = face_player_set_color(argv[1]);
        bsp_display_unlock();
    }
    if (!ok) {
        printf("usage: color white|brown|red|orange|yellow|green|cyan|blue|violet|magenta\n");
        return 1;
    }
    printf("color %s\n", face_player_color());
    return 0;
}

static int cmd_shape(int argc, char **argv)
{
    if (argc < 2) {
        printf("shape %s (%d shapes)\n", face_player_shape(), face_player_shape_count());
        printf("usage: shape round|squircle|teardrop|dome|tablet|clover|cylinder|pebble|bean|egg|\n"
               "             capsule|hex|gem|crystal|wedge|shield|arch|cloud|leaf|square|\n"
               "             sparkle|flower|heart|house|star\n");
        printf("       shape fullscreen\n");
        return 0;
    }
    bsp_display_lock(0);
    bool ok = face_player_set_shape(argv[1]);
    bsp_display_unlock();
    if (!ok) {
        printf("unknown shape '%s'\n", argv[1]);
        return 1;
    }
    printf("shape %s\n", face_player_shape());
    return 0;
}

static int cmd_theme(int argc, char **argv)
{
    if (argc < 2) {
        printf("usage: theme dark|light|black|cream\n");
        return 1;
    }
    if (strcmp(argv[1], "light") == 0 || strcmp(argv[1], "cream") == 0) {
        bsp_display_lock(0);
        face_player_set_theme(true);
        bsp_display_unlock();
    } else if (strcmp(argv[1], "dark") == 0 || strcmp(argv[1], "black") == 0) {
        bsp_display_lock(0);
        face_player_set_theme(false);
        bsp_display_unlock();
    } else {
        printf("usage: theme dark|light|black|cream\n");
        return 1;
    }
    printf("theme %s\n", face_player_theme_light() ? "light" : "dark");
    return 0;
}

static int cmd_wake(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    event_bus_post(GROKY_EVT_WAKE, 0, NULL);
    printf("wake posted\n");
    return 0;
}

static int cmd_say(int argc, char **argv)
{
    if (argc < 2) {
        sounds_play("done");
        printf("beep\n");
        return 0;
    }
    char text[160];
    text[0] = '\0';
    for (int i = 1; i < argc; i++) {
        if (i > 1 && strlen(text) + 1 < sizeof(text)) {
            strcat(text, " ");
        }
        strncat(text, argv[i], sizeof(text) - strlen(text) - 1);
    }
    if (voice_client_submit_text(text) == ESP_OK) {
        printf("say queued\n");
    } else {
        sounds_play("done");
        printf("say failed, beeped\n");
    }
    return 0;
}

static int cmd_wifi(int argc, char **argv)
{
    if (argc < 2) {
        printf("usage: wifi \"<ssid>\" [\"<password>\"]\n");
        return 1;
    }
    if (argc == 2) {
        wifi_mgr_join(argv[1], "");
    } else if (argc == 3) {
        wifi_mgr_join(argv[1], argv[2]);
    } else {
        /* Unquoted spaces: every token but the last is the SSID. */
        char ssid[33];
        ssid[0] = '\0';
        for (int i = 1; i < argc - 1; i++) {
            if (i > 1 && strlen(ssid) + 1 < sizeof(ssid)) {
                strncat(ssid, " ", sizeof(ssid) - strlen(ssid) - 1);
            }
            strncat(ssid, argv[i], sizeof(ssid) - strlen(ssid) - 1);
        }
        wifi_mgr_join(ssid, argv[argc - 1]);
    }
    printf("wifi join started\n");
    return 0;
}

/* Tailnet key setup (docs/KEY_SETUP.md). The setup token is printed on
 * this console only, never to the log (no ESP_LOG here) or over HTTP. */
static int cmd_keysetup(int argc, char **argv)
{
    if (!key_store_ready()) {
        printf("keysetup: key store not ready\n");
        return 1;
    }
    if (argc >= 2 && strcmp(argv[1], "token") == 0) {
        char token[KEY_SETUP_TOKEN_MAX + 1];
        if (key_store_copy_setup_token(token, sizeof(token)) != ESP_OK) {
            printf("keysetup: no token\n");
            return 1;
        }
        printf("setup token %s\n", token);
        fflush(stdout);
        key_setup_wipe(token, sizeof(token));
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "set") == 0) {
        if (argc != 3 || !key_setup_token_valid(argv[2])) {
            if (argc >= 3) {
                key_setup_wipe(argv[2], strlen(argv[2]));
            }
            printf("keysetup: bad token\n");
            return 1;
        }
        if (key_store_set_setup_token(argv[2]) != ESP_OK) {
            key_setup_wipe(argv[2], strlen(argv[2]));
            printf("keysetup: set failed\n");
            return 1;
        }
        key_setup_wipe(argv[2], strlen(argv[2]));
        printf("setup token set\n");
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "rotate") == 0) {
        if (key_store_rotate_setup_token() != ESP_OK) {
            printf("keysetup: rotate failed\n");
            return 1;
        }
        printf("setup token rotated (keysetup token to show it)\n");
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "status") == 0) {
        uint32_t bits = key_store_status_bits();
        for (int i = 0; i < KEY_SETUP_COUNT; i++) {
            printf("%s %s\n", key_setup_name(i), (bits & (1u << i)) ? "set" : "unset");
        }
        return 0;
    }
    printf("usage: keysetup token|set|rotate|status\n");
    return 1;
}

static int cmd_local(int argc, char **argv)
{
    /* Local mode (docs/LOCAL_MODE.md). Booleans, tags and status codes
     * only: no key, token or URL is ever printed here. */
    local_mode_req_t req;
    memset(&req, 0, sizeof(req));
    bool on = argc >= 3 && strcmp(argv[2], "on") == 0;
    bool off = argc >= 3 && strcmp(argv[2], "off") == 0;
    if (argc >= 3 && strcmp(argv[1], "notes") == 0 && (on || off)) {
        req.has_notes_local = true;
        req.notes_local = on;
    } else if (argc >= 3 && (on || off) &&
               (strcmp(argv[1], "grokbot") == 0 || strcmp(argv[1], "voice") == 0 ||
                strcmp(argv[1], "timers") == 0)) {
        /* Older switches: these paths are the only ones now. */
        printf("local: %s is always on\n", argv[1]);
    } else if (argc >= 2 && strcmp(argv[1], "grokbot_test") == 0) {
        req.action = LOCAL_ACTION_GROKBOT_TEST;
    } else if (argc >= 2 && strcmp(argv[1], "voice_test") == 0) {
        req.action = LOCAL_ACTION_VOICE_TEST;
    } else if (!(argc >= 2 && strcmp(argv[1], "status") == 0)) {
        printf("usage: local status | notes on|off | grokbot_test | voice_test\n");
        return 1;
    }
    if (req.has_notes_local || req.action != LOCAL_ACTION_NONE) {
        esp_err_t err = local_mode_apply(&req);
        if (err != ESP_OK) {
            printf("local: %s\n", esp_err_to_name(err));
            return 1;
        }
        if (req.action != LOCAL_ACTION_NONE) {
            printf("local: test started, see the log\n");
        }
    }
    /* tailnet_name is in the JSON too. The status is PSRAM, not the
     * console's internal stack. */
    local_mode_status_t *st = heap_caps_malloc(sizeof(*st), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    char *out = heap_caps_malloc(LOCAL_STATUS_JSON_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (st != NULL && out != NULL) {
        local_mode_status(st);
        if (local_mode_status_json(st, out, LOCAL_STATUS_JSON_MAX) > 0) {
            printf("%s\n", out);
        }
    }
    free(st);
    free(out);
    return 0;
}

static int cmd_timezone(int argc, char **argv)
{
    /* docs/TIMEZONE.md: "timezone" shows, "timezone America/Chicago" (or
     * an alias or a POSIX TZ string) sets, "timezone unset" clears to UTC. */
    if (argc > 2) {
        printf("usage: timezone [<zone>|unset]\n");
        return 1;
    }
    if (argc == 2) {
        tz_resolve_t kind = TZ_RESOLVE_INVALID;
        esp_err_t err = tz_setting_change(argv[1], &kind);
        if (err == ESP_ERR_INVALID_ARG) {
            printf("timezone: unknown zone or bad POSIX TZ string; nothing changed\n");
            return 1;
        }
        if (err != ESP_OK) {
            printf("timezone: save failed (%s); nothing changed\n", esp_err_to_name(err));
            return 1;
        }
    }
    tz_state_t st;
    tz_setting_get(&st);
    printf("timezone %s\n", st.set ? st.name : "(none, UTC)");
    printf("set %s\n", st.set ? "yes" : "no");
    printf("posix %s\n", st.set ? st.posix : "(TZ unset)");
    char *out = heap_caps_malloc(TZ_STATUS_JSON_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (out != NULL && tz_setting_status_json(out, TZ_STATUS_JSON_MAX) > 0) {
        printf("%s\n", out);
    }
    free(out);
    return 0;
}

static int cmd_status(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    int decode = 0;
    int blit = 0;
    int fps = 0;
    face_player_stats(&decode, &blit, &fps);
    esp_netif_ip_info_t ip;
    memset(&ip, 0, sizeof(ip));
    esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (netif != NULL) {
        esp_netif_get_ip_info(netif, &ip);
    }
    printf("state %s face %s color %s shape %s theme %s voice %s\n",
           groky_state_name(state_machine_state()), face_player_sequence(),
           face_player_color(), face_player_shape(), face_player_theme_light() ? "light" : "dark",
           voice_client_get_voice());
    printf("wifi %s rssi %d ip " IPSTR "\n", wifi_mgr_connected() ? "up" : "down", wifi_mgr_rssi(),
           IP2STR(&ip.ip));
    printf("heap free %u largest %u fps %d decode %d ms blit %d ms\n",
           (unsigned)esp_get_free_heap_size(),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
           fps, decode, blit);
    {
        voice_timing_snap_t timing;
        audio_playback_stats_t play;
        char line[192];
        uint32_t low_ms;
        uint32_t high_ms;
        voice_timing_snapshot(&timing);
        if (voice_timing_format(line, sizeof(line), &timing) > 0) {
            printf("%s input %s\n", line, voice_client_input_transport());
        }
        audio_pipeline_playback_stats(&play);
        low_ms = play.low_samples * 1000u / GROKY_SAMPLE_RATE_HZ;
        high_ms = play.high_samples * 1000u / GROKY_SAMPLE_RATE_HZ;
        printf("playback underrun %u ring_low %u ms high %u ms i2s_timeouts %u i2s_fails %u\n",
               (unsigned)play.underruns, (unsigned)low_ms, (unsigned)high_ms,
               (unsigned)play.i2s_timeouts, (unsigned)play.i2s_fails);
    }
    return 0;
}

static int cmd_jitter(int argc, char **argv)
{
    play_jitter_cfg_t cfg;
    play_jitter_result_t result;
    char line[192];
    play_jitter_cfg_default(&cfg);
    if (argc >= 2) {
        cfg.stall_ms = atoi(argv[1]);
    }
    if (argc >= 3) {
        cfg.burst_ms = atoi(argv[2]);
    }
    if (argc >= 4) {
        cfg.prime_ms = atoi(argv[3]);
    }
    if (play_jitter_run(&cfg, &result) < 0 || play_jitter_format(line, sizeof(line), &result) < 0) {
        printf("jitter failed\n");
        return 1;
    }
    printf("%s\n", line);
    return 0;
}

static int cmd_mute(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    audio_pipeline_set_muted(true);
    printf("speaker mute on\n");
    return 0;
}

static int cmd_unmute(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    audio_pipeline_set_muted(false);
    printf("speaker mute off\n");
    return 0;
}

static int cmd_volume(int argc, char **argv)
{
    char *end = NULL;
    long level;
    if (argc < 2) {
        printf("volume %d speaker %s\n", audio_pipeline_get_volume(),
               audio_pipeline_is_muted() ? "muted" : "on");
        return 0;
    }
    level = strtol(argv[1], &end, 10);
    if (end == argv[1] || *end != '\0' || level < 0 || level > 100) {
        printf("usage: volume [0-100]\n");
        return 1;
    }
    audio_pipeline_set_volume((int)level);
    if (audio_pipeline_is_muted()) {
        audio_pipeline_set_muted(false);
    }
    printf("volume %d\n", audio_pipeline_get_volume());
    return 0;
}

static int cmd_voice(int argc, char **argv)
{
    if (argc < 2) {
        char list[256];
        voice_prefs_format_list(list, sizeof(list));
        printf("voice %s\n", voice_client_get_voice());
        printf("voices: %s\n", list);
        printf("usage: voice [name|next]\n");
        return 0;
    }
    if (strcasecmp(argv[1], "next") == 0) {
        printf("voice %s\n", voice_client_next_voice());
        return 0;
    }
    if (!voice_client_set_voice(argv[1])) {
        char list[256];
        voice_prefs_format_list(list, sizeof(list));
        printf("unknown voice '%s'\n", argv[1]);
        printf("voices: %s\n", list);
        return 1;
    }
    printf("voice %s\n", voice_client_get_voice());
    return 0;
}

static int cmd_light(int argc, char **argv)
{
    char body[AMBIENT_LIGHT_JSON_MAX];
    ambient_light_t light;
    (void)argc;
    (void)argv;
    ambient_light_get(&light);
    if (ambient_light_json(&light, body, sizeof(body)) < 0) {
        return 1;
    }
    printf("%s\n", body);
    return 0;
}

static int cmd_reboot(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    printf("rebooting\n");
    audio_pipeline_prepare_restart();
    esp_restart();
    return 0;
}

static int cmd_help(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    printf("face <state|sequence|fullscreen [on|off]>\n");
    printf("color <name>\n");
    printf("shape [name]\n");
    printf("theme dark|light|black|cream\n");
    printf("wake\n");
    printf("say <text>\n");
    printf("beep\n");
    printf("mute\n");
    printf("unmute\n");
    printf("volume [0-100]\n");
    printf("voice [name|next]\n");
    printf("wifi <ssid> [pass]\n");
    printf("keysetup token|set <token>|rotate|status\n");
    printf("timezone [<zone>|unset]\n");
    printf("status\n");
    printf("light\n");
    printf("jitter [stall_ms] [burst_ms] [prime_ms]\n");
    printf("reboot\n");
    printf("help\n");
    return 0;
}

static void add_cmd(const char *name, const char *help, esp_console_cmd_func_t func)
{
    const esp_console_cmd_t cmd = {
        .command = name,
        .help = help,
        .hint = NULL,
        .func = func,
    };
    ESP_ERROR_CHECK(esp_console_cmd_register(&cmd));
}

static console_input_t s_input;

static void prompt(void)
{
    printf("groky> ");
    fflush(stdout);
}

static bool hide_setup_token_echo(int port, int used)
{
    static const char prefix[] = "keysetup set ";
    const int n = (int)(sizeof(prefix) - 1);
    const char *line;
    if (used <= n) {
        return false;
    }
    line = console_input_line(&s_input, port);
    return memcmp(line, prefix, (size_t)n) == 0;
}

/* port 0 is UART0 (stdin), port 1 is USB-JTAG. Each port has its own line,
 * and console_input drops the other port's copy of a line, so a command
 * sent to both ports runs once. */
static void feed_byte(int port, uint8_t ch)
{
    console_input_event_t ev;
    uint32_t now_ms;
    if (ch == '\r' || ch == '\n') {
        now_ms = (uint32_t)(esp_timer_get_time() / 1000);
        ev = console_input_feed(&s_input, port, ch, now_ms);
        if (ev == CONSOLE_INPUT_EMPTY) {
            prompt();
        } else if (ev == CONSOLE_INPUT_LINE_READY) {
            /* The typed characters were echoed on this line. Start the reply
             * on the next one, or "help" glues to "unknown command". */
            printf("\n");
            int cmd_ret = 0;
            esp_err_t err = esp_console_run(console_input_line(&s_input, port), &cmd_ret);
            if (err == ESP_ERR_NOT_FOUND) {
                printf("unknown command\n");
            }
            prompt();
        }
        /* CONSOLE_INPUT_DUPLICATE: the other port's copy, already run. */
        return;
    }
    if (ch == 0x7f || ch == '\b') {
        int before = console_input_used(&s_input, port);
        bool had = before > 0;
        bool hide = hide_setup_token_echo(port, before);
        console_input_feed(&s_input, port, ch, 0);
        if (had && !hide) {
            printf("\b \b");
            fflush(stdout);
        }
        return;
    }
    {
        int before = console_input_used(&s_input, port);
        console_input_feed(&s_input, port, ch, 0);
        if (console_input_used(&s_input, port) != before &&
            !hide_setup_token_echo(port, console_input_used(&s_input, port))) {
            putchar((char)ch);
            fflush(stdout);
        }
    }
}

static void console_task(void *arg)
{
    bool usb = (bool)(uintptr_t)arg;
    prompt();
    while (true) {
        uint8_t buf[32];
        int got = read(STDIN_FILENO, buf, sizeof(buf));
        if (got > 0) {
            for (int i = 0; i < got; i++) {
                feed_byte(0, buf[i]);
            }
        }
        int ugot = 0;
        if (usb) {
            ugot = usb_serial_jtag_read_bytes(buf, sizeof(buf), 0);
            if (ugot > 0) {
                for (int i = 0; i < ugot; i++) {
                    feed_byte(1, buf[i]);
                }
            }
        }
        if (got <= 0 && ugot <= 0) {
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    }
}

void usb_console_start(void)
{
    console_input_init(&s_input);
    /* The Mac sees UART0 through the WCH bridge. CR becomes LF so CR, LF,
     * and CRLF all submit a line. The bootloader console stays UART. */
    uart_vfs_dev_port_set_rx_line_endings(CONFIG_ESP_CONSOLE_UART_NUM, ESP_LINE_ENDINGS_CR);
    int flags = fcntl(STDIN_FILENO, F_GETFL, 0);
    if (flags >= 0) {
        fcntl(STDIN_FILENO, F_SETFL, flags | O_NONBLOCK);
    }
    bool usb = false;
    usb_serial_jtag_driver_config_t usb_cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    esp_err_t installed = usb_serial_jtag_driver_install(&usb_cfg);
    if (installed == ESP_OK || installed == ESP_ERR_INVALID_STATE) {
        usb = true;
    } else {
        ESP_LOGW(TAG, "usb serial not available: %s", esp_err_to_name(installed));
    }
    esp_console_config_t console = {
        .max_cmdline_length = 256,
        .max_cmdline_args = 8,
    };
    ESP_ERROR_CHECK(esp_console_init(&console));
    add_cmd("help", "list commands", cmd_help);
    add_cmd("face", "face <state|sequence|fullscreen [on|off]>", cmd_face);
    add_cmd("color", "color <name>", cmd_color);
    add_cmd("shape", "shape [name]", cmd_shape);
    add_cmd("theme", "theme dark|light", cmd_theme);
    add_cmd("wake", "simulate a wake word", cmd_wake);
    add_cmd("say", "say <text> or beep", cmd_say);
    add_cmd("beep", "play a short sound", cmd_say);
    add_cmd("mute", "mute the speaker", cmd_mute);
    add_cmd("unmute", "unmute the speaker", cmd_unmute);
    add_cmd("volume", "volume [0-100]", cmd_volume);
    add_cmd("voice", "voice [name|next]", cmd_voice);
    add_cmd("wifi", "wifi \"<ssid>\" [\"<password>\"]", cmd_wifi);
    add_cmd("keysetup", "keysetup token|set|rotate|status (tailnet key setup)", cmd_keysetup);
    add_cmd("local", "local status|notes on|off|grokbot_test|voice_test", cmd_local);
    add_cmd("timezone", "timezone [America/Chicago|<POSIX TZ>|unset]", cmd_timezone);
    add_cmd("status", "state, wifi, heap, fps, timing, playback", cmd_status);
    add_cmd("light", "ambient light in lux (optional VEML7700)", cmd_light);
    add_cmd("jitter", "jitter [stall_ms] [burst_ms] [prime_ms]", cmd_jitter);
    add_cmd("reboot", "restart", cmd_reboot);
    /* The console reads NVS. That disables the flash cache, so the stack
     * has to live in internal RAM. */
    if (xTaskCreate(console_task, "console", 6144, (void *)(uintptr_t)usb, 3, NULL) != pdPASS) {
        ESP_LOGE(TAG, "console task failed");
        return;
    }
    ESP_LOGI(TAG, "console on UART0 115200%s", usb ? " and USB-JTAG" : "");
}
