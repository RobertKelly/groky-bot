#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "convo.h"

/* Working dots: the site's "thinking" state (grok.com/product/bot), where
 * the body morphs into three dots that pulse in turn every 1.4 s.
 *
 * This decides, from the voice events, when the face shows the dots:
 *   - the realtime model is thinking: committed until its audio starts;
 *   - a Grok Bot ask is pending: from ask_grok_bot until the answer's audio
 *     starts (the answer arrives through /speak);
 *   - the gap after "checking" audio ends while that ask is pending.
 * Audio always wins: while Groky speaks, the talking face shows.
 *
 * The dots do not replace the face, and the face does not draw
 * them at all (face_vec_raster.h): the face keeps its size and its own
 * animation shows Groky is working.
 * The person can keep talking while it works, so a new listen turn (wake,
 * follow-up window, continuation) keeps a pending Grok Bot ask: the dots
 * stay on (under the listening face) until the answer speaks.
 * Pure C, no ESP-IDF types, so the host tests compile it.
 */

typedef enum {
    FACE_DOTS_EV_LISTENING = 0, /* wake word or tap: a new turn starts */
    FACE_DOTS_EV_COMMITTED,    /* server took the question */
    FACE_DOTS_EV_ASK_START,    /* ask_grok_bot queued for /v1/grokbot/ask */
    FACE_DOTS_EV_ASK_FAILED,   /* the ask could not be queued */
    FACE_DOTS_EV_SPEAK_ARRIVED,/* /speak delivered the Grok Bot answer */
    FACE_DOTS_EV_AUDIO_START,  /* first audio of a reply is playing */
    FACE_DOTS_EV_AUDIO_END,    /* reply playback finished */
    FACE_DOTS_EV_CANCEL,       /* tap/voice cancel, miss, error, disconnect */
    FACE_DOTS_EV_ASK_RESULT_PENDING, /* Grok Bot took the ask: the answer will come */
    FACE_DOTS_EV_ASK_RESULT_FAILED,  /* Grok Bot or network failed: no answer comes */
    FACE_DOTS_EV_RESPONSE_DONE,      /* the model's response finished */
} face_dots_event_t;

typedef enum {
    FACE_DOTS_OFF = 0,     /* show the app state's own face */
    FACE_DOTS_ON,          /* show the thinking dots */
    FACE_DOTS_HOLD_FRAME,  /* keep the current frame: the reply has not
                            * started, or its response has not finished */
} face_dots_view_t;

/* A pending ask gives up after this long with no /speak, so the dots
 * cannot stay forever if Grok Bot never answers. The voice client stops
 * waiting for the answer at the same point. */
#define FACE_DOTS_ASK_TIMEOUT_MS CONVO_ANSWER_WAIT_MS
/* The model never answered a committed turn. */
#define FACE_DOTS_THINK_TIMEOUT_MS 30000

typedef struct {
    bool listening;
    bool thinking;     /* committed, no audio yet */
    bool ask_pending;  /* ask_grok_bot sent, answer audio not started */
    bool speak_seen;   /* /speak arrived for the pending ask */
    bool audio;        /* a reply is playing */
    bool ask_failed;   /* the pending ask failed; cleared at response end */
    bool ask_settled;  /* the pending ask got its result */
    bool response_open;/* a response is in flight (response.created .. done) */
    int64_t think_ms;
    int64_t ask_ms;
} face_dots_t;

void face_dots_init(face_dots_t *d);
void face_dots_event(face_dots_t *d, face_dots_event_t ev, int64_t now_ms);
/* Applies timeouts. Call before reading face_dots_show(). */
void face_dots_tick(face_dots_t *d, int64_t now_ms);
bool face_dots_show(const face_dots_t *d);
face_dots_view_t face_dots_view(const face_dots_t *d);

/* Dots that come back within this long resume thinking_loop where they
 * left off instead of replaying the entry morph. */
#define FACE_DOTS_RESUME_MS 4000

/* Where the dots start when they (re)appear.
 * left_ms: when the dots last left, <0 if never. resume_frame: the
 * thinking_loop frame they left from, <0 if unknown.
 * Returns the thinking_loop frame to resume at, or -1 for the entry. */
int face_dots_resume_frame(int64_t left_ms, int64_t now_ms, int resume_frame);

/* thinking_loop phase (0..41) shown by sequence `which` (0 entry, 1 loop)
 * at `frame`, or -1 if the dots have not formed yet. */
int face_dots_phase(int which, int frame);

/* Firmware side (face_dots_esp.c). */
void face_dots_post(face_dots_event_t ev);
face_dots_view_t face_dots_view_now(void);
