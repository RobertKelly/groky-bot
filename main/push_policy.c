#include "push_policy.h"

#include <stdio.h>
#include <string.h>

void push_quiet_default(push_quiet_t *q)
{
    if (q != NULL) {
        q->on = true;
        q->start_min = PUSH_QUIET_START_DEFAULT;
        q->end_min = PUSH_QUIET_END_DEFAULT;
    }
}

bool push_quiet_valid(const push_quiet_t *q)
{
    return q != NULL && q->start_min >= 0 && q->start_min < 1440 && q->end_min >= 0 && q->end_min < 1440;
}

bool push_quiet_edit_any(const push_quiet_edit_t *e)
{
    return e != NULL && (e->has_on || e->has_start || e->has_end);
}

bool push_quiet_edit(const push_quiet_t *cur, const push_quiet_edit_t *e, push_quiet_t *out)
{
    if (cur == NULL || e == NULL || out == NULL) {
        return false;
    }
    push_quiet_t q = *cur;
    if (e->has_on) {
        q.on = e->on;
    }
    if (e->has_start) {
        q.start_min = e->start_min;
    }
    if (e->has_end) {
        q.end_min = e->end_min;
    }
    if (!push_quiet_valid(&q) || (q.on && q.start_min == q.end_min)) {
        return false;
    }
    *out = q;
    return true;
}

bool push_quiet_now(const push_quiet_t *q, bool clock_valid, int minute_of_day)
{
    if (!push_quiet_valid(q) || !q->on || !clock_valid || minute_of_day < 0 || minute_of_day >= 1440) {
        return false;
    }
    if (q->start_min == q->end_min) {
        return false;
    }
    if (q->start_min < q->end_min) {
        return minute_of_day >= q->start_min && minute_of_day < q->end_min;
    }
    return minute_of_day >= q->start_min || minute_of_day < q->end_min;
}

static bool digit(char c)
{
    return c >= '0' && c <= '9';
}

bool push_hhmm_parse(const char *s, int *minutes)
{
    if (s == NULL || minutes == NULL) {
        return false;
    }
    size_t n = strlen(s);
    int h = 0;
    int m = 0;
    if (n == 5 && digit(s[0]) && digit(s[1]) && s[2] == ':' && digit(s[3]) && digit(s[4])) {
        h = (s[0] - '0') * 10 + (s[1] - '0');
        m = (s[3] - '0') * 10 + (s[4] - '0');
    } else if (n == 4 && digit(s[0]) && s[1] == ':' && digit(s[2]) && digit(s[3])) {
        h = s[0] - '0';
        m = (s[2] - '0') * 10 + (s[3] - '0');
    } else {
        return false;
    }
    if (h > 23 || m > 59) {
        return false;
    }
    *minutes = h * 60 + m;
    return true;
}

int push_hhmm_format(int minutes, char *out, size_t cap)
{
    if (out == NULL || cap < 6 || minutes < 0 || minutes >= 1440) {
        return -1;
    }
    return snprintf(out, cap, "%02d:%02d", minutes / 60, minutes % 60);
}

void push_queue_init(push_queue_t *pq)
{
    if (pq != NULL) {
        memset(pq, 0, sizeof(*pq));
    }
}

int push_ttl_s(int requested_s)
{
    if (requested_s <= 0) {
        return PUSH_TTL_DEFAULT_S;
    }
    if (requested_s < PUSH_TTL_MIN_S) {
        return PUSH_TTL_MIN_S;
    }
    if (requested_s > PUSH_TTL_MAX_S) {
        return PUSH_TTL_MAX_S;
    }
    return requested_s;
}

push_admit_t push_admit(push_queue_t *pq, const char *text, bool urgent, bool quiet, int ttl_s, int64_t now_ms)
{
    if (pq == NULL || text == NULL || text[0] == '\0' || strlen(text) >= PUSH_TEXT_MAX) {
        return PUSH_ADMIT_BAD;
    }
    if (quiet && !urgent) {
        return PUSH_ADMIT_QUIET;
    }
    for (int i = 0; i < PUSH_SLOTS; i++) {
        push_item_t *it = &pq->items[i];
        if (!it->used) {
            memset(it, 0, sizeof(*it));
            it->used = true;
            it->urgent = urgent;
            it->arrived_ms = now_ms;
            it->expires_ms = now_ms + (int64_t)push_ttl_s(ttl_s) * 1000;
            it->chimed_ms = -1;
            snprintf(it->text, sizeof(it->text), "%s", text);
            return PUSH_ADMIT_OK;
        }
    }
    return PUSH_ADMIT_FULL;
}

