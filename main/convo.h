#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Alexa-style conversation rules. Pure C, no ESP-IDF types, so the host
 * tests compile this file.
 *
 * - Capture starts at the wake word, with a short pre-roll. The wake plays
 *   no sound: anything on the speaker while capture is open reaches the
 *   AEC and leaves the AFE output silent for the turn.
 * - After Groky answers and its audio has drained, the mic stays open for
 *   a follow-up window without "hey grok".
 * - The uplink drains its backlog faster than real time.
 * - server_vad gets an explicit silence window, dropped again if the server
 *   rejects it.
 */

/* Follow-up window after a reply has finished playing. */
#define CONVO_FOLLOWUP_MS 15000
/* Hard cap on one listen window, from the moment it opened. Only speech
 * server_vad confirmed (input_audio_buffer.speech_started) moves the
 * deadline at all; the AFE VAD alone flickers to speech on faint room
 * noise (afe rms 19 peak 101). Speech the server heard but never commits
 * still cannot keep Groky listening past this. */
#define CONVO_LISTEN_MAX_MS 20000
/* A reply that finishes within this long of the last user turn is part of
 * the conversation. Covers a Grok Bot answer that arrives through /speak. */
#define CONVO_ENGAGED_MS 60000
/* Reply playback ring, PSRAM only (16 kHz mono: 30 s is 960 KB). The
 * server streams a reply 2-5x faster than real time. A smaller ring makes
 * the realtime websocket task wait for room inside its DATA handler while
 * holding the client lock, so sends behind it fail and the reply stops.
 * 30 s takes a long reply whole, so the handler does not wait. */
#define CONVO_PLAY_RING_MS 30000
/* Longest wait for ring room per reply chunk, on the websocket task. Far
 * under CONVO_WS_SEND_WAIT_MS, the lock wait of every realtime send. */
#define CONVO_PLAY_WRITE_MS 400
#define CONVO_WS_SEND_WAIT_MS 2000
/* Longest wait for the playback ring to drain after response.done. With
 * the ring taking a reply whole, response.done can come with all of it
 * still queued, so this covers a full ring plus a margin. */
#define CONVO_DRAIN_WAIT_MAX_MS (CONVO_PLAY_RING_MS + 2000)

/* Wake pre-roll. MultiNet reports "hey grok" after the whole utterance
 * ends, so a one-breath "hey grok, what time is it" is already over when
 * it fires (about 1.1 s after speech began). The pre-roll goes
 * back to the onset of that speech burst (preroll_onset_*), plus a lead-in
 * because the AFE VAD flags speech late. The speech span is capped at
 * CONVO_PREROLL_MAX_MS; the quiet between the last word and the match
 * (under CONVO_PREROLL_STALE_MS) is always kept. Never under
 * CONVO_PREROLL_MS. */
#define CONVO_PREROLL_MS 600
#define CONVO_PREROLL_LEAD_MS 300
#define CONVO_PREROLL_MAX_MS 3000
/* A pause shorter than this does not start a new burst (the comma in
 * "hey grok, what time is it"). */
#define CONVO_PREROLL_GAP_MS 700
/* MultiNet fires within a second of the phrase ending. A burst that ended
 * longer ago than this did not wake us: fall back to CONVO_PREROLL_MS so
 * an old remark in the room is not sent. */
#define CONVO_PREROLL_STALE_MS 1500
/* Longest wake pre-roll: s_uplink takes it in one push. */
#define CONVO_PREROLL_TOTAL_MAX_MS (CONVO_PREROLL_MAX_MS + CONVO_PREROLL_STALE_MS)
/* Wake hold (preroll_wake_plan, wake_hold_*). A burst no longer than
 * CONVO_WAKE_PHRASE_MAX_MS is the wake phrase alone. Quiet of at most
 * CONVO_WAKE_TALKING_MS at the match means they are still talking. The
 * phrase goes up with CONVO_WAKE_KEEP_QUIET_MS of the quiet after it, far
 * under CONVO_VAD_SILENCE_MS, then live frames wait for speech for up to
 * CONVO_WAKE_HOLD_MAX_MS. */
