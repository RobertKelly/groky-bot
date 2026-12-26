#include "convo.h"

void convo_init(convo_t *c, bool enabled)
{
    if (c == 0) {
        return;
    }
    c->enabled = enabled ? 1 : 0;
    c->followup = 0;
    c->draining = 0;
    c->heard = 0;
    c->drain_since_us = 0;
    c->last_user_us = 0;
    c->window_us = 0;
}

void convo_note_user_turn(convo_t *c, int64_t now_us)
{
    if (c == 0) {
        return;
    }
    c->last_user_us = now_us != 0 ? now_us : 1;
    c->draining = 0;
}

void convo_on_listen(convo_t *c, bool followup, int64_t now_us)
{
    if (c == 0) {
        return;
    }
    c->followup = followup ? 1 : 0;
    c->heard = 0;
    c->draining = 0;
    c->window_us = now_us;
}

void convo_on_speech(convo_t *c, int64_t now_us)
{
    if (c == 0) {
        return;
    }
    if (c->followup && !c->heard) {
        c->window_us = now_us;
    }
    c->heard = 1;
    if (c->followup) {
        c->last_user_us = now_us != 0 ? now_us : 1;
    }
}

bool convo_on_vad_speech(convo_t *c, int64_t now_us, bool server_heard)
{
    if (c == 0 || !server_heard) {
        return false;
    }
    convo_on_speech(c, now_us);
    return true;
}

int convo_listen_extend_ms(const convo_t *c, int64_t now_us, int window_ms)
{
    if (c == 0 || window_ms <= 0) {
        return 0;
    }
    int64_t left_us = c->window_us + (int64_t)CONVO_LISTEN_MAX_MS * 1000 - now_us;
    if (left_us <= 0) {
        return 0;
    }
    if (left_us < (int64_t)window_ms * 1000) {
        return (int)(left_us / 1000);
    }
    return window_ms;
}

int convo_listen_hold_ms(const convo_t *c, int64_t now_us, bool server_heard, int window_ms)
{
    if (c == 0 || !c->enabled || !server_heard) {
        return 0;
    }
    return convo_listen_extend_ms(c, now_us, window_ms);
}

convo_act_t convo_followup_deadline(convo_t *c, int64_t now_us, bool server_heard, bool answer_listen)
{
    if (c == 0 || !c->followup) {
        return CONVO_ACT_IDLE;
    }
    if (answer_listen) {
        c->window_us = now_us;
        return CONVO_ACT_FOLLOWUP;
    }
    if ((server_heard || c->heard) && convo_listen_extend_ms(c, now_us, 1) > 0) {
        return CONVO_ACT_FOLLOWUP;
    }
    return CONVO_ACT_IDLE;
}

void convo_reset(convo_t *c)
{
    if (c == 0) {
        return;
    }
    c->followup = 0;
    c->draining = 0;
    c->heard = 0;
}

static bool engaged(const convo_t *c, int64_t now_us)
{
    if (!c->enabled || c->last_user_us == 0) {
        return false;
    }
    return now_us - c->last_user_us <= (int64_t)CONVO_ENGAGED_MS * 1000;
}

/* Playback has finished (or never ran): what the reply end leads to. */
static convo_act_t after_reply(const convo_t *c, int64_t now_us, bool reply_owed)
{
    if (reply_owed) {
        return CONVO_ACT_THINK;
    }
    return engaged(c, now_us) ? CONVO_ACT_FOLLOWUP : CONVO_ACT_IDLE;
}

convo_act_t convo_on_speak_end(convo_t *c, int64_t now_us, bool playback_busy, bool reply_owed)
{
    if (c == 0) {
        return reply_owed ? CONVO_ACT_THINK : CONVO_ACT_IDLE;
    }
    if (!reply_owed && !engaged(c, now_us)) {
        c->draining = 0;
        return CONVO_ACT_IDLE;
    }
    if (playback_busy) {
        c->draining = 1;
        c->drain_since_us = now_us;
        return CONVO_ACT_NONE;
    }
    c->draining = 0;
    return after_reply(c, now_us, reply_owed);
}

convo_act_t convo_tick(convo_t *c, int64_t now_us, bool playback_busy, bool reply_owed)
{
    if (c == 0 || !c->draining) {
        return CONVO_ACT_NONE;
    }
    if (!playback_busy || now_us - c->drain_since_us >= (int64_t)CONVO_DRAIN_WAIT_MAX_MS * 1000) {
        c->draining = 0;
        return after_reply(c, now_us, reply_owed);
    }
    return CONVO_ACT_NONE;
}

convo_act_t convo_on_think_end(bool reply_owed)
{
    return reply_owed ? CONVO_ACT_THINK : CONVO_ACT_IDLE;
}

bool convo_speak_expired(bool playback_busy, int64_t speaking_for_us)
{
    if (!playback_busy) {
        return true;
    }
    return speaking_for_us >= (int64_t)CONVO_SPEAK_MAX_MS * 1000;
}

bool convo_quiet_timeout(const convo_t *c, bool heard)
{
    if (c == 0) {
        return false;
    }
    return c->followup && !heard && !c->heard;
}

int convo_uplink_burst(size_t backlog_bytes, size_t frame_bytes)
{
    if (frame_bytes == 0) {
        return 1;
    }
    size_t frames = backlog_bytes / frame_bytes;
    if (frames < 1) {
        return 1;
    }
    if (frames > CONVO_UPLINK_BURST_FRAMES) {
        return CONVO_UPLINK_BURST_FRAMES;
    }
    return (int)frames;
}

bool convo_uplink_catching_up(bool can_send, size_t backlog_bytes, size_t frame_bytes)
{
    if (!can_send || frame_bytes == 0) {
        return false;
    }
    return backlog_bytes / frame_bytes >= CONVO_UPLINK_CATCHUP_FRAMES;
}

bool convo_vad_tune_allowed(int failures)
{
    return failures <= 0;
}

bool convo_may_continue(bool thinking_uplink_open, bool reply_audible, bool tool_owed)
{
    return thinking_uplink_open && !reply_audible && !tool_owed;
}

bool convo_listen_while_owed(bool conversation, bool tool_owed, bool answer_owed)
{
    return conversation && answer_owed && !tool_owed;
}

bool convo_defer_spoken(bool user_speaking, bool thinking, bool speaking, bool response_live)
{
    return user_speaking || thinking || speaking || response_live;
}

convo_act_t convo_on_miss(bool continuing)
{
    return continuing ? CONVO_ACT_THINK : CONVO_ACT_IDLE;
}

convo_uplink_t convo_reply_uplink(bool finishing, bool closing, bool reopen)
{
    if (!finishing && !closing) {
        return CONVO_UPLINK_OPEN;
    }
    if (finishing && reopen) {
        return CONVO_UPLINK_AFTER_FINISH;
    }
    return CONVO_UPLINK_SHUT;
}
