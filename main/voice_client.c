#include "voice_client.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "esp_memory_utils.h"
#include "esp_timer.h"
#include "esp_websocket_client.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"
#include "nvs.h"
#include "sdkconfig.h"

#include "audio_pipeline.h"
#include "groky.h"
#include "play_pcm.h"
#include "wifi_mgr.h"
#include "event_bus.h"
#include "face_dots.h"
#include "state_machine.h"
#include "uplink_gain.h"
#include "convo.h"
#include "barge.h"
#include <stdatomic.h>
#include "voice_prefs.h"
#include "voice_turn.h"
#include "voice_link.h"
#include "voice_endpoint.h"
#include "voice_warm.h"
#include "voice_warm_esp.h"
#include "voice_uplink.h"
#include "voice_timing.h"
#include "esp_transport.h"
#include "still_working.h"
#include "grokbot_turns.h"
#include "grokbot_voice.h"
#include "dma_budget.h"
#include "local_mode_esp.h"
#include "local_notes_esp.h"
#include "local_bots.h"
#include "local_settings.h"
#include "local_timers.h"
#include "tz_setting_esp.h"
#include "groky_alerts.h"
#include "wifi_mgr.h"
#include "voice_persona.h"
#include "handoff_pace.h"
#include "handoff_ack.h"
#include "wake_hist.h"
#include "bot_store.h"
#include "voice_rx.h"

#define SESSION_JSON_MAX VOICE_JSON_RX_MAX
#define ASK_TEXT_MAX 1400

typedef enum {
    JOB_ASK = 1,
    JOB_TIMER,
    JOB_CANCEL,
    JOB_TIME,
    JOB_PLAN, /* bot, notes, reminder and briefing tools (tool_plan.c) */
    JOB_LIST_TIMERS, /* local timers: list_timers */
} job_kind_t;

typedef struct {
    job_kind_t kind;
    char call_id[129];
    char text[ASK_TEXT_MAX];
    char extra[80];
    int seconds;
    /* Named bots, reminders, briefings and (notes_local off) notes go to
     * Grok Bot (JOB_PLAN only): set when the job was planned as one; bot
     * is the name the model passed, trimmed ("" when none). extra / text
     * hold tool_plan_make's path and body, which name the call. */
    bool bot_direct;
    char bot[LOCAL_BOTS_NAME_MAX];
} tool_job_t;

/* What the model hears when a tool could not run, or when control_home or
 * show_dial (not offered: Groky has no home control) is called anyway.
 * Short, so it says so briefly. */
#define TOOL_FAILED_LINE "That did not work. Say that briefly."
#define TOOL_CANCEL_FAILED_LINE "I could not cancel that timer. Say that briefly."

static QueueHandle_t s_asks;
static char s_user_caption[240];
static char s_groky_caption[400];

static const char *ASK_CONTRACT = VOICE_PERSONA_ASK_CONTRACT;
static const char *INSTANT_TOOL_CONTRACT = VOICE_PERSONA_INSTANT_CONTRACT;

/* turn-flow polish */
/* No SAY contract: the GROKY_SAY: tag (/speak, callbacks) is stripped on the device
 * and the line goes out as a force_message. A model told about the tag
 * started saying it. */

static const char *TAG = "voice";

#define OUT_QUEUE_LEN 8
#define JSON_ACCUM_MAX VOICE_JSON_RX_MAX
#define WS_TASK_PRIO 4
#define TOKEN_MAX 480
#define UPLINK_FRAME_BYTES 640
/* Eight seconds of 16 kHz mono, so a wake spoken while the socket is down
 * is still here when the new session opens. */
#define UPLINK_BYTES (8 * GROKY_SAMPLE_RATE_HZ * (int)sizeof(int16_t))
#define SESSION_LIFETIME_US (14LL * 60 * 1000000)
#define VOICE_SCRATCH 8192

static QueueHandle_t s_out;
static StreamBufferHandle_t s_uplink;
static esp_websocket_client_handle_t s_client;
static volatile int64_t s_rx_us;
static volatile bool s_send_busy;
static volatile bool s_connected;
static volatile bool s_session_ready;
static volatile bool s_session_update_sent;
static volatile bool s_persona_refresh;
static char s_session_error[192];
static volatile bool s_uplink_on;
static volatile bool s_awaiting_answer;
static volatile bool s_answer_playing;
static int64_t s_await_since_us;
static int64_t s_tool_args_us;
static bool s_handoff_ack;
static bool s_handoff_ack_started;
#define AWAIT_ANSWER_MAX_US ((int64_t)HANDOFF_WAIT_MS * 1000)
/* still-working (still_working.h): up to two short spoken updates while a
 * Grok Bot answer is on its way. An update goes out from voice_task on its
 * own path (still_working_tick), never through voice_client_submit_text, so
 * it never sets s_answer_playing and never ends the wait. s_sw_mu orders the
 * update against a real answer arriving on another task. */
static still_working_t s_sw;
static StaticSemaphore_t s_sw_mu_buf;
static SemaphoreHandle_t s_sw_mu;
/* An update was queued and its response.done has not come yet. */
static bool s_update_on_air;
/* The real answer arrived while an update was on air: its s_answer_playing
 * mark waits for the update's response.done, which would otherwise end the
 * wait for an answer that has not played yet. */
static bool s_answer_held;
static gb_progress_t s_gb_progress;
static gb_question_t s_gb_q;
static char *s_gb_wait[GB_WAIT_SLOTS];
static gb_wait_kind_t s_gb_wait_kind[GB_WAIT_SLOTS];
static bool s_q_on_air;
static volatile bool s_q_cancel_next;
static gb_turn_log_t *s_turns;
static StaticSemaphore_t s_turns_mu_buf;
static SemaphoreHandle_t s_turns_mu;
static void grokbot_response_done(void);
static void grokbot_question_commit(void);
static bool grokbot_user_said(const char *text);
static void grokbot_turn_log(bool user, const char *text);
static void grokbot_answer_arrived(const char *text);
static void grokbot_turn_tick(void);
static void still_working_ask_accepted(void);
static void still_working_response_done(void);
static volatile bool s_playing;
static uint32_t s_uplink_sent;
static char s_token[TOKEN_MAX];
static int64_t s_token_minted_us;
static uint32_t s_token_key_gen;
static bool s_token_cached;
static SemaphoreHandle_t s_token_mu;
static voice_warm_seq_t s_connect_seq;
static int64_t s_ws_open_us;
static bool s_update_logged;
static bool s_ready_logged;
static volatile int s_ws_handshake_status;
/* The realtime WebSocket URL for this attempt (local_mode_xai_ws_url), or
 * "" for the default xAI endpoint. Cleared on every token fetch. */
static char s_ws_url[VOICE_WS_URL_MAX];
/* Local mode (docs/LOCAL_MODE.md): this attempt's token and URL
 * came from xAI with the stored key. s_session_direct is the same for the
 * open socket. A failed attempt just fails: there is no other route. */
static bool s_attempt_direct;
static volatile bool s_session_direct;
/* Direct-voice self test (voice_client_direct_test_start). */
typedef enum { VT_IDLE = 0, VT_RUNNING, VT_PASS, VT_FAIL } vt_state_t;
static volatile vt_state_t s_vt_state;
static volatile bool s_vt_force;
static volatile bool s_vt_sent;
static volatile bool s_vt_done;
static volatile unsigned s_vt_deltas;
static volatile unsigned s_vt_bytes;
static int64_t s_vt_t0;
/* Bumped by each test start. The socket voice_task opened while that test
 * ran records it (s_vt_session_gen, voice_task only; 0: not a test
 * socket), so only the test's own session ending fails it, not an older
 * one the start closed. */
static volatile unsigned s_vt_gen;
static unsigned s_vt_session_gen;
#define VT_TEXT "This is a connection test. Reply with exactly: direct voice test complete."
#define VT_TIMEOUT_US (45LL * 1000000)
static char *s_json_accum;
static int s_json_len;
static int64_t s_ready_us;
/* When the socket came up, restarted when session.update goes out. */
static int64_t s_connected_us;
static int s_backoff_ms = 500;
static volatile bool s_reconnect;
static volatile bool s_listen_now;
static volatile bool s_keep_audio;
static volatile bool s_drop_uplink;
static volatile bool s_drop_audio;
static volatile bool s_playback_open;
static volatile int s_local_responses;
static const char *s_reconnect_why;
static SemaphoreHandle_t s_uplink_mu;
static int s_pad_left = -1;
static int s_out_rate = 24000;
static int s_out_channels = 1;
static bool s_out_pcm = true;
static bool s_transport_binary = true;
static int s_in_rate = GROKY_VOICE_PCM_RATE;
static bool s_in_binary;
static voice_uplink_t s_up_wire = {.want_binary = true, .use_binary = true, .fallback_json = false};
static volatile bool s_finish_turn;
typedef enum { REOPEN_NONE = 0, REOPEN_LISTEN, REOPEN_DUPLEX } reopen_t;
static volatile reopen_t s_reopen;
static volatile bool s_server_closed;
static bool s_sent_commit;
static bool s_sent_create;
static volatile bool s_audio_confirmed;
static bool s_commit_sent;
static bool s_response_sent;
static bool s_scripted;
static bool s_summary_due;
static uint32_t s_uplink_bytes;
static uplink_gain_t s_up_gain;
static volatile bool s_agc_reset;
static uint64_t s_up_sum_sq;
static uint32_t s_up_samples;
static int s_up_peak;
static int s_up_gain_x10;
static bool s_saw_speech_started;
static bool s_saw_speech_stopped;
static bool s_saw_committed;
static uint32_t s_listen_events;
static uint32_t s_delta_count;
static int64_t s_prev_delta_us;
static int64_t s_decode_max_us;
static int64_t s_gap_max_ms;
static play_jump_t s_play_jump;
static int64_t s_play_jump_us;
static ws_pcm_carry_t s_pcm_carry;
static uint8_t *s_pcm_piece;
static size_t s_pcm_piece_cap;
static int16_t *s_mono_scratch;
static int16_t *s_codec_scratch;
/* Wake capture, follow-up and barge-in */
/* A reply is in flight (response.created .. response.done). Barge-in
 * cancels only a live one: a cancel with nothing to cancel is an error,
 * and errors reconnect the socket. */
static volatile bool s_resp_live;
static atomic_bool s_reply_streaming;
static volatile int64_t s_barge_cancel_us;
/* barge-stop */
/* The uplink stays open while Groky speaks (full duplex,
 * voice_client_set_uplink_speaking); the listen after the reply is a new
 * turn on the same open uplink. */
static volatile bool s_speak_duplex;
/* Bumped on each server speech_started over the reply (wake task reads). */
static atomic_uint s_server_speech_seq;
/* That speech_started has not been matched by the device hearing the
 * person (barge.c): it may be Groky's own voice. */
static volatile bool s_echo_turn;
static volatile int64_t s_echo_turn_us;
static volatile int64_t s_echo_listen_until_us;
static volatile bool s_user_noted;
static volatile int64_t s_gain_hold_until_us;
/* The echo turn was committed: its response is cancelled. */
static volatile bool s_echo_cancel_next;
/* The dropped response is an echo turn's: the reply in the ring plays on. */
static volatile bool s_echo_drop;
static barge_echo_resp_t s_echo_resp;
/* Errors tolerated after one barge-in (cancel and truncate can both
 * miss when the server already stopped the reply). */
#define BARGE_CANCEL_ERRORS_MAX 3
#define ECHO_TURN_MAX_US (10LL * 1000000)
static int s_barge_errors;
static int64_t s_barge_errors_at;
/* Assistant audio item now playing, for conversation.item.truncate. */
static char s_reply_item[64];
/* server_vad silence window sent with session.update, until rejected. */
static bool s_vad_tuned;
static int s_vad_tune_fail;
/* Tool calls whose output is not sent yet, and a reply asked for with a
 * tool output that has not started. Either means a spoken reply is still
 * coming: the state machine stays thinking (no idle flash, no follow-up
 * mic). Set on the socket task, cleared on the worker. */
static atomic_int s_tools_open;
static volatile bool s_tool_reply_due;
static volatile int64_t s_tool_since_us;
/* connect-on-wake (CONFIG_GROKY_VOICE_CONNECT_ON_WAKE, rules in
 * voice_link.c). The xAI session is open only while a turn needs it.
 * s_link_demand is set by the state, wake and HTTP tasks (then voice_task
 * is notified) and taken by voice_task; set before the notify, so a demand
 * that lands while the session is closing is still there on the next pass.
 * s_link_active_ms is the last demand or busy moment, in ms (32-bit, so
 * every task reads it whole). s_link_attempt_us is voice_task's own: when
 * the on-demand connect started, 0 once ready. */
static TaskHandle_t s_voice_task;
static atomic_bool s_link_demand;
static const char *volatile s_link_why = "boot";
static atomic_uint s_link_active_ms;
static int64_t s_link_attempt_us;
static int64_t s_link_ready_us;
static atomic_bool s_link_conversed;

static bool link_on_wake(void)
{
#ifdef CONFIG_GROKY_VOICE_CONNECT_ON_WAKE
    return true;
#else
    return false;
#endif
}

static unsigned link_now_ms(void)
{
    return (unsigned)(esp_timer_get_time() / 1000);
}

/* The on-demand connect has run past VOICE_LINK_CONNECT_BUDGET_MS. */
static bool link_attempt_expired(void)
{
    return link_on_wake() && s_link_attempt_us != 0 &&
           voice_link_connect_expired((esp_timer_get_time() - s_link_attempt_us) / 1000);
}

typedef struct {
    int in_rate;
    int out_rate;
    int16_t last;
    int has_last;
    uint32_t numer;
} rs_t;

static rs_t s_rs = {.in_rate = 24000, .out_rate = GROKY_SAMPLE_RATE_HZ};
static rs_t s_up_rs = {.in_rate = GROKY_SAMPLE_RATE_HZ, .out_rate = GROKY_VOICE_PCM_RATE};

static char s_voice_cache[VOICE_PREFS_NAME_MAX];
static bool s_voice_cached;

static void load_voice_nvs(void)
{
    const char *def = voice_prefs_canonical(CONFIG_GROKY_VOICE_NAME);
    if (def == NULL) {
        def = VOICE_PREFS_DEFAULT;
    }
    snprintf(s_voice_cache, sizeof(s_voice_cache), "%s", def);
    nvs_handle_t handle;
    if (nvs_open("groky_voice", NVS_READONLY, &handle) == ESP_OK) {
        char saved[VOICE_PREFS_NAME_MAX];
        size_t n = sizeof(saved);
        if (nvs_get_str(handle, "voice", saved, &n) == ESP_OK) {
            const char *canon = voice_prefs_canonical(saved);
            if (canon != NULL) {
                snprintf(s_voice_cache, sizeof(s_voice_cache), "%s", canon);
            }
        }
        nvs_close(handle);
    }
    s_voice_cached = true;
}

static void write_voice_nvs(const char *voice)
{
    nvs_handle_t handle;
    if (nvs_open("groky_voice", NVS_READWRITE, &handle) == ESP_OK) {
        nvs_set_str(handle, "voice", voice);
        nvs_commit(handle);
        nvs_close(handle);
    }
}

static void save_voice_task(void *arg)
{
    char voice[VOICE_PREFS_NAME_MAX];
    snprintf(voice, sizeof(voice), "%s", (const char *)arg);
    free(arg);
    write_voice_nvs(voice);
    vTaskDelete(NULL);
}

static void persist_voice_nvs(const char *canon)
{
    int stack_probe = 0;
    if (esp_ptr_internal(&stack_probe)) {
        write_voice_nvs(canon);
        return;
    }
    char *copy = strdup(canon);
    if (copy == NULL) {
        return;
    }
    if (xTaskCreate(save_voice_task, "voice_nvs", 3072, copy, 2, NULL) != pdPASS) {
        free(copy);
        ESP_LOGW(TAG, "voice NVS save task failed");
    }
}

const char *voice_client_get_voice(void)
{
    if (!s_voice_cached) {
        load_voice_nvs();
    }
    return s_voice_cache;
}

void voice_client_load_voice(void)
{
    load_voice_nvs();
}

static void queue_json(char *json)
{
    if (json == NULL || s_out == NULL) {
        cJSON_free(json);
        return;
    }
    if (xQueueSend(s_out, &json, 0) != pdTRUE) {
        ESP_LOGW(TAG, "outbound queue full");
        cJSON_free(json);
        return;
    }
    if (s_voice_task != NULL) {
        xTaskNotifyGive(s_voice_task);
    }
}

static void queue_typed(const char *type)
{
    /* connect-on-wake: with no session ready there is no response to cancel
     * and no input buffer to clear. Queued, they would go to the next fresh
     * session, where a cancel with nothing to cancel is a server error. */
    if (link_on_wake() && !s_session_ready &&
        (strcmp(type, "response.cancel") == 0 || strcmp(type, "input_audio_buffer.clear") == 0)) {
        return;
    }
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "type", type);
    queue_json(cJSON_PrintUnformatted(root));
    cJSON_Delete(root);
}

static void queue_response_create(void)
{
    s_local_responses++;
    queue_typed("response.create");
}

static void add_tool_json(cJSON *tools, const char *name, const char *description, const char *params)
{
    cJSON *tool = cJSON_CreateObject();
    cJSON_AddStringToObject(tool, "type", "function");
    cJSON_AddStringToObject(tool, "name", name);
    cJSON_AddStringToObject(tool, "description", description);
    cJSON *parsed = cJSON_Parse(params);
    if (parsed != NULL) {
        cJSON_AddItemToObject(tool, "parameters", parsed);
    }
    cJSON_AddItemToArray(tools, tool);
}

static cJSON *make_tool(const char *name, const char *description, const char *prop,
                        const char *prop_type, const char *prop_desc)
{
    cJSON *tool = cJSON_CreateObject();
    cJSON_AddStringToObject(tool, "type", "function");
    cJSON_AddStringToObject(tool, "name", name);
    cJSON_AddStringToObject(tool, "description", description);
    cJSON *params = cJSON_AddObjectToObject(tool, "parameters");
    cJSON_AddStringToObject(params, "type", "object");
    cJSON *props = cJSON_AddObjectToObject(params, "properties");
    cJSON *field = cJSON_AddObjectToObject(props, prop);
    cJSON_AddStringToObject(field, "type", prop_type);
    cJSON_AddStringToObject(field, "description", prop_desc);
    cJSON *required = cJSON_AddArrayToObject(params, "required");
    cJSON_AddItemToArray(required, cJSON_CreateString(prop));
    return tool;
}

static cJSON *make_builtin_tool(const char *type)
{
    cJSON *tool = cJSON_CreateObject();
    cJSON_AddStringToObject(tool, "type", type);
    return tool;
}

static char *build_session_update(void)
{
    const char *base = CONFIG_GROKY_VOICE_INSTRUCTIONS;
    const char *ask = strstr(base, VOICE_PERSONA_ASK_MARK) != NULL ? "" : ASK_CONTRACT;
    const char *instant = strstr(base, "Call them silently") != NULL ? "" : INSTANT_TOOL_CONTRACT;
    size_t n = strlen(base) + strlen(ask) + strlen(instant) + 1;
    char *instructions = malloc(n);
    if (instructions == NULL) {
        return NULL;
    }
    snprintf(instructions, n, "%s%s%s", base, ask, instant);

    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "type", "session.update");
    cJSON *session = cJSON_AddObjectToObject(root, "session");
    cJSON_AddStringToObject(session, "voice", voice_client_get_voice());
    cJSON_AddStringToObject(session, "instructions", instructions);
    free(instructions);
    cJSON *reasoning = cJSON_AddObjectToObject(session, "reasoning");
    cJSON_AddStringToObject(reasoning, "effort", CONFIG_GROKY_VOICE_EFFORT);
    cJSON *turn = cJSON_AddObjectToObject(session, "turn_detection");
    cJSON_AddStringToObject(turn, "type", "server_vad");
    cJSON *audio = cJSON_AddObjectToObject(session, "audio");
    cJSON *input = cJSON_AddObjectToObject(audio, "input");
    cJSON *in_fmt = cJSON_AddObjectToObject(input, "format");
    cJSON_AddStringToObject(in_fmt, "type", "audio/pcm");
    cJSON_AddNumberToObject(in_fmt, "rate", GROKY_VOICE_PCM_RATE);
    cJSON_AddStringToObject(input, "transport", voice_uplink_request_transport(&s_up_wire));
    cJSON *output = cJSON_AddObjectToObject(audio, "output");
    cJSON *out_fmt = cJSON_AddObjectToObject(output, "format");
    cJSON_AddStringToObject(out_fmt, "type", "audio/pcm");
    cJSON_AddNumberToObject(out_fmt, "rate", GROKY_VOICE_PCM_RATE);
    cJSON_AddStringToObject(output, "transport", "binary");
    cJSON *tools = cJSON_AddArrayToObject(session, "tools");
    cJSON_AddItemToArray(tools, make_tool(
        "ask_grok_bot",
        VOICE_PERSONA_ASK_TOOL_DESC,
        "request", "string", VOICE_PERSONA_ASK_TOOL_ARG));
    add_tool_json(tools, "get_time",
                  "Get the current local time. Call it only when the person asks what time it is.",
                  "{\"type\":\"object\",\"properties\":{}}");
    cJSON_AddItemToArray(tools, make_tool(
        "set_volume",
        "Set Groky's speaker volume. 0 is silent, 100 is full.",
        "level", "integer", "Volume from 0 to 100."));
    cJSON_AddItemToArray(tools, make_tool(
        "set_voice",
        "Switch Groky's speaking voice to one of the 28 built-in xAI Realtime voices.",
        "voice", "string", "Voice name (case-insensitive, e.g. ara, eve, leo, rex, sal, luna, orion)."));
    add_tool_json(tools, "list_voices",
                  "List all 28 available xAI Realtime voices and the currently active voice.",
                  "{\"type\":\"object\",\"properties\":{}}");
    add_tool_json(tools, "set_timer", "Start a countdown ring on Groky.",
                  "{\"type\":\"object\",\"properties\":{\"label\":{\"type\":\"string\"},\"seconds\":{\"type\":\"integer\"}},\"required\":[\"label\",\"seconds\"]}");
    add_tool_json(tools, "cancel_timer",
                  "Cancel a countdown by its id or its name. Leave out the id to cancel the only running timer.",
                  "{\"type\":\"object\",\"properties\":{\"id\":{\"type\":\"string\","
                  "\"description\":\"Timer id from set_timer, or the timer's name. Optional if only one timer is running.\"},"
                  "\"label\":{\"type\":\"string\",\"description\":\"The timer's name, if the id is not known.\"}}}");
    add_tool_json(tools, "list_timers", "List the countdown timers that are running, with their names and ids.",
                  "{\"type\":\"object\",\"properties\":{}}");
    cJSON_AddItemToArray(tools, make_builtin_tool("web_search"));
    cJSON_AddItemToArray(tools, make_builtin_tool("x_search"));
    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return json;
}

