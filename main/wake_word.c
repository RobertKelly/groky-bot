#include "wake_word.h"

#include "esp_afe_sr_iface.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "audio_pipeline.h"
#include "afe_pcm.h"
#include "barge.h"
#include "command_gate.h"
#include "groky.h"
#include "convo.h"
#include "preroll.h"
#include "commands.h"
#include "event_bus.h"
#include "face_level.h"
#include "moods.h"
#include "state_machine.h"
#include "voice_client.h"
#include "micro_wake.h"
#include "mww_decide.h"
#include "wake_hist.h"

static const char *TAG = "wake";

/* Last CONVO_PREROLL_RING_MS of AFE output. Written after each frame's
 * wake check, so a pre-roll taken at detection holds the frames before the
 * live one, and the live frame is then pushed once by the normal path. */
static preroll_t s_pre;
/* Onset of the latest speech burst, fed in step with s_pre. */
static preroll_onset_t s_onset;
static int16_t *s_pre_out;
static size_t s_pre_out_cap;
static barge_t s_barge;
/* Live frames held after a bare "hey grok" until the person speaks. */
static wake_hold_t s_hold;
/* Speech caught inside the echo guard, sent when the guard ends on it. */
static echo_catch_t s_catch;
static groky_state_t s_seen_state = GROKY_STATE_IDLE;
/* barge-stop: last server speech_started over the reply already weighed,
 * and whether the last fire sent the pre-roll (no full-duplex uplink). */
static unsigned s_server_seq_seen;
static bool s_barge_preroll;

static size_t ms_samples(int ms)
{
    return (size_t)GROKY_SAMPLE_RATE_HZ * (size_t)ms / 1000u;
}

static size_t take_preroll_samples(size_t want)
{
    if (s_pre_out == NULL) {
        return 0;
    }
    return preroll_tail(&s_pre, want, s_pre_out, s_pre_out_cap);
}

static size_t take_preroll(int ms)
{
    return take_preroll_samples(ms_samples(ms));
}

/* "hey grok": open the uplink first, then tell the state machine. No
 * sound: the face shows listening. A tick here goes into the open capture
 * and the AEC reference, and the AFE output then reads silence (rms 0)
 * for the whole listen window while the raw mics still carry speech.
 * Nothing may reach the speaker while the
 * capture is open; tests/test_wake_capture_quiet.py holds that. */
static void start_capture(void)
{
    /* The person has the turn: no echo tail when the reply stops. */
    barge_skip_tail(&s_barge);
    preroll_wake_plan_t plan =
        preroll_wake_plan(&s_onset, ms_samples(CONVO_PREROLL_MS), ms_samples(CONVO_PREROLL_LEAD_MS),
                          ms_samples(CONVO_PREROLL_MAX_MS), ms_samples(CONVO_PREROLL_STALE_MS),
                          ms_samples(CONVO_WAKE_PHRASE_MAX_MS), ms_samples(CONVO_WAKE_TALKING_MS),
                          ms_samples(CONVO_WAKE_KEEP_QUIET_MS));
    size_t n = 0;
    if (s_pre_out != NULL) {
        n = preroll_range(&s_pre, plan.skip, plan.send, s_pre_out, s_pre_out_cap);
    }
    if (plan.hold && n > 0) {
        /* Only the wake phrase so far: hold the pause after it. */
        wake_hold_start(&s_hold, ms_samples(CONVO_WAKE_HOLD_MAX_MS));
    } else {
        wake_hold_cancel(&s_hold);
    }
    voice_client_begin_capture(s_pre_out, n);
    ESP_LOGI(TAG, "wake pre-roll %u ms, quiet trimmed %u ms, %s", (unsigned)(n * 1000u / GROKY_SAMPLE_RATE_HZ),
             (unsigned)(plan.skip * 1000u / GROKY_SAMPLE_RATE_HZ),
             s_hold.active ? "holding for speech" : "live");
    event_bus_post(GROKY_EVT_WAKE, 0, NULL);
}

/* Sends the newest want samples of the pre-roll ring (the live frame is
 * the newest), or the live frame alone if the ring is unavailable. */
static void push_newest(const int16_t *frame, size_t frame_samples, size_t want)
{
    if (want == frame_samples || s_pre_out == NULL) {
        voice_client_push_audio(frame, frame_samples);
        return;
    }
    size_t n = take_preroll_samples(want);
    if (n < frame_samples) {
        voice_client_push_audio(frame, frame_samples);
        return;
    }
    voice_client_push_audio(s_pre_out, n);
}

