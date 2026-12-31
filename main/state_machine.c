#include "state_machine.h"

#include <inttypes.h>
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "audio_pipeline.h"
#include "groky.h"
#include "convo.h"
#include "event_bus.h"
#include "sounds.h"
#include "ui_eyes.h"
#include "ux_status.h"
#include "voice_client.h"
#include "voice_turn.h"
#include "wake_hist.h"
#include "bot_store.h"

static const char *TAG = "state";

static groky_state_t s_state = GROKY_STATE_IDLE;

groky_state_t state_machine_state(void)
{
    return s_state;
}
static int64_t s_deadline_us;
/* When SPEAKING started (the deadline rule, convo_speak_expired). */
static int64_t s_speak_since_us;
/* THINKING keeps the uplink open (a server_vad turn in conversation mode):
 * the person can keep talking while it works. */
static bool s_think_listen;
/* This listen window continues a turn whose reply was cancelled. */
static bool s_continuing;
/* Follow-up window, drain wait and engagement. The rules live in convo.c;
 * the Kconfig switch and window length come from Kconfig. */
static convo_t s_convo;

bool state_machine_followup(void)
{
    return s_convo.followup && s_state == GROKY_STATE_LISTENING;
}

static void note_turn(ux_turn_t result)
{
    ux_status_note_turn(result, esp_timer_get_time() / 1000);
}

static bool conversation_on(void)
{
#ifdef CONFIG_GROKY_CONVERSATION_MODE
    return true;
#else
    return false;
#endif
}

static int followup_ms(void)
{
#ifdef CONFIG_GROKY_FOLLOWUP_WINDOW_MS
    return CONFIG_GROKY_FOLLOWUP_WINDOW_MS;
#else
    return CONVO_FOLLOWUP_MS;
#endif
}

static void arm_ms(int ms)
{
    s_deadline_us = esp_timer_get_time() + (int64_t)ms * 1000;
}

static void enter(groky_state_t next)
{
    groky_state_t prev = s_state;
    s_state = next;
    if (next != GROKY_STATE_LISTENING) {
        s_convo.followup = 0;
        wake_hist_followup_close();
    }
    ui_eyes_set_state(next);
    /* Mic audio goes upstream while listening and, in a conversation,
     * through the reply that answers the person (barge-stop: full duplex).
     * The uplink carries the echo-cancelled mic, the device still decides barge-in (barge.c, in the wake task), and a
     * server turn the device never heard as the person is not answered
     * (voice_client.c, s_echo_turn). A reply nobody asked for (a /speak
     * line or alarm from idle) keeps the uplink shut. */
    if (next != GROKY_STATE_THINKING) {
        s_think_listen = false;
    }
    if (next == GROKY_STATE_SPEAKING || next == GROKY_STATE_IDLE || next == GROKY_STATE_ERROR) {
        s_continuing = false;
    }
    /* THINKING listens only when entered with s_think_listen (enter_thinking).
     * Outside the full-duplex reply the wake task never sends while the
     * speaker plays. */
    if (next == GROKY_STATE_SPEAKING && conversation_on() &&
        (prev == GROKY_STATE_LISTENING || prev == GROKY_STATE_THINKING)) {
        voice_client_set_uplink_speaking();
    } else {
        voice_client_set_uplink(next == GROKY_STATE_LISTENING || (next == GROKY_STATE_THINKING && s_think_listen));
    }
    if (next == GROKY_STATE_IDLE) {
        voice_client_on_idle();
    }
#ifdef CONFIG_GROKY_VOICE_CONNECT_ON_WAKE
    /* connect-on-wake: a turn (wake, tap, follow-up, a reply) needs the
     * xAI session. Only flags demand and wakes voice_task; never blocks.
     * Idle and error do not: the session closes once idle (voice_link.h). */
    if (next == GROKY_STATE_LISTENING || next == GROKY_STATE_THINKING || next == GROKY_STATE_SPEAKING) {
        voice_client_link_demand(next == GROKY_STATE_LISTENING ? "wake" : "turn");
    }
#endif
    ESP_LOGI(TAG, "state %s", groky_state_name(next));
    switch (next) {
    case GROKY_STATE_LISTENING:
        arm_ms(8000);
        break;
    case GROKY_STATE_THINKING:
        arm_ms(15000);
        break;
    case GROKY_STATE_SPEAKING:
        s_speak_since_us = esp_timer_get_time();
        arm_ms(CONVO_SPEAK_DEADLINE_MS);
        break;
    case GROKY_STATE_ERROR:
        arm_ms(8000);
        break;
    default:
        s_deadline_us = INT64_MAX;
        break;
    }
}

