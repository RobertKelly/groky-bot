#include "commands.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_memory_utils.h"
#include "esp_mn_iface.h"
#include "esp_mn_models.h"
#include "esp_mn_speech_commands.h"
#include "esp_timer.h"
#include "model_path.h"
#include "sdkconfig.h"

#include "audio_pipeline.h"
#include "command_gate.h"
#include "internal_call.h"
#include "event_bus.h"
#include "face.h"
#include "moods.h"
#include "sounds.h"
#include "state_machine.h"
#include "voice_client.h"
#include "voice_turn.h"
#include "wake_hist.h"

static const char *TAG = "cmd";

enum {
    CMD_STOP = COMMAND_ID_STOP,
    CMD_CANCEL = 2,
    CMD_VOL_UP = COMMAND_ID_VOL_UP,
    CMD_VOL_DOWN = COMMAND_ID_VOL_DOWN,
    CMD_MUTE = COMMAND_ID_MUTE,
    CMD_UNMUTE = COMMAND_ID_UNMUTE,
    CMD_CANCEL_TIMER = 20,
    CMD_TIME = 21,
    CMD_SLEEP = 22,
    CMD_WAKE = 23,
    CMD_TIMER = 100
};

static const esp_mn_iface_t *s_mn;
static model_iface_data_t *s_model;
static bool s_ready;
static int s_suppress;
static bool s_latched;
static int16_t s_chunk[2048];
static int s_fill;
static int64_t s_aec_speech_until_us;

void commands_note_aec_speech(bool aec_speech)
{
    if (aec_speech) {
        s_aec_speech_until_us = esp_timer_get_time() + (int64_t)COMMAND_STOP_SPEECH_HOLD_MS * 1000;
    }
}

static bool commands_aec_speech_held(void)
{
    return s_aec_speech_until_us != 0 && esp_timer_get_time() < s_aec_speech_until_us;
}

static void add_phrase(int id, const char *phrase)
{
    esp_err_t err = esp_mn_commands_add(id, phrase);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "command rejected: %s", phrase);
    }
}

static void commands_start_here(void);

static esp_err_t commands_start_job(void *arg)
{
    (void)arg;
    commands_start_here();
    return ESP_OK;
}

void commands_start(void)
{
    int probe = 0;
    if (!esp_ptr_internal(&probe)) {
        (void)run_on_internal_stack(commands_start_job, NULL);
        return;
    }
    commands_start_here();
}

static void commands_start_here(void)
{
    srmodel_list_t *models = esp_srmodel_init("model");
    if (models == NULL) {
        ESP_LOGW(TAG, "no model partition, offline commands disabled");
        return;
    }
    char *name = esp_srmodel_filter(models, ESP_MN_PREFIX, ESP_MN_ENGLISH);
    if (name == NULL) {
        ESP_LOGW(TAG, "English MultiNet is not in the model partition");
        return;
    }
    s_mn = esp_mn_handle_from_name(name);
    if (s_mn == NULL || s_mn->create == NULL) {
        return;
    }
    s_model = s_mn->create(name, 4000);
    if (s_model == NULL) {
        return;
    }
    esp_mn_commands_alloc(s_mn, s_model);
    esp_mn_commands_clear();
    /* stop, cancel, and wake up false-fire while idle. what time is it
     * is answered by realtime. "stop" is loaded for the speaking window
     * and the follow-up window; commands_feed ignores it in every other
     * state. "thanks" and "thank you" are not loaded: they would false-fire
     * on ordinary speech. They end a follow-up through the cloud transcript
     * (voice_turn_is_end_phrase). */
    add_phrase(CMD_STOP, "stop");
    add_phrase(CMD_STOP, "stop talking");
    add_phrase(CMD_VOL_UP, "volume up");
    add_phrase(CMD_VOL_DOWN, "volume down");
    add_phrase(CMD_MUTE, "mute");
    add_phrase(CMD_UNMUTE, "unmute");
    add_phrase(CMD_CANCEL_TIMER, "cancel the timer");
    add_phrase(CMD_SLEEP, "go to sleep");
    static const char *numbers[] = {
        "one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten",
    };
    char phrase[48];
    for (int i = 0; i < 10; i++) {
        snprintf(phrase, sizeof(phrase), "set a timer for %s minute%s", numbers[i], i == 0 ? "" : "s");
        add_phrase(CMD_TIMER + (i + 1), phrase);
    }
    esp_mn_error_t *errors = esp_mn_commands_update();
    if (errors != NULL && errors->num > 0) {
        ESP_LOGW(TAG, "%d commands were not accepted", errors->num);
    }
    if (s_mn->set_det_threshold != NULL) {
        int engine = command_engine_threshold_x10k(CONFIG_GROKY_MN_DET_THRESHOLD);
        s_mn->set_det_threshold(s_model, (float)engine / 10000.0f);
        ESP_LOGI(TAG, "detection threshold %d/10000, command gate %d", engine, COMMAND_MIN_X10K);
    }
    s_ready = true;
    ESP_LOGI(TAG, "MultiNet %s ready, detect chunk %d samples", name,
             s_mn->get_samp_chunksize(s_model));
}

