#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

void voice_client_start(void);
void voice_client_prefetch_token(void);
/* Read the saved voice from NVS once, from a task whose stack is in internal RAM. */
void voice_client_load_voice(void);
void voice_client_set_uplink(bool enable);
/* Idle: drop leftover mic audio unless a wake is waiting on reconnect. */
void voice_client_on_idle(void);
/* Listening window ended. Flush mic audio and stop. server_vad commits. */
void voice_client_finish_turn(bool keep_listening);
/* True after input_audio_buffer.speech_started for this uplink. */
bool voice_client_speech_started(void);
/* response.cancel, flush playback, drop buffered mic audio. */
void voice_client_cancel(void);
/* True between an accepted ask_grok_bot and the end of its spoken answer. */
bool voice_client_awaiting_answer(void);
/* A spoken reply is still to come: a tool call whose output is not sent,
 * a reply requested with a tool output that has not started, or a Grok Bot
 * answer. Expires after CONVO_TOOL_REPLY_MAX_MS (tools) or the answer
 * wait. */
bool voice_client_reply_owed(void);
/* A tool's spoken reply is owed (not a Grok Bot answer). */
bool voice_client_tool_reply_owed(void);
/* The person spoke again while thinking: cancel the reply that has not
 * spoken and keep the uplink open for the rest of the turn. */
void voice_client_continue_turn(void);
/* A continued turn came to nothing: ask for the reply to the first request. */
void voice_client_resume_reply(void);
esp_err_t voice_client_submit_text(const char *text);
/* connect-on-wake (CONFIG_GROKY_VOICE_CONNECT_ON_WAKE): a turn needs the
 * xAI session. Flags the demand and wakes voice_task, which connects if the
 * session is down; never blocks, safe from any task. why is a static string
 * for the log ("wake", "turn", "speak"). */
void voice_client_link_demand(const char *why);
void voice_client_push_audio(const int16_t *pcm, size_t samples);

/* Wake word heard: open the uplink now and queue the pre-roll ahead of the
 * live mic frames. Works while the session is still connecting. */
void voice_client_begin_capture(const int16_t *pcm, size_t samples);
/* The person talked over Groky: drop the reply's audio (flush and
 * everything still in flight), cancel it on the server if it is still
 * streaming and truncate it to what was heard. Without the full-duplex
 * uplink it then captures with the speech that triggered this; with it
 * (voice_client_duplex_uplink) the person's words are already upstream and
 * the pre-roll is not sent. */
void voice_client_barge_in(const int16_t *pcm, size_t samples);
/* barge-stop */
/* Entering SPEAKING in a conversation: keep the uplink open through the
 * reply (full duplex). The next set_uplink(true) is a new turn. */
void voice_client_set_uplink_speaking(void);
/* The uplink is open through the reply now. */
bool voice_client_duplex_uplink(void);
/* Bumped on each server speech_started over the reply. */
unsigned voice_client_server_speech_seq(void);
/* The device heard the person (not Groky's echo) just now. */
void voice_client_note_user_speech(void);
/* True only while a server reply is actively streaming audio (false once
 * output_audio.done or response.done lands, while playback drains). */
bool voice_client_reply_streaming(void);

/* Active xAI Realtime voice (persisted in NVS key "voice"). */
const char *voice_client_get_voice(void);
/* Validate case-insensitively against the 28 built-in voices, save to NVS,
 * and send a mid-session session.update when connected. */
bool voice_client_set_voice(const char *name);
void voice_client_refresh_session(void);
/* Cycle to the next voice in the 28-voice list, persist, and apply live. */
const char *voice_client_next_voice(void);
const char *voice_client_input_transport(void);
const char *voice_client_last_session_error(void);