static int oldest(const push_queue_t *pq)
{
    int best = -1;
    for (int i = 0; i < PUSH_SLOTS; i++) {
        if (pq->items[i].used && (best < 0 || pq->items[i].arrived_ms < pq->items[best].arrived_ms)) {
            best = i;
        }
    }
    return best;
}

static push_act_t step(push_queue_t *pq, const push_in_t *in, int64_t now_ms, int *speak)
{
    *speak = -1;
    if (pq == NULL || in == NULL) {
        return PUSH_ACT_NONE;
    }
    for (int i = 0; i < PUSH_SLOTS; i++) {
        push_item_t *it = &pq->items[i];
        if (it->used && it->chimed_ms < 0 && now_ms >= it->expires_ms) {
            it->used = false;
            return PUSH_ACT_DROP_STALE;
        }
    }
    if (in->conversation) {
        pq->busy_ms = now_ms;
    }
    int i = oldest(pq);
    if (i < 0) {
        return PUSH_ACT_NONE;
    }
    push_item_t *it = &pq->items[i];
    if (it->chimed_ms < 0) {
        if (in->quiet && !it->urgent) {
            it->used = false;
            return PUSH_ACT_DROP_QUIET;
        }
        if (in->conversation || now_ms - pq->busy_ms < PUSH_IDLE_GAP_MS) {
            return PUSH_ACT_NONE;
        }
        it->chimed_ms = now_ms;
        return PUSH_ACT_CHIME;
    }
    if (now_ms - it->chimed_ms < PUSH_CHIME_LEAD_MS) {
        return PUSH_ACT_NONE;
    }
    if (in->conversation) {
        it->chimed_ms = -1;
        return PUSH_ACT_NONE;
    }
    *speak = i;
    return PUSH_ACT_SPEAK;
}

push_act_t push_step(push_queue_t *pq, const push_in_t *in, int64_t now_ms, char *out, size_t cap)
{
    if (out != NULL && cap > 0) {
        out[0] = '\0';
    }
    int i = -1;
    push_act_t act = step(pq, in, now_ms, &i);
    if (act == PUSH_ACT_SPEAK) {
        if (out == NULL || cap == 0) {
            return PUSH_ACT_NONE;
        }
        snprintf(out, cap, "%s", pq->items[i].text);
        pq->items[i].used = false;
    }
    return act;
}

push_act_t push_step_take(push_queue_t *pq, const push_in_t *in, int64_t now_ms, push_item_t *taken)
{
    if (taken == NULL) {
        return PUSH_ACT_NONE;
    }
    memset(taken, 0, sizeof(*taken));
    int i = -1;
    push_act_t act = step(pq, in, now_ms, &i);
    if (act == PUSH_ACT_SPEAK) {
        *taken = pq->items[i];
        pq->items[i].used = false;
    }
    return act;
}

bool push_put_back(push_queue_t *pq, const push_item_t *taken, int64_t now_ms)
{
    if (pq == NULL || taken == NULL || !taken->used) {
        return false;
    }
    for (int i = 0; i < PUSH_SLOTS; i++) {
        push_item_t *it = &pq->items[i];
        if (!it->used) {
            *it = *taken;
            it->chimed_ms = -1;
            pq->busy_ms = now_ms;
            return true;
        }
    }
    return false;
}

int push_pending(const push_queue_t *pq)
{
    int n = 0;
    for (int i = 0; pq != NULL && i < PUSH_SLOTS; i++) {
        n += pq->items[i].used ? 1 : 0;
    }
    return n;
}

const char *push_admit_name(push_admit_t a)
{
    switch (a) {
    case PUSH_ADMIT_OK:
        return "queued";
    case PUSH_ADMIT_QUIET:
        return "quiet_hours";
    case PUSH_ADMIT_FULL:
        return "queue_full";
    default:
        return "bad";
    }
}