#if CONFIG_GROKY_AUDIO_DIAG
static int64_t s_diag_us;
static esp_mn_state_t s_last_mn = ESP_MN_STATE_DETECTING;
static int s_last_id;
static int s_last_milli;
static char s_last_phrase[48];

static void diag_note(esp_mn_state_t state, int id, int milli, const char *phrase)
{
    s_last_mn = state;
    s_last_id = id;
    s_last_milli = milli;
    snprintf(s_last_phrase, sizeof(s_last_phrase), "%s", phrase != NULL ? phrase : "");
    int64_t now = esp_timer_get_time();
    if (s_diag_us == 0) {
        s_diag_us = now;
    }
    if (now - s_diag_us < 1000000) {
        return;
    }
    const char *name = "detecting";
    if (state == ESP_MN_STATE_DETECTED) {
        name = "detected";
    } else if (state == ESP_MN_STATE_TIMEOUT) {
        name = "timeout";
    }
    ESP_LOGI(TAG, "multinet %s top id %d prob %d.%03d \"%s\"", name, id, milli / 1000,
             milli % 1000, s_last_phrase);
    s_diag_us = now;
}
#endif

static void handle(int id)
{
    if (id >= CMD_TIMER + 1 && id <= CMD_TIMER + 10) {
        face_start_minutes(id - CMD_TIMER);
        sounds_play("done");
        event_bus_post(GROKY_EVT_LOCAL_DONE, 0, NULL);
        return;
    }
    switch (id) {
    case CMD_STOP:
        if (voice_turn_on_stop((voice_phase_t)state_machine_state()) != VOICE_ACT_CANCEL) {
            break;
        }
        ESP_LOGI(TAG, "stop");
        voice_client_cancel();
        event_bus_post(GROKY_EVT_LOCAL_DONE, 0, NULL);
        break;
    case CMD_CANCEL:
        break;
    case CMD_VOL_UP:
        audio_pipeline_adjust_volume(10);
        sounds_play("done");
        break;
    case CMD_VOL_DOWN:
        audio_pipeline_adjust_volume(-10);
        sounds_play("done");
        break;
    case CMD_MUTE:
        audio_pipeline_set_muted(true);
        sounds_play("done");
        break;
    case CMD_UNMUTE:
        audio_pipeline_set_muted(false);
        sounds_play("done");
        break;
    case CMD_CANCEL_TIMER:
        face_cancel_timers();
        sounds_play("done");
        break;
    case CMD_SLEEP:
        moods_set_asleep(true);
        event_bus_post(GROKY_EVT_LOCAL_DONE, 0, NULL);
        sounds_play("done");
        break;
    case CMD_WAKE:
        moods_set_asleep(false);
        sounds_play_why("wake", "wake command");
        wake_hist_add(WAKE_HIST_COMMAND, NULL, 0, 0, 0, 0);
        break;
    default:
        break;
    }
}