/* listen: keep the mic open while thinking. Only for a turn server_vad
 * committed in conversation mode; a tap or a listen timeout commits from
 * the device and closes the mic as before. */
static void enter_thinking(bool listen)
{
    s_think_listen = listen && conversation_on();
    enter(GROKY_STATE_THINKING);
}

static void commit_turn(void)
{
    voice_client_finish_turn(conversation_on());
    enter_thinking(true);
}

/* A user turn (wake, tap, barge-in) opens a fresh listen window. */
static void listen_for_user(void)
{
    convo_note_user_turn(&s_convo, esp_timer_get_time());
    convo_on_listen(&s_convo, false, esp_timer_get_time());
    enter(GROKY_STATE_LISTENING);
    voice_client_note_user_speech();
}

/* The reply has finished playing: keep listening without "hey grok".
 * The face shows listening; nothing is written on it. */
static void enter_followup(void)
{
    convo_on_listen(&s_convo, true, esp_timer_get_time());
    enter(GROKY_STATE_LISTENING);
    wake_hist_followup_open();
    arm_ms(followup_ms());
    ESP_LOGI(TAG, "follow-up window %d ms", followup_ms());
}

/* A spoken reply is still owed. A tool call is out (get_time, set_timer,
 * the ask hand-off): its reply comes next on the realtime socket, so think
 * with the mic closed. Only a Grok Bot answer is out: it comes later
 * through /speak, so listen (the face shows the working dots over it) and
 * let the person keep talking. No idle flash either way. */
static void wait_for_reply(void)
{
    bool answer = voice_client_awaiting_answer();
    bool tool = voice_client_tool_reply_owed();
    if (convo_listen_while_owed(conversation_on(), tool, answer)) {
        convo_on_listen(&s_convo, true, esp_timer_get_time());
        enter(GROKY_STATE_LISTENING);
        wake_hist_followup_open();
        arm_ms(followup_ms());
        ESP_LOGI(TAG, "listening while the Grok Bot answer is on its way");
        return;
    }
    s_think_listen = false;
    if (s_state != GROKY_STATE_THINKING) {
        enter(GROKY_STATE_THINKING);
    } else {
        voice_client_set_uplink(false);
    }
    arm_ms(answer ? CONVO_ANSWER_WAIT_MS : CONVO_TOOL_REPLY_MAX_MS);
    ESP_LOGI(TAG, "%s", answer ? "waiting for the Grok Bot answer" : "waiting for the tool reply");
}

static void apply_convo(convo_act_t act)
{
    if (act == CONVO_ACT_FOLLOWUP) {
        enter_followup();
    } else if (act == CONVO_ACT_THINK) {
        wait_for_reply();
    } else if (act == CONVO_ACT_IDLE) {
        enter(GROKY_STATE_IDLE);
    }
}

/* A turn that took no action. It plays no sound: it is only logged and
 * counted; the face going back to idle is the cue. */
static void miss_quietly(const char *why)
{
    ESP_LOGI(TAG, "no action: %s", why);
    note_turn(UX_TURN_MISS);
}

/* A miss. In a continued turn the first request is still unanswered: ask
 * for its reply instead of idling (convo_on_miss). */
static void on_miss(const char *why)
{
    if (convo_on_miss(s_continuing) == CONVO_ACT_THINK) {
        ESP_LOGI(TAG, "continuation empty (%s), answering the first request", why);
        s_continuing = false;
        voice_client_resume_reply();
        enter_thinking(false);
        return;
    }
    miss_quietly(why);
    enter(GROKY_STATE_IDLE);
}

