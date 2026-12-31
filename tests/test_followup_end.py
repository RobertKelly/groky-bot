#!/usr/bin/env python3
"""Regression checks for ending a conversation and closing the follow-up window.

1. A local MultiNet "stop" in the follow-up window reaches its CMD_STOP
handler while LISTENING.

2. An end-phrase transcript ("thanks", "thank you", "stop") arrives after
server_vad committed the turn, when the state machine is THINKING and the
follow-up flag is cleared; GROKY_EVT_FOLLOWUP_END still ends the
conversation.

3. Faint room noise flickers the AFE VAD to speech; a flicker neither re-arms
the listen deadline nor keeps the follow-up window open.

state_machine.c and commands.c are compiled on the host with stub ESP-IDF
headers (#include of the source, so the static handlers are reachable) and
driven event by event, for main/.

usage: test_followup_end.py
"""

from __future__ import annotations

import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

FAILED = 0


def expect(name: str, cond: bool) -> None:
    global FAILED
    if cond:
        print(f"ok {name}")
    else:
        print(f"FAIL {name}")
        FAILED += 1


STUBS = {
    "esp_log.h": """
#pragma once
#include <stdio.h>
#define ESP_LOG_STUB(tag, ...) do { (void)(tag); if (0) { printf(__VA_ARGS__); } } while (0)
#define ESP_LOGI ESP_LOG_STUB
#define ESP_LOGW ESP_LOG_STUB
#define ESP_LOGE ESP_LOG_STUB
#define ESP_LOGD ESP_LOG_STUB
""",
    "esp_timer.h": """
#pragma once
#include <stdint.h>
int64_t esp_timer_get_time(void);
""",
    "esp_err.h": """
#pragma once
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
""",
    "esp_afe_sr_iface.h": """
#pragma once
typedef struct esp_afe_sr_iface_stub esp_afe_sr_iface_t;
typedef struct esp_afe_sr_data_stub esp_afe_sr_data_t;
""",
    "freertos/FreeRTOS.h": """
#pragma once
#include <stdint.h>
#define pdPASS 1
typedef void *TaskHandle_t;
""",
    "freertos/task.h": """
#pragma once
int xTaskCreate(void (*fn)(void *), const char *name, unsigned stack, void *arg, unsigned prio, TaskHandle_t *out);
""",
    "freertos/idf_additions.h": """
#pragma once
#include "freertos/task.h"
#define tskNO_AFFINITY 0x7FFFFFFF
int xTaskCreatePinnedToCoreWithCaps(void (*fn)(void *), const char *name, unsigned stack, void *arg,
                                    unsigned prio, TaskHandle_t *out, int core, unsigned caps);
""",
    "esp_heap_caps.h": """
#pragma once
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define MALLOC_CAP_INTERNAL 4
#define MALLOC_CAP_DMA 8
""",
    "esp_memory_utils.h": """
#pragma once
#include <stdbool.h>
static inline bool esp_ptr_internal(const void *p) { (void)p; return true; }
""",
    "internal_call.h": """
#pragma once
#include "esp_err.h"
static inline esp_err_t run_on_internal_stack(esp_err_t (*fn)(void *), void *arg) { return fn(arg); }
""",
    "sdkconfig.h": """
#pragma once
#define CONFIG_GROKY_CONVERSATION_MODE 1
#define CONFIG_GROKY_FOLLOWUP_WINDOW_MS 8000
#define CONFIG_GROKY_MN_DET_THRESHOLD 2000
""",
    "model_path.h": """
#pragma once
typedef struct { int num; } srmodel_list_t;
srmodel_list_t *esp_srmodel_init(const char *partition);
char *esp_srmodel_filter(srmodel_list_t *models, const char *prefix, const char *lang);
""",
    "esp_mn_models.h": """
#pragma once
#include "esp_mn_iface.h"
#define ESP_MN_PREFIX "mn"
#define ESP_MN_ENGLISH "en"
const esp_mn_iface_t *esp_mn_handle_from_name(char *name);
""",
    "esp_mn_iface.h": """
#pragma once
#include <stdint.h>
typedef struct model_iface_data_stub model_iface_data_t;
typedef enum {
    ESP_MN_STATE_DETECTING = 0,
    ESP_MN_STATE_DETECTED = 1,
    ESP_MN_STATE_TIMEOUT = 2,
} esp_mn_state_t;
typedef struct {
    esp_mn_state_t state;
    int num;
    int command_id[5];
    int phrase_id[5];
    float prob[5];
    char string[256];
} esp_mn_results_t;
typedef struct {
    model_iface_data_t *(*create)(const char *name, int duration);
    int (*get_samp_chunksize)(model_iface_data_t *model);
    int (*set_det_threshold)(model_iface_data_t *model, float threshold);
    esp_mn_state_t (*detect)(model_iface_data_t *model, int16_t *samples);
    esp_mn_results_t *(*get_results)(model_iface_data_t *model);
    void (*clean)(model_iface_data_t *model);
} esp_mn_iface_t;
""",
    "esp_mn_speech_commands.h": """
#pragma once
#include "esp_err.h"
#include "esp_mn_iface.h"
typedef struct { int num; } esp_mn_error_t;
esp_err_t esp_mn_commands_alloc(const esp_mn_iface_t *mn, model_iface_data_t *model);
esp_err_t esp_mn_commands_clear(void);
esp_err_t esp_mn_commands_add(int id, const char *phrase);
esp_mn_error_t *esp_mn_commands_update(void);
""",
}