static void queue_force_speak_ex(const char *line, bool interruptible)
{
    cJSON *root = cJSON_CreateObject();
    cJSON *item;
    cJSON *content;
    cJSON *part;
    cJSON_AddStringToObject(root, "type", "conversation.item.create");
    item = cJSON_AddObjectToObject(root, "item");
    cJSON_AddStringToObject(item, "type", "force_message");
    cJSON_AddStringToObject(item, "role", "assistant");
    cJSON_AddBoolToObject(item, "interruptible", interruptible);
    content = cJSON_AddArrayToObject(item, "content");
    part = cJSON_CreateObject();
    cJSON_AddStringToObject(part, "type", "output_text");
    cJSON_AddStringToObject(part, "text", line);
    cJSON_AddItemToArray(content, part);
    queue_json(cJSON_PrintUnformatted(root));
    cJSON_Delete(root);
    s_scripted = true;
}

static void queue_force_speak(const char *line)
{
    queue_force_speak_ex(line, false);
}

static void clear_handoff_ack(void)
{
    s_handoff_ack = false;
    s_handoff_ack_started = false;
}

static void stop_handoff_ack(void)
{
    if (s_handoff_ack && (s_handoff_ack_started || s_playing || s_playback_open)) {
        s_drop_audio = true;
        audio_pipeline_playback_flush();
        queue_typed("response.cancel");
    }
    clear_handoff_ack();
}

static void speak_handoff_ack(const char *request)
{
    char line[HANDOFF_ACK_MAX];
    bool playing = s_playing || s_playback_open || audio_pipeline_playback_busy();
    if (handoff_ack_blocks_dispatch()) {
        return;
    }
    if (!handoff_ack_should_speak(playing, s_handoff_ack)) {
        return;
    }
    if (handoff_ack_line(s_user_caption, request, line, sizeof(line)) < 0) {
        return;
    }
    s_handoff_ack = true;
    s_handoff_ack_started = false;
    ESP_LOGI(TAG, "handoff: ack queued with dispatch");
    queue_force_speak_ex(line, true);
}

static void queue_text_turn(const char *text)
{
    char line[ASK_TEXT_MAX];
    cJSON *root;
    cJSON *item;
    cJSON *content;
    cJSON *part;
    if (voice_turn_classify_speak(text) == VOICE_SPEAK_FORCE &&
        voice_turn_speak_line(text, line, sizeof(line))) {
        queue_force_speak(line);
        return;
    }
    root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "type", "conversation.item.create");
    item = cJSON_AddObjectToObject(root, "item");
    cJSON_AddStringToObject(item, "type", "message");
    cJSON_AddStringToObject(item, "role", "user");
    content = cJSON_AddArrayToObject(item, "content");
    part = cJSON_CreateObject();
    cJSON_AddStringToObject(part, "type", "input_text");
    cJSON_AddStringToObject(part, "text", text);
    cJSON_AddItemToArray(content, part);
    queue_json(cJSON_PrintUnformatted(root));
    cJSON_Delete(root);
    queue_response_create();
}

static void queue_function_output(const char *call_id, const char *output, bool reply)
{
    /* Owed stays true across the hand-over: reply first, then the count. */
    if (reply) {
        s_tool_since_us = esp_timer_get_time();
        s_tool_reply_due = true;
    }
    if (atomic_fetch_sub(&s_tools_open, 1) <= 0) {
        atomic_store(&s_tools_open, 0);
    }
    if (!reply && atomic_load(&s_tools_open) == 0 && voice_client_awaiting_answer()) {
        event_bus_post(GROKY_EVT_ANSWER_WAIT, 0, NULL);
    }
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "type", "conversation.item.create");
    cJSON *item = cJSON_AddObjectToObject(root, "item");
    cJSON_AddStringToObject(item, "type", "function_call_output");
    cJSON_AddStringToObject(item, "call_id", call_id);
    cJSON_AddStringToObject(item, "output", output != NULL ? output : "");
    queue_json(cJSON_PrintUnformatted(root));
    cJSON_Delete(root);
    if (reply) {
        queue_response_create();
    }
}

static void queue_function_result(const char *call_id, const char *output)
{
    queue_function_output(call_id, output, true);
}

static void handle_set_volume(const char *call_id, const cJSON *args)
{
    int level = 0;
    const cJSON *field = args != NULL ? cJSON_GetObjectItemCaseSensitive(args, "level") : NULL;
    if (cJSON_IsNumber(field)) {
        level = field->valueint;
    }
    if (level < 0) {
        level = 0;
    }
    if (level > 100) {
        level = 100;
    }
    audio_pipeline_set_muted(level == 0);
    audio_pipeline_set_volume(level);
    char out[48];
    snprintf(out, sizeof(out), "{\"ok\":true,\"level\":%d}", level);
    ESP_LOGI(TAG, "set_volume %d", level);
    queue_function_result(call_id, out);
}

static void queue_voice_update(const char *canon)
{
    if (s_out == NULL || !s_session_ready) {
        return;
    }
    char msg[96];
    if (voice_prefs_format_session_update(canon, msg, sizeof(msg)) > 0) {
        queue_json(strdup(msg));
    }
}

void voice_client_refresh_session(void)
{
    s_persona_refresh = true;
    if (s_voice_task != NULL) {
        xTaskNotifyGive(s_voice_task);
    }
}

bool voice_client_set_voice(const char *name)
{
    const char *canon = voice_prefs_canonical(name);
    if (canon == NULL) {
        return false;
    }
    snprintf(s_voice_cache, sizeof(s_voice_cache), "%s", canon);
    s_voice_cached = true;
    persist_voice_nvs(canon);
    queue_voice_update(canon);
    ESP_LOGI(TAG, "voice set to %s", canon);
    return true;
}

const char *voice_client_next_voice(void)
{
    const char *next = voice_prefs_next(voice_client_get_voice());
    voice_client_set_voice(next);
    return voice_client_get_voice();
}

static void handle_set_voice(const char *call_id, const cJSON *args)
{
    const cJSON *item = args != NULL ? cJSON_GetObjectItemCaseSensitive(args, "voice") : NULL;
    if (!cJSON_IsString(item) || item->valuestring == NULL) {
        item = args != NULL ? cJSON_GetObjectItemCaseSensitive(args, "name") : NULL;
    }
    if (!cJSON_IsString(item) || item->valuestring == NULL || item->valuestring[0] == '\0') {
        queue_function_result(call_id, "{\"ok\":false,\"error\":\"missing voice\"}");
        return;
    }
    const char *canon = voice_prefs_canonical(item->valuestring);
    if (canon == NULL) {
        char list[256];
        char out[384];
        voice_prefs_format_list(list, sizeof(list));
        snprintf(out, sizeof(out), "{\"ok\":false,\"error\":\"unknown_voice\",\"voices\":\"%s\"}", list);
        queue_function_result(call_id, out);
        return;
    }
    /* Send mid-session session.update before the tool result so the
     * confirmation speaks in the newly selected voice. */
    voice_client_set_voice(canon);
    char out[64];
    snprintf(out, sizeof(out), "{\"ok\":true,\"voice\":\"%s\"}", canon);
    queue_function_result(call_id, out);
}

static void handle_list_voices(const char *call_id)
{
    char out[384];
    if (voice_prefs_format_list_json(voice_client_get_voice(), out, sizeof(out)) == 0) {
        queue_function_result(call_id, "{\"error\":\"format\"}");
        return;
    }
    queue_function_result(call_id, out);
}

static const char *tool_output(int status, const char *response, const char *fallback)
{
    cJSON *root = response != NULL ? cJSON_Parse(response) : NULL;
    const cJSON *fn = root != NULL ? cJSON_GetObjectItemCaseSensitive(root, "function_call_output") : NULL;
    static char kept[240];
    kept[0] = '\0';
    if (status >= 200 && status < 300 && cJSON_IsString(fn) && fn->valuestring != NULL && fn->valuestring[0] != '\0') {
        snprintf(kept, sizeof(kept), "%s", fn->valuestring);
    }
    cJSON_Delete(root);
    return kept[0] != '\0' ? kept : fallback;
}

static const char *body_string(const cJSON *body, const char *key)
{
    const cJSON *v = body != NULL ? cJSON_GetObjectItemCaseSensitive(body, key) : NULL;
    return cJSON_IsString(v) ? v->valuestring : NULL;
}

/* Named bots straight to Grok Bot (docs/LOCAL_NOTES.md): ask_bot, list_bots,
 * set_default_bot and bot_status become a question to the stored webhook,
 * the same post as ask_grok_bot plus "bot"; remind_me, get_briefing and
 * (notes_local off) note / read_notes become plain questions (section 5).
 * Returns the "pending" ack, or NULL when the call is not one of these, the
 * webhook route is not ready or the post failed. */
static char *bots_direct(const tool_job_t *job, bool get, int *status)
{
    local_bots_call_t call = local_bots_grokbot_call(get, job->extra);
    if (call == LOCAL_BOTS_CALL_NONE) {
        return NULL;
    }
    /* ask_bot's request, note's text, remind_me's text and when are in the
     * body tool_plan_make built. */
    cJSON *body = get ? NULL : cJSON_Parse(job->text);
    local_bots_args_t args = {
        .bot = job->bot,
        .request = body_string(body, "request"),
        .text = body_string(body, "text"),
        .when = body_string(body, "when"),
    };
    char *text = malloc(ASK_TEXT_MAX);
    char *ack = NULL;
    if (text != NULL && local_bots_ask_text(call, &args, text, ASK_TEXT_MAX) > 0) {
        ack = local_mode_grokbot_ask_bot(job->call_id, text, local_bots_body_bot(call, job->bot), status);
    }
    free(text);
    cJSON_Delete(body);
    return ack;
}

static void post_tool(const tool_job_t *job)
{
    int status = 0;
    char *response = NULL;
    const char *fallback = TOOL_FAILED_LINE;
    char clock[200];
    if (job->kind == JOB_PLAN) {
        /* The extra field is the path; seconds bit 0 is
         * GET, bit 1 an ask whose answer is spoken later. */
        bool get = (job->seconds & 1) != 0;
        bool ask = (job->seconds & 2) != 0;
        /* A named-bot, reminder, briefing or (notes on Grok Bot) note call
         * goes to Grok Bot and is treated as an ask: its answer comes back
         * through POST /v1/grokbot/callback. NULL means it was not sent: the
         * call fails below with the short line. */
        response = job->bot_direct ? bots_direct(job, get, &status) : NULL;
        if (response != NULL) {
            bool accepted = voice_turn_ask_accepted(status, response);
            if (accepted) {
                s_awaiting_answer = true;
                s_answer_playing = false;
                s_await_since_us = esp_timer_get_time();
                still_working_ask_accepted();
                ESP_LOGI(TAG, "handoff: ask accepted %lld ms after tool args",
                         (long long)handoff_elapsed_ms(s_tool_args_us, s_await_since_us));
            }
            ESP_LOGI(TAG, "bot tool sent to Grok Bot directly, status %d accepted %d", status, accepted);
            if (!accepted) {
                stop_handoff_ack();
            }
            queue_function_output(job->call_id, tool_output(status, response, fallback),
                                  voice_turn_tool_wants_reply("ask_grok_bot", accepted));
            free(response);
            return;
        }
        /* Local notes (docs/LOCAL_NOTES.md): with notes_local on, note and
         * read_notes are answered from the store on Groky; NULL when the
         * switch is off or the store could not be loaded or saved. */
        response = local_notes_voice(get, job->extra, job->text, &status);
        if (response == NULL) {
            /* Not answered on Groky and not sent to Grok Bot: a short
             * failure line. Every answer here is made on Groky. */
            ESP_LOGW(TAG, "tool %s could not run, failing", job->extra);
            status = 0;
        }
        bool accepted = ask && voice_turn_ask_accepted(status, response);
        if (ask && !accepted) {
            stop_handoff_ack();
        }
        if (accepted) {
            s_awaiting_answer = true;
            s_answer_playing = false;
            s_await_since_us = esp_timer_get_time();
            still_working_ask_accepted();
            ESP_LOGI(TAG, "handoff: ask accepted %lld ms after tool args",
                     (long long)handoff_elapsed_ms(s_tool_args_us, s_await_since_us));
        }
        char *out = malloc(1024);
        if (out != NULL) {
            groky_alerts_tool_result(job->extra, get, status, response, out, 1024);
            /* A failure gets the short local line. */
            const char *failed = local_tool_failure_line(true, status);
            if (failed != NULL) {
                snprintf(out, 1024, "%s", failed);
            }
        }
        ESP_LOGI(TAG, "tool %s status %d accepted %d", job->extra, status, accepted);
        queue_function_output(job->call_id, out != NULL ? out : fallback,
                              voice_turn_tool_wants_reply(ask ? "ask_grok_bot" : "", accepted));
        free(out);
        free(response);
        return;
    }
    if (job->kind == JOB_TIME) {
        int64_t t0 = esp_timer_get_time();
        /* The clock is SNTP: local time in the zone set on Groky
         * (docs/TIMEZONE.md), or UTC said plainly when none is set. */
        if (tz_setting_time_answer(time(NULL), clock, sizeof(clock))) {
            fallback = clock;
        } else {
            fallback = "The clock is not set yet. Say you do not know the time yet.";
        }
        ESP_LOGI(TAG, "get_time answered locally in %lld ms", (long long)((esp_timer_get_time() - t0) / 1000));
        queue_function_result(job->call_id, tool_output(status, response, fallback));
        free(response);
        return;
    }
    bool timer_handled = false;
    if (job->kind == JOB_ASK) {
        /* Local timers: "cancel the pasta timer" sent to Grok Bot is
         * answered here. */
        response = local_mode_timer_request(job->text, &timer_handled, &status);
    }
    if (timer_handled) {
        fallback = TOOL_FAILED_LINE;
    } else if (job->kind == JOB_ASK) {
        fallback = VOICE_PERSONA_ASK_FAILED;
        speak_handoff_ack(job->text);
        response = local_mode_grokbot_ask_bot(job->call_id, job->text, bot_store_webhook_bot(), &status);
        if (response != NULL) {
            ESP_LOGI(TAG, "ask sent to Grok Bot, status %d", status);
        } else {
            ESP_LOGW(TAG, "ask: Grok Bot post failed");
            status = 0;
        }
    } else if (job->kind == JOB_TIMER) {
        /* Local mode: the countdown starts on Groky. NULL (clock not
         * set, memory or the face queue) fails with the short line. */
        response = local_mode_timer_set(job->text, job->seconds, &status);
        if (response != NULL) {
            ESP_LOGI(TAG, "set_timer answered locally, status %d", status);
        } else {
            ESP_LOGW(TAG, "set_timer could not run");
            fallback = TOOL_FAILED_LINE;
        }
    } else if (job->kind == JOB_CANCEL) {
        char id[80];
        memcpy(id, job->text, sizeof(id) - 1);
        id[sizeof(id) - 1] = '\0';
        /* An id or name of a timer set here is cancelled here. */
        response = local_mode_timer_cancel(id, &status);
        if (response != NULL) {
            ESP_LOGI(TAG, "cancel_timer answered locally, status %d", status);
        } else {
            /* An id that is not one of Groky's timers, or no memory. */
            ESP_LOGW(TAG, "cancel_timer: not a timer on Groky");
            fallback = TOOL_CANCEL_FAILED_LINE;
        }
    } else if (job->kind == JOB_LIST_TIMERS) {
        response = local_mode_timer_list(&status);
        if (response != NULL) {
            ESP_LOGI(TAG, "list_timers answered locally, status %d", status);
        } else {
            ESP_LOGW(TAG, "list_timers could not run");
            fallback = TOOL_FAILED_LINE;
        }
    }
    bool accepted = job->kind == JOB_ASK && !timer_handled && voice_turn_ask_accepted(status, response);
    if (job->kind == JOB_ASK && !timer_handled && !accepted) {
        stop_handoff_ack();
    }
    if (accepted) {
        s_awaiting_answer = true;
        s_answer_playing = false;
        s_await_since_us = esp_timer_get_time();
        still_working_ask_accepted();
        ESP_LOGI(TAG, "handoff: ask accepted %lld ms after tool args",
                 (long long)handoff_elapsed_ms(s_tool_args_us, s_await_since_us));
    }
    bool reply = voice_turn_tool_wants_reply(job->kind == JOB_ASK && !timer_handled ? "ask_grok_bot" : "", accepted);
    if (job->kind == JOB_ASK) {
        ESP_LOGI(TAG, "ask status %d accepted %d reply %d", status, accepted, reply);
    }
    queue_function_output(job->call_id, tool_output(status, response, fallback), reply);
    free(response);
}

static void grok_worker(void *arg)
{
    (void)arg;
    while (true) {
        tool_job_t *job = NULL;
        if (xQueueReceive(s_asks, &job, portMAX_DELAY) != pdTRUE || job == NULL) {
            continue;
        }
        ESP_LOGI(TAG, "handoff: worker start %lld ms after tool args",
                 (long long)handoff_elapsed_ms(s_tool_args_us, esp_timer_get_time()));
        post_tool(job);
        ESP_LOGI(TAG, "handoff: worker done %lld ms after tool args",
                 (long long)handoff_elapsed_ms(s_tool_args_us, esp_timer_get_time()));
        free(job);
    }
}

static bool enqueue_job(tool_job_t *job)
{
    if (job == NULL || s_asks == NULL || xQueueSend(s_asks, &job, 0) != pdTRUE) {
        free(job);
        return false;
    }
    return true;
}

/* Named bots straight to Grok Bot: plans a named-bot tool (and remind_me,
 * get_briefing and with notes_local off note / read_notes) like the JOB_PLAN
 * block in handle_tool and also keeps the bot name the model passed. False
 * when it did not take the call (not one of these, bad arguments, a name
 * that does not fit, memory): the JOB_PLAN block then handles it, and its
 * job fails with the short line in post_tool unless Groky answers it. */
static bool queue_bot_job(const char *name, const char *call_id, const cJSON *args)
{
    if (!local_bots_grokbot_tool(name, local_mode_notes_local())) {
        return false;
    }
    const cJSON *bot = args != NULL ? cJSON_GetObjectItemCaseSensitive(args, "bot") : NULL;
    char bot_name[LOCAL_BOTS_NAME_MAX] = "";
    if (cJSON_IsString(bot) && bot->valuestring != NULL && bot->valuestring[0] != '\0' &&
        !local_bots_name(bot->valuestring, bot_name, sizeof(bot_name))) {
        return false;
    }
    const char *plan_error = NULL;
    tool_plan_t *plan = groky_alerts_tool_plan(name, args, &plan_error);
    if (plan == NULL) {
        return false;
    }
    tool_job_t *job = calloc(1, sizeof(*job));
    if (job == NULL) {
        free(plan);
        return false;
    }
    job->kind = JOB_PLAN;
    snprintf(job->call_id, sizeof(job->call_id), "%s", call_id);
    snprintf(job->extra, sizeof(job->extra), "%s", plan->path);
    snprintf(job->text, sizeof(job->text), "%s", plan->body);
    job->seconds = (plan->get ? 1 : 0) | (plan->ask ? 2 : 0);
    job->bot_direct = true;
    snprintf(job->bot, sizeof(job->bot), "%s", bot_name);
    free(plan);
    if (!enqueue_job(job)) {
        queue_function_result(call_id, "That did not work. Say that briefly.");
        return true;
    }
    {
        const cJSON *request = args != NULL ? cJSON_GetObjectItemCaseSensitive(args, "request") : NULL;
        speak_handoff_ack(cJSON_IsString(request) ? request->valuestring : NULL);
    }
    return true;
}

static void handle_tool(const char *name, const char *call_id, const cJSON *args)
{
    s_tool_args_us = esp_timer_get_time();
    ESP_LOGI(TAG, "handoff: tool args %s", name);
    s_tool_since_us = s_tool_args_us;
    atomic_fetch_add(&s_tools_open, 1);
    if (queue_bot_job(name, call_id, args)) {
        return;
    }
    {
        /* Named bots, notes, reminders and briefing run
         * on the tool worker, never on this task. */
        const char *plan_error = NULL;
        tool_plan_t *plan = groky_alerts_tool_plan(name, args, &plan_error);
        if (plan != NULL || plan_error != NULL) {
            tool_job_t *job = plan != NULL ? calloc(1, sizeof(*job)) : NULL;
            if (job == NULL) {
                queue_function_result(call_id, plan_error != NULL ? plan_error
                                                                  : "That did not work. Say that briefly.");
                free(plan);
                return;
            }
            job->kind = JOB_PLAN;
            snprintf(job->call_id, sizeof(job->call_id), "%s", call_id);
            snprintf(job->extra, sizeof(job->extra), "%s", plan->path);
            snprintf(job->text, sizeof(job->text), "%s", plan->body);
            job->seconds = (plan->get ? 1 : 0) | (plan->ask ? 2 : 0);
            free(plan);
            if (!enqueue_job(job)) {
                queue_function_result(call_id, "That did not work. Say that briefly.");
            }
            return;
        }
    }
    if (strcmp(name, "get_time") == 0) {
        tool_job_t *job = calloc(1, sizeof(*job));
        char clock[200];
        if (job == NULL) {
            queue_function_result(call_id, tz_setting_time_answer(time(NULL), clock, sizeof(clock))
                                               ? clock
                                               : "The clock is not set yet. Say you do not know the time yet.");
            return;
        }
        job->kind = JOB_TIME;
        snprintf(job->call_id, sizeof(job->call_id), "%s", call_id);
        if (!enqueue_job(job)) {
            queue_function_result(call_id, tz_setting_time_answer(time(NULL), clock, sizeof(clock))
                                               ? clock
                                               : "The clock is not set yet. Say you do not know the time yet.");
        }
        return;
    }
    if (strcmp(name, "set_volume") == 0) {
        handle_set_volume(call_id, args);
        return;
    }
    if (strcmp(name, "set_voice") == 0) {
        handle_set_voice(call_id, args);
        return;
    }
    if (strcmp(name, "list_voices") == 0) {
        handle_list_voices(call_id);
        return;
    }
    if (strcmp(name, "ask_grok_bot") == 0) {
        const cJSON *request = args != NULL ? cJSON_GetObjectItemCaseSensitive(args, "request") : NULL;
        if (!cJSON_IsString(request) || request->valuestring == NULL || request->valuestring[0] == '\0') {
            queue_function_result(call_id, "{\"error\":\"missing request\"}");
            return;
        }
        tool_job_t *job = calloc(1, sizeof(*job));
        if (job == NULL) {
            queue_function_result(call_id, VOICE_PERSONA_ASK_FAILED);
            return;
        }
        job->kind = JOB_ASK;
        snprintf(job->call_id, sizeof(job->call_id), "%s", call_id);
        snprintf(job->text, sizeof(job->text), "%s", request->valuestring);
        if (!enqueue_job(job)) {
            queue_function_result(call_id, VOICE_PERSONA_ASK_FAILED);
        }
        return;
    }
    if (strcmp(name, "list_timers") == 0) {
        tool_job_t *job = calloc(1, sizeof(*job));
        if (job == NULL) {
            queue_function_result(call_id, "That did not work. Say that briefly.");
            return;
        }
        job->kind = JOB_LIST_TIMERS;
        snprintf(job->call_id, sizeof(job->call_id), "%s", call_id);
        if (!enqueue_job(job)) {
            queue_function_result(call_id, "That did not work. Say that briefly.");
        }
        return;
    }
    if (strcmp(name, "set_timer") == 0) {
        const cJSON *label = args != NULL ? cJSON_GetObjectItemCaseSensitive(args, "label") : NULL;
        const cJSON *seconds = args != NULL ? cJSON_GetObjectItemCaseSensitive(args, "seconds") : NULL;
        if (!cJSON_IsString(label) || !cJSON_IsNumber(seconds)) {
            queue_function_result(call_id, "Say which timer and how long.");
            return;
        }
        tool_job_t *job = calloc(1, sizeof(*job));
        if (job == NULL) {
            queue_function_result(call_id, "That did not work. Say that briefly.");
            return;
        }
        job->kind = JOB_TIMER;
        snprintf(job->call_id, sizeof(job->call_id), "%s", call_id);
        snprintf(job->text, sizeof(job->text), "%s", label->valuestring);
        job->seconds = seconds->valueint;
        if (!enqueue_job(job)) {
            queue_function_result(call_id, "That did not work. Say that briefly.");
        }
        return;
    }
    if (strcmp(name, "cancel_timer") == 0) {
        const cJSON *id = args != NULL ? cJSON_GetObjectItemCaseSensitive(args, "id") : NULL;
        const cJSON *label = args != NULL ? cJSON_GetObjectItemCaseSensitive(args, "label") : NULL;
        const char *which = "";
        if (cJSON_IsString(id) && id->valuestring != NULL && id->valuestring[0] != '\0') {
            which = id->valuestring;
        } else if (cJSON_IsString(label) && label->valuestring != NULL) {
            which = label->valuestring;
        }
        tool_job_t *job = calloc(1, sizeof(*job));
        if (job == NULL) {
            queue_function_result(call_id, "That did not work. Say that briefly.");
            return;
        }
        job->kind = JOB_CANCEL;
        snprintf(job->call_id, sizeof(job->call_id), "%s", call_id);
        snprintf(job->text, sizeof(job->text), "%s", which);
        if (!enqueue_job(job)) {
            queue_function_result(call_id, "That did not work. Say that briefly.");
        }
        return;
    }
    if (strcmp(name, "talk_to_bot") == 0) {
        const cJSON *who = args != NULL ? cJSON_GetObjectItemCaseSensitive(args, "name") : NULL;
        if (!cJSON_IsString(who) || who->valuestring == NULL || who->valuestring[0] == '\0') {
            who = args != NULL ? cJSON_GetObjectItemCaseSensitive(args, "bot") : NULL;
        }
        if (!cJSON_IsString(who) || who->valuestring == NULL || !bot_store_select_spoken(who->valuestring)) {
            queue_function_result(call_id, "I could not find that bot. Say that briefly.");
            return;
        }
        voice_client_refresh_session();
        queue_function_result(call_id, "Switched. Speak as that bot from now on.");
        return;
    }
    if (strcmp(name, "back_to_groky") == 0) {
        (void)bot_store_select_spoken("Groky");
        voice_client_refresh_session();
        queue_function_result(call_id, "Back to Groky.");
        return;
    }
    if (strcmp(name, "control_home") == 0 || strcmp(name, "show_dial") == 0) {
        /* Home control (docs/LOCAL_MODE.md, "Home control"): never offered
         * to the model and nothing to send it to. A call that comes anyway
         * is answered at once with the short line; no job, nothing sent. */
        ESP_LOGW(TAG, "%s: home control is not available", name);
        queue_function_result(call_id, TOOL_FAILED_LINE);
        return;
    }
    ESP_LOGW(TAG, "unknown tool %s", name);
    queue_function_result(call_id, "{\"error\":\"unknown_tool\"}");
}

