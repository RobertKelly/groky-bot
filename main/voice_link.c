#include "voice_link.h"

#include <string.h>

voice_link_next_t voice_link_next(voice_link_end_t last, bool demand, bool active)
{
    if (demand) {
        return VOICE_LINK_CONNECT;
    }
    if (last == VOICE_LINK_END_LOST && active) {
        return VOICE_LINK_RETRY;
    }
    return VOICE_LINK_WAIT;
}

voice_link_end_t voice_link_ended(bool ready, bool idle_close)
{
    if (idle_close) {
        return VOICE_LINK_END_IDLE;
    }
    return ready ? VOICE_LINK_END_LOST : VOICE_LINK_END_FAILED;
}

bool voice_link_restarts_quiet(const voice_link_idle_t *in)
{
    return in != NULL && (!in->idle || in->demand || in->test_running);
}

bool voice_link_idle_close(const voice_link_idle_t *in)
{
    if (in == NULL || !in->idle || in->demand || in->test_running) {
        return false;
    }
    if (in->quiet_ms >= VOICE_LINK_IDLE_MAX_MS) {
        return true;
    }
    if (in->quiet_ms < (in->conversed ? VOICE_LINK_IDLE_KEEP_MS : VOICE_LINK_IDLE_GRACE_MS)) {
        return false;
    }
    if (in->response_pending && in->quiet_ms < VOICE_LINK_RESPONSE_WAIT_MS) {
        return false;
    }
    return !in->uplink_busy && !in->playback_busy && !in->reply_owed && !in->spoken_waiting &&
           !in->outbound_waiting;
}

bool voice_link_connect_expired(int64_t elapsed_ms)
{
    return elapsed_ms >= VOICE_LINK_CONNECT_BUDGET_MS;
}

int64_t voice_link_token_left_ms(bool have, int64_t age_ms, bool same_key)
{
    if (!have || !same_key || age_ms < 0) {
        return 0;
    }
    int64_t left = (int64_t)VOICE_LINK_TOKEN_TTL_MS - VOICE_LINK_TOKEN_MARGIN_MS - age_ms;
    return left > 0 ? left : 0;
}

bool voice_link_token_retry(bool cached, bool connected, bool retried)
{
    return cached && !connected && !retried;
}

/* The JSON this firmware queues starts {"type":"<type>", and a
 * conversation.item.create carries "item":{"type":"<item type>". */
static bool has_type(const char *json, const char *type)
{
    static const char prefix[] = "{\"type\":\"";
    size_t p = sizeof(prefix) - 1;
    size_t n = strlen(type);
    return strncmp(json, prefix, p) == 0 && strncmp(json + p, type, n) == 0 && json[p + n] == '"';
}

voice_link_msg_t voice_link_msg_kind(const char *json)
{
    if (json == NULL) {
        return VOICE_LINK_MSG_OTHER;
    }
    if (has_type(json, "response.create")) {
        return VOICE_LINK_MSG_RESPONSE;
    }
    if (!has_type(json, "conversation.item.create")) {
        return VOICE_LINK_MSG_OTHER;
    }
    if (strstr(json, "\"item\":{\"type\":\"message\"") != NULL) {
        return VOICE_LINK_MSG_TEXT_TURN;
    }
    if (strstr(json, "\"item\":{\"type\":\"force_message\"") != NULL) {
        return VOICE_LINK_MSG_SPOKEN;
    }
    return VOICE_LINK_MSG_OTHER;
}

bool voice_link_keep_queued(voice_link_msg_t kind, bool *after_text)
{
    bool owed = after_text != NULL && *after_text;
    bool keep = false;
    switch (kind) {
    case VOICE_LINK_MSG_TEXT_TURN:
        keep = true;
        owed = true;
        break;
    case VOICE_LINK_MSG_SPOKEN:
        keep = true;
        break;
    case VOICE_LINK_MSG_RESPONSE:
        /* Kept only as the answer to a kept text turn. */
        keep = owed;
        owed = false;
        break;
    default:
        /* Dropped. Another task may have queued it between a text turn and
         * its response.create, so it does not end the pairing. */
        break;
    }
    if (after_text != NULL) {
        *after_text = owed;
    }
    return keep;
}