# Stubs for the project calls state_machine.c makes. The harness owns the
# clock and the voice_client answers.
SM_HARNESS = r"""
#include "state_machine.c"

#include <stdio.h>

static int64_t g_now;
static bool g_speech_started;
static bool g_awaiting_answer;
static int g_cancels;

int64_t esp_timer_get_time(void) { return g_now; }
int xTaskCreate(void (*fn)(void *), const char *name, unsigned stack, void *arg, unsigned prio, TaskHandle_t *out)
{
    (void)fn; (void)name; (void)stack; (void)arg; (void)prio; (void)out;
    return pdPASS;
}
int xTaskCreatePinnedToCoreWithCaps(void (*fn)(void *), const char *name, unsigned stack, void *arg,
                                    unsigned prio, TaskHandle_t *out, int core, unsigned caps)
{
    (void)core; (void)caps;
    return xTaskCreate(fn, name, stack, arg, prio, out);
}
void voice_client_set_uplink(bool enable) { if (enable) { g_speech_started = false; } }
void voice_client_set_uplink_speaking(void) {}
void voice_client_on_idle(void) {}
void voice_client_finish_turn(bool keep_listening) { (void)keep_listening; }
bool voice_client_speech_started(void) { return g_speech_started; }
void voice_client_cancel(void) { g_cancels++; g_awaiting_answer = false; }
bool voice_client_awaiting_answer(void) { return g_awaiting_answer; }
bool voice_client_reply_owed(void) { return g_awaiting_answer; }
bool voice_client_tool_reply_owed(void) { return false; }
void voice_client_continue_turn(void) {}
void voice_client_resume_reply(void) {}
void voice_client_note_user_speech(void) {}
bool audio_pipeline_playback_busy(void) { return false; }
void ui_eyes_set_state(groky_state_t state) { (void)state; }
void ux_status_note_turn(ux_turn_t result, int64_t now_ms) { (void)result; (void)now_ms; }
void sounds_play_why(const char *name, const char *why) { (void)name; (void)why; }
bool event_bus_receive(groky_event_t *evt, uint32_t timeout_ms) { (void)evt; (void)timeout_ms; return false; }
bool bot_store_tick(bool talking) { (void)talking; return false; }
void voice_client_refresh_session(void) {}

static int g_failed;
static void expect(const char *name, int cond)
{
    printf("%s %s\n", cond ? "ok" : "FAIL", name);
    if (!cond) {
        g_failed++;
    }
}

static void post(groky_evt_type_t type, const char *text)
{
    groky_event_t evt = {.type = type, .arg = 0};
    snprintf(evt.text, sizeof(evt.text), "%s", text != NULL ? text : "");
    on_event(&evt);
}

/* Fresh state, then a wake turn answered: the follow-up window is open. */
static void open_followup(void)
{
    g_now = 1000000;
    g_speech_started = false;
    g_awaiting_answer = false;
    g_cancels = 0;
    convo_init(&s_convo, conversation_on());
    enter(GROKY_STATE_IDLE);
    post(GROKY_EVT_WAKE, NULL);
    g_speech_started = true;
    post(GROKY_EVT_THINK, NULL);
    post(GROKY_EVT_SPEAK_START, NULL);
    g_now += 2000000;
    post(GROKY_EVT_SPEAK_END, NULL);
}

/* The state task's deadline poll, at time t (us). */
static void poll_at(int64_t t)
{
    g_now = t;
    if (s_state != GROKY_STATE_IDLE && g_now > s_deadline_us) {
        on_deadline();
    }
}

int main(void)
{
    /* Case 2: "thanks" said in the follow-up window. server_vad commits the
     * turn (THINKING, follow-up flag cleared), then the transcript ends it. */
    open_followup();
    expect("follow-up window is open", s_state == GROKY_STATE_LISTENING && state_machine_followup());
    g_speech_started = true;
    post(GROKY_EVT_THINK, NULL);
    expect("server_vad commit thinks and clears the follow-up flag",
           s_state == GROKY_STATE_THINKING && s_convo.followup == 0);
    post(GROKY_EVT_FOLLOWUP_END, "end phrase");
    expect("end phrase in THINKING goes idle", s_state == GROKY_STATE_IDLE);
    expect("end phrase in THINKING cancels the response", g_cancels == 1);
    expect("end phrase in THINKING resets the conversation", s_convo.followup == 0 && s_convo.heard == 0);

    /* Case 1: local "stop" in the follow-up window (LISTENING). */
    open_followup();
    post(GROKY_EVT_FOLLOWUP_END, "stop");
    expect("stop in follow-up LISTENING goes idle", s_state == GROKY_STATE_IDLE && g_cancels == 1);
    expect("stop in follow-up LISTENING closes the window", !state_machine_followup());

    /* The answer to "thanks" already playing. */
    open_followup();
    g_speech_started = true;
    post(GROKY_EVT_THINK, NULL);
    post(GROKY_EVT_SPEAK_START, NULL);
    expect("reply to the end phrase is speaking", s_state == GROKY_STATE_SPEAKING);
    post(GROKY_EVT_FOLLOWUP_END, "end phrase");
    expect("end phrase in SPEAKING goes idle", s_state == GROKY_STATE_IDLE && g_cancels == 1);

    /* Idle: nothing to end, nothing cancelled. */
    open_followup();
    enter(GROKY_STATE_IDLE);
    post(GROKY_EVT_FOLLOWUP_END, "end phrase");
    expect("end phrase while idle does nothing", s_state == GROKY_STATE_IDLE && g_cancels == 0);

    /* A /speak line or tool reply with no end phrase plays on. */
    open_followup();
    g_speech_started = true;
    post(GROKY_EVT_THINK, NULL);
    post(GROKY_EVT_SPEAK_START, NULL);
    expect("an ordinary reply is not cut", s_state == GROKY_STATE_SPEAKING && g_cancels == 0);

    /* Case 3: AFE flickers once a second for a minute, server_vad hears
     * nothing. The window closes at its 8 s deadline. */
    open_followup();
    int64_t opened = g_now;
    int64_t deadline = s_deadline_us;
    expect("follow-up deadline is the 8 s window",
           deadline == opened + (int64_t)CONFIG_GROKY_FOLLOWUP_WINDOW_MS * 1000 && CONFIG_GROKY_FOLLOWUP_WINDOW_MS == 8000);
    int64_t closed = -1;
    for (int64_t t = opened + 500000; t < opened + 60000000; t += 1000000) {
        g_now = t;
        post(GROKY_EVT_VAD_SPEECH, NULL);
        poll_at(t + 1);
        if (s_state == GROKY_STATE_IDLE) {
            closed = t;
            break;
        }
    }
    expect("ambient flicker does not move the deadline", s_deadline_us == INT64_MAX);
    expect("ambient flicker: window closes on time",
           closed > opened + (int64_t)CONFIG_GROKY_FOLLOWUP_WINDOW_MS * 1000 &&
               closed <= opened + (int64_t)CONFIG_GROKY_FOLLOWUP_WINDOW_MS * 1000 + 1000000);
    expect("closing a quiet window cancels nothing", g_cancels == 0);

    /* Server-confirmed speech that never commits is cut at the hard cap. */
    open_followup();
    opened = g_now;
    g_speech_started = true;
    closed = -1;
    for (int64_t t = opened + 200000; t < opened + 120000000; t += 200000) {
        g_now = t;
        post(GROKY_EVT_VAD_SPEECH, NULL);
        poll_at(t + 1);
        if (s_state == GROKY_STATE_IDLE) {
            closed = t;
            break;
        }
    }
    expect("uncommitted speech closes at CONVO_LISTEN_MAX_MS",
           closed >= opened + (int64_t)CONVO_LISTEN_MAX_MS * 1000 &&
               closed <= opened + (int64_t)CONVO_LISTEN_MAX_MS * 1000 + 400000);

    /* Real speech in the window: server_vad commits it, the turn goes on. */
    open_followup();
    opened = g_now;
    g_speech_started = true;
    g_now = opened + 4000000;
    post(GROKY_EVT_VAD_SPEECH, NULL);
    expect("real speech extends the window", s_deadline_us == g_now + (int64_t)CONFIG_GROKY_FOLLOWUP_WINDOW_MS * 1000);
    poll_at(opened + (int64_t)CONFIG_GROKY_FOLLOWUP_WINDOW_MS * 1000 + 1000000);
    expect("real speech keeps listening past the window", s_state == GROKY_STATE_LISTENING);
    post(GROKY_EVT_THINK, NULL);
    expect("then server_vad commits it", s_state == GROKY_STATE_THINKING);

    /* Wake window: ambient flicker does not hold it open either. */
    open_followup();
    enter(GROKY_STATE_IDLE);
    convo_reset(&s_convo);
    g_now += 1000000;
    opened = g_now;
    post(GROKY_EVT_WAKE, NULL);
    for (int64_t t = opened + 500000; t < opened + 7500000; t += 1000000) {
        g_now = t;
        post(GROKY_EVT_VAD_SPEECH, NULL);
    }
    expect("wake window deadline stays at 8 s under ambient flicker", s_deadline_us == opened + 8000000);

    printf(g_failed ? "state machine harness failed\n" : "state machine harness passed\n");
    return g_failed ? 1 : 0;
}
"""