static void mark_reconnect(const char *why)
{
    if (s_reconnect_why == NULL) {
        s_reconnect_why = why;
    }
    s_reconnect = true;
    s_session_ready = false;
    s_ready_us = 0;
    atomic_store(&s_reply_streaming, false);
    if (s_uplink_on) {
        s_listen_now = true;
        s_keep_audio = true;
        s_pad_left = -1;
    }
    ESP_LOGW(TAG, "reconnect: %s", s_reconnect_why);
    groky_log_heap("voice reconnect");
}

static void note_output_format(int rate, int channels, bool pcm, bool binary)
{
    if (rate < 8000 || rate > 48000) {
        rate = 24000;
    }
    if (channels < 1 || channels > 2) {
        channels = 1;
    }
    bool changed = rate != s_out_rate || channels != s_out_channels || pcm != s_out_pcm ||
                   binary != s_transport_binary;
    s_out_rate = rate;
    s_out_channels = channels;
    s_out_pcm = pcm;
    s_transport_binary = binary;
    if (!changed) {
        return;
    }
    s_rs.in_rate = rate;
    s_rs.out_rate = GROKY_SAMPLE_RATE_HZ;
    s_rs.has_last = 0;
    s_rs.numer = 0;
    s_rs.last = 0;
    ESP_LOGI(TAG, "output audio %s s16le %d ch %d Hz -> %d Hz %s", pcm ? "pcm" : "other", channels, rate,
             GROKY_SAMPLE_RATE_HZ, binary ? "binary" : "json");
}

static void note_input_format(int rate, bool echoed_binary)
{
    if (rate < 8000 || rate > 48000) {
        rate = 24000;
    }
    (void)echoed_binary;
    s_in_binary = voice_uplink_send_binary(&s_up_wire);
    if (rate == s_in_rate && s_up_rs.out_rate == rate) {
        ESP_LOGI(TAG, "input audio pcm s16le %d Hz %s", rate, s_in_binary ? "binary" : "json");
        return;
    }
    s_in_rate = rate;
    s_up_rs.in_rate = GROKY_SAMPLE_RATE_HZ;
    s_up_rs.out_rate = rate;
    s_up_rs.has_last = 0;
    s_up_rs.numer = 0;
    s_up_rs.last = 0;
    ESP_LOGI(TAG, "input audio pcm s16le %d Hz %s", rate, s_in_binary ? "binary" : "json");
}

static bool transport_is_binary(const cJSON *transport, bool current)
{
    if (!cJSON_IsString(transport) || transport->valuestring == NULL) {
        return current;
    }
    return strcmp(transport->valuestring, "binary") == 0;
}

static void read_pcm_format(const cJSON *node, int *rate, bool *pcm)
{
    if (!cJSON_IsObject(node)) {
        return;
    }
    const cJSON *format = cJSON_GetObjectItemCaseSensitive(node, "format");
    if (cJSON_IsString(format) && format->valuestring != NULL) {
        const char *kind = format->valuestring;
        *pcm = strstr(kind, "pcm") != NULL && strstr(kind, "pcmu") == NULL && strstr(kind, "pcma") == NULL;
        return;
    }
    if (!cJSON_IsObject(format)) {
        return;
    }
    const cJSON *type = cJSON_GetObjectItemCaseSensitive(format, "type");
    const cJSON *rate_j = cJSON_GetObjectItemCaseSensitive(format, "rate");
    if (cJSON_IsString(type) && type->valuestring != NULL) {
        const char *kind = type->valuestring;
        *pcm = strstr(kind, "pcm") != NULL && strstr(kind, "pcmu") == NULL && strstr(kind, "pcma") == NULL;
    }
    if (cJSON_IsNumber(rate_j) && rate_j->valueint >= 8000 && rate_j->valueint <= 48000) {
        *rate = rate_j->valueint;
    }
}

static void apply_session_audio(const cJSON *session)
{
    if (!cJSON_IsObject(session)) {
        return;
    }
    const cJSON *audio = cJSON_GetObjectItemCaseSensitive(session, "audio");
    const cJSON *input = cJSON_IsObject(audio) ? cJSON_GetObjectItemCaseSensitive(audio, "input") : NULL;
    const cJSON *output = cJSON_IsObject(audio) ? cJSON_GetObjectItemCaseSensitive(audio, "output") : NULL;
    if (cJSON_IsObject(input)) {
        int rate = s_in_rate;
        bool pcm = true;
        read_pcm_format(input, &rate, &pcm);
        const cJSON *in_transport = cJSON_GetObjectItemCaseSensitive(input, "transport");
        bool present = cJSON_IsString(in_transport) && in_transport->valuestring != NULL;
        bool binary = transport_is_binary(in_transport, voice_uplink_send_binary(&s_up_wire));
        if (pcm) {
            if (s_session_update_sent) {
                voice_uplink_on_echo(&s_up_wire, present, binary);
            }
            note_input_format(rate, binary);
        } else {
            ESP_LOGW(TAG, "input audio is not pcm");
        }
    }
    if (cJSON_IsObject(output)) {
        int rate = s_out_rate;
        int channels = s_out_channels;
        bool pcm = s_out_pcm;
        read_pcm_format(output, &rate, &pcm);
        const cJSON *ch = NULL;
        const cJSON *format = cJSON_GetObjectItemCaseSensitive(output, "format");
        if (cJSON_IsObject(format)) {
            ch = cJSON_GetObjectItemCaseSensitive(format, "channels");
        }
        if (cJSON_IsNumber(ch) && ch->valueint >= 1 && ch->valueint <= 2) {
            channels = ch->valueint;
        }
        bool binary = transport_is_binary(cJSON_GetObjectItemCaseSensitive(output, "transport"), s_transport_binary);
        note_output_format(rate, channels, pcm, binary);
    }
}

static void log_session_offer(const cJSON *session)
{
    const char *turn_name = "missing";
    const cJSON *turn = cJSON_IsObject(session) ? cJSON_GetObjectItemCaseSensitive(session, "turn_detection") : NULL;
    if (cJSON_IsNull(turn)) {
        turn_name = "null";
    } else if (cJSON_IsObject(turn)) {
        const cJSON *type = cJSON_GetObjectItemCaseSensitive(turn, "type");
        if (cJSON_IsString(type) && type->valuestring != NULL && type->valuestring[0] != '\0') {
            turn_name = type->valuestring;
        } else {
            turn_name = "object";
        }
    }
    ESP_LOGI(TAG, "session.update turn %s input pcm %d %s output pcm %d %s", turn_name, s_in_rate,
             s_in_binary ? "binary" : "json", s_out_rate, s_transport_binary ? "binary" : "json");
}

static void force_input_transport(cJSON *session)
{
    cJSON *audio;
    cJSON *input;
    cJSON *format;
    if (!cJSON_IsObject(session)) {
        return;
    }
    audio = cJSON_GetObjectItemCaseSensitive(session, "audio");
    if (!cJSON_IsObject(audio)) {
        audio = cJSON_AddObjectToObject(session, "audio");
    }
    input = cJSON_GetObjectItemCaseSensitive(audio, "input");
    if (!cJSON_IsObject(input)) {
        input = cJSON_AddObjectToObject(audio, "input");
    }
    format = cJSON_GetObjectItemCaseSensitive(input, "format");
    if (!cJSON_IsObject(format)) {
        cJSON_DeleteItemFromObject(input, "format");
        format = cJSON_AddObjectToObject(input, "format");
    }
    cJSON_DeleteItemFromObject(format, "type");
    cJSON_DeleteItemFromObject(format, "rate");
    cJSON_AddStringToObject(format, "type", "audio/pcm");
    cJSON_AddNumberToObject(format, "rate", GROKY_VOICE_PCM_RATE);
    cJSON_DeleteItemFromObject(input, "transport");
    cJSON_AddStringToObject(input, "transport", voice_uplink_request_transport(&s_up_wire));
}

static void log_session_payload(const cJSON *root)
{
    cJSON *copy = cJSON_Duplicate(root, true);
    cJSON *session;
    char *printed;
    if (copy == NULL) {
        return;
    }
    session = cJSON_GetObjectItemCaseSensitive(copy, "session");
    if (cJSON_IsObject(session)) {
        cJSON_DeleteItemFromObject(session, "instructions");
        cJSON_AddStringToObject(session, "instructions", "[redacted]");
    }
    printed = cJSON_PrintUnformatted(copy);
    cJSON_Delete(copy);
    if (printed == NULL) {
        return;
    }
    ESP_LOGI(TAG, "session.update send %.1100s", printed);
    cJSON_free(printed);
}

/* End of turn comes CONVO_VAD_SILENCE_MS after speech stops instead of
 * the server default. Fields already set are kept. */
static void tune_turn_detection(cJSON *session)
{
    s_vad_tuned = false;
    if (!cJSON_IsObject(session) || !convo_vad_tune_allowed(s_vad_tune_fail)) {
        return;
    }
    cJSON *turn = cJSON_GetObjectItemCaseSensitive(session, "turn_detection");
    const cJSON *type = cJSON_IsObject(turn) ? cJSON_GetObjectItemCaseSensitive(turn, "type") : NULL;
    if (!cJSON_IsString(type) || type->valuestring == NULL || strcmp(type->valuestring, "server_vad") != 0) {
        return;
    }
    if (!cJSON_HasObjectItem(turn, "silence_duration_ms")) {
        cJSON_AddNumberToObject(turn, "silence_duration_ms", CONVO_VAD_SILENCE_MS);
        s_vad_tuned = true;
    }
}

/* Drop any sentence that mentions the wire tag from the instructions and
 * tool text; the firmware's own session.update has none. */
static void scrub_session_say(cJSON *session)
{
    if (!cJSON_IsObject(session)) {
        return;
    }
    int removed = 0;
    cJSON *instructions = cJSON_GetObjectItemCaseSensitive(session, "instructions");
    if (cJSON_IsString(instructions) && instructions->valuestring != NULL) {
        removed += voice_turn_scrub_say(instructions->valuestring);
    }
    cJSON *tools = cJSON_GetObjectItemCaseSensitive(session, "tools");
    cJSON *tool;
    cJSON_ArrayForEach(tool, tools) {
        cJSON *desc = cJSON_GetObjectItemCaseSensitive(tool, "description");
        if (cJSON_IsString(desc) && desc->valuestring != NULL) {
            removed += voice_turn_scrub_say(desc->valuestring);
        }
    }
    if (removed > 0) {
        ESP_LOGW(TAG, "dropped %d GROKY_SAY sentence(s) from session.update", removed);
    }
}

static void ensure_voice_tools(cJSON *session)
{
    if (!cJSON_IsObject(session)) {
        return;
    }
    cJSON *tools = cJSON_GetObjectItemCaseSensitive(session, "tools");
    if (!cJSON_IsArray(tools)) {
        tools = cJSON_AddArrayToObject(session, "tools");
    }
    bool has_set = false;
    bool has_list = false;
    const cJSON *t = NULL;
    cJSON_ArrayForEach(t, tools) {
        const cJSON *n = cJSON_GetObjectItemCaseSensitive(t, "name");
        if (cJSON_IsString(n) && n->valuestring != NULL) {
            if (strcmp(n->valuestring, "set_voice") == 0) {
                has_set = true;
            } else if (strcmp(n->valuestring, "list_voices") == 0) {
                has_list = true;
            }
        }
    }
    if (!has_set) {
        cJSON_AddItemToArray(tools, make_tool(
            "set_voice",
            "Switch Groky's speaking voice to one of the 28 built-in xAI Realtime voices.",
            "voice", "string", "Voice name (case-insensitive, e.g. ara, eve, leo, rex, sal, luna, orion)."));
    }
    if (!has_list) {
        add_tool_json(tools, "list_voices",
                      "List all 28 available xAI Realtime voices and the currently active voice.",
                      "{\"type\":\"object\",\"properties\":{}}");
    }
}

/* Override session.voice from NVS so reconnects and reboots keep the user's pick. */
static void apply_session_voice(cJSON *session)
{
    if (!cJSON_IsObject(session)) {
        return;
    }
    const char *voice = voice_client_get_voice();
    cJSON_DeleteItemFromObjectCaseSensitive(session, "voice");
    cJSON_AddStringToObject(session, "voice", voice);
    ensure_voice_tools(session);
}

/* Local timers: tell the model to use the timer tools, never ask_grok_bot,
 * for timers. */
static void add_timer_instructions(cJSON *session)
{
    if (!cJSON_IsObject(session)) {
        return;
    }
    cJSON *ins = cJSON_GetObjectItemCaseSensitive(session, "instructions");
    const char *base = cJSON_IsString(ins) && ins->valuestring != NULL ? ins->valuestring : "";
    if (strstr(base, "Never use ask_grok_bot for timers") != NULL) {
        return;
    }
    size_t n = strlen(base) + strlen(LOCAL_TIMER_INSTRUCTIONS) + 1;
    char *merged = malloc(n);
    if (merged == NULL) {
        return;
    }
    snprintf(merged, n, "%s%s", base, LOCAL_TIMER_INSTRUCTIONS);
    cJSON_DeleteItemFromObjectCaseSensitive(session, "instructions");
    cJSON_AddStringToObject(session, "instructions", merged);
    free(merged);
}

static bool session_has_tool(void *ctx, const char *name)
{
    const cJSON *t = NULL;
    cJSON_ArrayForEach(t, (const cJSON *)ctx) {
        const cJSON *n = cJSON_GetObjectItemCaseSensitive(t, "name");
        if (cJSON_IsString(n) && n->valuestring != NULL && strcmp(n->valuestring, name) == 0) {
            return true;
        }
    }
    return false;
}

/* Appends rule sentences to the session's instructions (base is their
 * current text). Nothing changes when count is 0 or memory is short. */
static void append_rules(cJSON *session, const char *base, const char *const *rules, size_t count)
{
    if (count == 0) {
        return;
    }
    size_t n = strlen(base) + 1;
    for (size_t i = 0; i < count; i++) {
        n += strlen(rules[i]);
    }
    char *merged = malloc(n);
    if (merged == NULL) {
        return;
    }
    size_t at = (size_t)snprintf(merged, n, "%s", base);
    for (size_t i = 0; i < count && at < n; i++) {
        at += (size_t)snprintf(merged + at, n - at, "%s", rules[i]);
    }
    cJSON_DeleteItemFromObjectCaseSensitive(session, "instructions");
    cJSON_AddStringToObject(session, "instructions", merged);
    free(merged);
}

/* Notes on Groky (docs/LOCAL_NOTES.md): offer note / read_notes while
 * notes_local is on, plus their rule sentence. A tool or sentence already
 * there is not added twice. */
static void add_local_tools(cJSON *session)
{
    bool notes = local_mode_notes_local();
    if (!cJSON_IsObject(session)) {
        return;
    }
    cJSON *tools = cJSON_GetObjectItemCaseSensitive(session, "tools");
    if (!cJSON_IsArray(tools)) {
        tools = cJSON_AddArrayToObject(session, "tools");
    }
    cJSON *ins = cJSON_GetObjectItemCaseSensitive(session, "instructions");
    const char *base = cJSON_IsString(ins) && ins->valuestring != NULL ? ins->valuestring : "";
    local_session_extras_t extras;
    local_session_extras(notes, session_has_tool, tools, base, &extras);
    for (size_t i = 0; i < extras.tool_count; i++) {
        add_tool_json(tools, extras.tools[i]->name, extras.tools[i]->description, extras.tools[i]->parameters);
    }
    append_rules(session, base, extras.rules, extras.rule_count);
}

/* Named bots straight to Grok Bot (docs/LOCAL_NOTES.md): offer ask_bot,
 * list_bots, set_default_bot and bot_status (bot_status says its answer
 * comes later) and the two bot sentences, plus remind_me, get_briefing and,
 * with notes_local off, note / read_notes, with a sentence saying Grok Bot
 * keeps them. Nothing already there is added twice. */
static void add_bot_tools(cJSON *session)
{
    if (!cJSON_IsObject(session)) {
        return;
    }
    cJSON *tools = cJSON_GetObjectItemCaseSensitive(session, "tools");
    if (!cJSON_IsArray(tools)) {
        tools = cJSON_AddArrayToObject(session, "tools");
    }
    cJSON *ins = cJSON_GetObjectItemCaseSensitive(session, "instructions");
    const char *base = cJSON_IsString(ins) && ins->valuestring != NULL ? ins->valuestring : "";
    local_bots_extras_t extras;
    local_bots_grokbot_extras(local_mode_notes_local(), session_has_tool, tools, base, &extras);
    for (size_t i = 0; i < extras.tool_count; i++) {
        add_tool_json(tools, extras.tools[i]->name, extras.tools[i]->description, extras.tools[i]->parameters);
    }
    append_rules(session, base, extras.rules, extras.rule_count);
}