#define CONVO_WAKE_PHRASE_MAX_MS 1200
#define CONVO_WAKE_TALKING_MS 160
#define CONVO_WAKE_KEEP_QUIET_MS 120
#define CONVO_WAKE_HOLD_MAX_MS 3000

/* Barge-in keeps the speech that triggered it. */
#define CONVO_BARGE_PREROLL_MS 600
/* Pre-roll ring in the wake task (PSRAM, 160 KB): the longest pre-roll. */
#define CONVO_PREROLL_RING_MS 5000

/* Most 20 ms uplink frames sent per voice loop pass. */
#define CONVO_UPLINK_BURST_FRAMES 12
/* wake-duplex-barge: the voice loop slept 20 ms after every burst even with
 * a backlog left, so a 3 s one-breath pre-roll reached the server about
 * 0.25 s later than it had to and server_vad committed the turn that much
 * later. With at least this many frames still queued (and the socket able
 * to take them) the loop only yields one tick before the next burst. One
 * frame is what live capture adds per pass, so it does not count. */
#define CONVO_UPLINK_CATCHUP_FRAMES 2

/* server_vad end-of-turn silence. xAI documents 0-10000 ms and no default
 * in the spec; integrations ship 900 ms. */
#define CONVO_VAD_SILENCE_MS 900

/* Reply playback starts after this much audio is buffered. */
#define CONVO_PLAY_START_MS 160

/* SPEAKING times out 60 s after it starts (state_machine.c). With the ring
 * taking a reply whole, a reply still playing then is not stuck: the
 * deadline moves on while playback is busy, up to this hard cap. A dead
 * socket releases the ring (voice_client.c), so busy always ends. */
#define CONVO_SPEAK_DEADLINE_MS 60000
#define CONVO_SPEAK_MAX_MS 180000

/* Longest wait for a tool's spoken reply (get_time, set_timer, the ask
 * hand-off) before Groky gives up and idles. */
#define CONVO_TOOL_REPLY_MAX_MS 20000
/* Longest wait for a Grok Bot answer through /speak. */
#define CONVO_ANSWER_WAIT_MS 60000

typedef enum {
    CONVO_ACT_NONE = 0,
    CONVO_ACT_IDLE,
    CONVO_ACT_FOLLOWUP,
    /* A spoken reply is still owed (a tool call is out, or Grok Bot has
     * the question): show thinking, keep the mic closed, no follow-up. */
    CONVO_ACT_THINK,
} convo_act_t;

typedef struct {
    int enabled;
    int followup;      /* current LISTENING window is a follow-up */
    int draining;      /* reply done, waiting for playback to drain */
    int heard;         /* speech in the current follow-up window */
    int64_t drain_since_us;
    int64_t last_user_us; /* last wake, tap or follow-up speech; 0 = never */
    int64_t window_us;    /* when the current listen window opened */
} convo_t;

void convo_init(convo_t *c, bool enabled);
/* Wake, tap or barge-in: a user turn starts now. */
void convo_note_user_turn(convo_t *c, int64_t now_us);
/* Entered LISTENING at now_us. followup says whether it is the follow-up
 * window. */
void convo_on_listen(convo_t *c, bool followup, int64_t now_us);
/* Confirmed speech heard while listening. */
void convo_on_speech(convo_t *c, int64_t now_us);
/* The AFE VAD flagged speech while listening (GROKY_EVT_VAD_SPEECH).
 * server_heard: server_vad sent speech_started for this uplink. Without it
 * the flag is room noise: nothing is noted and false is returned, so the
 * listen deadline stays where it is. With it the speech is noted and true
 * says the deadline may move (convo_listen_extend_ms). */
bool convo_on_vad_speech(convo_t *c, int64_t now_us, bool server_heard);
/* How far to move the listen deadline from now: window_ms, but never past
 * CONVO_LISTEN_MAX_MS after the window opened. 0 when the cap is reached. */