static void on_event(const groky_event_t *evt)
{
    switch (evt->type) {
    case GROKY_EVT_WAKE:
        /* A wake, or a barge-in from the wake task while speaking. */
        if (voice_turn_on_wake((voice_phase_t)s_state) == VOICE_ACT_LISTEN) {
            listen_for_user();
        } else if (s_convo.followup) {
            /* "hey grok" inside a follow-up window is a fresh turn. */
            convo_note_user_turn(&s_convo, esp_timer_get_time());
            convo_on_listen(&s_convo, false, esp_timer_get_time());
            wake_hist_followup_close();
            voice_client_note_user_speech();
            arm_ms(followup_ms() > 8000 ? followup_ms() : 8000);
        }
        break;
    case GROKY_EVT_TALK:
        switch (voice_turn_on_tap((voice_phase_t)s_state, voice_client_speech_started())) {
        case VOICE_ACT_COMMIT:
            commit_turn();
            break;
        case VOICE_ACT_MISS:
            /* No beep: a miss goes quietly back to idle. */
            on_miss("tap with no speech");
            break;
        case VOICE_ACT_CANCEL:
            voice_client_cancel();
            convo_reset(&s_convo);
            enter(GROKY_STATE_IDLE);
            break;
        case VOICE_ACT_LISTEN:
            listen_for_user();
            break;
        case VOICE_ACT_IDLE:
            enter(GROKY_STATE_IDLE);
            break;
        default:
            break;
        }
        break;
    case GROKY_EVT_VAD_SPEECH:
        /* The AFE VAD flickers to speech on faint room noise. Only speech
         * server_vad also heard moves the deadline, and never past
         * CONVO_LISTEN_MAX_MS from the window opening (convo.c). */
        if (s_state == GROKY_STATE_LISTENING &&
            convo_on_vad_speech(&s_convo, esp_timer_get_time(), voice_client_speech_started())) {
            int ms = convo_listen_extend_ms(&s_convo, esp_timer_get_time(), s_convo.followup ? followup_ms() : 8000);
            if (ms > 0) {
                arm_ms(ms);
            }
        }
        break;
    case GROKY_EVT_THINK:
        if (s_state == GROKY_STATE_LISTENING) {
            /* server_vad committed the turn: keep listening while it works. */
            enter_thinking(true);
        }
        break;
    case GROKY_EVT_CONTINUE:
        if (s_state == GROKY_STATE_THINKING && s_think_listen) {
            ESP_LOGI(TAG, "more said while thinking, continuing the turn");
            voice_client_continue_turn();
            s_continuing = true;
            convo_note_user_turn(&s_convo, esp_timer_get_time());
            convo_on_listen(&s_convo, false, esp_timer_get_time());
            enter(GROKY_STATE_LISTENING);
        }
        break;
    case GROKY_EVT_ANSWER_WAIT:
        if (s_state == GROKY_STATE_THINKING && !s_think_listen) {
            apply_convo(convo_on_think_end(voice_client_reply_owed()));
        }
        break;
    case GROKY_EVT_SPEAK_START:
        if (s_state == GROKY_STATE_LISTENING || s_state == GROKY_STATE_THINKING ||
            s_state == GROKY_STATE_IDLE) {
            note_turn(UX_TURN_REPLY);
            enter(GROKY_STATE_SPEAKING);
        }
        break;
    case GROKY_EVT_SPEAK_END:
        if (s_state == GROKY_STATE_SPEAKING) {
            /* response.done comes when the server stops sending, not when
             * the speaker stops. Stay SPEAKING until the ring drains; then
             * think if a reply is still owed, else follow up or idle. */
            apply_convo(convo_on_speak_end(&s_convo, esp_timer_get_time(),
                                           audio_pipeline_playback_busy(), voice_client_reply_owed()));
        } else if (s_state == GROKY_STATE_THINKING) {
            /* A response that only called a tool ends here; its spoken
             * reply comes in the next response. */
            apply_convo(convo_on_think_end(voice_client_reply_owed()));
        }
        break;
    case GROKY_EVT_FOLLOWUP_END:
        /* A local stop or an end-phrase transcript. The transcript comes
         * after server_vad committed the turn: Groky is THINKING by then
         * (s_convo.followup already cleared) or speaking the reply to it. */
        if (voice_turn_on_end_phrase((voice_phase_t)s_state) == VOICE_ACT_CANCEL) {
            ESP_LOGI(TAG, "conversation ended: %s", evt->text);
            voice_client_cancel();
            convo_reset(&s_convo);
            enter(GROKY_STATE_IDLE);
        }
        break;
    case GROKY_EVT_WIFI_UP:
        if (s_state == GROKY_STATE_ERROR) {
            enter(GROKY_STATE_IDLE);
        }
        break;
    case GROKY_EVT_ERROR:
        note_turn(UX_TURN_ERROR);
        enter(GROKY_STATE_ERROR);
        if (strcmp(evt->text, "voice") == 0) {
            sounds_play_why("offline", "voice socket error");
        } else {
            sounds_play_why("error", evt->text[0] != '\0' ? evt->text : "error event");
        }
        break;
    case GROKY_EVT_LOCAL_DONE:
        note_turn(UX_TURN_CANCEL);
        convo_reset(&s_convo);
        enter(GROKY_STATE_IDLE);
        break;
    case GROKY_EVT_MISS:
        on_miss(evt->text[0] != '\0' ? evt->text : "empty turn");
        break;
    default:
        break;
    }
}