static void add_picker_tools(cJSON *session)
{
    char *extra;
    cJSON *tools;
    cJSON *ins;
    const char *base;
    char *merged;
    size_t n;
    if (!cJSON_IsObject(session)) {
        return;
    }
    tools = cJSON_GetObjectItemCaseSensitive(session, "tools");
    if (!cJSON_IsArray(tools)) {
        tools = cJSON_AddArrayToObject(session, "tools");
    }
    if (!session_has_tool(tools, "talk_to_bot")) {
        add_tool_json(tools, "talk_to_bot",
                      "Switch Groky to another bot so the live voice session talks as that bot. "
                      "Use it when the person says talk to a bot by name or alias.",
                      "{\"type\":\"object\",\"properties\":{\"name\":{\"type\":\"string\","
                      "\"description\":\"Bot name, alias or id.\"}},\"required\":[\"name\"]}");
    }
    if (!session_has_tool(tools, "back_to_groky")) {
        add_tool_json(tools, "back_to_groky",
                      "Switch the live voice session back to Groky.",
                      "{\"type\":\"object\",\"properties\":{}}");
    }
    extra = heap_caps_malloc(BOT_INSTR_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (extra == NULL) {
        extra = malloc(BOT_INSTR_MAX);
    }
    if (extra == NULL) {
        return;
    }
    if (bot_store_instructions(extra, BOT_INSTR_MAX) <= 0 || extra[0] == '\0') {
        free(extra);
        return;
    }
    ins = cJSON_GetObjectItemCaseSensitive(session, "instructions");
    base = cJSON_IsString(ins) && ins->valuestring != NULL ? ins->valuestring : "";
    if (strstr(base, extra) != NULL) {
        free(extra);
        return;
    }
    n = strlen(base) + strlen(extra) + 1;
    merged = malloc(n);
    if (merged == NULL) {
        free(extra);
        return;
    }
    snprintf(merged, n, "%s%s", base, extra);
    cJSON_DeleteItemFromObjectCaseSensitive(session, "instructions");
    cJSON_AddStringToObject(session, "instructions", merged);
    free(merged);
    free(extra);
}

static char *tune_session_json(char *json)
{
    cJSON *root;
    cJSON *session;
    char *printed;
    if (json == NULL) {
        return NULL;
    }
    root = cJSON_Parse(json);
    if (root == NULL) {
        ESP_LOGW(TAG, "session.update did not parse");
        return json;
    }
    session = cJSON_GetObjectItemCaseSensitive(root, "session");
    force_input_transport(session);
    tune_turn_detection(session);
    scrub_session_say(session);
    apply_session_voice(session);
    apply_session_audio(session);
    add_timer_instructions(session);
    add_local_tools(session);
    add_bot_tools(session);
    add_picker_tools(session);
    log_session_offer(session);
    log_session_payload(root);
    printed = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (printed == NULL) {
        return json;
    }
    free(json);
    return printed;
}

static size_t rs_process(rs_t *rs, const int16_t *in, size_t n, int16_t *out, size_t cap)
{
    if (n == 0 || cap == 0) {
        return 0;
    }
    if (rs->in_rate == rs->out_rate) {
        size_t c = n < cap ? n : cap;
        memcpy(out, in, c * sizeof(int16_t));
        rs->last = in[n - 1];
        rs->has_last = 1;
        rs->numer = 0;
        return c;
    }
    uint32_t step = ((uint32_t)rs->in_rate << 16) / (uint32_t)rs->out_rate;
    if (step == 0) {
        step = 1;
    }
    size_t produced = 0;
    uint32_t pos = rs->has_last ? rs->numer : 0;
    while (produced < cap) {
        uint32_t idx = pos >> 16;
        uint32_t frac = pos & 0xffffu;
        int32_t i0;
        if (rs->has_last) {
            if (idx > n || (idx == n && frac != 0)) {
                break;
            }
            i0 = (int32_t)idx - 1;
        } else if (idx >= n) {
            break;
        } else {
            i0 = (int32_t)idx;
        }
        int16_t a;
        int16_t b;
        if (i0 < 0) {
            a = rs->last;
        } else if ((size_t)i0 < n) {
            a = in[i0];
        } else {
            break;
        }
        int32_t i1 = i0 + 1;
        if (i1 < 0) {
            b = rs->last;
        } else if ((size_t)i1 < n) {
            b = in[i1];
        } else if (frac == 0) {
            b = a;
        } else {
            break;
        }
        int32_t mixed = (int32_t)a + ((((int32_t)b - (int32_t)a) * (int32_t)frac) >> 16);
        out[produced++] = (int16_t)mixed;
        pos += step;
    }
    uint32_t end_idx = rs->has_last ? (uint32_t)n : (uint32_t)(n - 1);
    uint32_t end_q16 = end_idx << 16;
    if (pos >= end_q16) {
        rs->numer = pos - end_q16;
    } else {
        rs->numer = 0;
    }
    rs->last = in[n - 1];
    rs->has_last = 1;
    return produced;
}

static void note_delta(int bytes, int64_t decode_us)
{
    int64_t now = esp_timer_get_time();
    int64_t gap_ms = 0;
    if (s_prev_delta_us != 0) {
        gap_ms = (now - s_prev_delta_us) / 1000;
        if (gap_ms > s_gap_max_ms) {
            s_gap_max_ms = gap_ms;
        }
    }
    s_prev_delta_us = now;
    if (decode_us > s_decode_max_us) {
        s_decode_max_us = decode_us;
    }
    s_delta_count++;
    if (s_vt_state == VT_RUNNING && s_vt_sent) {
        s_vt_deltas++;
        s_vt_bytes += (unsigned)(bytes > 0 ? bytes : 0);
    }
    ESP_LOGI(TAG, "audio delta %u bytes %d decode_us %lld gap_ms %lld", (unsigned)s_delta_count, bytes,
             (long long)decode_us, (long long)gap_ms);
}

static void log_playback(const char *status)
{
    audio_playback_stats_t stats;
    audio_pipeline_playback_stats(&stats);
    uint32_t high_ms = stats.high_samples * 1000u / GROKY_SAMPLE_RATE_HZ;
    uint32_t low_ms = stats.low_samples * 1000u / GROKY_SAMPLE_RATE_HZ;
    ESP_LOGI(TAG,
             "playback status %s underrun %u ring_low %ums high %ums i2s_timeouts %u i2s_fails %u "
             "i2s_tx_ovf %u loop_max_us %u fill_to_write_us %u deltas %u "
             "decode_max_us %lld gap_max_ms %lld rate %d uplink %u odd %u joins %u leftover %u",
             status != NULL ? status : "none", (unsigned)stats.underruns, (unsigned)low_ms, (unsigned)high_ms,
             (unsigned)stats.i2s_timeouts, (unsigned)stats.i2s_fails, (unsigned)stats.i2s_tx_ovf,
             (unsigned)stats.loop_max_us, (unsigned)stats.fill_to_write_us, (unsigned)s_delta_count,
             (long long)s_decode_max_us, (long long)s_gap_max_ms, s_out_rate, (unsigned)s_uplink_sent,
             (unsigned)s_pcm_carry.odd_pieces, (unsigned)s_pcm_carry.joins,
             (unsigned)s_pcm_carry.leftover_drops);
}

static bool response_allowed(void)
{
    if (s_local_responses > 0 || s_scripted) {
        return true;
    }
    groky_state_t state = state_machine_state();
    return state == GROKY_STATE_LISTENING || state == GROKY_STATE_THINKING ||
           state == GROKY_STATE_SPEAKING;
}

/* voice-responsiveness: the ring stayed full for CONVO_PLAY_WRITE_MS. Rate
 * limited: a reply longer than the ring can hit this every chunk. */
static void note_ring_full(void)
{
    static int64_t s_full_log_us;
    static uint32_t s_full_drops;
    int64_t now = esp_timer_get_time();
    s_full_drops++;
    if (now - s_full_log_us >= 2000000) {
        ESP_LOGW(TAG, "playback ring stayed full %d ms, dropped part of a delta (%u so far)",
                 CONVO_PLAY_WRITE_MS, (unsigned)s_full_drops);
        s_full_log_us = now;
    }
}

static void play_pcm(const uint8_t *data, int len)
{
    if (s_drop_audio || !s_out_pcm || data == NULL || len < 2 || s_mono_scratch == NULL ||
        s_codec_scratch == NULL) {
        if (!s_out_pcm) {
            static bool logged;
            if (!logged) {
                logged = true;
                ESP_LOGW(TAG, "drop non-pcm output");
            }
        }
        return;
    }
    len &= ~1;
    int channels = s_out_channels > 0 ? s_out_channels : 1;
    const int16_t *in = (const int16_t *)data;
    int total = len / (int)sizeof(int16_t);
    int off = 0;
    while (off < total) {
        int frames_left = (total - off) / channels;
        int max_in = VOICE_SCRATCH - 16;
        if (s_out_rate > 0 && s_out_rate < GROKY_SAMPLE_RATE_HZ) {
            max_in = (VOICE_SCRATCH - 16) * s_out_rate / GROKY_SAMPLE_RATE_HZ;
        }
        if (max_in < 1) {
            max_in = 1;
        }
        if (frames_left > max_in) {
            frames_left = max_in;
        }
        if (frames_left <= 0) {
            break;
        }
        {
            size_t copied = play_pcm_mono((const uint8_t *)(in + off),
                                          (size_t)frames_left * (size_t)channels * sizeof(int16_t), channels,
                                          s_mono_scratch, (size_t)frames_left);
            frames_left = (int)copied;
        }
        if (frames_left <= 0) {
            break;
        }
        play_jump_update(&s_play_jump, s_mono_scratch, (size_t)frames_left);
        {
            int64_t jump_now = esp_timer_get_time();
            if (s_play_jump_us == 0) {
                s_play_jump_us = jump_now;
            }
            if (jump_now - s_play_jump_us >= 1000000) {
                ESP_LOGI(TAG, "playback clip %u jump %d samples %u", (unsigned)s_play_jump.clipped,
                         s_play_jump.max_jump, (unsigned)s_play_jump.samples);
                play_jump_window_reset(&s_play_jump);
                s_play_jump_us = jump_now;
            }
        }
        off += frames_left * channels;
        s_rs.in_rate = s_out_rate;
        s_rs.out_rate = GROKY_SAMPLE_RATE_HZ;
        size_t produced = rs_process(&s_rs, s_mono_scratch, (size_t)frames_left, s_codec_scratch, VOICE_SCRATCH);
        if (produced == 0) {
            continue;
        }
        /* wake-duplex-barge: a barge-in or cancel landed while this delta
         * was being written. The rest is the interrupted reply: reopening
         * playback here played it on and posted SPEAK_START again. */
        if (s_drop_audio) {
            break;
        }
        if (!s_playback_open) {
            s_playback_open = true;
            s_rs.has_last = 0;
            s_rs.numer = 0;
            audio_pipeline_playback_begin();
        }
        if (!s_playing) {
            s_playing = true;
            event_bus_post(GROKY_EVT_SPEAK_START, 0, NULL);
        }
        /* Bounded wait for ring room. The 30 s ring takes a reply whole, so
         * it rarely waits. The write stops early when playback is flushed. */
        if (audio_pipeline_write(s_codec_scratch, produced, CONVO_PLAY_WRITE_MS) == ESP_ERR_TIMEOUT) {
            note_ring_full();
        }
        if (s_drop_audio) {
            /* Interrupted during the write: flush what got in. */
            audio_pipeline_playback_flush();
            s_playing = false;
            s_playback_open = false;
            break;
        }
    }
}

static void note_server_event(const char *name)
{
    if (name == NULL || name[0] == '\0') {
        return;
    }
    groky_state_t state = state_machine_state();
    if (state != GROKY_STATE_LISTENING && state != GROKY_STATE_THINKING) {
        return;
    }
    s_listen_events++;
    static char last[48];
    static int64_t last_us;
    int64_t now = esp_timer_get_time();
    if (strncmp(last, name, sizeof(last)) == 0 && now - last_us < 1000000) {
        return;
    }
    snprintf(last, sizeof(last), "%s", name);
    last_us = now;
    ESP_LOGI(TAG, "server event %s", name);
}

static void log_db_x10(const char *label, int x10)
{
    int neg = x10 < 0;
    int v = neg ? -x10 : x10;
    ESP_LOGI(TAG, "%s %s%d.%d", label, neg ? "-" : "", v / 10, v % 10);
}

static void log_uplink_summary(void)
{
    bool rms_ok = false;
    int rms_x10 = uplink_level_dbfs_x10(s_up_sum_sq, s_up_samples, &rms_ok);
    ESP_LOGI(TAG,
             "uplink off appends %u bytes %u commit %d response.create %d events %u peak %d speech_started %d speech_stopped %d committed %d",
             (unsigned)s_uplink_sent, (unsigned)s_uplink_bytes, s_sent_commit ? 1 : 0, s_sent_create ? 1 : 0,
             (unsigned)s_listen_events, s_up_peak, s_saw_speech_started ? 1 : 0, s_saw_speech_stopped ? 1 : 0,
             s_saw_committed ? 1 : 0);
    if (rms_ok) {
        log_db_x10("uplink rms dBFS", rms_x10);
    } else {
        ESP_LOGI(TAG, "uplink rms dBFS n/a");
    }
    log_db_x10("uplink gain dB", s_up_gain_x10);
    s_summary_due = false;
}

static void note_sent_level(const int16_t *pcm, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++) {
        int sample = pcm[i];
        int abs_sample = sample < 0 ? -sample : sample;
        if (sample == -32768) {
            abs_sample = 32768;
        }
        if (abs_sample > s_up_peak) {
            s_up_peak = abs_sample;
        }
        s_up_sum_sq += (uint64_t)((int64_t)sample * (int64_t)sample);
    }
    s_up_samples += (uint32_t)n;
    s_up_gain_x10 = uplink_gain_db_x10(&s_up_gain);
}

static void reset_uplink_meter(void)
{
    uplink_gain_reset(&s_up_gain);
    s_up_sum_sq = 0;
    s_up_samples = 0;
    s_up_peak = 0;
    s_up_gain_x10 = 0;
    s_saw_speech_started = false;
    s_saw_speech_stopped = false;
    s_saw_committed = false;
    s_agc_reset = false;
}

static bool inbound_rx_live(void)
{
    return voice_turn_rx_live(esp_timer_get_time(), s_rx_us);
}

static bool send_should_reconnect(int sent)
{
    return sent < 0 && !s_send_busy;
}

static int ws_send(const char *data, int len)
{
    int busy = 0;
    s_send_busy = false;
    while (true) {
        int sent = esp_websocket_client_send_text(s_client, data, len, pdMS_TO_TICKS(CONVO_WS_SEND_WAIT_MS));
        voice_send_t verdict = voice_turn_send_verdict(sent, esp_websocket_client_is_connected(s_client),
                                                       !s_connected || s_reconnect, busy, inbound_rx_live());
        if (verdict == VOICE_SEND_RETRY) {
            busy++;
            ESP_LOGW(TAG, "send found the socket lock busy, socket still up, retry %d of %d", busy,
                     VOICE_SEND_BUSY_TRIES_MAX - 1);
            continue;
        }
        if (voice_turn_send_busy_keeps_session(verdict)) {
            s_send_busy = true;
            ESP_LOGW(TAG, "send found the socket lock busy, inbound audio still arriving, keeping the session");
        }
        return sent;
    }
}

static int ws_send_bin(const char *data, int len)
{
    int busy = 0;
    s_send_busy = false;
    while (true) {
        int sent = esp_websocket_client_send_bin(s_client, data, len, pdMS_TO_TICKS(CONVO_WS_SEND_WAIT_MS));
        voice_send_t verdict = voice_turn_send_verdict(sent, esp_websocket_client_is_connected(s_client),
                                                       !s_connected || s_reconnect, busy, inbound_rx_live());
        if (verdict == VOICE_SEND_RETRY) {
            busy++;
            ESP_LOGW(TAG, "send found the socket lock busy, socket still up, retry %d of %d", busy,
                     VOICE_SEND_BUSY_TRIES_MAX - 1);
            continue;
        }
        if (voice_turn_send_busy_keeps_session(verdict)) {
            s_send_busy = true;
            ESP_LOGW(TAG, "send found the socket lock busy, inbound audio still arriving, keeping the session");
        }
        return sent;
    }
}

static bool send_mic_frame(const uint8_t *pcm, size_t nbytes, bool count_level)
{
    nbytes &= ~(sizeof(int16_t) - 1);
    if (nbytes < sizeof(int16_t) || s_client == NULL) {
        return false;
    }
    static int16_t tx_pcm[1024];
    static unsigned char tx_b64[2800];
    static char tx_json[3000];
    s_up_rs.in_rate = GROKY_SAMPLE_RATE_HZ;
    s_up_rs.out_rate = s_in_rate > 0 ? s_in_rate : GROKY_SAMPLE_RATE_HZ;
    size_t produced = rs_process(&s_up_rs, (const int16_t *)pcm, nbytes / sizeof(int16_t), tx_pcm,
                                 sizeof(tx_pcm) / sizeof(tx_pcm[0]));
    if (produced == 0) {
        return false;
    }
    if (s_agc_reset) {
        reset_uplink_meter();
    }
    /* Gain is uplink-only. The AFE stream used by wake and MultiNet is untouched. */
    {
        int64_t now_us = esp_timer_get_time();
        bool hold_gain = state_machine_state() == GROKY_STATE_SPEAKING || audio_pipeline_playback_busy() ||
                         now_us < s_gain_hold_until_us;
        if (audio_pipeline_playback_busy() || state_machine_state() == GROKY_STATE_SPEAKING) {
            s_gain_hold_until_us = now_us + (int64_t)BARGE_TAIL_MS * 1000;
            hold_gain = true;
        }
        if (hold_gain) {
            uplink_gain_hold(&s_up_gain, tx_pcm, produced);
        } else {
            uplink_gain_process(&s_up_gain, tx_pcm, produced);
        }
    }
    if (count_level) {
        note_sent_level(tx_pcm, produced);
    }
    size_t out_bytes = produced * sizeof(int16_t);
    size_t b64_len = 0;
    int sent;
    int n;
    if (voice_uplink_send_binary(&s_up_wire)) {
        sent = ws_send_bin((const char *)tx_pcm, (int)out_bytes);
    } else {
        if (mbedtls_base64_encode(tx_b64, sizeof(tx_b64) - 1, &b64_len, (const unsigned char *)tx_pcm, out_bytes) != 0 ||
            b64_len >= sizeof(tx_b64)) {
            ESP_LOGW(TAG, "mic base64 failed");
            return false;
        }
        tx_b64[b64_len] = '\0';
        n = voice_uplink_json_append(tx_json, sizeof(tx_json), (char *)tx_b64);
        if (n <= 0) {
            ESP_LOGW(TAG, "mic append truncated");
            return false;
        }
        sent = ws_send(tx_json, n);
    }
    if (sent < 0) {
        ESP_LOGW(TAG, "audio send failed sent %u", (unsigned)s_uplink_sent);
        if (send_should_reconnect(sent)) {
            mark_reconnect("send failed");
        }
        return false;
    }
    s_uplink_bytes += (uint32_t)out_bytes;
    return true;
}

static const char *event_response_id(const cJSON *root)
{
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(root, "response_id");
    if (!cJSON_IsString(id)) {
        const cJSON *response = cJSON_GetObjectItemCaseSensitive(root, "response");
        id = cJSON_IsObject(response) ? cJSON_GetObjectItemCaseSensitive(response, "id") : NULL;
    }
    return cJSON_IsString(id) ? id->valuestring : NULL;
}

static void note_session_error(const char *text)
{
    size_t n;
    if (text == NULL) {
        text = "";
    }
    n = strlen(text);
    if (n >= sizeof(s_session_error)) {
        n = sizeof(s_session_error) - 1;
    }
    memcpy(s_session_error, text, n);
    s_session_error[n] = '\0';
}