/* Barge-in belongs to conversation mode, with the follow-up window. */
static bool barge_enabled(void)
{
#ifdef CONFIG_GROKY_CONVERSATION_MODE
    return true;
#else
    return false;
#endif
}

/* Groky is speaking and the person talks over it. Stop the reply, keep
 * what they said, and listen. Returns true when it fired.
 * barge-stop: barge.c fires after BARGE_HOLD_MS, or when the server's VAD
 * hears speech the device heard too (barge_server_speech). Until then the
 * reply plays on untouched. A fire mutes the DAC at once, then flushes and
 * cancels the reply. */
static bool check_barge(const afe_fetch_result_t *result, const int16_t *pcm, int samples)
{
    groky_state_t state = state_machine_state();
    int64_t now = esp_timer_get_time();
    if (state != s_seen_state) {
        s_seen_state = state;
        if (state == GROKY_STATE_SPEAKING) {
            barge_reset(&s_barge, now);
        } else if (state == GROKY_STATE_THINKING) {
            barge_reset(&s_barge, now - (int64_t)BARGE_ARM_MS * 1000);
        }
    }
    unsigned seq = voice_client_server_speech_seq();
    bool server_speech = seq != s_server_seq_seen;
    s_server_seq_seen = seq;
    if (!barge_enabled() || (state != GROKY_STATE_SPEAKING && state != GROKY_STATE_THINKING) || samples <= 0 ||
        pcm == NULL || audio_pipeline_is_mic_muted() || moods_asleep()) {
        return false;
    }
    int frame_ms = samples * 1000 / GROKY_SAMPLE_RATE_HZ;
    int mic = barge_rms(pcm, (size_t)samples);
    int ref = audio_pipeline_ref_rms();
    bool fired = barge_feed(&s_barge, now, frame_ms, result->vad_state == VAD_SPEECH, mic, ref);
    if (barge_person_confirmed(&s_barge, now)) {
        /* This frame is the person, not Groky: a server speech_started
         * over the reply is theirs. */
        voice_client_note_user_speech();
    }
    if (!fired && server_speech) {
        fired = barge_server_speech(&s_barge, now);
        ESP_LOGI(TAG, "server heard speech over the reply: %s",
                 fired ? "the device heard it too, stop" : "the device did not, Groky's own voice");
    }
    if (!fired) {
        return false;
    }
    wake_hist_add(WAKE_HIST_BARGE, NULL, 0, 0, 0, 0);
    if (state == GROKY_STATE_THINKING) {
        ESP_LOGI(TAG, "barge-in while thinking mic rms %d ref rms %d, cancelling the pending reply", mic, ref);
        voice_client_cancel();
        event_bus_post(GROKY_EVT_LOCAL_DONE, 0, NULL);
        return true;
    }
    audio_pipeline_set_hush(true);
    /* Only the speech that fired, not the reply that came before it. */
    size_t n = take_preroll(barge_keep_ms(&s_barge, CONVO_BARGE_PREROLL_MS));
    ESP_LOGI(TAG, "barge-in mic rms %d ref rms %d held %d, run %d ms over %d ms, keeping %u ms", mic, ref,
             s_barge.ref_hold, s_barge.fired_run_ms, s_barge.fired_span_ms,
             (unsigned)(n * 1000u / GROKY_SAMPLE_RATE_HZ));
    /* Over the full-duplex uplink the person's words are already upstream
     * and barge_in sends no pre-roll; the live frame goes up as usual. */
    s_barge_preroll = !voice_client_duplex_uplink();
    voice_client_barge_in(s_pre_out, n);
    audio_pipeline_set_hush(false);
    event_bus_post(GROKY_EVT_WAKE, 0, NULL);
    return true;
}

static bool session_busy(void)
{
    groky_state_t state = state_machine_state();
    return state == GROKY_STATE_LISTENING || state == GROKY_STATE_THINKING ||
           state == GROKY_STATE_SPEAKING;
}