bool commands_feed(const int16_t *samples, int count)
{
    groky_state_t state = state_machine_state();
    bool speaking = state == GROKY_STATE_SPEAKING;
    /* Listening and thinking belong to realtime. A local match was playing
     * an earcon and dropping the mic audio. Stop is the exception: while
     * Groky itself is speaking, and in the follow-up window, where it
     * ends the conversation (command_feed_mode). */
    command_feed_t mode = command_feed_mode(state == GROKY_STATE_LISTENING, state == GROKY_STATE_THINKING,
                                            state_machine_followup());
    if (mode == COMMAND_FEED_OFF) {
        s_suppress = 0;
        s_latched = false;
        s_fill = 0;
        return false;
    }
    if (!s_ready || s_mn == NULL || samples == NULL || count <= 0) {
        return false;
    }
    static groky_state_t s_fed = GROKY_STATE_IDLE;
    if (state != s_fed) {
        s_fed = state;
        s_fill = 0;
        s_latched = false;
        s_suppress = 0;
        if (s_mn->clean != NULL) {
            s_mn->clean(s_model);
        }
    }
    int chunk = s_mn->get_samp_chunksize(s_model);
    if (chunk <= 0 || chunk > (int)(sizeof(s_chunk) / sizeof(s_chunk[0]))) {
        return s_suppress > 0;
    }
    bool handled = false;
    int offset = 0;
    while (offset < count) {
        int room = chunk - s_fill;
        int take = count - offset;
        if (take > room) {
            take = room;
        }
        memcpy(s_chunk + s_fill, samples + offset, (size_t)take * sizeof(int16_t));
        s_fill += take;
        offset += take;
        if (s_fill < chunk) {
            break;
        }
        s_fill = 0;
        esp_mn_state_t heard = s_mn->detect(s_model, s_chunk);
        esp_mn_results_t *live = s_mn->get_results(s_model);
        int live_id = (live != NULL && live->num > 0) ? live->command_id[0] : 0;
        float live_prob = (live != NULL && live->num > 0) ? live->prob[0] : 0.0f;
        int live_milli = (int)(live_prob * 1000.0f);
        if (live_milli < 0) {
            live_milli = 0;
        }
        const char *live_phrase = (live != NULL && live->string[0] != '\0') ? live->string : "";
#if CONFIG_GROKY_AUDIO_DIAG
        diag_note(heard, live_id, live_milli, live_phrase);
#endif
        if (heard == ESP_MN_STATE_TIMEOUT) {
            /* The 4 s window ends the recognition. clean() restarts it
             * so an always-on listener does not stay silent. */
            s_latched = false;
            if (s_mn->clean != NULL) {
                s_mn->clean(s_model);
            }
            continue;
        }
        if (heard != ESP_MN_STATE_DETECTED) {
            s_latched = false;
            continue;
        }
        if (s_latched) {
            continue;
        }
        s_latched = true;
        ESP_LOGI(TAG, "detected \"%s\" id %d prob %d.%03d", live_phrase, live_id, live_milli / 1000,
                 live_milli % 1000);
        if (!command_accept(live_id, live_prob)) {
            ESP_LOGI(TAG, "id %d below command gate", live_id);
            continue;
        }
        /* Echo of Groky's own voice sits under this. 0.85 keeps a
         * quiet "stop" in the room from landing, and idle ignores it.
         * Mute and volume need 0.60. A 0.225 "mute" used to silence
         * the speaker until reboot. */
        if (speaking) {
            const char *why;
            if (command_gate_speech(live_id, live_prob, true, commands_aec_speech_held()) == COMMAND_ACT_STOP) {
                handle(CMD_STOP);
            } else if ((why = command_gate_reject(live_id, live_prob, true)) != NULL) {
                ESP_LOGI(TAG, "%s", why);
            }
            continue;
        }
        if (mode == COMMAND_FEED_STOP_ONLY) {
            /* In a follow-up window "stop" ends the conversation. Nothing
             * else acts here: no earcon, and the mic audio keeps going up. */
            if (command_gate_followup(live_id, live_prob) == COMMAND_ACT_STOP) {
                ESP_LOGI(TAG, "stop in follow-up window");
                event_bus_post(GROKY_EVT_FOLLOWUP_END, 0, "stop");
            } else if (live_id == CMD_STOP) {
                ESP_LOGI(TAG, "follow-up stop below threshold");
            }
            continue;
        }
        if (live_id == CMD_STOP) {
            /* Idle ignores stop: it false-fires there. */
            continue;
        }
        if (command_is_speaker(live_id)) {
            const char *why = command_gate_reject(live_id, live_prob, false);
            if (why != NULL) {
                ESP_LOGI(TAG, "%s", why);
                continue;
            }
        }
        handle(live_id);
        handled = true;
    }
    if (handled) {
        s_suppress = 30;
        return true;
    }
    if (s_suppress > 0) {
        s_suppress--;
        return true;
    }
    return false;
}

bool commands_ready(void)
{
    return s_ready;
}