/* The current state's deadline passed (state_task polls it). */
static void on_deadline(void)
{
    voice_act_t act = voice_turn_on_silence((voice_phase_t)s_state, voice_client_speech_started());
    if (s_convo.followup && s_state == GROKY_STATE_LISTENING) {
        /* The Grok Bot answer still on its way (voice_client gives
         * up on it after 60 s) keeps listening. So does speech
         * server_vad heard, a turn in progress it commits (no second
         * response.create from here), up to CONVO_LISTEN_MAX_MS.
         * Room noise the AFE VAD alone flagged does not. */
        bool answer = convo_listen_while_owed(conversation_on(), voice_client_tool_reply_owed(),
                                              voice_client_awaiting_answer());
        int64_t now = esp_timer_get_time();
        if (convo_followup_deadline(&s_convo, now, voice_client_speech_started(), answer) ==
            CONVO_ACT_FOLLOWUP) {
            arm_ms(convo_listen_extend_ms(&s_convo, now, followup_ms()));
        } else {
            /* Nobody took the follow-up. Not a miss: no earcon. */
            ESP_LOGI(TAG, "follow-up window closed");
            convo_reset(&s_convo);
            enter(GROKY_STATE_IDLE);
        }
    } else if (act == VOICE_ACT_COMMIT) {
        int ms = convo_listen_hold_ms(&s_convo, esp_timer_get_time(), voice_client_speech_started(), 8000);
        if (ms > 0) {
            arm_ms(ms);
            ESP_LOGI(TAG, "server still hears speech, listening %d ms more for its commit", ms);
        } else {
            commit_turn();
        }
    } else if (act == VOICE_ACT_MISS) {
        on_miss("listen window timed out");
    } else if (s_state == GROKY_STATE_THINKING && voice_client_awaiting_answer() && !voice_client_tool_reply_owed()) {
        wait_for_reply();
    } else {
        enter(GROKY_STATE_IDLE);
    }
}

static void state_task(void *arg)
{
    (void)arg;
    convo_init(&s_convo, conversation_on());
    enter(GROKY_STATE_IDLE);
    while (true) {
        groky_event_t evt;
        /* 50 ms so the follow-up window opens close to the last sample. */
        if (event_bus_receive(&evt, 50)) {
            on_event(&evt);
        }
        if (s_state == GROKY_STATE_SPEAKING) {
            apply_convo(convo_tick(&s_convo, esp_timer_get_time(), audio_pipeline_playback_busy(),
                                   voice_client_reply_owed()));
        }
        if (s_state == GROKY_STATE_SPEAKING && esp_timer_get_time() > s_deadline_us &&
            !convo_speak_expired(audio_pipeline_playback_busy(), esp_timer_get_time() - s_speak_since_us)) {
            /* A long reply is still playing from the ring: not stuck. */
            arm_ms(1000);
        }
        if (s_state != GROKY_STATE_IDLE && esp_timer_get_time() > s_deadline_us) {
            on_deadline();
        }
        if (bot_store_tick(s_state != GROKY_STATE_IDLE)) {
            voice_client_refresh_session();
        }
    }
}

void state_machine_start(void)
{
    if (xTaskCreatePinnedToCoreWithCaps(state_task, "state", 6144, NULL, 4, NULL, tskNO_AFFINITY,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGE(TAG, "task create failed");
    }
}

const char *groky_state_name(groky_state_t state)
{
    switch (state) {
    case GROKY_STATE_IDLE:
        return "idle";
    case GROKY_STATE_LISTENING:
        return "listening";
    case GROKY_STATE_THINKING:
        return "thinking";
    case GROKY_STATE_SPEAKING:
        return "speaking";
    case GROKY_STATE_ERROR:
        return "error";
    default:
        return "unknown";
    }
}