/* microWakeWord "Hey Grok Bot" / "Hey Groky" on the AFE output, so AEC and noise
 * suppression stay in front of it. True when it opens a capture; the loop
 * then runs start_capture() before this frame reaches the pre-roll, and the
 * live frame goes up the normal way.
 * Between sessions only, with the mic live: a session, or a muted mic,
 * pauses it, and it restarts from a clean state (1 s warm-up) after.
 * Asleep still hears it: wake from sleep, unmute the speaker, play nothing.
 * A frame held on the device for a local command feeds the model but cannot wake. */
static bool micro_wake_check(const int16_t *pcm, int samples, bool local)
{
    static mww_gate_t s_gate = MWW_GATE_WAKE;
    if (!micro_wake_ready()) {
        return false;
    }
    bool muted = audio_pipeline_is_mic_muted();
    mww_gate_t gate = mww_gate(muted, session_busy(), state_machine_followup());
    mww_gate_t prev = s_gate;
    s_gate = gate;
    if (gate == MWW_GATE_PAUSE) {
        return false;
    }
    if (mww_gate_resets(prev, gate)) {
        micro_wake_reset("session over or mic live again");
    }
    if (pcm == NULL || samples <= 0) {
        return false;
    }
    micro_wake_hit_t hit;
    bool detected = micro_wake_feed(pcm, (size_t)samples, &hit);
    if (!detected || local) {
        if (!local) {
            int i;
            int n = micro_wake_model_count();
            for (i = 0; i < n; i++) {
                micro_wake_hit_t score;
                if (micro_wake_model_score(i, &score)) {
                    wake_hist_observe(i, score.name, score.peak_milli, score.avg_milli, score.cutoff_milli, 0);
                }
            }
        }
        return false;
    }
    if (gate == MWW_GATE_LISTEN) {
        ESP_LOGI(TAG, "%s in the follow-up window: window avg %d/1000 over %d > cutoff %d/1000, listening on as a new turn",
                 hit.name, hit.avg_milli, hit.window, hit.cutoff_milli);
        wake_hist_add(WAKE_HIST_FOLLOWUP, hit.name, hit.peak_milli, hit.avg_milli, hit.cutoff_milli, 0);
        event_bus_post(GROKY_EVT_WAKE, 0, NULL);
        return false;
    }
    moods_set_asleep(false);
    if (audio_pipeline_is_muted()) {
        ESP_LOGI(TAG, "unmute on wake");
        audio_pipeline_set_muted(false);
    }
    ESP_LOGI(TAG, "%s: window avg %d/1000 over %d > cutoff %d/1000 (prob %d/1000), capture starts now",
             hit.name, hit.avg_milli, hit.window, hit.cutoff_milli, hit.prob_milli);
    wake_hist_add(WAKE_HIST_WAKE, hit.name, hit.peak_milli, hit.avg_milli, hit.cutoff_milli, 0);
    return true;
}