# commands.c with a scripted MultiNet. Each detect() returns the next
# result; the harness sets the voice state through state_machine_state().
CMD_HARNESS = r"""
#include "commands.c"

#include <stdio.h>

static int64_t g_now;
static groky_state_t g_state;
static bool g_followup;
static int g_posted[32];
static char g_last_text[64];
static int g_sounds;
static int g_cancels;
static int g_cleans;
static esp_mn_state_t g_next_state;
static esp_mn_results_t g_result;

int64_t esp_timer_get_time(void) { return g_now; }
esp_err_t run_on_internal_stack(esp_err_t (*fn)(void *), void *arg) { return fn(arg); }
groky_state_t state_machine_state(void) { return g_state; }
bool state_machine_followup(void) { return g_followup && g_state == GROKY_STATE_LISTENING; }
void event_bus_post(groky_evt_type_t type, int32_t arg, const char *text)
{
    (void)arg;
    g_posted[type]++;
    snprintf(g_last_text, sizeof(g_last_text), "%s", text != NULL ? text : "");
}
void sounds_play(const char *name) { (void)name; g_sounds++; }
void sounds_play_why(const char *name, const char *why) { (void)name; (void)why; g_sounds++; }
void voice_client_cancel(void) { g_cancels++; }
void audio_pipeline_set_muted(bool muted) { (void)muted; }
bool audio_pipeline_is_muted(void) { return false; }
void audio_pipeline_adjust_volume(int delta) { (void)delta; }
void face_start_minutes(int minutes) { (void)minutes; }
void face_cancel_timers(void) {}
void moods_set_asleep(bool asleep) { (void)asleep; }
srmodel_list_t *esp_srmodel_init(const char *partition) { (void)partition; return NULL; }
char *esp_srmodel_filter(srmodel_list_t *models, const char *prefix, const char *lang)
{
    (void)models; (void)prefix; (void)lang;
    return NULL;
}
const esp_mn_iface_t *esp_mn_handle_from_name(char *name) { (void)name; return NULL; }
esp_err_t esp_mn_commands_alloc(const esp_mn_iface_t *mn, model_iface_data_t *model)
{
    (void)mn; (void)model;
    return ESP_OK;
}
esp_err_t esp_mn_commands_clear(void) { return ESP_OK; }
esp_err_t esp_mn_commands_add(int id, const char *phrase) { (void)id; (void)phrase; return ESP_OK; }
esp_mn_error_t *esp_mn_commands_update(void) { return NULL; }

static int fake_chunk(model_iface_data_t *model) { (void)model; return 512; }
static esp_mn_state_t fake_detect(model_iface_data_t *model, int16_t *samples)
{
    (void)model; (void)samples;
    return g_next_state;
}
static esp_mn_results_t *fake_results(model_iface_data_t *model) { (void)model; return &g_result; }
static void fake_clean(model_iface_data_t *model) { (void)model; g_cleans++; }
static const esp_mn_iface_t s_fake = {
    .get_samp_chunksize = fake_chunk,
    .detect = fake_detect,
    .get_results = fake_results,
    .clean = fake_clean,
};

static int g_failed;
static void expect(const char *name, int cond)
{
    printf("%s %s\n", cond ? "ok" : "FAIL", name);
    if (!cond) {
        g_failed++;
    }
}

static int16_t g_pcm[512];

/* One chunk in the given state, MultiNet reporting id at prob. */
static bool hear(groky_state_t state, bool followup, int id, float prob, const char *phrase)
{
    g_state = state;
    g_followup = followup;
    g_next_state = ESP_MN_STATE_DETECTED;
    g_result.num = 1;
    g_result.command_id[0] = id;
    g_result.prob[0] = prob;
    snprintf(g_result.string, sizeof(g_result.string), "%s", phrase);
    s_latched = false;
    s_suppress = 0;
    memset(g_posted, 0, sizeof(g_posted));
    g_sounds = 0;
    g_cancels = 0;
    return commands_feed(g_pcm, 512);
}

int main(void)
{
    s_mn = &s_fake;
    s_ready = true;
    g_now = 10000000;

    /* Case 1: "stop" in the follow-up window ends the conversation. */
    bool dropped = hear(GROKY_STATE_LISTENING, true, CMD_STOP, 0.70f, "stop");
    expect("follow-up stop posts FOLLOWUP_END", g_posted[GROKY_EVT_FOLLOWUP_END] == 1 &&
                                                    strcmp(g_last_text, "stop") == 0);
    expect("follow-up stop plays no earcon and keeps the mic audio", g_sounds == 0 && !dropped);
    hear(GROKY_STATE_LISTENING, true, CMD_STOP, 0.95f, "stop talking");
    expect("follow-up stop talking posts FOLLOWUP_END", g_posted[GROKY_EVT_FOLLOWUP_END] == 1);
    hear(GROKY_STATE_LISTENING, true, CMD_STOP, 0.40f, "stop");
    expect("weak follow-up stop is ignored", g_posted[GROKY_EVT_FOLLOWUP_END] == 0);

    /* Every other command is ignored in the follow-up window. */
    static const int others[] = {CMD_MUTE, CMD_UNMUTE, CMD_VOL_UP, CMD_VOL_DOWN, CMD_SLEEP, CMD_CANCEL_TIMER,
                                 CMD_TIMER + 3};
    int acted = 0;
    for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
        bool drop = hear(GROKY_STATE_LISTENING, true, others[i], 0.99f, "other");
        int posted = 0;
        for (int e = 0; e < 32; e++) {
            posted += g_posted[e];
        }
        acted += (drop || g_sounds != 0 || posted != 0) ? 1 : 0;
    }
    expect("follow-up ignores every other command (no earcon, no dropped audio)", acted == 0);

    /* Wake listening and thinking stay realtime's: MultiNet is not run. */
    int cleans = g_cleans;
    hear(GROKY_STATE_LISTENING, false, CMD_STOP, 0.99f, "stop");
    expect("wake listening ignores stop", g_posted[GROKY_EVT_FOLLOWUP_END] == 0 && g_cancels == 0);
    hear(GROKY_STATE_THINKING, false, CMD_STOP, 0.99f, "stop");
    expect("thinking ignores stop", g_posted[GROKY_EVT_FOLLOWUP_END] == 0 && g_cancels == 0);
    hear(GROKY_STATE_THINKING, true, CMD_MUTE, 0.99f, "mute");
    expect("thinking ignores mute", g_sounds == 0);
    (void)cleans;

    /* Speaking: stop still cuts the reply at the 0.85 echo gate. */
    hear(GROKY_STATE_SPEAKING, false, CMD_STOP, 0.90f, "stop");
    expect("speaking stop cancels the reply", g_cancels == 1 && g_posted[GROKY_EVT_LOCAL_DONE] == 1);
    hear(GROKY_STATE_SPEAKING, false, CMD_STOP, 0.70f, "stop");
    expect("speaking stop under 0.85 is echo", g_cancels == 0);
    g_now = 20000000;
    commands_note_aec_speech(true);
    hear(GROKY_STATE_SPEAKING, false, CMD_STOP, 0.50f, "stop");
    expect("speaking stop at 0.50 with AEC speech cancels", g_cancels == 1 && g_posted[GROKY_EVT_LOCAL_DONE] == 1);
    hear(GROKY_STATE_SPEAKING, false, CMD_STOP, 0.40f, "stop");
    expect("speaking stop under 0.45 with AEC speech is ignored", g_cancels == 0);
    commands_note_aec_speech(false);
    g_now += 600000;
    hear(GROKY_STATE_SPEAKING, false, CMD_STOP, 0.594f, "stop");
    expect("0.594 stop 600 ms after speech still cancels", g_cancels == 1 && g_posted[GROKY_EVT_LOCAL_DONE] == 1);
    g_now = 20000000 + (int64_t)COMMAND_STOP_SPEECH_HOLD_MS * 1000;
    hear(GROKY_STATE_SPEAKING, false, CMD_STOP, 0.594f, "stop");
    expect("0.594 stop after the speech hold is echo", g_cancels == 0);

    /* Idle: stop false-fires there and is ignored. */
    hear(GROKY_STATE_IDLE, false, CMD_STOP, 0.99f, "stop");
    expect("idle ignores stop", g_cancels == 0 && g_posted[GROKY_EVT_FOLLOWUP_END] == 0);
    bool drop = hear(GROKY_STATE_IDLE, false, CMD_MUTE, 0.90f, "mute");
    expect("idle mute still acts", g_sounds == 1 && drop);

    printf(g_failed ? "commands harness failed\n" : "commands harness passed\n");
    return g_failed ? 1 : 0;
}
"""


