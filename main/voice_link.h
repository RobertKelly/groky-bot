#pragma once

/* connect-on-wake: when the xAI Realtime socket should be open.
 *
 * xAI bills a server_vad session for as long as it is open, so with
 * CONFIG_GROKY_VOICE_CONNECT_ON_WAKE the socket opens only on demand (a
 * wake, a tap, a /speak line) and closes once the conversation is over and
 * Groky is back to idle. These are the rules; voice_client.c gathers the
 * inputs and does the socket work. Pure C (no ESP-IDF, FreeRTOS or
 * sdkconfig) so the host tests run them. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Idle this long, with nothing pending, before the session closes. Lets the
 * IDLE transition and the cleanup it queues (input_audio_buffer.clear) go
 * out first, and absorbs a wake that follows the end of a turn at once. */
#define VOICE_LINK_IDLE_GRACE_MS 600
#define VOICE_LINK_IDLE_KEEP_MS 90000
/* A response asked for (a /speak text turn) that never started stops
 * holding the session open after this. */
#define VOICE_LINK_RESPONSE_WAIT_MS 20000
/* Idle this long closes the session whatever else claims to be pending:
 * past every other wait (the Grok Bot answer gives up after 60 s), so a
 * stuck flag never bills an idle session for long. */
#define VOICE_LINK_IDLE_MAX_MS 120000
/* One on-demand connect (token, socket, session.update, session.updated)
 * gets this long, the token fetch included. The 8 s uplink buffer
 * holds the mic audio for the whole of it. */
#define VOICE_LINK_CONNECT_BUDGET_MS 8000
#define VOICE_LINK_TOKEN_TTL_MS 300000
#define VOICE_LINK_TOKEN_MARGIN_MS 60000

/* Why the last session (or attempt) ended. */
typedef enum {
    VOICE_LINK_END_BOOT = 0,  /* no session yet */
    VOICE_LINK_END_IDLE,      /* closed on purpose: idle, nothing pending */
    VOICE_LINK_END_FAILED,    /* never reached session.updated */
    VOICE_LINK_END_LOST,      /* was ready, then the socket went away */
} voice_link_end_t;

/* What voice_task does before the next connect. */
typedef enum {
    VOICE_LINK_WAIT = 0,  /* no socket: block until there is demand */
    VOICE_LINK_RETRY,     /* a conversation lost its socket: back off, reconnect */
    VOICE_LINK_CONNECT,   /* demand is waiting: connect now */
} voice_link_next_t;

/* Top of voice_task. demand: a wake, tap or /speak line asked for the
 * session. active: a conversation is in progress (listening, thinking,
 * speaking, or the mic uplink is open). Without demand only a conversation
 * that lost its socket mid-session reconnects; boot, an idle close and a
 * failed connect wait for the next demand. */
voice_link_next_t voice_link_next(voice_link_end_t last, bool demand, bool active);

/* How a session ended. ready: session.updated came. idle_close: voice_task
 * closed it because voice_link_idle_close said so. */
voice_link_end_t voice_link_ended(bool ready, bool idle_close);

/* A snapshot of everything that keeps an open session open. */
typedef struct {
    bool idle;              /* the state machine is IDLE */
    int64_t quiet_ms;       /* since the last demand, state change or reply end */
    bool demand;            /* a demand is waiting (a wake as the session idles) */
    bool uplink_busy;       /* mic uplink open, or buffered audio still to flush */
    bool playback_busy;     /* reply audio still playing or streaming */
    bool response_pending;  /* a response asked for, or live */
    bool reply_owed;        /* tool reply or Grok Bot answer still to come */
    bool spoken_waiting;    /* deferred /speak lines */
    bool outbound_waiting;  /* outbound messages not sent yet */
    bool test_running;      /* the direct-voice self test is running (it has
                             * its own timeout and ends the hold itself) */
    bool conversed;
} voice_link_idle_t;

/* The quiet clock (quiet_ms) restarts: Groky is not idle, a demand
 * came, or the self test is running (it counts as activity, so the grace
 * runs from its end). Only these restart it, so a pending flag that never clears cannot
 * hold the session past VOICE_LINK_IDLE_MAX_MS. */
bool voice_link_restarts_quiet(const voice_link_idle_t *in);

/* True when the open session should close now: idle and quiet for
 * VOICE_LINK_IDLE_GRACE_MS with nothing pending (uplink, playback, a
 * response asked for within VOICE_LINK_RESPONSE_WAIT_MS, a reply owed,
 * deferred /speak lines, unsent messages), or quiet for
 * VOICE_LINK_IDLE_MAX_MS whatever is pending. Never with a demand
 * waiting, while the self test runs, or outside IDLE (follow-up window,
 * thinking, speaking). */
bool voice_link_idle_close(const voice_link_idle_t *in);

/* The on-demand connect has used up VOICE_LINK_CONNECT_BUDGET_MS. */
bool voice_link_connect_expired(int64_t elapsed_ms);

int64_t voice_link_token_left_ms(bool have, int64_t age_ms, bool same_key);
bool voice_link_token_retry(bool cached, bool connected, bool retried);

/* Outbound messages left in the queue when a session ends. */
typedef enum {
    VOICE_LINK_MSG_OTHER = 0,   /* cancel, clear, truncate, tool output, voice update */
    VOICE_LINK_MSG_TEXT_TURN,   /* conversation.item.create of a user message */
    VOICE_LINK_MSG_SPOKEN,      /* conversation.item.create of a force_message */
    VOICE_LINK_MSG_RESPONSE,    /* response.create */
} voice_link_msg_t;

voice_link_msg_t voice_link_msg_kind(const char *json);

/* Walks the queue in order. Only turns a new session can still answer are
 * kept: /speak text turns, each with the response.create that follows it,
 * and spoken lines. Everything else (response.cancel,
 * input_audio_buffer.clear, truncate, tool outputs for the old session's
 * calls) means nothing to a fresh session, and a cancel with nothing to
 * cancel is a server error. *after_text carries whether the previous kept
 * message was a text turn; start it false. */
bool voice_link_keep_queued(voice_link_msg_t kind, bool *after_text);