static void handle_event_json(const char *json, int len)
{
    cJSON *root = cJSON_ParseWithLength(json, (size_t)len);
    if (root == NULL) {
        return;
    }
    const cJSON *type = cJSON_GetObjectItemCaseSensitive(root, "type");
    if (!cJSON_IsString(type) || type->valuestring == NULL) {
        cJSON_Delete(root);
        return;
    }
    const char *name = type->valuestring;
    note_server_event(name);
    const char *resp_id = event_response_id(root);
    if (barge_echo_resp_event(&s_echo_resp, name, resp_id)) {
        if (strcmp(name, "response.done") == 0) {
            s_echo_drop = false;
            ESP_LOGI(TAG, "echo turn's response done, the reply played on");
        }
        cJSON_Delete(root);
        return;
    }
    if (strcmp(name, "response.created") == 0 && s_echo_cancel_next && s_local_responses == 0 && !s_scripted &&
        barge_echo_resp_keep(&s_echo_resp, resp_id, s_resp_live)) {
        ESP_LOGW(TAG, "response.created for an echo turn while the reply is still arriving, cancel only it");
        s_echo_cancel_next = false;
        s_echo_drop = true;
        s_barge_cancel_us = esp_timer_get_time();
        cJSON *cancel = cJSON_CreateObject();
        if (cancel != NULL) {
            cJSON_AddStringToObject(cancel, "type", "response.cancel");
            cJSON_AddStringToObject(cancel, "response_id", s_echo_resp.id);
            queue_json(cJSON_PrintUnformatted(cancel));
            cJSON_Delete(cancel);
        }
        cJSON_Delete(root);
        return;
    }

    if (strcmp(name, "session.updated") == 0 || strcmp(name, "session.created") == 0) {
        const cJSON *session = cJSON_GetObjectItemCaseSensitive(root, "session");
        apply_session_audio(session);
        log_session_offer(session);
        if (strcmp(name, "session.updated") == 0) {
            s_session_ready = true;
            if (s_ready_us == 0) {
                s_ready_us = esp_timer_get_time();
            }
            s_backoff_ms = 500;
            s_listen_now = false;
            s_session_error[0] = '\0';
            ESP_LOGI(TAG, "session ready");
            if (!s_ready_logged && s_link_attempt_us != 0) {
                voice_warm_esp_log_ready((esp_timer_get_time() - s_link_attempt_us) / 1000);
                s_ready_logged = true;
                (void)voice_warm_seq_advance(&s_connect_seq, VOICE_WARM_PHASE_READY);
            }
            if (s_voice_task != NULL) {
                xTaskNotifyGive(s_voice_task);
            }
            if (s_vt_state == VT_RUNNING) {
                ESP_LOGI(TAG, "voice test: session.updated after %lld ms",
                         (long long)((esp_timer_get_time() - s_vt_t0) / 1000));
            }
        }
    } else if (strcmp(name, "input_audio_buffer.speech_started") == 0) {
        s_audio_confirmed = true;
        s_saw_speech_started = true;
        ESP_LOGI(TAG, "speech_started");
        /* barge-stop: the uplink stays open while Groky speaks (full
         * duplex), so the server's VAD hears the person over the reply
         * too. The wake task weighs it against what the device heard
         * (barge_server_speech): with no matching speech on the device it
         * is Groky's own echo, and the turn it starts is not answered. */
        if (s_speak_duplex && state_machine_state() == GROKY_STATE_SPEAKING) {
            s_echo_turn = true;
            s_echo_turn_us = esp_timer_get_time();
            atomic_fetch_add(&s_server_speech_seq, 1);
            ESP_LOGI(TAG, "speech_started over the reply");
        } else if (!s_user_noted && esp_timer_get_time() < s_echo_listen_until_us) {
            s_echo_turn = true;
            s_echo_turn_us = esp_timer_get_time();
            ESP_LOGI(TAG, "speech_started in the echo listen window");
        }
        /* voice-responsiveness: more said while it works continues the turn. */
        if (state_machine_followup()) {
            wake_hist_followup_speech();
        }
        if (convo_may_continue(s_uplink_on && state_machine_state() == GROKY_STATE_THINKING, s_playing,
                               voice_client_tool_reply_owed())) {
            wake_hist_add(WAKE_HIST_OTHER, NULL, 0, 0, 0, 0);
            event_bus_post(GROKY_EVT_CONTINUE, 0, NULL);
        }
    } else if (strcmp(name, "input_audio_buffer.committed") == 0) {
        s_audio_confirmed = true;
        s_saw_committed = true;
        ESP_LOGI(TAG, "input_audio_buffer.committed");
        /* barge-stop: Groky's own echo made this turn. */
        if (s_echo_turn) {
            s_echo_turn = false;
            if (esp_timer_get_time() - s_echo_turn_us < ECHO_TURN_MAX_US) {
                s_echo_cancel_next = true;
                ESP_LOGW(TAG, "committed turn was Groky's own voice, its response is cancelled");
            }
        }
        grokbot_question_commit();
        /* server_vad creates the response itself. A client response.create
         * here collides with it. The harness showed that for both server_vad
         * and turn_detection null. */
        if (voice_turn_send_response_create(true, s_response_sent, false)) {
            s_response_sent = true;
            s_sent_create = true;
            queue_response_create();
        }
    } else if (strcmp(name, "input_audio_buffer.speech_stopped") == 0) {
        s_saw_speech_stopped = true;
        ESP_LOGI(TAG, "speech_stopped uplink_frames %u", (unsigned)s_uplink_sent);
        s_server_closed = true;
        if (state_machine_state() == GROKY_STATE_LISTENING) {
            event_bus_post(GROKY_EVT_THINK, 0, NULL);
        }
    } else if (strcmp(name, "response.created") == 0) {
        s_tool_reply_due = false;
        s_reply_item[0] = '\0';
        s_delta_count = 0;
        s_decode_max_us = 0;
        s_gap_max_ms = 0;
        s_prev_delta_us = 0;
        if (!response_allowed()) {
            ESP_LOGW(TAG, "response.created while idle, cancel");
            s_drop_audio = true;
            queue_typed("response.cancel");
        } else if (!voice_turn_may_create_response(s_audio_confirmed, s_local_responses > 0 || s_scripted)) {
            ESP_LOGW(TAG, "response.created without committed audio, cancel");
            s_drop_audio = true;
            queue_typed("response.cancel");
        } else if (s_echo_cancel_next && s_local_responses == 0 && !s_scripted) {
            /* barge-stop: the turn was Groky's own voice (speech_started
             * over the reply that the device never heard as the person).
             * Its answer is dropped; what is left of the reply plays on. */
            ESP_LOGW(TAG, "response.created for an echo turn, cancel");
            s_echo_cancel_next = false;
            s_echo_drop = true;
            s_drop_audio = true;
            s_barge_cancel_us = esp_timer_get_time();
            queue_typed("response.cancel");
        } else if (s_q_cancel_next && s_local_responses == 0 && !s_scripted) {
            ESP_LOGI(TAG, "response.created for a reply to Grok Bot's question, cancel");
            s_q_cancel_next = false;
            s_echo_drop = true;
            s_drop_audio = true;
            s_barge_cancel_us = esp_timer_get_time();
            queue_typed("response.cancel");
        } else {
            s_echo_drop = false;
            if (s_handoff_ack && s_scripted) {
                s_handoff_ack_started = true;
            }
            if (s_local_responses > 0) {
                s_local_responses--;
            }
            s_drop_audio = false;
            if (!s_playback_open) {
                s_playback_open = true;
                s_rs.has_last = 0;
                s_rs.numer = 0;
                audio_pipeline_playback_begin();
            }
            s_response_sent = true;
            ws_pcm_carry_reset(&s_pcm_carry);
            ESP_LOGI(TAG, "response.created");
            s_resp_live = true;
            atomic_store(&s_reply_streaming, true);
        }
    } else if (strcmp(name, "response.output_item.added") == 0) {
        /* barge-stop: the reply's assistant message, so a barge-in can
         * truncate it to what the person heard. */
        const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, "item");
        const cJSON *id = cJSON_IsObject(item) ? cJSON_GetObjectItemCaseSensitive(item, "id") : NULL;
        const cJSON *kind = cJSON_IsObject(item) ? cJSON_GetObjectItemCaseSensitive(item, "type") : NULL;
        bool message = !cJSON_IsString(kind) || kind->valuestring == NULL ||
                       strcmp(kind->valuestring, "message") == 0;
        if (!s_drop_audio && message && cJSON_IsString(id) && id->valuestring != NULL &&
            strlen(id->valuestring) < sizeof(s_reply_item)) {
            snprintf(s_reply_item, sizeof(s_reply_item), "%s", id->valuestring);
        }
    } else if (strcmp(name, "conversation.item.added") == 0 ||
               strcmp(name, "conversation.item.created") == 0) {
        const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, "item");
        const cJSON *role = cJSON_IsObject(item) ? cJSON_GetObjectItemCaseSensitive(item, "role")
                                                 : cJSON_GetObjectItemCaseSensitive(root, "role");
        if (cJSON_IsString(role) && role->valuestring != NULL && strcmp(role->valuestring, "user") == 0) {
            ESP_LOGI(TAG, "conversation.item.added role=user");
        }
    } else if (strcmp(name, "conversation.item.input_audio_transcription.completed") == 0 ||
               strcmp(name, "conversation.item.input_audio_transcription.updated") == 0) {
        const cJSON *text = cJSON_GetObjectItemCaseSensitive(root, "transcript");
        if (!cJSON_IsString(text)) {
            text = cJSON_GetObjectItemCaseSensitive(root, "text");
        }
        if (cJSON_IsString(text) && text->valuestring != NULL) {
            snprintf(s_user_caption, sizeof(s_user_caption), "%s", text->valuestring);
            bool final = strstr(name, "completed") != NULL;
            if (final) {
                ESP_LOGI(TAG, "user transcript: %s", s_user_caption);
                bool question_reply = grokbot_user_said(s_user_caption);
#ifdef CONFIG_GROKY_CONVERSATION_MODE
                /* An echo turn (Groky's own voice, being dropped) is not
                 * the person saying "thanks". */
                if (!question_reply && voice_turn_is_end_phrase(s_user_caption) && !s_echo_cancel_next &&
                    !s_echo_drop) {
                    ESP_LOGI(TAG, "end phrase");
                    if (s_drop_audio) {
                        ESP_LOGI(TAG, "stop phrase after barge-in");
                    }
                    event_bus_post(GROKY_EVT_FOLLOWUP_END, 0, "end phrase");
                }
#endif
            }
        }
    } else if (strcmp(name, "response.output_audio_transcript.delta") == 0) {
        const cJSON *delta = cJSON_GetObjectItemCaseSensitive(root, "delta");
        if (!cJSON_IsString(delta)) {
            delta = cJSON_GetObjectItemCaseSensitive(root, "transcript");
        }
        if (cJSON_IsString(delta) && delta->valuestring != NULL) {
            const char *piece = delta->valuestring;
            if (strncmp(piece, s_groky_caption, strlen(s_groky_caption)) == 0) {
                snprintf(s_groky_caption, sizeof(s_groky_caption), "%s", piece);
            } else {
                size_t used = strlen(s_groky_caption);
                snprintf(s_groky_caption + used, sizeof(s_groky_caption) - used, "%s", piece);
            }
        }
    } else if (strcmp(name, "response.output_audio_transcript.done") == 0) {
        const cJSON *text = cJSON_GetObjectItemCaseSensitive(root, "transcript");
        if (cJSON_IsString(text) && text->valuestring != NULL && text->valuestring[0] != '\0') {
            snprintf(s_groky_caption, sizeof(s_groky_caption), "%s", text->valuestring);
        }
        if (!s_update_on_air && !s_drop_audio) {
            grokbot_turn_log(false, s_groky_caption);
        }
        if (s_groky_caption[0] != '\0') {
            ESP_LOGI(TAG, "response transcript: %s", s_groky_caption);
        }
        s_groky_caption[0] = '\0';
    } else if (strcmp(name, "response.output_audio.delta") == 0 ||
               strcmp(name, "response.audio.delta") == 0) {
        const cJSON *delta = cJSON_GetObjectItemCaseSensitive(root, "delta");
        if (!cJSON_IsString(delta)) {
            delta = cJSON_GetObjectItemCaseSensitive(root, "audio");
        }
        if (!s_transport_binary && !s_drop_audio && cJSON_IsString(delta) && delta->valuestring != NULL) {
            int64_t t0 = esp_timer_get_time();
            size_t in_len = strlen(delta->valuestring);
            size_t out_cap = (in_len / 4) * 3 + 4;
            uint8_t *pcm = malloc(out_cap);
            if (pcm != NULL) {
                size_t out_len = 0;
                int rc = mbedtls_base64_decode(pcm, out_cap, &out_len,
                                                (const unsigned char *)delta->valuestring, in_len);
                if (rc == 0 && (out_len % 2) == 0) {
                    play_pcm(pcm, (int)out_len);
                }
                free(pcm);
            }
            note_delta((int)in_len, esp_timer_get_time() - t0);
        }
    } else if (strcmp(name, "response.done") == 0 ||
               strcmp(name, "response.output_audio.done") == 0) {
        const char *status = "audio";
        if (strcmp(name, "response.done") == 0) {
            status = "none";
            const cJSON *response = cJSON_GetObjectItemCaseSensitive(root, "response");
            if (cJSON_IsObject(response)) {
                const cJSON *st = cJSON_GetObjectItemCaseSensitive(response, "status");
                if (cJSON_IsString(st) && st->valuestring != NULL && st->valuestring[0] != '\0') {
                    status = st->valuestring;
                }
            }
        }
        if (strcmp(name, "response.output_audio.done") == 0) {
            atomic_store(&s_reply_streaming, false);
            audio_pipeline_playback_release();
        }
        if (strcmp(name, "response.done") == 0) {
            s_resp_live = false;
            atomic_store(&s_reply_streaming, false);
            s_scripted = false;
            log_playback(status);
            audio_pipeline_log_prof();
            if (s_vt_state == VT_RUNNING && s_vt_sent && !s_vt_done) {
                s_vt_done = true;
                ESP_LOGI(TAG, "voice test: response.done %s, %u audio deltas, %u bytes", status != NULL ? status : "?",
                         s_vt_deltas, s_vt_bytes);
            }
            audio_pipeline_playback_release();
            s_playback_open = false;
            if (s_drop_audio && !s_playing) {
                s_drop_audio = false;
                if (s_echo_drop) {
                    /* barge-stop: an echo turn's answer was dropped. The
                     * reply still in the ring is not ours to flush. */
                    s_echo_drop = false;
                    if (state_machine_state() == GROKY_STATE_THINKING) {
                        event_bus_post(GROKY_EVT_SPEAK_END, 0, NULL);
                    }
                } else {
                    audio_pipeline_playback_flush();
                }
            } else {
                s_playing = false;
                s_drop_audio = false;
                if (s_awaiting_answer && s_answer_playing) {
                    s_awaiting_answer = false;
                    s_answer_playing = false;
                }
                event_bus_post(GROKY_EVT_SPEAK_END, 0, NULL);
            }
            /* still-working: after the check above, so an update's own
             * response.done never ends the wait for the answer. */
            still_working_response_done();
            grokbot_response_done();
            if (handoff_ack_clears_on_done(s_handoff_ack_started)) {
                clear_handoff_ack();
            }
        }
    } else if (strcmp(name, "response.function_call_arguments.done") == 0) {
        const cJSON *call_id = cJSON_GetObjectItemCaseSensitive(root, "call_id");
        const cJSON *fn = cJSON_GetObjectItemCaseSensitive(root, "name");
        const cJSON *raw_args = cJSON_GetObjectItemCaseSensitive(root, "arguments");
        cJSON *args = NULL;
        if (cJSON_IsString(raw_args) && raw_args->valuestring != NULL) {
            args = cJSON_Parse(raw_args->valuestring);
        } else if (cJSON_IsObject(raw_args)) {
            args = cJSON_Duplicate(raw_args, true);
        }
        if (cJSON_IsString(call_id) && call_id->valuestring != NULL &&
            cJSON_IsString(fn) && fn->valuestring != NULL) {
            handle_tool(fn->valuestring, call_id->valuestring, args);
        }
        cJSON_Delete(args);
    } else if (strcmp(name, "error") == 0) {
        if (s_barge_errors_at != s_barge_cancel_us) {
            s_barge_errors_at = s_barge_cancel_us;
            s_barge_errors = 0;
        }
        if (s_barge_cancel_us != 0 && esp_timer_get_time() - s_barge_cancel_us < 1500000 &&
            s_barge_errors < BARGE_CANCEL_ERRORS_MAX) {
            /* The reply ended before our cancel landed, or the server had
             * already stopped it on its own VAD: the cancel and the
             * truncate can both come back as errors (barge-stop). Not a
             * socket fault. */
            s_barge_errors++;
            ESP_LOGW(TAG, "error right after barge-in cancel, ignored");
            cJSON_Delete(root);
            return;
        }
        if (s_vad_tuned && !s_session_ready) {
            /* session.update with the silence window was refused. */
            s_vad_tune_fail++;
            ESP_LOGW(TAG, "server_vad silence window rejected, next session uses the default");
        }
        if (!s_session_ready && voice_uplink_send_binary(&s_up_wire)) {
            char *raw_err = cJSON_PrintUnformatted(root);
            bool reject = raw_err == NULL || voice_uplink_error_rejects_binary(raw_err) ||
                          strstr(raw_err, "session.update") != NULL;
            if (raw_err != NULL) {
                cJSON_free(raw_err);
            }
            if (reject && voice_uplink_on_reject(&s_up_wire)) {
                s_in_binary = false;
                ESP_LOGW(TAG, "binary input rejected, next session uses json appends");
            }
        }
        char *raw = cJSON_PrintUnformatted(root);
        if (raw != NULL) {
            for (char *p = raw; *p != '\0'; p++) {
                if (strncasecmp(p, "bearer ", 7) == 0) {
                    char *v = p + 7;
                    while (*v != '\0' && *v != '"' && *v != ' ' && *v != ',' && *v != '}') {
                        *v++ = '*';
                    }
                }
            }
            if (state_machine_state() == GROKY_STATE_LISTENING || s_commit_sent) {
                ESP_LOGE(TAG, "listening error raw: %.400s", raw);
            } else {
                ESP_LOGE(TAG, "server error raw: %.400s", raw);
            }
            {
                const cJSON *err = cJSON_GetObjectItemCaseSensitive(root, "error");
                const cJSON *msg = cJSON_IsObject(err) ? cJSON_GetObjectItemCaseSensitive(err, "message") : NULL;
                if (cJSON_IsString(msg) && msg->valuestring != NULL && msg->valuestring[0] != '\0') {
                    note_session_error(msg->valuestring);
                } else {
                    note_session_error(raw);
                }
            }
            cJSON_free(raw);
        }
        if (voice_turn_commit_failed(s_commit_sent, s_audio_confirmed)) {
            s_commit_sent = false;
            s_drop_audio = true;
            event_bus_post(GROKY_EVT_MISS, 0, "empty commit");
        } else {
            mark_reconnect("server error");
            if (state_machine_state() != GROKY_STATE_IDLE) {
                event_bus_post(GROKY_EVT_ERROR, 0, "voice");
            }
        }
    }
    cJSON_Delete(root);
}

static void clear_reply_owed(void);

/* voice-responsiveness: socket loss finishes the reply */
/* The realtime socket is gone: closed, errored (a missed pong), or torn
 * down for a reconnect (a failed send, the ready deadline). A reply that
 * was streaming gets no response.done, and nothing else ended it: the ring
 * was never released, so playback sat waiting for more, Groky stayed
 * SPEAKING (up to its 60 s deadline) and the face kept working while the
 * speaker had gone quiet. Release what arrived so it plays out, and finish
 * the reply the normal way. A tool reply cannot come on a new session; a
 * pending Grok Bot answer still can (it comes through /speak). Idempotent. */
static void drop_reply_on_socket_loss(const char *why)
{
    bool active = s_resp_live || s_playing || s_playback_open;
    atomic_store(&s_reply_streaming, false);
    s_resp_live = false;
    s_drop_audio = false;
    s_scripted = false;
    if (s_playback_open) {
        audio_pipeline_playback_release();
    }
    s_playback_open = false;
    s_playing = false;
    if (s_awaiting_answer && s_answer_playing) {
        /* The answer itself was cut off: it is over. */
        s_awaiting_answer = false;
        s_answer_playing = false;
    }
    clear_reply_owed();
    if (active) {
        ESP_LOGW(TAG, "reply cut off by socket loss (%s), finishing it", why != NULL ? why : "closed");
        face_dots_post(FACE_DOTS_EV_RESPONSE_DONE);
        face_dots_post(FACE_DOTS_EV_AUDIO_END);
        event_bus_post(GROKY_EVT_SPEAK_END, 0, NULL);
    }
}

/* voice-responsiveness: keep talking while it works */
/* A /speak line (Grok Bot answer, notification) that arrived while the
 * person was talking or a reply was in progress. PSRAM, two slots: it goes
 * out from voice_task once convo_defer_spoken() says the way is clear. */
#define DEFER_SLOTS 2
static char *s_defer[DEFER_SLOTS];
static portMUX_TYPE s_defer_mux = portMUX_INITIALIZER_UNLOCKED;

static bool spoken_must_wait(void)
{
    groky_state_t state = state_machine_state();
    bool user_speaking = state == GROKY_STATE_LISTENING && s_audio_confirmed;
    bool speaking = state == GROKY_STATE_SPEAKING || audio_pipeline_playback_busy();
    return convo_defer_spoken(user_speaking, state == GROKY_STATE_THINKING, speaking, s_resp_live) ||
           handoff_ack_holds_answer(s_handoff_ack, s_handoff_ack_started, s_playing && s_handoff_ack);
}

