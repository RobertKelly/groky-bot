#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

/* Pure turn rules. No ESP-IDF types, so the host tests compile this file. */

#define VOICE_SESSION_LIFETIME_US (14LL * 60 * 1000000)
#define VOICE_LISTEN_SILENCE_MS 8000
#define VOICE_BACKOFF_MIN_MS 500
#define VOICE_BACKOFF_MAX_MS 8000

typedef enum {
    VOICE_PHASE_IDLE = 0,
    VOICE_PHASE_LISTENING = 1,
    VOICE_PHASE_THINKING = 2,
    VOICE_PHASE_SPEAKING = 3,
} voice_phase_t;

typedef enum {
    VOICE_ACT_NONE = 0,
    VOICE_ACT_LISTEN,
    /* Stop sending mic audio and wait for the server's speech_stopped.
     * This does not send input_audio_buffer.commit. */
    VOICE_ACT_COMMIT,
    VOICE_ACT_IDLE,
    VOICE_ACT_CANCEL,
    /* Uplink ended with no speech_started. Play the miss earcon. */
    VOICE_ACT_MISS,
} voice_act_t;

typedef enum {
    VOICE_SPEAK_USER = 0,
    VOICE_SPEAK_FORCE,
} voice_speak_t;

bool voice_turn_input_uses_binary(bool echoed_binary);

/* Keep a response.created that follows confirmed mic audio or a local
 * text/tool/scripted turn. Unconfirmed responses are cancelled. */
bool voice_turn_may_create_response(bool audio_confirmed, bool local_turn);

/* input_audio_buffer.commit is ignored while turn_detection is server_vad. */
bool voice_turn_send_commit(bool server_vad);

/* Mic turns: the server creates the response after committed, so the
 * client sends none. A local turn sends one. already_sent blocks a second
 * create on the same trigger so it cannot collide with the server. */
bool voice_turn_send_response_create(bool server_auto_responds, bool already_sent, bool local_turn);

/* A commit error before any confirmation is an empty buffer, not a reply. */
bool voice_turn_commit_failed(bool commit_sent, bool audio_confirmed);

voice_speak_t voice_turn_classify_speak(const char *text);
/* Copies the words after GROKY_SAY: into out. Returns false otherwise. */
bool voice_turn_speak_line(const char *text, char *out, int out_len);

bool voice_turn_should_reconnect(bool idle, int64_t age_us, bool closed_or_error);

/* Realtime socket liveness: a deadline for session.updated, websocket
 * ping/pong so a half-open TLS socket reports DISCONNECTED, and a reconnect
 * on any failed send. */
#define VOICE_READY_TIMEOUT_US (15LL * 1000 * 1000)
#define VOICE_WS_PING_INTERVAL_SEC 30
#define VOICE_WS_PINGPONG_TIMEOUT_SEC 10

/* True when the socket has been up for VOICE_READY_TIMEOUT_US or longer and
 * the server still has not confirmed the session. */
bool voice_turn_ready_timed_out(bool connected, bool session_ready, int64_t connected_age_us);
/* True when esp_websocket_client_send_text reported a failure (< 0). */
bool voice_turn_send_should_reconnect(int sent_bytes);

#define VOICE_SEND_BUSY_TRIES_MAX 3
#define VOICE_RX_LIVE_MS 1500

typedef enum {
    VOICE_SEND_DONE = 0,
    VOICE_SEND_RETRY,
    VOICE_SEND_LOST,
    VOICE_SEND_BUSY,
} voice_send_t;

bool voice_turn_rx_live(int64_t now_us, int64_t last_rx_us);
voice_send_t voice_turn_send_verdict(int sent_bytes, bool ws_connected, bool loss_seen, int busy_tries,
                                     bool rx_live);
bool voice_turn_send_busy_keeps_session(voice_send_t verdict);
int voice_turn_next_backoff_ms(int backoff_ms);

bool voice_turn_uplink_allowed(voice_phase_t phase);
bool voice_turn_cancel_unsolicited(voice_phase_t phase, bool local_turn);

voice_act_t voice_turn_on_wake(voice_phase_t phase);
voice_act_t voice_turn_on_tap(voice_phase_t phase, bool heard);
voice_act_t voice_turn_on_silence(voice_phase_t phase, bool heard);
voice_act_t voice_turn_on_stop(voice_phase_t phase);

/* Server VAD events while the mic streams. speech_stopped alone does not end
 * the turn: a short blip can get speech_stopped while the server never
 * commits it, and stopping the uplink there loses the rest of the
 * question. The turn ends on committed, the server's word
 * that it took the audio. Without one, the mic keeps streaming and the
 * listen timeout (re-armed by local speech) closes the turn. */
voice_act_t voice_turn_on_speech_stopped(voice_phase_t phase);
voice_act_t voice_turn_on_committed(voice_phase_t phase);

/* Whether a function_call_output needs a response.create after it.
 * An accepted ask_grok_bot gets none: the model already said one short
 * "Let me check" line, and the answer comes later as a GROKY_SAY. */
bool voice_turn_tool_wants_reply(const char *tool, bool accepted);

/* True when an ask's 2xx answer says {"status":"pending"}: the question
 * was taken and the answer comes later (Grok Bot callback or /speak). */
bool voice_turn_ask_accepted(int status, const char *body);

/* Conversation mode: after a reply Groky keeps listening for a
 * follow-up without a wake word, and speech over a reply barges in. */
typedef enum {
    CONV_ACT_NONE = 0,
    /* Open the follow-up window: listening, mic on, no wake word. */
    CONV_ACT_FOLLOWUP,
    /* Stay as is: a Grok Bot answer is still on its way. */
    CONV_ACT_WAIT_ANSWER,
    /* End the conversation and go idle. */
    CONV_ACT_END,
    /* Cut the reply and take the new speech as a turn. */
    CONV_ACT_BARGE_IN,
} conv_act_t;

/* Playback of a reply ended (or a reply had no audio). */
conv_act_t voice_turn_conv_on_reply_end(bool enabled, voice_phase_t phase, bool awaiting_answer);
/* The follow-up window ran out. */
conv_act_t voice_turn_conv_on_window_timeout(bool followup, bool heard);
/* Server VAD heard speech while Groky was speaking. */
conv_act_t voice_turn_conv_on_speech_started(bool enabled, voice_phase_t phase);
/* "stop", "that's all", "that is all", "goodbye", "bye", "never mind". */
/* Also "thanks" and "thank you". The whole transcript must be the phrase:
 * "thanks for the help" and "stop the timer" are not. */
bool voice_turn_is_end_phrase(const char *transcript);
/* GROKY_EVT_FOLLOWUP_END: a local "stop" in the follow-up window or a user
 * transcript that is an end phrase. The transcript arrives after server_vad
 * committed the turn, so Groky is usually THINKING (enter() has cleared
 * the follow-up flag by then), or already SPEAKING the answer to "thanks".
 * LISTENING, THINKING and SPEAKING all CANCEL: the response in flight is
 * cancelled and the conversation ends. IDLE (and error) is NONE. Only an end
 * phrase posts the event, so a /speak line or tool reply is never cut by it. */
voice_act_t voice_turn_on_end_phrase(voice_phase_t phase);

/* Removes every sentence that mentions GROKY_SAY from model-facing text
 * (session instructions, tool descriptions), in place. The prefix is a
 * wire tag for lines sent to the device (/speak, the Grok Bot callback);
 * a model that is told about
 * it starts saying it. A
 * sentence ends at . ! or ? followed by a space or the end. Returns how
 * many sentences were removed. */
int voice_turn_scrub_say(char *text);