int convo_listen_extend_ms(const convo_t *c, int64_t now_us, int window_ms);
/* The follow-up window's deadline passed. FOLLOWUP keeps listening (re-arm
 * with convo_listen_extend_ms); IDLE closes the window quietly, no earcon.
 * answer_listen: only a Grok Bot answer is owed and Groky listens for it
 * (convo_listen_while_owed); it keeps listening and the cap starts over,
 * voice_client gives up on the answer after CONVO_ANSWER_WAIT_MS. Speech
 * the server confirmed keeps it open up to CONVO_LISTEN_MAX_MS; server_vad
 * commits it from there. Anything else closes. */
convo_act_t convo_followup_deadline(convo_t *c, int64_t now_us, bool server_heard, bool answer_listen);
int convo_listen_hold_ms(const convo_t *c, int64_t now_us, bool server_heard, int window_ms);
/* Left the reply without a follow-up (cancel, error, idle). */
void convo_reset(convo_t *c);

/* response.done while SPEAKING. NONE means stay SPEAKING until the
 * playback ring drains; convo_tick then says what to do. reply_owed: a
 * tool call or a Grok Bot answer is still to come (the ask may not be
 * accepted yet when response.done arrives). Owed wins over the
 * follow-up and over idle, also with conversation mode off. */
convo_act_t convo_on_speak_end(convo_t *c, int64_t now_us, bool playback_busy, bool reply_owed);
convo_act_t convo_tick(convo_t *c, int64_t now_us, bool playback_busy, bool reply_owed);
/* response.done while THINKING (a response that only called a tool, or
 * produced no audio). THINK while a reply is owed, else IDLE. */
convo_act_t convo_on_think_end(bool reply_owed);

/* The SPEAKING deadline passed. True when it should end the reply: the
 * speaker is idle, or the reply has played for CONVO_SPEAK_MAX_MS. */
bool convo_speak_expired(bool playback_busy, int64_t speaking_for_us);

/* The person can keep talking while Groky works. The mic stays open
 * while a server_vad turn is thinking, and while only a Grok Bot answer is
 * out (it comes later through /speak, the realtime session is free). A tool reply (get_time, set_timer, the ask
 * hand-off) comes next on the realtime socket: the mic stays closed for it.
 * Nothing goes up while Groky's speaker plays (wake_word.c). */

/* Speech the server heard while thinking continues the turn: the response
 * that has not spoken yet is cancelled, the person keeps talking, and the
 * next commit answers both (the first request is already in the
 * conversation). Not once the reply is audible, and not with a tool out. */
bool convo_may_continue(bool thinking_uplink_open, bool reply_audible, bool tool_owed);

typedef enum {
    CONVO_UPLINK_SHUT = 0,
    CONVO_UPLINK_OPEN,
    CONVO_UPLINK_AFTER_FINISH,
} convo_uplink_t;

convo_uplink_t convo_reply_uplink(bool finishing, bool closing, bool reopen);

/* A reply is owed: listen for more (true) or think with the mic closed. */
bool convo_listen_while_owed(bool conversation, bool tool_owed, bool answer_owed);

/* A /speak line (a Grok Bot answer, a notification) waits rather than talk
 * over the person or collide with a reply in progress. */
bool convo_defer_spoken(bool user_speaking, bool thinking, bool speaking, bool response_live);

/* A continued turn ended with nothing usable (empty commit, no speech):
 * the first request is still unanswered, so ask for the reply (THINK)
 * instead of going idle. */
convo_act_t convo_on_miss(bool continuing);

/* Listen window timed out. True when it should end quietly: a follow-up
 * window nobody spoke into is not a miss and plays no earcon. */
bool convo_quiet_timeout(const convo_t *c, bool heard);

/* Frames to send this pass for a backlog. At least 1, at most the burst. */
int convo_uplink_burst(size_t backlog_bytes, size_t frame_bytes);
/* True when the voice loop should send again after one tick instead of
 * sleeping a full pass: it can send now and CONVO_UPLINK_CATCHUP_FRAMES or
 * more are still queued. */
bool convo_uplink_catching_up(bool can_send, size_t backlog_bytes, size_t frame_bytes);

/* The silence window is sent until the server rejects one session.update. */
bool convo_vad_tune_allowed(int failures);