def run_harness(tag: str, main_dir: Path, name: str, source: str, extra: list[str]) -> None:
    gcc = shutil.which("gcc")
    if gcc is None:
        expect(f"{tag}: gcc is available for the {name} harness", False)
        return
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        stubs = tmp_path / "stubs"
        for rel, text in STUBS.items():
            path = stubs / rel
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text)
        src = tmp_path / f"{name}.c"
        src.write_text(source)
        exe = tmp_path / name
        cmd = [gcc, "-Wall", "-Werror", "-Wno-unused-function", "-include", "sdkconfig.h", "-pthread",
               "-I", str(stubs), "-I", str(main_dir), str(src), *[str(main_dir / e) for e in extra],
               "-o", str(exe)]
        build = subprocess.run(cmd, capture_output=True, text=True)
        expect(f"{tag}: {name} harness builds", build.returncode == 0)
        if build.returncode != 0:
            print(build.stderr)
            return
        run = subprocess.run([str(exe)], capture_output=True, text=True)
        for line in run.stdout.splitlines():
            if line.startswith("ok ") or line.startswith("FAIL "):
                verdict, _, what = line.partition(" ")
                expect(f"{tag}: {what}", verdict == "ok")
        expect(f"{tag}: {name} harness exits 0", run.returncode == 0)
        if run.returncode != 0:
            print(run.stdout + run.stderr)


def check_tree(tag: str, main_dir: Path) -> None:
    run_harness(tag, main_dir, "state_machine_harness", SM_HARNESS, ["convo.c", "voice_turn.c", "wake_hist.c"])
    run_harness(tag, main_dir, "commands_harness", CMD_HARNESS, ["command_gate.c", "voice_turn.c", "wake_hist.c"])


def main() -> None:
    check_tree("main", ROOT / "main")
    if FAILED:
        print(f"{FAILED} follow-up end checks failed")
        raise SystemExit(1)
    print("follow-up end checks passed")


if __name__ == "__main__":
    main()
