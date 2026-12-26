#include "face_dots.h"

void face_dots_init(face_dots_t *d)
{
    *d = (face_dots_t){0};
}

void face_dots_event(face_dots_t *d, face_dots_event_t ev, int64_t now_ms)
{
    switch (ev) {
    case FACE_DOTS_EV_LISTENING:
        /* A new listen turn. A Grok Bot answer still on its way stays
         * pending: the person may keep talking while it works. */
        d->listening = true;
        d->thinking = false;
        d->audio = false;
        break;
    case FACE_DOTS_EV_COMMITTED:
        d->listening = false;
        d->thinking = true;
        d->response_open = true;
        d->think_ms = now_ms;
        break;
    case FACE_DOTS_EV_ASK_START:
        d->ask_pending = true;
        d->speak_seen = false;
        d->ask_failed = false;
        d->ask_settled = false;
        d->ask_ms = now_ms;
        break;
    case FACE_DOTS_EV_ASK_RESULT_PENDING:
        if (d->ask_pending) {
            d->ask_settled = true;
        }
        break;
    case FACE_DOTS_EV_ASK_RESULT_FAILED:
        if (d->ask_pending) {
            d->ask_failed = true;
            d->ask_settled = true;
        }
        break;
    case FACE_DOTS_EV_RESPONSE_DONE:
        d->response_open = false;
        /* The reply to a failed ask has ended and no /speak will come. */
        if (d->ask_pending && d->ask_failed && !d->speak_seen) {
            d->ask_pending = false;
            d->ask_failed = false;
        }
        /* The model's turn ended without audio (no reply, or only a tool
         * call whose ask is tracked separately). */
        d->thinking = false;
        break;
    case FACE_DOTS_EV_ASK_FAILED:
        d->ask_pending = false;
        d->speak_seen = false;
        d->ask_failed = false;
        break;
    case FACE_DOTS_EV_SPEAK_ARRIVED:
        if (d->ask_pending) {
            d->speak_seen = true;
        }
        break;
    case FACE_DOTS_EV_AUDIO_START:
        d->audio = true;
        d->response_open = true;
        d->thinking = false;
        d->listening = false;
        /* The answer itself is speaking: the ask is done. The "checking"
         * line plays before /speak arrives, so the ask stays pending. */
        if (d->ask_pending && d->speak_seen) {
            d->ask_pending = false;
            d->speak_seen = false;
        }
        break;
    case FACE_DOTS_EV_AUDIO_END:
        d->audio = false;
        break;
    case FACE_DOTS_EV_CANCEL:
        face_dots_init(d);
        break;
    }
}

void face_dots_tick(face_dots_t *d, int64_t now_ms)
{
    if (d->thinking && now_ms - d->think_ms > FACE_DOTS_THINK_TIMEOUT_MS) {
        d->thinking = false;
    }
    if (d->ask_pending && now_ms - d->ask_ms > FACE_DOTS_ASK_TIMEOUT_MS) {
        d->ask_pending = false;
        d->speak_seen = false;
    }
}

bool face_dots_show(const face_dots_t *d)
{
    if (d->audio) {
        return false;
    }
    return d->ask_pending || (d->thinking && !d->listening);
}

face_dots_view_t face_dots_view(const face_dots_t *d)
{
    if (d->audio) {
        return FACE_DOTS_OFF;
    }
    if (d->ask_pending) {
        return FACE_DOTS_ON;
    }
    if (d->listening) {
        return FACE_DOTS_OFF;
    }
    if (d->thinking || d->ask_pending) {
        return FACE_DOTS_ON;
    }
    /* Between response.created and the first audio the talking face is not
     * up yet, and after the last audio but before response.done the reply
     * may still continue. Hold the frame instead of flashing idle. */
    if (d->response_open) {
        return FACE_DOTS_HOLD_FRAME;
    }
    return FACE_DOTS_OFF;
}

int face_dots_resume_frame(int64_t left_ms, int64_t now_ms, int resume_frame)
{
    if (left_ms < 0 || resume_frame < 0 || now_ms - left_ms > FACE_DOTS_RESUME_MS) {
        return -1;
    }
    return resume_frame;
}

int face_dots_phase(int which, int frame)
{
    int loop;
    if (which == 1) {
        loop = frame;
    } else if (which == 0) {
        /* Entry frame 44 equals thinking_loop frame 11 (checked on the pack). */
        if (frame < 33) {
            return -1;
        }
        loop = frame - 33;
    } else {
        return -1;
    }
    if (loop < 0) {
        return -1;
    }
    return loop % 42;
}