static void wake_task(void *arg)
{
    (void)arg;
    while (!audio_pipeline_afe_ready() && !audio_pipeline_afe_failed()) {
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    if (!audio_pipeline_afe_ready()) {
        ESP_LOGW(TAG, "AFE unavailable, wake word idle");
        vTaskDeleteWithCaps(NULL);
        return;
    }

    {
        size_t ring = (size_t)GROKY_SAMPLE_RATE_HZ * CONVO_PREROLL_RING_MS / 1000u;
        int16_t *buf = heap_caps_malloc(ring * sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        s_pre_out_cap = ring;
        s_pre_out = heap_caps_malloc(ring * sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        preroll_init(&s_pre, buf, buf != NULL ? ring : 0);
        preroll_onset_init(&s_onset);
        if (buf == NULL || s_pre_out == NULL) {
            ESP_LOGW(TAG, "pre-roll buffers failed, capture starts at the wake");
        }
    }
    const esp_afe_sr_iface_t *afe = audio_pipeline_afe();
    esp_afe_sr_data_t *data = audio_pipeline_afe_data();
    int mono_cap = afe->get_fetch_chunksize(data);
    int16_t *afe_mono = NULL;
    if (mono_cap > 0) {
        afe_mono = heap_caps_malloc((size_t)mono_cap * sizeof(int16_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    commands_start();
    if (micro_wake_start()) {
        int n = micro_wake_model_count();
        if (n == 1) {
            ESP_LOGI(TAG, "listening for %s (microWakeWord)", micro_wake_model_name(0));
        } else if (n == 2) {
            ESP_LOGI(TAG, "listening for %s or %s (microWakeWord)", micro_wake_model_name(0),
                     micro_wake_model_name(1));
        } else {
            ESP_LOGI(TAG, "listening for %s, %s or %s (microWakeWord)", micro_wake_model_name(0),
                     micro_wake_model_name(1), micro_wake_model_name(2));
        }
    } else {
        ESP_LOGW(TAG, "microWakeWord unavailable: no wake word, push-to-talk and commands still work");
    }

    while (true) {
        if (audio_pipeline_ota_parked()) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        afe_fetch_result_t *result = afe->fetch(data);
        if (result == NULL || result->ret_value != ESP_OK) {
            /* fetch() blocks while a frame is pending. An immediate
             * error must not spin this core or the idle task misses
             * the watchdog. A good frame is not delayed. */
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        static vad_state_t previous_vad = VAD_SILENCE;
        int samples = 0;
        if (result->data != NULL && result->data_size > 0) {
            samples = result->data_size / (int)sizeof(int16_t);
        }
        const int16_t *pcm = afe_pcm_frame(result->data, result->raw_data, result->raw_data_channels,
                                           result->trigger_channel_id, samples, afe_mono, mono_cap);
#if CONFIG_GROKY_AUDIO_DIAG
        static int logged_fetch;
        static int64_t afe_diag_us;
        static uint64_t afe_sq;
        static uint32_t afe_n;
        static int afe_peak;
        static int fetch_peak;
        static int raw_peak[3];
        if (!logged_fetch) {
            logged_fetch = 1;
            ESP_LOGI(TAG, "AFE fetch %d bytes (%d samples), vad %d, channel %d, raw channels %d", result->data_size,
                     samples, (int)result->vad_state, result->trigger_channel_id, result->raw_data_channels);
        }
        if (pcm != NULL) {
            for (int i = 0; i < samples; i++) {
                int sample = pcm[i];
                int mag = sample < 0 ? -sample : sample;
                if (mag > afe_peak) {
                    afe_peak = mag;
                }
                afe_sq += (uint64_t)mag * (uint64_t)mag;
            }
            afe_n += (uint32_t)samples;
        }
        if (result->data != NULL) {
            for (int i = 0; i < samples; i++) {
                int sample = result->data[i];
                int mag = sample < 0 ? -sample : sample;
                if (mag > fetch_peak) {
                    fetch_peak = mag;
                }
            }
        }
        if (result->raw_data != NULL && result->raw_data_channels > 1) {
            int channels = result->raw_data_channels;
            if (channels > 3) {
                channels = 3;
            }
            for (int i = 0; i < samples; i++) {
                for (int ch = 0; ch < channels; ch++) {
                    int sample = result->raw_data[i * result->raw_data_channels + ch];
                    int mag = sample < 0 ? -sample : sample;
                    if (mag > raw_peak[ch]) {
                        raw_peak[ch] = mag;
                    }
                }
            }
        }
        int64_t now = esp_timer_get_time();
        if (afe_diag_us == 0) {
            afe_diag_us = now;
        }
        if (now - afe_diag_us >= 1000000 && afe_n > 0) {
            uint32_t mean = (uint32_t)(afe_sq / afe_n);
            uint32_t guess = mean > 0 ? mean : 0;
            if (guess > 0) {
                uint32_t next = (guess + mean / guess) / 2;
                while (next < guess) {
                    guess = next;
                    next = (guess + mean / guess) / 2;
                }
            }
            ESP_LOGI(TAG, "afe rms %u peak %d fetch peak %d channel %d raw peak %d %d %d vad %s", (unsigned)guess,
                     afe_peak, fetch_peak, result->trigger_channel_id, raw_peak[0], raw_peak[1], raw_peak[2],
                     result->vad_state == VAD_SPEECH ? "speech" : "silence");
            afe_sq = 0;
            afe_n = 0;
            afe_peak = 0;
            fetch_peak = 0;
            raw_peak[0] = raw_peak[1] = raw_peak[2] = 0;
            afe_diag_us = now;
        }
#endif
        commands_note_aec_speech(result->vad_state == VAD_SPEECH &&
                                 barge_rms(pcm, (size_t)samples) >= COMMAND_STOP_SPEECH_RMS &&
                                 (state_machine_state() != GROKY_STATE_SPEAKING ||
                                  esp_timer_get_time() >= s_barge.armed_at_us));
        bool local = samples > 0 && commands_feed(pcm, samples);
        bool wake = micro_wake_check(pcm, samples, local);
        if (wake) {
            start_capture();
        }
        if (samples > 0) {
            preroll_write(&s_pre, pcm, (size_t)samples);
            preroll_onset_feed(&s_onset, (size_t)samples, result->vad_state == VAD_SPEECH,
                               ms_samples(CONVO_PREROLL_GAP_MS));
        }
        /* Echo guard: the end of a reply and the room ringing after it. */
        int64_t guard_now = esp_timer_get_time();
        barge_note_playback(&s_barge, guard_now, audio_pipeline_playback_busy(),
                            audio_pipeline_playback_drain_ms());
        bool echo_tail = barge_echo_guard(&s_barge, guard_now);
        /* Barge-in pre-roll already holds this frame; do not push it twice. */
        bool barged = !local && check_barge(result, pcm, samples);
        if (audio_pipeline_is_mic_muted() || moods_asleep() || local) {
            previous_vad = result->vad_state;
            continue;
        }
        bool woke_now = wake;
        if (result->vad_state == VAD_SPEECH) {
            static int64_t vad_us;
            int64_t now_us = esp_timer_get_time();
            if (previous_vad != VAD_SPEECH || now_us - vad_us > 1000000) {
                event_bus_post(GROKY_EVT_VAD_SPEECH, 0, NULL);
                vad_us = now_us;
            }
        }
        previous_vad = result->vad_state;
        if (samples > 0 && state_machine_state() == GROKY_STATE_LISTENING) {
            face_level_mic_feed(pcm, (size_t)samples);
        }
        /* A follow-up window opens as the reply drains; its first frames are
         * Groky's own voice. Drop them rather than send them as the user's,
         * but if the person is already talking when the guard ends, their
         * words from inside it go up too (echo_catch_feed). */
        if (barged) {
            echo_catch_init(&s_catch);
            wake_hold_cancel(&s_hold);
        }
        /* A fire without the full-duplex uplink sent the pre-roll, which
         * already holds this frame. */
        if ((!barged || !s_barge_preroll) && pcm != NULL && samples > 0 && !woke_now) {
            bool speech = result->vad_state == VAD_SPEECH;
            size_t lead = ms_samples(CONVO_PREROLL_LEAD_MS);
            /* The mic stays open while thinking, so a reply that
             * starts before SPEAKING is entered must not go up as the
             * person's words: nothing is sent while the speaker plays.
             * wake-duplex-barge: "plays" means reply audio has arrived. From
             * response.created to the first delta the speaker is silent and
             * the person's words go up (they continue the turn).
             * barge-stop: in a conversation the uplink stays open through
             * the reply (voice_client_set_uplink_speaking) and the
             * echo-cancelled mic goes up the whole time, hushed or not; the
             * server's VAD hears the person too. Only the tail after the
             * reply is held back (barge_uplink_guard). */
            bool duplex = voice_client_duplex_uplink();
            bool audible = audio_pipeline_playback_audible();
            bool speaker = !duplex && audible;
            bool guard = barge_uplink_guard(duplex, audible, audio_pipeline_playback_busy(), echo_tail);
            size_t send = echo_catch_feed(&s_catch, (size_t)samples, guard, speaker, speech, lead);
            if (state_machine_state() != GROKY_STATE_SPEAKING &&
                barge_user_speech(&s_barge, esp_timer_get_time(), samples * 1000 / GROKY_SAMPLE_RATE_HZ, speech, guard,
                                  audio_pipeline_playback_busy(), echo_tail, barge_rms(pcm, (size_t)samples),
                                  audio_pipeline_ref_rms())) {
                /* Outside the reply and its tail, the device VAD hears the
                 * person: a server turn that began over the reply is theirs. */
                voice_client_note_user_speech();
            }
            if (send > 0) {
                size_t held = wake_hold_feed(&s_hold, (size_t)samples, speech, lead);
                if (held == 0) {
                    send = 0;
                } else if (held > send) {
                    send = held;
                }
            }
            if (send > 0) {
                push_newest(pcm, (size_t)samples, send);
            }
        }
    }
}

void wake_word_start(void)
{
    /* Below the AFE task (core 1, priority 5) so that task drains the
     * feed ring. fetch() blocks, so this task still yields. */
    if (xTaskCreatePinnedToCoreWithCaps(wake_task, "wake", 16384, NULL, 4, NULL, 1,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGE(TAG, "task create failed");
    }
}