/* True when the line was kept for later. */
static bool defer_spoken(const char *text)
{
    if (!spoken_must_wait()) {
        return false;
    }
    size_t n = strnlen(text, ASK_TEXT_MAX - 1);
    char *copy = heap_caps_malloc(n + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (copy == NULL) {
        return false;
    }
    memcpy(copy, text, n);
    copy[n] = '\0';
    char *dropped = NULL;
    portENTER_CRITICAL(&s_defer_mux);
    if (s_defer[DEFER_SLOTS - 1] != NULL) {
        dropped = s_defer[0];
        for (int i = 1; i < DEFER_SLOTS; i++) {
            s_defer[i - 1] = s_defer[i];
        }
        s_defer[DEFER_SLOTS - 1] = NULL;
    }
    for (int i = 0; i < DEFER_SLOTS; i++) {
        if (s_defer[i] == NULL) {
            s_defer[i] = copy;
            break;
        }
    }
    portEXIT_CRITICAL(&s_defer_mux);
    if (dropped != NULL) {
        ESP_LOGW(TAG, "two /speak lines already waiting, oldest dropped");
        free(dropped);
    }
    ESP_LOGI(TAG, "/speak line waits for the turn to finish");
    return true;
}

/* voice_task, every pass: send one waiting /speak line when clear. */
static void deliver_deferred_spoken(void)
{
    if (s_defer[0] == NULL || spoken_must_wait()) {
        return;
    }
    portENTER_CRITICAL(&s_defer_mux);
    char *text = s_defer[0];
    for (int i = 1; i < DEFER_SLOTS; i++) {
        s_defer[i - 1] = s_defer[i];
    }
    s_defer[DEFER_SLOTS - 1] = NULL;
    portEXIT_CRITICAL(&s_defer_mux);
    if (text != NULL) {
        ESP_LOGI(TAG, "waiting /speak line goes out");
        queue_text_turn(text);
        free(text);
    }
}

/* still-working -------------------------------------------------------- */

/* post_tool, right after an ask was accepted (s_await_since_us set): the
 * update schedule starts over for this ask. */
static void still_working_ask_accepted(void)
{
    if (s_sw_mu == NULL) {
        return;
    }
    xSemaphoreTake(s_sw_mu, portMAX_DELAY);
    still_working_arm(&s_sw, s_await_since_us);
    xSemaphoreGive(s_sw_mu);
}

/* The update's response is over: a real answer that came meanwhile now
 * counts as playing, exactly as voice_client_submit_text would have marked
 * it. Caller holds s_sw_mu. */
static void still_working_end_update_locked(void)
{
    s_update_on_air = false;
    if (s_answer_held) {
        s_answer_held = false;
        s_awaiting_answer = true;
        s_answer_playing = true;
        ESP_LOGI(TAG, "still-working: update done, the answer comes next");
    }
}

/* Websocket task, every response.done. Nothing else was live or queued when
 * an update was queued, so the first response.done after it is its own. */
static void still_working_response_done(void)
{
    if (s_sw_mu == NULL) {
        return;
    }
    xSemaphoreTake(s_sw_mu, portMAX_DELAY);
    if (s_update_on_air) {
        still_working_end_update_locked();
    }
    xSemaphoreGive(s_sw_mu);
}

/* voice_task, after the session ended: an update on air will get no
 * response.done. */
static void still_working_session_end(void)
{
    if (s_sw_mu == NULL) {
        return;
    }
    xSemaphoreTake(s_sw_mu, portMAX_DELAY);
    if (s_update_on_air) {
        still_working_end_update_locked();
    }
    xSemaphoreGive(s_sw_mu);
}

/* voice_client_submit_text, for a GROKY_SAY: line: the real answer (or a
 * notification) arrived, so no further updates for this ask. True when an
 * update is on air: the caller does not mark the answer playing now; the
 * mark is held for the update's response.done. */
static bool still_working_answer_arrived(void)
{
    if (s_sw_mu == NULL) {
        return false;
    }
    xSemaphoreTake(s_sw_mu, portMAX_DELAY);
    still_working_cancel(&s_sw);
    bool held = s_update_on_air;
    if (held && s_awaiting_answer) {
        s_answer_held = true;
    }
    xSemaphoreGive(s_sw_mu);
    return held;
}

/* voice_task, every pass while the session is ready, before the outbound
 * queue drains. An update is said only when nothing else is going on: the
 * person talking, thinking, a reply or playback, a tool reply owed, a
 * waiting /speak line or anything queued holds it, and a slot not clear
 * within STILL_WORKING_GRACE_MS is skipped (still_working_due). It goes
 * straight to queue_text_turn: no deferral, no face or bot-look change, no
 * s_answer_playing. With the session closed (connect-on-wake) there is no
 * tick and the update is skipped: a connect just for a filler line would
 * mint a token and land late. The answer wait keeps the session open
 * (voice_client_reply_owed), so this is only after a lost socket. */
static void still_working_tick(void)
{
    if (s_sw_mu == NULL) {
        return;
    }
    xSemaphoreTake(s_sw_mu, portMAX_DELAY);
    if (!s_sw.armed) {
        xSemaphoreGive(s_sw_mu);
        return;
    }
    groky_state_t state = state_machine_state();
    still_working_in_t in = {
        .awaiting = voice_client_awaiting_answer(),
        .answer_in = s_answer_playing || s_answer_held,
        .session_ready = s_session_ready && s_client != NULL,
        .person_talking = state == GROKY_STATE_LISTENING && s_audio_confirmed,
        .reply_busy = spoken_must_wait() || s_update_on_air || s_resp_live || s_playing || s_playback_open ||
                      s_scripted || s_local_responses > 0 || atomic_load(&s_reply_streaming) ||
                      voice_client_tool_reply_owed() || s_vt_state == VT_RUNNING || s_handoff_ack,
        .spoken_waiting = s_defer[0] != NULL,
        .outbound_waiting = s_out != NULL && uxQueueMessagesWaiting(s_out) > 0,
    };
    const char *line = still_working_due(&s_sw, esp_timer_get_time(), &in);
    if (line != NULL) {
        s_update_on_air = true;
        ESP_LOGI(TAG, "still-working: update %d of %d", s_sw.next, STILL_WORKING_MAX);
        queue_text_turn(line);
    }
    xSemaphoreGive(s_sw_mu);
}

static void gb_wait_free_at(int i)
{
    free(s_gb_wait[i]);
    for (int k = i + 1; k < GB_WAIT_SLOTS; k++) {
        s_gb_wait[k - 1] = s_gb_wait[k];
        s_gb_wait_kind[k - 1] = s_gb_wait_kind[k];
    }
    s_gb_wait[GB_WAIT_SLOTS - 1] = NULL;
    s_gb_wait_kind[GB_WAIT_SLOTS - 1] = GB_WAIT_EMPTY;
}

static void gb_wait_drop(gb_wait_kind_t kind)
{
    for (int i = GB_WAIT_SLOTS - 1; i >= 0; i--) {
        if (s_gb_wait[i] != NULL && s_gb_wait_kind[i] == kind) {
            gb_wait_free_at(i);
        }
    }
}

static bool gb_wait_put(const char *line, gb_wait_kind_t kind)
{
    int pick = gb_wait_pick(s_gb_wait_kind, kind);
    if (pick == GB_WAIT_REFUSE) {
        return false;
    }
    size_t n = strnlen(line, ASK_TEXT_MAX - 1);
    char *copy = heap_caps_malloc(n + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (copy == NULL) {
        return false;
    }
    memcpy(copy, line, n);
    copy[n] = '\0';
    if (pick >= 0) {
        gb_wait_free_at(pick);
    }
    for (int i = 0; i < GB_WAIT_SLOTS; i++) {
        if (s_gb_wait[i] == NULL) {
            s_gb_wait[i] = copy;
            s_gb_wait_kind[i] = kind;
            return true;
        }
    }
    free(copy);
    return false;
}

static bool gb_line_must_wait(void)
{
    return !s_session_ready || s_client == NULL || spoken_must_wait() || s_update_on_air || s_resp_live ||
           s_playing || s_playback_open || s_scripted || s_local_responses > 0 || atomic_load(&s_reply_streaming) ||
           voice_client_tool_reply_owed() || s_defer[0] != NULL || s_vt_state == VT_RUNNING ||
           (s_out != NULL && uxQueueMessagesWaiting(s_out) > 0);
}

static bool voice_ready_for_lines(void)
{
    return s_out != NULL && s_sw_mu != NULL && local_mode_voice_route_now(NULL) == LOCAL_ROUTE_DIRECT;
}

int voice_client_submit_progress(const char *line, const char **why)
{
    if (why != NULL) {
        *why = "queued";
    }
    if (line == NULL || line[0] == '\0' || !voice_ready_for_lines()) {
        return -1;
    }
    xSemaphoreTake(s_sw_mu, portMAX_DELAY);
    gb_progress_act_t act = gb_progress_decide(&s_gb_progress, voice_client_awaiting_answer(),
                                               s_answer_playing || s_answer_held || gb_question_active(&s_gb_q),
                                               s_await_since_us);
    bool kept = act == GB_PROGRESS_SPEAK && gb_wait_put(line, GB_WAIT_PROGRESS);
    xSemaphoreGive(s_sw_mu);
    if (!kept) {
        const char *w = act == GB_PROGRESS_SPEAK ? "busy" : gb_progress_why(act);
        if (why != NULL) {
            *why = w;
        }
        ESP_LOGI(TAG, "grokbot progress line not spoken: %s", w);
        return 1;
    }
    ESP_LOGI(TAG, "grokbot progress line waits for a clear moment");
    voice_client_link_demand("speak");
    return 0;
}

int voice_client_submit_question(const char *line, const char *request_id, const char **why)
{
    if (why != NULL) {
        *why = "queued";
    }
    if (line == NULL || line[0] == '\0' || !voice_ready_for_lines()) {
        return -1;
    }
    if (!gb_rid_ok(request_id)) {
        if (why != NULL) {
            *why = "request_id";
        }
        return 2;
    }
    int64_t now_us = esp_timer_get_time();
    xSemaphoreTake(s_sw_mu, portMAX_DELAY);
    gb_q_begin_t begun = gb_question_begin(&s_gb_q, request_id, now_us);
    bool kept = false;
    if (begun == GB_Q_OK) {
        still_working_cancel(&s_sw);
        gb_wait_drop(GB_WAIT_PROGRESS);
        gb_wait_drop(GB_WAIT_QUESTION);
        s_q_cancel_next = false;
        kept = gb_wait_put(line, GB_WAIT_QUESTION);
        if (kept) {
            s_awaiting_answer = true;
            s_answer_playing = false;
            s_await_since_us = now_us;
        } else {
            gb_question_cancel(&s_gb_q);
        }
    }
    int asked = s_gb_q.asked;
    xSemaphoreGive(s_sw_mu);
    if (begun == GB_Q_LIMIT || !kept) {
        if (why != NULL) {
            *why = "question_limit";
        }
        ESP_LOGW(TAG, "grokbot question %s: spoken as an answer", begun == GB_Q_LIMIT ? "over the limit" : "not kept");
        return voice_client_submit_text(line) == ESP_OK ? 1 : -1;
    }
    ESP_LOGI(TAG, "grokbot question %d of %d: Groky listens for the reply after it", asked, GB_QUESTION_MAX);
    voice_client_link_demand("speak");
    return 0;
}

static void grokbot_answer_arrived(const char *text)
{
    if (s_sw_mu == NULL || text == NULL || strncmp(text, "GROKY_SAY:", 10) != 0) {
        return;
    }
    xSemaphoreTake(s_sw_mu, portMAX_DELAY);
    gb_wait_drop(GB_WAIT_PROGRESS);
    gb_wait_drop(GB_WAIT_QUESTION);
    if (gb_question_active(&s_gb_q)) {
        ESP_LOGI(TAG, "grokbot answer arrived: the open question is closed");
        gb_question_cancel(&s_gb_q);
    }
    s_q_on_air = false;
    s_q_cancel_next = false;
    xSemaphoreGive(s_sw_mu);
}

static void grokbot_response_done(void)
{
    if (s_sw_mu == NULL) {
        return;
    }
    xSemaphoreTake(s_sw_mu, portMAX_DELAY);
    if (s_q_on_air) {
        s_q_on_air = false;
        gb_question_spoken(&s_gb_q, esp_timer_get_time());
        ESP_LOGI(TAG, "grokbot question spoken, listening for the reply");
    }
    xSemaphoreGive(s_sw_mu);
}

static void grokbot_question_commit(void)
{
    if (s_sw_mu == NULL || s_echo_cancel_next) {
        return;
    }
    int64_t now_us = esp_timer_get_time();
    xSemaphoreTake(s_sw_mu, portMAX_DELAY);
    if (s_q_on_air && s_gb_q.phase == GB_Q_ASKING) {
        gb_question_spoken(&s_gb_q, now_us);
    }
    if (gb_question_commit(&s_gb_q, now_us)) {
        s_q_cancel_next = true;
        s_awaiting_answer = true;
        s_answer_playing = false;
        s_await_since_us = now_us;
        ESP_LOGI(TAG, "grokbot question: the reply is captured for Grok Bot");
    }
    xSemaphoreGive(s_sw_mu);
}

static void grokbot_turn_log(bool user, const char *text)
{
    if (s_turns == NULL || s_turns_mu == NULL || text == NULL) {
        return;
    }
    xSemaphoreTake(s_turns_mu, portMAX_DELAY);
    gb_turn_log_add(s_turns, user, text);
    xSemaphoreGive(s_turns_mu);
}

static bool grokbot_user_said(const char *text)
{
    gb_heard_t heard = GB_HEARD_NONE;
    char rid[GB_RID_MAX] = "";
    int64_t now_us = esp_timer_get_time();
    if (s_sw_mu != NULL) {
        xSemaphoreTake(s_sw_mu, portMAX_DELAY);
        heard = gb_question_heard(&s_gb_q, text);
        if (heard == GB_HEARD_REPLY) {
            snprintf(rid, sizeof(rid), "%s", s_gb_q.rid);
            s_awaiting_answer = true;
            s_answer_playing = false;
            s_await_since_us = now_us;
        }
        xSemaphoreGive(s_sw_mu);
    }
    if (heard == GB_HEARD_REPLY || (!s_echo_cancel_next && !s_echo_drop)) {
        grokbot_turn_log(true, text);
    }
    if (heard == GB_HEARD_REPLY) {
        still_working_ask_accepted();
        esp_err_t err = local_mode_grokbot_followup(rid, text, NULL);
        ESP_LOGI(TAG, "grokbot question: reply goes to Grok Bot (%s)", esp_err_to_name(err));
        if (err != ESP_OK) {
            voice_client_followup_posted(-2);
        }
    } else if (heard == GB_HEARD_EMPTY) {
        ESP_LOGI(TAG, "grokbot question: empty reply, still listening");
    }
    return heard != GB_HEARD_NONE;
}

void voice_client_followup_posted(int status)
{
    if (status >= 200 && status < 300) {
        return;
    }
    ESP_LOGW(TAG, "grokbot follow-up reply not taken (status %d)", status);
    if (s_sw_mu != NULL) {
        xSemaphoreTake(s_sw_mu, portMAX_DELAY);
        still_working_cancel(&s_sw);
        if (!s_answer_playing && !s_answer_held) {
            s_awaiting_answer = false;
        }
        xSemaphoreGive(s_sw_mu);
    }
    (void)voice_client_submit_text(VOICE_PERSONA_FOLLOWUP_FAILED);
}

void voice_client_turn_context(char *transcript, size_t tcap, char *history, size_t hcap)
{
    if (transcript != NULL && tcap > 0) {
        transcript[0] = '\0';
    }
    if (history != NULL && hcap > 0) {
        history[0] = '\0';
    }
    if (s_turns == NULL || s_turns_mu == NULL) {
        return;
    }
    xSemaphoreTake(s_turns_mu, portMAX_DELAY);
    if (transcript != NULL && tcap > 0) {
        snprintf(transcript, tcap, "%s", gb_turn_log_last_user(s_turns));
    }
    if (history != NULL && hcap > 0) {
        (void)gb_turn_log_json(s_turns, GB_TURN_SLOTS, history, hcap);
    }
    xSemaphoreGive(s_turns_mu);
}

bool voice_client_conversation_active(void)
{
    bool waiting = s_defer[0] != NULL || s_gb_wait[0] != NULL || gb_question_active(&s_gb_q);
    return state_machine_state() != GROKY_STATE_IDLE || voice_client_reply_owed() || s_resp_live || s_playing ||
           s_playback_open || atomic_load(&s_reply_streaming) || audio_pipeline_playback_busy() || waiting;
}

static void grokbot_turn_tick(void)
{
    if (s_sw_mu == NULL) {
        return;
    }
    int64_t now_us = esp_timer_get_time();
    char rid[GB_RID_MAX] = "";
    bool expired = false;
    xSemaphoreTake(s_sw_mu, portMAX_DELAY);
    if (s_q_on_air && !s_session_ready) {
        s_q_on_air = false;
        gb_question_spoken(&s_gb_q, now_us);
    }
    if (gb_question_expired(&s_gb_q, now_us)) {
        expired = true;
        snprintf(rid, sizeof(rid), "%s", s_gb_q.rid);
        gb_wait_drop(GB_WAIT_QUESTION);
        s_q_cancel_next = false;
        if (!s_answer_playing && !s_answer_held) {
            s_awaiting_answer = false;
        }
    }
    if (s_gb_wait[0] != NULL && !gb_line_must_wait()) {
        gb_wait_kind_t kind = s_gb_wait_kind[0];
        bool stale = kind == GB_WAIT_PROGRESS &&
                     (s_answer_playing || s_answer_held || !voice_client_awaiting_answer());
        if (stale) {
            ESP_LOGI(TAG, "grokbot progress line dropped: the wait is over");
        } else {
            s_update_on_air = true;
            s_q_on_air = kind == GB_WAIT_QUESTION;
            ESP_LOGI(TAG, "grokbot %s line goes out", kind == GB_WAIT_QUESTION ? "question" : "progress");
            queue_text_turn(s_gb_wait[0]);
        }
        gb_wait_free_at(0);
    }
    xSemaphoreGive(s_sw_mu);
    if (expired) {
        ESP_LOGI(TAG, "grokbot question: no reply in time");
        (void)local_mode_grokbot_followup(rid, "", "no_reply");
    }
}

bool voice_client_tool_reply_owed(void)
{
    bool tools = atomic_load(&s_tools_open) > 0 || s_tool_reply_due;
    if (tools && esp_timer_get_time() - s_tool_since_us > (int64_t)CONVO_TOOL_REPLY_MAX_MS * 1000) {
        return false;
    }
    return tools;
}

/* The person spoke again while Groky was thinking (server
 * speech_started, convo_may_continue). The response that has not spoken
 * yet is cancelled; the committed request stays in the conversation and
 * the next commit answers both. The uplink stays open: a new turn. */
void voice_client_continue_turn(void)
{
    if (s_resp_live && !s_playing) {
        s_drop_audio = true;
        s_barge_cancel_us = esp_timer_get_time();
        queue_typed("response.cancel");
        ESP_LOGI(TAG, "more said while thinking, cancel the unspoken reply");
    }
    if (s_playback_open && !s_playing) {
        audio_pipeline_playback_flush();
        s_playback_open = false;
    }
    atomic_store(&s_reply_streaming, false);
    s_sent_commit = false;
    s_sent_create = false;
    s_server_closed = false;
    s_commit_sent = false;
    s_response_sent = false;
    s_summary_due = false;
    s_finish_turn = false;
    /* speech_started is what brought us here. */
    s_audio_confirmed = true;
}

/* A continued turn came to nothing: answer the request already committed. */
void voice_client_resume_reply(void)
{
    s_drop_audio = false;
    queue_response_create();
    ESP_LOGI(TAG, "continuation was empty, answer the first request");
}

static void ws_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    esp_websocket_event_data_t *evt = (esp_websocket_event_data_t *)data;
    if (id == WEBSOCKET_EVENT_DATA && evt != NULL && evt->data_len > 0) {
        s_rx_us = esp_timer_get_time();
        wifi_mgr_note_transport_ok();
    }
    if (id == WEBSOCKET_EVENT_CONNECTED) {
        ESP_LOGI(TAG, "websocket connected");
        s_connected = true;
        s_connected_us = esp_timer_get_time();
        s_rx_us = 0;
        if (s_vt_state == VT_RUNNING) {
            ESP_LOGI(TAG, "voice test: websocket connected (TLS ok) after %lld ms",
                     (long long)((esp_timer_get_time() - s_vt_t0) / 1000));
        }
        s_session_ready = false;
        s_session_update_sent = false;
        s_playing = false;
        s_ws_open_us = esp_timer_get_time();
        voice_warm_esp_ws_save_ticket();
        if (s_voice_task != NULL) {
            xTaskNotifyGive(s_voice_task);
        }
        return;
    }
    if (id == WEBSOCKET_EVENT_DISCONNECTED || id == WEBSOCKET_EVENT_ERROR) {
        if (id == WEBSOCKET_EVENT_ERROR && evt != NULL && evt->error_handle.esp_ws_handshake_status_code != 0) {
            s_ws_handshake_status = evt->error_handle.esp_ws_handshake_status_code;
        }
        mark_reconnect(id == WEBSOCKET_EVENT_ERROR ? "websocket error" : "websocket closed");
        s_connected = false;
        s_connected_us = 0;
        s_rx_us = 0;
        drop_reply_on_socket_loss(id == WEBSOCKET_EVENT_ERROR ? "websocket error" : "websocket closed");
        return;
    }
    if (id != WEBSOCKET_EVENT_DATA || evt == NULL || evt->data_len <= 0) {
        return;
    }

    bool binary = (evt->op_code == 0x2);
    if (binary) {
        if (!s_transport_binary || s_drop_audio) {
            static bool logged;
            if (!s_transport_binary && !logged) {
                logged = true;
                ESP_LOGW(TAG, "drop binary frame, output transport is base64");
            }
            return;
        }
        {
            int total = evt->payload_len > 0 ? evt->payload_len : evt->data_len;
            int start = evt->payload_offset == 0;
            int fin = evt->payload_offset + evt->data_len >= total;
            size_t n;
            uint8_t *piece = s_pcm_piece;
            uint8_t *heap_piece = NULL;
            if (piece == NULL || (size_t)evt->data_len + 1 > s_pcm_piece_cap) {
                heap_piece = heap_caps_malloc((size_t)evt->data_len + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
                piece = heap_piece;
            }
            if (piece == NULL) {
                return;
            }
            {
                uint32_t drops_before = s_pcm_carry.leftover_drops;
                n = ws_pcm_feed(&s_pcm_carry, (const uint8_t *)evt->data_ptr, (size_t)evt->data_len,
                                start, fin, piece, (size_t)evt->data_len + 1);
                if (s_pcm_carry.leftover_drops != drops_before) {
                    ESP_LOGW(TAG, "pcm leftover byte dropped");
                }
            }
            if (n >= 2) {
                int64_t t0 = esp_timer_get_time();
                play_pcm(piece, (int)n);
                note_delta(evt->data_len, esp_timer_get_time() - t0);
            }
            free(heap_piece);
        }
        return;
    }
    if (evt->op_code != 0x1) {
        return;
    }

    int total = evt->payload_len > 0 ? evt->payload_len : evt->data_len;
    if (total > JSON_ACCUM_MAX) {
        char why[64];
        snprintf(why, sizeof(why), "session event too large (%d)", total);
        note_session_error(why);
        ESP_LOGW(TAG, "drop json frame of %d bytes, over %d", total, JSON_ACCUM_MAX);
        return;
    }
    if (evt->payload_offset == 0) {
        s_json_len = 0;
    }
    if (s_json_accum == NULL) {
        s_json_accum = malloc(JSON_ACCUM_MAX + 1);
        if (s_json_accum == NULL) {
            return;
        }
    }
    if (s_json_len + evt->data_len > JSON_ACCUM_MAX) {
        s_json_len = 0;
        return;
    }
    memcpy(s_json_accum + s_json_len, evt->data_ptr, (size_t)evt->data_len);
    s_json_len += evt->data_len;
    if (evt->payload_offset + evt->data_len >= total) {
        s_json_accum[s_json_len] = '\0';
        handle_event_json(s_json_accum, s_json_len);
        s_json_len = 0;
    }
}

static void vt_finish(bool pass, const char *why)
{
    if (s_vt_state != VT_RUNNING) {
        return;
    }
    s_vt_state = pass ? VT_PASS : VT_FAIL;
    s_vt_force = false;
    ESP_LOGI(TAG, "voice test: %s (%s) after %lld ms, %u audio deltas, %u bytes", pass ? "PASS" : "FAIL", why,
             (long long)((esp_timer_get_time() - s_vt_t0) / 1000), s_vt_deltas, s_vt_bytes);
}

static void token_lock(void)
{
    if (s_token_mu != NULL) {
        xSemaphoreTake(s_token_mu, portMAX_DELAY);
    }
}

static void token_unlock(void)
{
    if (s_token_mu != NULL) {
        xSemaphoreGive(s_token_mu);
    }
}

static void token_wipe_locked(void)
{
    memset(s_token, 0, sizeof(s_token));
    s_token_minted_us = 0;
}

static void token_wipe(void)
{
    token_lock();
    token_wipe_locked();
    token_unlock();
}

static int64_t token_left_ms_locked(void)
{
    return voice_link_token_left_ms(s_token[0] != '\0' && s_token_minted_us != 0,
                                    (esp_timer_get_time() - s_token_minted_us) / 1000,
                                    local_mode_xai_key_gen() == s_token_key_gen);
}

static int64_t token_left_ms(void)
{
    int64_t left;
    token_lock();
    left = voice_link_token_left_ms(s_token[0] != '\0' && s_token_minted_us != 0,
                                    (esp_timer_get_time() - s_token_minted_us) / 1000,
                                    local_mode_xai_key_gen() == s_token_key_gen);
    token_unlock();
    return left;
}

static void token_expire(void)
{
    token_lock();
    if (s_token[0] != '\0' && token_left_ms_locked() <= 0) {
        token_wipe_locked();
        token_unlock();
        ESP_LOGI(TAG, "voice: cached xAI token expired, wiped");
        return;
    }
    token_unlock();
}

/* Local mode: the token and URL from xAI with the stored key.
 * False when the key is not stored (*no_key) or the request failed: the
 * attempt fails, there is no other route. */
static bool fetch_token_direct(bool *no_key)
{
    bool forced = s_vt_force;
    s_vt_force = false;
    *no_key = false;
    local_why_t why = LOCAL_WHY_OK;
    if (local_mode_voice_route_now(&why) != LOCAL_ROUTE_DIRECT) {
        token_wipe();
        *no_key = why == LOCAL_WHY_NO_KEY;
        if (forced) {
            vt_finish(false, local_mode_why_name(why));
        }
        return false;
    }
    int64_t left = forced ? 0 : token_left_ms();
    s_token_cached = left > 0;
    if (s_token_cached) {
        ESP_LOGI(TAG, "voice: reusing the cached xAI token, %lld s left", (long long)(left / 1000));
    } else {
        token_wipe();
        uint32_t gen = local_mode_xai_key_gen();
        int64_t minted_us = esp_timer_get_time();
        token_lock();
        if (local_mode_xai_token(s_token, sizeof(s_token)) != ESP_OK) {
            token_wipe_locked();
            token_unlock();
            ESP_LOGW(TAG, "voice: xAI token failed");
            if (forced) {
                vt_finish(false, "token");
            }
            return false;
        }
        s_token_minted_us = minted_us != 0 ? minted_us : 1;
        s_token_key_gen = gen;
        token_unlock();
    }
    if (local_mode_xai_ws_url(CONFIG_GROKY_VOICE_MODEL, s_ws_url, sizeof(s_ws_url)) < 0) {
        token_wipe();
        ESP_LOGW(TAG, "voice: bad model name for the xAI URL");
        if (forced) {
            vt_finish(false, "model");
        }
        return false;
    }
    ESP_LOGI(TAG, "voice: xAI token ok, dma largest %u",
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA));
    return true;
}

/* voice_task: an attempt failed to start or connect (why). The attempt
 * just fails (connect on wake drops it and the turn hears the offline
 * line); the next wake or retry starts a new one. */
static void voice_direct_failed(const char *why)
{
    vt_finish(false, why);
    ESP_LOGW(TAG, "voice: xAI connect failed (%s)", why);
}

/* ESP_ERR_NOT_FOUND when no xAI key is stored: the client idles. */
static esp_err_t fetch_token(void)
{
    /* A failed fetch must never reuse an earlier response's endpoint. */
    s_ws_url[0] = '\0';
    bool no_key = false;
    s_attempt_direct = fetch_token_direct(&no_key);
    if (s_attempt_direct) {
        return ESP_OK;
    }
    s_ws_url[0] = '\0';
    return no_key ? ESP_ERR_NOT_FOUND : ESP_FAIL;
}

void voice_client_prefetch_token(void)
{
    bool no_key = false;
    if (s_vt_force) {
        return;
    }
    if (!voice_warm_token_needs_refresh(token_left_ms(), VOICE_WARM_TOKEN_REFRESH_MS)) {
        return;
    }
    local_why_t why = LOCAL_WHY_OK;
    if (local_mode_voice_route_now(&why) != LOCAL_ROUTE_DIRECT) {
        return;
    }
    (void)fetch_token_direct(&no_key);
}

static void maybe_refresh_session(void)
{
    char *json;
    if (!s_persona_refresh || !s_session_ready) {
        return;
    }
    s_persona_refresh = false;
    json = tune_session_json(build_session_update());
    if (json != NULL) {
        queue_json(json);
    }
}

static void drain_outbound(void)
{
    char *json = NULL;
    while (s_session_ready && xQueueReceive(s_out, &json, 0) == pdTRUE) {
        if (json != NULL && s_client != NULL) {
            if (s_awaiting_answer && strstr(json, "force_message") != NULL) {
                ESP_LOGI(TAG, "handoff: tts start %lld ms after ask",
                         (long long)handoff_elapsed_ms(s_await_since_us, esp_timer_get_time()));
            }
            int sent = ws_send(json, (int)strlen(json));
            if (sent < 0) {
                ESP_LOGW(TAG, "text send failed");
                if (!send_should_reconnect(sent)) {
                    if (xQueueSendToFront(s_out, &json, 0) == pdTRUE) {
                        json = NULL;
                    }
                    break;
                }
                mark_reconnect("send failed");
            }
        }
        cJSON_free(json);
        json = NULL;
    }
}

static void uplink_discard_locked(void)
{
    if (s_uplink == NULL) {
        return;
    }
    uint8_t dump[UPLINK_FRAME_BYTES];
    while (xStreamBufferReceive(s_uplink, dump, sizeof(dump), 0) > 0) {
    }
    s_drop_uplink = false;
    s_pad_left = -1;
}

static void drain_uplink(void)
{
    if (s_uplink == NULL || s_uplink_mu == NULL) {
        return;
    }
    uint8_t frame[UPLINK_FRAME_BYTES];
    size_t n = 0;
    bool silence = false;
    bool do_commit = false;
    bool do_summary = false;
    reopen_t reopened = REOPEN_NONE;
    xSemaphoreTake(s_uplink_mu, portMAX_DELAY);
    if (s_drop_uplink && !s_finish_turn) {
        uplink_discard_locked();
    } else if (s_drop_uplink) {
        s_drop_uplink = false;
    }
    if (s_session_ready && s_client != NULL && (s_uplink_on || s_keep_audio || s_finish_turn)) {
        n = xStreamBufferReceive(s_uplink, frame, sizeof(frame), 0);
        if (s_uplink_on && s_keep_audio && n < sizeof(int16_t) &&
            xStreamBufferBytesAvailable(s_uplink) == 0) {
            s_keep_audio = false;
        }
        if (s_finish_turn && !s_uplink_on && n < sizeof(int16_t) &&
            xStreamBufferBytesAvailable(s_uplink) == 0) {
            /* Trailing silence lets server_vad endpoint. commit is ignored
             * while turn_detection is server_vad, so it is not sent. */
            if (s_pad_left < 0) {
                s_pad_left = 20;
            }
            if (s_pad_left > 0) {
                memset(frame, 0, sizeof(frame));
                n = sizeof(frame);
                silence = true;
                s_pad_left--;
            } else {
                s_finish_turn = false;
                s_keep_audio = false;
                s_pad_left = -1;
                do_summary = s_summary_due;
                if (!s_server_closed) {
                    do_commit = true;
                }
                reopened = s_reopen;
                if (reopened != REOPEN_NONE) {
                    s_reopen = REOPEN_NONE;
                    s_speak_duplex = reopened == REOPEN_DUPLEX;
                    s_agc_reset = true;
                    s_uplink_on = true;
                }
            }
        } else if (n < sizeof(int16_t) && !s_uplink_on && s_keep_audio && !s_finish_turn) {
            if (s_pad_left < 0) {
                s_pad_left = 20;
            }
            if (s_pad_left > 0) {
                memset(frame, 0, sizeof(frame));
                n = sizeof(frame);
                silence = true;
                s_pad_left--;
            } else {
                s_keep_audio = false;
                s_pad_left = -1;
            }
        }
    }
    if (!do_summary && s_summary_due && !s_uplink_on && !s_finish_turn && !s_keep_audio) {
        do_summary = true;
    }
    xSemaphoreGive(s_uplink_mu);
    if (n >= sizeof(int16_t) && s_client != NULL && s_session_ready) {
        n &= ~(sizeof(int16_t) - 1);
        if (send_mic_frame(frame, n, !silence) && !silence) {
            s_uplink_sent++;
            voice_timing_note_first_mic(esp_timer_get_time());
        }
    }
    if (do_commit && voice_turn_send_commit(true)) {
        queue_typed("input_audio_buffer.commit");
        s_sent_commit = true;
        s_commit_sent = true;
    }
    if (do_summary || do_commit) {
        log_uplink_summary();
    }
    if (reopened != REOPEN_NONE) {
        ESP_LOGI(TAG, "turn closed, uplink open again %s",
                 reopened == REOPEN_DUPLEX ? "through the reply" : "while thinking");
    }
}

static void wait_for_retry(void)
{
    if (s_reconnect_why == NULL) {
        return;
    }
    /* No xAI key stored: look again every 30 s, quietly. */
    bool placeholder = strcmp(s_reconnect_why, "no key") == 0;
    int wait_ms = placeholder ? 30000 : (s_listen_now ? 0 : s_backoff_ms);
    if (!placeholder) {
        ESP_LOGW(TAG, "reconnect in %d ms: %s", wait_ms, s_reconnect_why);
    }
    int64_t start = esp_timer_get_time();
    while (!s_listen_now && esp_timer_get_time() - start < (int64_t)wait_ms * 1000) {
        vTaskDelay(pdMS_TO_TICKS(50));
    }
        if (!placeholder) {
            s_backoff_ms = voice_turn_next_backoff_ms(s_backoff_ms);
        }
}

/* connect-on-wake */

void voice_client_link_demand(const char *why)
{
    if (!link_on_wake()) {
        return;
    }
    s_link_why = why != NULL ? why : "demand";
    if (why != NULL && (strcmp(why, "wake") == 0 || strcmp(why, "speak") == 0 || strcmp(why, "turn") == 0)) {
        voice_timing_begin(why, esp_timer_get_time());
    }
    if (why != NULL && strcmp(why, "wake") == 0) {
        atomic_store(&s_link_conversed, true);
    }
    atomic_store(&s_link_active_ms, link_now_ms());
    atomic_store(&s_link_demand, true);
    TaskHandle_t task = s_voice_task;
    if (task != NULL) {
        xTaskNotifyGive(task);
    }
}

/* A turn is in progress: a socket lost now is reconnected (with backoff). */
static bool link_conversation_active(void)
{
    groky_state_t state = state_machine_state();
    return s_uplink_on || state == GROKY_STATE_LISTENING || state == GROKY_STATE_THINKING ||
           state == GROKY_STATE_SPEAKING;
}

/* Empties the outbound queue. keep_turns keeps what a new session can still
 * answer (voice_link_keep_queued: /speak text turns with their
 * response.create, spoken lines) and recounts the responses owed to them.
 * Returns how many messages were dropped. voice_task only. */
static int link_purge_outbound(bool keep_turns)
{
    if (s_out == NULL) {
        return 0;
    }
    int waiting = (int)uxQueueMessagesWaiting(s_out);
    int dropped = 0;
    int responses = 0;
    bool spoken = false;
    bool after_text = false;
    for (int i = 0; i < waiting; i++) {
        char *json = NULL;
        if (xQueueReceive(s_out, &json, 0) != pdTRUE) {
            break;
        }
        voice_link_msg_t kind = voice_link_msg_kind(json);
        if (keep_turns && voice_link_keep_queued(kind, &after_text) && xQueueSend(s_out, &json, 0) == pdTRUE) {
            responses += kind == VOICE_LINK_MSG_RESPONSE ? 1 : 0;
            spoken = spoken || kind == VOICE_LINK_MSG_SPOKEN;
            continue;
        }
        cJSON_free(json);
        dropped++;
    }
    s_local_responses = responses;
    s_scripted = spoken;
    return dropped;
}

static int link_drop_deferred_spoken(void)
{
    char *drop[DEFER_SLOTS];
    portENTER_CRITICAL(&s_defer_mux);
    for (int i = 0; i < DEFER_SLOTS; i++) {
        drop[i] = s_defer[i];
        s_defer[i] = NULL;
    }
    portEXIT_CRITICAL(&s_defer_mux);
    int n = 0;
    for (int i = 0; i < DEFER_SLOTS; i++) {
        if (drop[i] != NULL) {
            free(drop[i]);
            n++;
        }
    }
    return n;
}

/* The on-demand connect failed (token, socket, or no session.updated within
 * the budget). Whatever was held for it goes: the mic audio buffered since
 * the wake, queued text turns and waiting /speak lines. A turn in progress
 * hears the error sound and the state machine returns to idle through
 * ERROR. No retry: the next wake, tap or /speak connects again. */
static void link_drop_attempt(const char *why)
{
    unsigned held_ms = 0;
    if (s_uplink != NULL && s_uplink_mu != NULL) {
        xSemaphoreTake(s_uplink_mu, portMAX_DELAY);
        held_ms = (unsigned)(xStreamBufferBytesAvailable(s_uplink) * 1000u /
                             (GROKY_SAMPLE_RATE_HZ * sizeof(int16_t)));
        uplink_discard_locked();
        s_keep_audio = false;
        s_finish_turn = false;
        s_reopen = REOPEN_NONE;
        /* Frames still pushed before the state machine closes the uplink
         * are dropped too. */
        s_drop_uplink = true;
        xSemaphoreGive(s_uplink_mu);
    }
    s_listen_now = false;
    int dropped = link_purge_outbound(false) + link_drop_deferred_spoken();
    atomic_store(&s_link_demand, false);
    groky_state_t state = state_machine_state();
    bool turn = state == GROKY_STATE_LISTENING || state == GROKY_STATE_THINKING || state == GROKY_STATE_SPEAKING;
    ESP_LOGW(TAG, "voice: connect on %s failed (%s), dropped %u ms of mic audio and %d queued message(s)",
             s_link_why, why != NULL ? why : "closed", held_ms, dropped);
    if (state != GROKY_STATE_ERROR && (turn || dropped > 0)) {
        event_bus_post(GROKY_EVT_ERROR, 0, "voice");
    }
}

/* voice_task, after a session or attempt ends (socket already stopped and
 * destroyed). */
static voice_link_end_t link_after_session(bool ready, bool idle_close, const char *why)
{
    voice_link_end_t end = voice_link_ended(ready, idle_close);
    int64_t up_s = s_link_ready_us != 0 ? (esp_timer_get_time() - s_link_ready_us) / 1000000 : 0;
    s_link_attempt_us = 0;
    s_link_ready_us = 0;
    if (end == VOICE_LINK_END_FAILED) {
        link_drop_attempt(why);
        return end;
    }
    /* A /speak line queued as the session closed stays for the next one. */
    int dropped = link_purge_outbound(true);
    if (end == VOICE_LINK_END_IDLE) {
        s_backoff_ms = 500;
        ESP_LOGI(TAG, "voice: idle, xAI session closed after %lld s", (long long)up_s);
    } else {
        ESP_LOGW(TAG, "voice: xAI session lost after %lld s (%s), %d stale message(s) dropped", (long long)up_s,
                 why != NULL ? why : "closed", dropped);
    }
    return end;
}

/* voice_task: no socket until there is demand. Blocks on the task
 * notification (no polling). A conversation that lost its socket backs off
 * and reconnects, unless it ends first. */
static void link_wait(voice_link_end_t last)
{
    bool logged = false;
    while (true) {
        bool demand = atomic_exchange(&s_link_demand, false);
        voice_link_next_t next = voice_link_next(last, demand, link_conversation_active());
        if (next == VOICE_LINK_CONNECT) {
            ESP_LOGI(TAG, "voice: connecting on %s", s_link_why);
            break;
        }
        if (next == VOICE_LINK_RETRY) {
            int wait_ms = s_listen_now ? 0 : s_backoff_ms;
            ESP_LOGW(TAG, "voice: reconnect in %d ms: %s", wait_ms,
                     s_reconnect_why != NULL ? s_reconnect_why : "websocket closed");
            if (wait_ms > 0) {
                (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(wait_ms));
            }
            s_backoff_ms = voice_turn_next_backoff_ms(s_backoff_ms);
            if (atomic_exchange(&s_link_demand, false) || link_conversation_active()) {
                ESP_LOGI(TAG, "voice: reconnecting for the conversation");
                break;
            }
            /* The conversation ended while backing off. */
            last = VOICE_LINK_END_IDLE;
            continue;
        }
        if (!logged) {
            ESP_LOGI(TAG, "voice: no xAI session while idle, waiting for a wake");
            logged = true;
        }
        int64_t token_ms = token_left_ms();
        int64_t wait_ms = voice_warm_idle_wait_ms(token_ms, VOICE_WARM_DNS_TTL_MS);
        (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS((uint32_t)wait_ms));
        token_expire();
    }
    /* Anything queued while there was no session (a late tool output for
     * the old session's call) would be an error on the new one. Turns stay. */
    int stale = link_purge_outbound(true);
    if (stale > 0) {
        ESP_LOGI(TAG, "voice: %d stale message(s) dropped before connecting", stale);
    }
    s_link_attempt_us = esp_timer_get_time();
    s_update_logged = false;
    s_ready_logged = false;
    voice_warm_seq_reset(&s_connect_seq);
    voice_warm_esp_note_connect_begin();
}

/* voice_task, once per connect: session.updated came. Buffered mic audio
 * (s_uplink) and queued turns go out from here, in order. */
static void link_on_ready(void)
{
    s_link_ready_us = esp_timer_get_time();
    if (!link_on_wake() || s_link_attempt_us == 0) {
        return;
    }
    unsigned held_ms = s_uplink != NULL ? (unsigned)(xStreamBufferBytesAvailable(s_uplink) * 1000u /
                                                    (GROKY_SAMPLE_RATE_HZ * sizeof(int16_t)))
                                        : 0;
    ESP_LOGI(TAG, "voice: xAI session ready %lld ms after the %s, flushing %u ms of mic audio",
             (long long)((s_link_ready_us - s_link_attempt_us) / 1000), s_link_why, held_ms);
    s_link_attempt_us = 0;
}

/* The self test ran out of time. Checked here and on every status read,
 * so a test whose socket never comes up still ends. */
static bool vt_expired(void)
{
    if (s_vt_state == VT_RUNNING && esp_timer_get_time() - s_vt_t0 > VT_TIMEOUT_US) {
        vt_finish(false, "timeout");
        return true;
    }
    return false;
}

/* voice_task, each pass while ready: close the session now? */
static bool link_idle_due(void)
{
    if (!link_on_wake()) {
        return false;
    }
    voice_link_idle_t in = {
        .idle = state_machine_state() == GROKY_STATE_IDLE,
        .demand = atomic_exchange(&s_link_demand, false),
        .uplink_busy = s_uplink_on || s_keep_audio || s_finish_turn,
        .playback_busy = s_playing || s_playback_open || audio_pipeline_playback_busy() ||
                         atomic_load(&s_reply_streaming),
        .response_pending = s_resp_live || s_local_responses > 0 || s_scripted,
        .reply_owed = voice_client_reply_owed(),
        .spoken_waiting = s_defer[0] != NULL,
        .outbound_waiting = s_out != NULL && uxQueueMessagesWaiting(s_out) > 0,
        /* The self test connects with nothing else pending and queues its
         * text turn only after session.updated: without this the session
         * closed as idle before the turn went out. Held until it passes,
         * fails or times out (vt_expired), then the grace runs as usual. */
        .test_running = s_vt_state == VT_RUNNING && !vt_expired(),
        .conversed = atomic_load(&s_link_conversed),
    };
    unsigned now = link_now_ms();
    if (voice_link_restarts_quiet(&in)) {
        atomic_store(&s_link_active_ms, now);
    }
    /* Signed: a demand on another task can stamp a time after now. */
    int32_t quiet = (int32_t)(now - atomic_load(&s_link_active_ms));
    in.quiet_ms = quiet > 0 ? quiet : 0;
    return voice_link_idle_close(&in);
}

/* voice_task, each pass: drive the direct-voice self test. */
static void vt_tick(void)
{
    if (s_vt_state != VT_RUNNING || vt_expired()) {
        return;
    }
    if (s_session_ready && !s_vt_sent) {
        if (!s_session_direct) {
            vt_finish(false, "session is not direct");
            return;
        }
        s_vt_sent = true;
        ESP_LOGI(TAG, "voice test: sending a text turn");
        queue_text_turn(VT_TEXT);
        return;
    }
    if (s_vt_done && !s_playing && !s_playback_open && !audio_pipeline_playback_busy()) {
        ESP_LOGI(TAG, "voice test: playback complete");
        vt_finish(s_vt_bytes > 0, s_vt_bytes > 0 ? "audio played" : "no audio");
    }
}

/* voice_task: the test's text turn (and its response.create) still
 * queued when its session ended. Kept, it would be asked of the next
 * session, a later wake or /speak. Returns how many messages went. */
static int vt_drop_queued_turn(void)
{
    if (s_out == NULL) {
        return 0;
    }
    int waiting = (int)uxQueueMessagesWaiting(s_out);
    int dropped = 0;
    bool after_vt = false;
    for (int i = 0; i < waiting; i++) {
        char *json = NULL;
        if (xQueueReceive(s_out, &json, 0) != pdTRUE) {
            break;
        }
        voice_link_msg_t kind = voice_link_msg_kind(json);
        bool vt_turn = kind == VOICE_LINK_MSG_TEXT_TURN && json != NULL && strstr(json, VT_TEXT) != NULL;
        bool vt_resp = kind == VOICE_LINK_MSG_RESPONSE && after_vt;
        if (kind == VOICE_LINK_MSG_TEXT_TURN || kind == VOICE_LINK_MSG_RESPONSE) {
            after_vt = vt_turn;
        }
        if (vt_turn || vt_resp) {
            if (vt_resp && s_local_responses > 0) {
                s_local_responses--;
            }
            cJSON_free(json);
            dropped++;
            continue;
        }
        if (xQueueSend(s_out, &json, 0) != pdTRUE) {
            cJSON_free(json);
        }
    }
    return dropped;
}

/* voice_task, after a socket closes: the running test's own session ended
 * (lost, timed out or failed to connect). Fail it now with the reason
 * rather than at VT_TIMEOUT_US. */
static void vt_session_ended(const char *why)
{
    unsigned gen = s_vt_session_gen;
    s_vt_session_gen = 0;
    if (gen == 0 || gen != s_vt_gen || s_vt_state != VT_RUNNING) {
        return;
    }
    int dropped = vt_drop_queued_turn();
    ESP_LOGW(TAG, "voice test: its xAI session ended before the test finished (%s)%s",
             why != NULL ? why : "closed", dropped > 0 ? ", unsent text turn dropped" : "");
    vt_finish(false, why != NULL ? why : "session closed");
}

esp_err_t voice_client_direct_test_start(void)
{
    if (s_out == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!local_mode_xai_key_set()) {
        ESP_LOGW(TAG, "voice test: no xAI credential stored");
        return ESP_ERR_INVALID_STATE;
    }
    if (s_vt_state == VT_RUNNING && !vt_expired()) {
        return ESP_ERR_INVALID_STATE;
    }
    s_vt_sent = false;
    s_vt_done = false;
    s_vt_deltas = 0;
    s_vt_bytes = 0;
    s_vt_t0 = esp_timer_get_time();
    s_vt_gen = s_vt_gen + 1 != 0 ? s_vt_gen + 1 : 1;
    s_vt_force = true;
    s_vt_state = VT_RUNNING;
    ESP_LOGI(TAG, "voice test: start (direct xAI session, one text turn)");
    if (s_connected) {
        /* A fresh socket, so token, TLS and session.updated are all seen. */
        mark_reconnect("voice test");
    }
    s_listen_now = true;
    voice_client_link_demand("test");
    return ESP_OK;
}

void voice_client_direct_test_status(const char **state, unsigned *deltas, unsigned *bytes)
{
    static const char *const names[] = {"idle", "running", "pass", "fail"};
    (void)vt_expired();
    vt_state_t st = s_vt_state;
    if (state != NULL) {
        *state = names[st <= VT_FAIL ? st : 0];
    }
    if (deltas != NULL) {
        *deltas = s_vt_deltas;
    }
    if (bytes != NULL) {
        *bytes = s_vt_bytes;
    }
}

static void voice_task(void *arg)
{
    (void)arg;
    bool logged_no_key = false;
    /* connect-on-wake: how the last session ended, and this attempt. */
    voice_link_end_t link_end = VOICE_LINK_END_BOOT;
    bool link_attempt = false;
    bool link_ready = false;
    bool link_idle = false;
    bool token_retry = false;
    bool token_retried = false;
    while (true) {
        if (token_retry) {
            token_retry = false;
            token_retried = true;
        } else if (link_on_wake()) {
            /* No socket at boot or while idle: wait for a wake, tap or
             * /speak (voice_client_link_demand). Each connect mints a fresh
             * ephemeral token below. */
            if (link_attempt) {
                link_end = link_after_session(link_ready, link_idle, s_reconnect_why);
            }
            link_wait(link_end);
            atomic_store(&s_link_conversed, false);
            link_attempt = true;
            link_ready = false;
            link_idle = false;
            token_retried = false;
        } else {
            wait_for_retry();
            token_retried = false;
        }
        s_listen_now = false;
        s_reconnect = false;
        s_reconnect_why = NULL;

        int64_t token_t0 = esp_timer_get_time();
        esp_err_t token_err = fetch_token();
        voice_warm_esp_log_token((esp_timer_get_time() - token_t0) / 1000, s_token_cached);
        (void)voice_warm_seq_advance(&s_connect_seq, VOICE_WARM_PHASE_TOKEN);
        voice_warm_esp_resolve();
        (void)voice_warm_seq_advance(&s_connect_seq, VOICE_WARM_PHASE_DNS);
        if (token_err != ESP_OK) {
            if (token_err == ESP_ERR_NOT_FOUND) {
                if (!logged_no_key) {
                    ESP_LOGW(TAG, "no xAI key stored (key setup); voice client idle");
                    logged_no_key = true;
                }
                s_reconnect_why = "no key";
            } else {
                ESP_LOGW(TAG, "token fetch failed");
                s_reconnect_why = "token fetch failed";
            }
            voice_warm_esp_note_connect_end();
            continue;
        }
        logged_no_key = false;

        char uri[VOICE_WS_URL_MAX];
        const char *picked = voice_endpoint_pick(s_ws_url, NULL);
        if (picked != NULL) {
            snprintf(uri, sizeof(uri), "%s", picked);
            ESP_LOGI(TAG, "voice: xAI websocket endpoint (%s)", voice_endpoint_is_plain(uri) ? "ws" : "wss");
        } else {
            snprintf(uri, sizeof(uri), "wss://api.grok.com/v1/realtime?model=%s", CONFIG_GROKY_VOICE_MODEL);
            ESP_LOGI(TAG, "voice: default xAI websocket endpoint");
        }
        char headers[TOKEN_MAX + 48];
        token_lock();
        snprintf(headers, sizeof(headers), "Authorization: Bearer %s\r\n", s_token);
        token_unlock();
        s_ws_handshake_status = 0;

        char *session_json = build_session_update();
        session_json = tune_session_json(session_json);

        const char *path = strchr(uri + 6, '/');
        voice_warm_esp_transport_lock();
        voice_warm_esp_ws_prepare(path != NULL ? path : "/", headers);
        voice_warm_esp_ws_use_ticket();

        esp_websocket_client_config_t ws_cfg = {
            .uri = uri,
            .headers = headers,
            .buffer_size = 4096,
            .task_stack = 8192,
            .task_prio = WS_TASK_PRIO,
            .crt_bundle_attach = esp_crt_bundle_attach,
            .network_timeout_ms = 10000,
            .reconnect_timeout_ms = 10000,
            .disable_auto_reconnect = true,
            .port = VOICE_WS_PORT,
            .ext_transport = voice_warm_esp_ws_transport(),
            /* A half-open TLS socket never reports a close; a missed pong does. */
            .ping_interval_sec = VOICE_WS_PING_INTERVAL_SEC,
            .pingpong_timeout_sec = VOICE_WS_PINGPONG_TIMEOUT_SEC,
        };
        s_client = esp_websocket_client_init(&ws_cfg);
        memset(headers, 0, sizeof(headers));
        if (s_client == NULL) {
            voice_warm_esp_transport_unlock();
            free(session_json);
            s_reconnect_why = "websocket start failed";
            if (s_attempt_direct) {
                voice_direct_failed(s_reconnect_why);
            }
            continue;
        }
        esp_websocket_register_events(s_client, WEBSOCKET_EVENT_ANY, ws_event, NULL);
        if (esp_websocket_client_start(s_client) != ESP_OK) {
            esp_websocket_client_destroy(s_client);
            s_client = NULL;
            voice_warm_esp_transport_unlock();
            free(session_json);
            s_reconnect_why = "websocket start failed";
            if (s_attempt_direct) {
                voice_direct_failed(s_reconnect_why);
            }
            continue;
        }
        s_session_direct = s_attempt_direct;
        /* This socket is the running self test's (vt_session_ended). */
        s_vt_session_gen = s_vt_state == VT_RUNNING ? s_vt_gen : 0;

        TickType_t start = xTaskGetTickCount();
        unsigned dma_min = (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
        while (!s_connected && !s_reconnect && (xTaskGetTickCount() - start) < pdMS_TO_TICKS(15000) &&
               !link_attempt_expired()) {
            (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(20));
            unsigned dma_now = (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
            dma_min = dma_now < dma_min ? dma_now : dma_min;
        }
        voice_warm_esp_transport_release();
        if (s_connected) {
            int64_t origin = s_link_attempt_us != 0 ? s_link_attempt_us : voice_warm_esp_connect_origin_us();
            (void)voice_warm_seq_advance(&s_connect_seq, VOICE_WARM_PHASE_TCP);
            (void)voice_warm_seq_advance(&s_connect_seq, VOICE_WARM_PHASE_TLS);
            (void)voice_warm_seq_advance(&s_connect_seq, VOICE_WARM_PHASE_WS);
            voice_warm_esp_log_ws((esp_timer_get_time() - origin) / 1000);
        }
        if (s_attempt_direct) {
            /* The TLS connect is where internal DMA is tightest. */
            ESP_LOGI(TAG, "voice: connect %s in %u ms, dma largest min %u (floor %u)",
                     s_connected ? "ok" : "failed", (unsigned)((xTaskGetTickCount() - start) * portTICK_PERIOD_MS),
                     dma_min, (unsigned)GROKY_DMA_TLS_MIN);
        }
        if (!s_connected && s_reconnect_why == NULL) {
            s_reconnect_why = "websocket connect timeout";
        }
        if (!link_attempt_expired() && voice_link_token_retry(s_token_cached, s_connected, token_retried)) {
            token_retry = true;
            s_reconnect = true;
            token_wipe();
            ESP_LOGW(TAG, "voice: connect with the cached xAI token failed (%s, handshake status %d), retrying with a fresh token",
                     s_reconnect_why, s_ws_handshake_status);
        } else if (!s_connected && s_attempt_direct && !link_attempt_expired()) {
            voice_direct_failed(s_reconnect_why);
        }
        while (s_connected && !s_reconnect) {
            if (s_session_ready && s_ready_us != 0 &&
                voice_turn_should_reconnect(state_machine_state() == GROKY_STATE_IDLE,
                                            esp_timer_get_time() - s_ready_us, false)) {
                mark_reconnect("session lifetime");
                break;
            }
            if (!s_session_update_sent) {
                if (session_json != NULL && s_client != NULL) {
                    int sent = ws_send(session_json, (int)strlen(session_json));
                    if (sent < 0) {
                        if (send_should_reconnect(sent)) {
                            ESP_LOGW(TAG, "session.update send failed");
                            mark_reconnect("send failed");
                            s_session_update_sent = true;
                        }
                    } else {
                        s_session_update_sent = true;
                    }
                } else {
                    s_session_update_sent = true;
                }
                if (!s_session_update_sent) {
                    continue;
                }
                /* The session-config fetch can take 15 s on its own;
                 * the ready deadline counts from the update, not the connect. */
                s_connected_us = esp_timer_get_time();
                if (!s_update_logged && s_link_attempt_us != 0) {
                    voice_warm_esp_log_update((s_connected_us - s_link_attempt_us) / 1000);
                    s_update_logged = true;
                    (void)voice_warm_seq_advance(&s_connect_seq, VOICE_WARM_PHASE_UPDATE);
                }
            }
            /* Up but never session.updated: nothing else here times out, the
             * lifetime check waits for ready, and every wake ends in a miss. */
            if (voice_turn_ready_timed_out(s_connected, s_session_ready,
                                           esp_timer_get_time() - s_connected_us)) {
                if (s_session_error[0] == '\0') {
                    note_session_error("session ready timeout");
                }
                mark_reconnect("session ready timeout");
                break;
            }
            /* connect-on-wake: the whole on-demand connect, token fetch
             * included, gets VOICE_LINK_CONNECT_BUDGET_MS (voice_link.h). */
            if (!s_session_ready && link_attempt_expired()) {
                mark_reconnect("connect budget");
                break;
            }
            token_expire();
            if (s_session_ready && !link_ready) {
                /* The mic audio held since the wake goes out below, in
                 * order, ahead of the live frames. */
                link_ready = true;
                link_on_ready();
            }
            /* connect-on-wake: the conversation is over and nothing is
             * pending: close the session (stop and destroy below). */
            if (link_ready && link_idle_due()) {
                link_idle = true;
                s_reconnect_why = "idle";
                s_session_ready = false;
                s_ready_us = 0;
                break;
            }
            grokbot_turn_tick();
            vt_tick();
            if (s_session_ready) {
                still_working_tick();
                deliver_deferred_spoken();
                maybe_refresh_session();
                drain_outbound();
            }
            drain_uplink();
            /* One 20 ms frame per 20 ms pass never catches up: send time and
             * tick rounding made the backlog grow, and audio queued while the
             * socket connected stayed late for the whole turn. Drain it. */
            for (int burst = convo_uplink_burst(s_uplink != NULL ? xStreamBufferBytesAvailable(s_uplink) : 0,
                                                UPLINK_FRAME_BYTES);
                 burst > 1 && s_session_ready; burst--) {
                drain_uplink();
            }
            /* wake-duplex-barge: a backlog (the wake pre-roll) goes on after
             * one tick, not a full 20 ms pass (convo_uplink_catching_up). */
            if (s_uplink != NULL &&
                convo_uplink_catching_up(s_session_ready && s_client != NULL &&
                                             (s_uplink_on || s_keep_audio || s_finish_turn),
                                         xStreamBufferBytesAvailable(s_uplink), UPLINK_FRAME_BYTES)) {
                vTaskDelay(1);
                continue;
            }
            if (!s_session_ready) {
                (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(20));
            } else {
                vTaskDelay(pdMS_TO_TICKS(20));
            }
        }

        voice_warm_esp_note_connect_end();
        free(session_json);
        if (s_client != NULL) {
            esp_websocket_client_stop(s_client);
            vTaskDelay(pdMS_TO_TICKS(100));
            esp_websocket_client_destroy(s_client);
            s_client = NULL;
        }
        voice_warm_esp_transport_unlock();
        s_connected = false;
        s_connected_us = 0;
        s_session_ready = false;
        s_ready_us = 0;
        s_session_direct = false;
        if (s_reconnect_why == NULL) {
            s_reconnect_why = "websocket closed";
        }
        if (token_retry) {
            continue;
        }
        /* A reconnect this task started (send failed, ready timeout, session
         * lifetime) stops the client without a DISCONNECTED event. */
        drop_reply_on_socket_loss(s_reconnect_why);
        vt_session_ended(s_reconnect_why);
        /* still-working: an update on air gets no response.done now. */
        still_working_session_end();
    }
}

void voice_client_start(void)
{
    if (s_out != NULL) {
        return;
    }
    /* PSRAM keeps the uplink buffer off the internal DMA pool the C6 link uses. */
    s_out = xQueueCreateWithCaps(OUT_QUEUE_LEN, sizeof(char *), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_asks = xQueueCreateWithCaps(4, sizeof(tool_job_t *), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_uplink_mu = xSemaphoreCreateMutex();
    s_token_mu = xSemaphoreCreateMutex();
    s_sw_mu = xSemaphoreCreateMutexStatic(&s_sw_mu_buf);
    s_turns_mu = xSemaphoreCreateMutexStatic(&s_turns_mu_buf);
    s_turns = heap_caps_calloc(1, sizeof(*s_turns), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    gb_progress_init(&s_gb_progress);
    gb_question_init(&s_gb_q);
    voice_uplink_init(&s_up_wire);
    s_pcm_piece_cap = 4098;
    s_pcm_piece = heap_caps_malloc(s_pcm_piece_cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_mono_scratch = heap_caps_malloc(VOICE_SCRATCH * sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_codec_scratch = heap_caps_malloc(VOICE_SCRATCH * sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    static StaticStreamBuffer_t uplink_cb;
    uint8_t *uplink_mem = heap_caps_malloc(UPLINK_BYTES + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (uplink_mem != NULL) {
        s_uplink = xStreamBufferCreateStatic(UPLINK_BYTES, UPLINK_FRAME_BYTES, uplink_mem, &uplink_cb);
    }
    if (s_out == NULL || s_uplink == NULL || s_asks == NULL || s_uplink_mu == NULL ||
        s_mono_scratch == NULL || s_codec_scratch == NULL || s_pcm_piece == NULL) {
        ESP_LOGE(TAG, "queues failed internal %u largest %u",
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA));
        return;
    }
    const uint32_t caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    BaseType_t grok_ok = pdFAIL;
    BaseType_t voice_ok = pdFAIL;
    for (int attempt = 0; attempt < 5 && (grok_ok != pdPASS || voice_ok != pdPASS); attempt++) {
        if (grok_ok != pdPASS) {
            grok_ok = xTaskCreatePinnedToCoreWithCaps(grok_worker, "grok", 16384, NULL, 5, NULL,
                                                      tskNO_AFFINITY, caps);
        }
        if (voice_ok != pdPASS) {
            voice_ok = xTaskCreatePinnedToCoreWithCaps(voice_task, "voice", 16384, NULL, 5, &s_voice_task,
                                                       tskNO_AFFINITY, caps);
        }
        if (grok_ok != pdPASS || voice_ok != pdPASS) {
            ESP_LOGW(TAG, "task create failed attempt %d, internal largest %u", attempt + 1,
                     (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
            vTaskDelay(pdMS_TO_TICKS(200));
        }
    }
    if (grok_ok != pdPASS || voice_ok != pdPASS) {
        ESP_LOGE(TAG, "task create failed");
    }
    voice_warm_esp_start();
}

void voice_client_set_uplink(bool enable)
{
    if (enable && s_finish_turn && s_reopen != REOPEN_NONE) {
        s_listen_now = true;
        s_reopen = REOPEN_LISTEN;
        s_speak_duplex = false;
        if (s_uplink_on) {
            s_summary_due = true;
            s_uplink_on = false;
        }
        ESP_LOGI(TAG, "turn closing, uplink opens again after its closing silence");
        return;
    }
    s_reopen = REOPEN_NONE;
    if (enable) {
        s_listen_now = true;
        if (!s_session_ready) {
            s_keep_audio = true;
            s_pad_left = -1;
            if (!s_uplink_on) {
                ESP_LOGW(TAG, "reconnect: wake while session down");
            }
        }
    }
    /* barge-stop: the uplink stayed open through the reply (full duplex).
     * The listen after it is still a new turn: reset the turn below, but
     * keep the uplink, and what is queued in it, open. */
    bool fresh = enable && s_speak_duplex && s_uplink_on;
    s_speak_duplex = false;
    if (s_uplink_on == enable && !fresh) {
        return;
    }
    if (enable) {
        s_uplink_sent = 0;
        s_uplink_bytes = 0;
        s_listen_events = 0;
        s_sent_commit = false;
        s_sent_create = false;
        s_server_closed = false;
        s_audio_confirmed = false;
        s_commit_sent = false;
        s_response_sent = false;
        s_summary_due = false;
        s_finish_turn = false;
        s_agc_reset = true;
        if (!fresh) {
            s_echo_turn = false;
            s_echo_cancel_next = false;
            s_user_noted = false;
        } else {
            s_echo_listen_until_us = esp_timer_get_time() + (int64_t)BARGE_ECHO_LISTEN_MS * 1000;
            s_gain_hold_until_us = esp_timer_get_time() + (int64_t)BARGE_TAIL_MS * 1000;
            s_user_noted = false;
        }
        ESP_LOGI(TAG, "%s", fresh ? "uplink stays on, new turn after the reply" : "uplink on");
    } else {
        s_summary_due = true;
        if (!s_keep_audio && !s_finish_turn) {
            s_drop_uplink = true;
        }
    }
    s_uplink_on = enable;
}

bool voice_client_speech_started(void)
{
    return s_audio_confirmed;
}

void voice_client_finish_turn(bool keep_listening)
{
    s_finish_turn = true;
    s_keep_audio = true;
    s_pad_left = -1;
    s_reopen = keep_listening ? REOPEN_LISTEN : REOPEN_NONE;
    ESP_LOGI(TAG, "finish turn%s", keep_listening ? ", uplink reopens after it" : "");
}

void voice_client_on_idle(void)
{
    voice_timing_end();
    if (!s_keep_audio) {
        s_drop_uplink = true;
        queue_typed("input_audio_buffer.clear");
    }
}

static void clear_reply_owed(void)
{
    atomic_store(&s_tools_open, 0);
    s_tool_reply_due = false;
}

bool voice_client_reply_owed(void)
{
    bool tools = atomic_load(&s_tools_open) > 0 || s_tool_reply_due;
    if (tools && esp_timer_get_time() - s_tool_since_us > (int64_t)CONVO_TOOL_REPLY_MAX_MS * 1000) {
        ESP_LOGW(TAG, "tool reply never came, giving up");
        clear_reply_owed();
        tools = false;
    }
    return tools || voice_client_awaiting_answer();
}

bool voice_client_awaiting_answer(void)
{
    if (s_awaiting_answer && !s_answer_playing &&
        esp_timer_get_time() - s_await_since_us > AWAIT_ANSWER_MAX_US) {
        s_awaiting_answer = false;
    }
    return s_awaiting_answer;
}

void voice_client_cancel(void)
{
    s_drop_audio = true;
    s_playing = false;
    s_playback_open = false;
    atomic_store(&s_reply_streaming, false);
    s_keep_audio = false;
    s_drop_uplink = true;
    s_pad_left = -1;
    s_reopen = REOPEN_NONE;
    s_local_responses = 0;
    audio_pipeline_playback_flush();
    if (s_resp_live) {
        queue_typed("response.cancel");
    }
    queue_typed("input_audio_buffer.clear");
    s_awaiting_answer = false;
    s_answer_playing = false;
    clear_handoff_ack();
    clear_reply_owed();
    ESP_LOGI(TAG, "cancel");
}

esp_err_t voice_client_submit_text(const char *text)
{
    if (text == NULL || text[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_out == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (local_mode_voice_route_now(NULL) != LOCAL_ROUTE_DIRECT) {
        /* No xAI key stored: nothing can speak it. */
        return ESP_ERR_INVALID_STATE;
    }
    grokbot_answer_arrived(text);
    if (s_awaiting_answer && s_await_since_us != 0) {
        ESP_LOGI(TAG, "handoff: callback queued %lld ms after ask",
                 (long long)handoff_elapsed_ms(s_await_since_us, esp_timer_get_time()));
    }
    if (strncmp(text, "GROKY_SAY:", 10) == 0) {
        ESP_LOGI(TAG, "speak verbatim line");
        /* still-working: the answer is in, no further updates. With an
         * update on air the playing mark waits for its response.done. */
        bool update_on_air = still_working_answer_arrived();
        if (s_awaiting_answer && !update_on_air) {
            s_answer_playing = true;
        }
    }
    if (defer_spoken(text)) {
        /* The line waits for the turn in progress, which holds the session. */
        voice_client_link_demand("speak");
        return ESP_OK;
    }
    char clipped[ASK_TEXT_MAX];
    snprintf(clipped, sizeof(clipped), "%s", text);
    queue_text_turn(clipped);
    /* connect-on-wake: queued first, then the demand, so voice_task cannot
     * close an idle session between the two and lose the line. With the
     * session down it connects; the turn goes out once session.updated. */
    voice_client_link_demand("speak");
    return ESP_OK;
}

static bool push_must_wait_locked(void)
{
    return voice_client_awaiting_answer() || s_answer_playing || s_answer_held || s_update_on_air || s_q_on_air ||
           gb_question_active(&s_gb_q) || s_gb_wait[0] != NULL || s_defer[0] != NULL || spoken_must_wait();
}

esp_err_t voice_client_submit_push(const char *text)
{
    if (text == NULL || text[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    if (!voice_ready_for_lines()) {
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreTake(s_sw_mu, portMAX_DELAY);
    bool wait = push_must_wait_locked();
    if (!wait) {
        char clipped[ASK_TEXT_MAX];
        snprintf(clipped, sizeof(clipped), "%s", text);
        queue_text_turn(clipped);
    }
    xSemaphoreGive(s_sw_mu);
    if (wait) {
        return ESP_ERR_NOT_FINISHED;
    }
    ESP_LOGI(TAG, "pushed line goes out");
    voice_client_link_demand("speak");
    return ESP_OK;
}

void voice_client_push_audio(const int16_t *pcm, size_t samples)
{
    if (!s_uplink_on || s_uplink == NULL || s_uplink_mu == NULL || pcm == NULL || samples == 0) {
        return;
    }
    const uint8_t *bytes = (const uint8_t *)pcm;
    size_t left = samples * sizeof(int16_t);
    xSemaphoreTake(s_uplink_mu, portMAX_DELAY);
    if (!s_uplink_on || s_drop_uplink) {
        if (s_drop_uplink) {
            uplink_discard_locked();
        }
        xSemaphoreGive(s_uplink_mu);
        return;
    }
    size_t off = 0;
    while (off < left) {
        size_t n = xStreamBufferSend(s_uplink, bytes + off, left - off, 0);
        if (n > 0) {
            off += n;
            continue;
        }
        uint8_t dump[UPLINK_FRAME_BYTES];
        if (xStreamBufferReceive(s_uplink, dump, sizeof(dump), 0) == 0) {
            break;
        }
    }
    xSemaphoreGive(s_uplink_mu);
}

/* one-breath pre-roll */
/* The wake pre-roll (up to CONVO_PREROLL_TOTAL_MAX_MS) goes into s_uplink in one
 * push. push_audio drops the oldest bytes when full, and those would be the
 * question itself. Keep a second of headroom for live frames. */
_Static_assert(UPLINK_BYTES >= (CONVO_PREROLL_TOTAL_MAX_MS + 1000) * GROKY_SAMPLE_RATE_HZ / 1000 * (int)sizeof(int16_t),
               "s_uplink must hold the longest wake pre-roll");
/* connect-on-wake: s_uplink is also the pre-buffer while the session
 * connects after a wake (voice_link.h). It holds the whole connect budget;
 * past it the connect fails and the buffer is dropped (link_drop_attempt).
 * A full buffer drops its oldest frames (voice_client_push_audio). */
_Static_assert(UPLINK_BYTES >= VOICE_LINK_CONNECT_BUDGET_MS * GROKY_SAMPLE_RATE_HZ / 1000 * (int)sizeof(int16_t),
               "s_uplink must hold the mic audio of a whole on-demand connect");

void voice_client_begin_capture(const int16_t *pcm, size_t samples)
{
    voice_timing_begin("wake", esp_timer_get_time());
    voice_client_set_uplink(true);
    if (s_uplink_mu != NULL) {
        /* Leftovers from the last turn go; the pre-roll must not. */
        xSemaphoreTake(s_uplink_mu, portMAX_DELAY);
        if (s_drop_uplink) {
            uplink_discard_locked();
        }
        xSemaphoreGive(s_uplink_mu);
    }
    if (pcm != NULL && samples > 0) {
        voice_client_push_audio(pcm, samples);
    }
    ESP_LOGI(TAG, "capture open, pre-roll %u ms, session %s",
             (unsigned)(samples * 1000u / GROKY_SAMPLE_RATE_HZ), s_session_ready ? "ready" : "connecting");
}

bool voice_client_reply_streaming(void)
{
    return atomic_load(&s_reply_streaming);
}

/* barge-stop: the server keeps only what the person heard of the reply. */
static void queue_truncate(const char *item_id, int audio_end_ms)
{
    cJSON *root = cJSON_CreateObject();
    if (root == NULL) {
        return;
    }
    cJSON_AddStringToObject(root, "type", "conversation.item.truncate");
    cJSON_AddStringToObject(root, "item_id", item_id);
    cJSON_AddNumberToObject(root, "content_index", 0);
    cJSON_AddNumberToObject(root, "audio_end_ms", audio_end_ms);
    queue_json(cJSON_PrintUnformatted(root));
    cJSON_Delete(root);
}

void voice_client_set_uplink_speaking(void)
{
    /* barge-stop: full duplex. The echo-cancelled mic keeps going up while
     * Groky speaks, so the conversation runs both ways and the server's
     * VAD hears the person too. A turn still closing (tap commit padding
     * its silence) keeps the uplink shut for this reply: opening it would
     * end the padding before its commit. */
    convo_uplink_t how = convo_reply_uplink(s_finish_turn, s_keep_audio && !s_uplink_on, s_reopen != REOPEN_NONE);
    if (how == CONVO_UPLINK_AFTER_FINISH) {
        s_reopen = REOPEN_DUPLEX;
        ESP_LOGI(TAG, "reply starts while the turn is still closing, uplink opens after its closing silence");
        return;
    }
    if (how == CONVO_UPLINK_SHUT) {
        voice_client_set_uplink(false);
        ESP_LOGI(TAG, "reply starts while the turn is still closing, uplink shut");
        return;
    }
    if (!s_uplink_on) {
        s_agc_reset = true;
    }
    s_speak_duplex = true;
    s_uplink_on = true;
    ESP_LOGI(TAG, "uplink open through the reply");
}

bool voice_client_duplex_uplink(void)
{
    return s_speak_duplex && s_uplink_on;
}

unsigned voice_client_server_speech_seq(void)
{
    return atomic_load(&s_server_speech_seq);
}

void voice_client_note_user_speech(void)
{
    s_user_noted = true;
    if (s_echo_turn) {
        s_echo_turn = false;
        ESP_LOGI(TAG, "speech_started over the reply was the person");
    }
}

void voice_client_barge_in(const int16_t *pcm, size_t samples)
{
    /* barge-stop: what the person heard of the reply, read before the flush
     * resets the count. */
    int heard_ms = audio_pipeline_played_ms();
    bool duplex = voice_client_duplex_uplink();
    s_drop_audio = true;
    s_playing = false;
    s_playback_open = false;
    s_local_responses = 0;
    s_scripted = false;
    clear_handoff_ack();
    atomic_store(&s_reply_streaming, false);
    /* Everything still queued or in flight of the reply is dropped here and
     * by s_drop_audio (play_pcm, binary frames) until its response.done. */
    audio_pipeline_playback_flush();
    s_barge_cancel_us = esp_timer_get_time();
    if (s_resp_live) {
        queue_typed("response.cancel");
        ESP_LOGI(TAG, "barge-in cancel");
    }
    if (s_reply_item[0] != '\0') {
        queue_truncate(s_reply_item, heard_ms);
        ESP_LOGI(TAG, "barge-in truncate at %d ms", heard_ms);
        s_reply_item[0] = '\0';
    }
    s_echo_listen_until_us = esp_timer_get_time() + (int64_t)BARGE_ECHO_LISTEN_MS * 1000;
    s_gain_hold_until_us = esp_timer_get_time() + (int64_t)BARGE_TAIL_MS * 1000;
    if (!s_user_noted) {
        s_echo_turn = true;
        s_echo_turn_us = esp_timer_get_time();
    } else {
        s_echo_turn = false;
        s_echo_cancel_next = false;
    }
    if (s_awaiting_answer && s_answer_playing) {
        /* They talked over the Grok Bot answer itself: it is over. One
         * still on its way stays owed (Dec 18: keep talking while it
         * works, without losing the earlier request). */
        s_awaiting_answer = false;
        s_answer_playing = false;
    }
    /* The person took the turn back: a late tool reply is not owed. */
    clear_reply_owed();
    if (duplex) {
        /* The uplink was open through the reply: the person's words are
         * already upstream and the server's VAD has them. Clearing the
         * input buffer would cut them; the pre-roll would send them twice. */
        ESP_LOGI(TAG, "barge-in over the open uplink");
        return;
    }
    /* Clear server input buffer so pre-end playback echo is never transcribed. */
    queue_typed("input_audio_buffer.clear");
    voice_client_begin_capture(pcm, samples);
}

const char *voice_client_input_transport(void)
{
    return voice_uplink_send_binary(&s_up_wire) ? "binary" : "json";
}

const char *voice_client_last_session_error(void)
{
    return s_session_error;
}
