#include "grokbot_turns.h"

#include <stdio.h>
#include <string.h>

#include "tool_plan.h"

gb_kind_t gb_kind_parse(const char *kind, bool push_flag)
{
    if (kind == NULL || kind[0] == '\0') {
        return push_flag ? GB_KIND_PUSH : GB_KIND_ANSWER;
    }
    gb_kind_t k = GB_KIND_BAD;
    if (strcmp(kind, "answer") == 0 || strcmp(kind, "final") == 0) {
        k = GB_KIND_ANSWER;
    } else if (strcmp(kind, "progress") == 0 || strcmp(kind, "partial") == 0) {
        k = GB_KIND_PROGRESS;
    } else if (strcmp(kind, "question") == 0) {
        k = GB_KIND_QUESTION;
    } else if (strcmp(kind, "push") == 0 || strcmp(kind, "reminder") == 0 || strcmp(kind, "briefing") == 0 ||
               strcmp(kind, "announcement") == 0) {
        k = GB_KIND_PUSH;
    }
    if (push_flag && k != GB_KIND_PUSH) {
        return GB_KIND_BAD;
    }
    return k;
}

const char *gb_kind_name(gb_kind_t kind)
{
    switch (kind) {
    case GB_KIND_ANSWER:
        return "answer";
    case GB_KIND_PROGRESS:
        return "progress";
    case GB_KIND_QUESTION:
        return "question";
    case GB_KIND_PUSH:
        return "push";
    default:
        return "bad";
    }
}

bool gb_rid_ok(const char *rid)
{
    if (rid == NULL || rid[0] == '\0') {
        return false;
    }
    size_t n = 0;
    for (const char *p = rid; *p != '\0'; p++, n++) {
        char c = *p;
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
                  c == '_' || c == '.' || c == ':';
        if (!ok || n + 1 >= GB_RID_MAX) {
            return false;
        }
    }
    return true;
}

void gb_progress_init(gb_progress_t *p)
{
    if (p != NULL) {
        memset(p, 0, sizeof(*p));
    }
}

gb_progress_act_t gb_progress_decide(gb_progress_t *p, bool awaiting, bool answer_in, int64_t ask_us)
{
    if (p == NULL || !awaiting) {
        return GB_PROGRESS_NOT_AWAITED;
    }
    if (answer_in) {
        return GB_PROGRESS_ANSWER_IN;
    }
    if (p->ask_us != ask_us) {
        p->ask_us = ask_us;
        p->said = 0;
    }
    if (p->said >= GB_PROGRESS_MAX) {
        return GB_PROGRESS_LIMIT;
    }
    p->said++;
    return GB_PROGRESS_SPEAK;
}

const char *gb_progress_why(gb_progress_act_t act)
{
    switch (act) {
    case GB_PROGRESS_SPEAK:
        return "queued";
    case GB_PROGRESS_NOT_AWAITED:
        return "not_awaited";
    case GB_PROGRESS_ANSWER_IN:
        return "answer_in";
    case GB_PROGRESS_LIMIT:
        return "limit";
    default:
        return "unknown";
    }
}

void gb_question_init(gb_question_t *q)
{
    if (q != NULL) {
        memset(q, 0, sizeof(*q));
    }
}

gb_q_begin_t gb_question_begin(gb_question_t *q, const char *rid, int64_t now_us)
{
    if (q == NULL || !gb_rid_ok(rid)) {
        return GB_Q_BAD_ID;
    }
    if (strcmp(q->rid, rid) != 0) {
        snprintf(q->rid, sizeof(q->rid), "%s", rid);
        q->asked = 0;
    }
    if (q->asked >= GB_QUESTION_MAX) {
        q->phase = GB_Q_IDLE;
        return GB_Q_LIMIT;
    }
    q->asked++;
    q->phase = GB_Q_ASKING;
    q->deadline_us = now_us + (int64_t)GB_QUESTION_SPEAK_MS * 1000;
    return GB_Q_OK;
}

void gb_question_spoken(gb_question_t *q, int64_t now_us)
{
    if (q != NULL && q->phase == GB_Q_ASKING) {
        q->phase = GB_Q_LISTEN;
        q->deadline_us = now_us + (int64_t)GB_QUESTION_REPLY_MS * 1000;
    }
}

bool gb_question_commit(gb_question_t *q, int64_t now_us)
{
    if (q == NULL || q->phase != GB_Q_LISTEN) {
        return false;
    }
    q->phase = GB_Q_CAPTURE;
    q->deadline_us = now_us + (int64_t)GB_QUESTION_TRANSCRIPT_MS * 1000;
    return true;
}

static bool blank(const char *s)
{
    if (s == NULL) {
        return true;
    }
    for (; *s != '\0'; s++) {
        if (*s != ' ' && *s != '\t' && *s != '\n' && *s != '\r' && *s != '.' && *s != ',') {
            return false;
        }
    }
    return true;
}

gb_heard_t gb_question_heard(gb_question_t *q, const char *transcript)
{
    if (q == NULL || q->phase != GB_Q_CAPTURE) {
        return GB_HEARD_NONE;
    }
    if (blank(transcript)) {
        q->phase = GB_Q_LISTEN;
        return GB_HEARD_EMPTY;
    }
    q->phase = GB_Q_IDLE;
    return GB_HEARD_REPLY;
}

bool gb_question_expired(gb_question_t *q, int64_t now_us)
{
    if (q == NULL || q->phase == GB_Q_IDLE || now_us <= q->deadline_us) {
        return false;
    }
    q->phase = GB_Q_IDLE;
    return true;
}

void gb_question_cancel(gb_question_t *q)
{
    if (q != NULL) {
        q->phase = GB_Q_IDLE;
    }
}

bool gb_question_active(const gb_question_t *q)
{
    return q != NULL && q->phase != GB_Q_IDLE;
}

int gb_wait_pick(const gb_wait_kind_t kinds[GB_WAIT_SLOTS], gb_wait_kind_t incoming)
{
    if (kinds == NULL || incoming == GB_WAIT_EMPTY) {
        return GB_WAIT_REFUSE;
    }
    for (int i = 0; i < GB_WAIT_SLOTS; i++) {
        if (kinds[i] == GB_WAIT_EMPTY) {
            return GB_WAIT_APPEND;
        }
    }
    if (incoming == GB_WAIT_PROGRESS) {
        return GB_WAIT_REFUSE;
    }
    for (int i = 0; i < GB_WAIT_SLOTS; i++) {
        if (kinds[i] == GB_WAIT_PROGRESS) {
            return i;
        }
    }
    return 0;
}

void gb_turn_log_init(gb_turn_log_t *log)
{
    if (log != NULL) {
        memset(log, 0, sizeof(*log));
    }
}

static size_t utf8_clip(const char *s, size_t max)
{
    size_t n = strlen(s);
    if (n <= max) {
        return n;
    }
    n = max;
    while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) {
        n--;
    }
    return n;
}

void gb_turn_log_add(gb_turn_log_t *log, bool user, const char *text)
{
    if (log == NULL || text == NULL) {
        return;
    }
    while (*text == ' ' || *text == '\t' || *text == '\n' || *text == '\r') {
        text++;
    }
    if (strncmp(text, "GROKY_SAY:", 10) == 0) {
        text += 10;
        while (*text == ' ') {
            text++;
        }
    }
    size_t n = utf8_clip(text, GB_TURN_TEXT_MAX - 1);
    while (n > 0 && (text[n - 1] == ' ' || text[n - 1] == '\n' || text[n - 1] == '\r' || text[n - 1] == '\t')) {
        n--;
    }
    if (n == 0) {
        return;
    }
    gb_turn_t *t = &log->turns[log->next];
    t->user = user;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)text[i];
        t->text[i] = c < 0x20 ? ' ' : (char)c;
    }
    t->text[n] = '\0';
    log->next = (log->next + 1) % GB_TURN_SLOTS;
    if (log->count < GB_TURN_SLOTS) {
        log->count++;
    }
}

static const gb_turn_t *turn_at(const gb_turn_log_t *log, int age)
{
    int idx = (log->next - 1 - age + 2 * GB_TURN_SLOTS) % GB_TURN_SLOTS;
    return &log->turns[idx];
}

const char *gb_turn_log_last_user(const gb_turn_log_t *log)
{
    if (log == NULL) {
        return "";
    }
    for (int age = 0; age < log->count; age++) {
        const gb_turn_t *t = turn_at(log, age);
        if (t->user) {
            return t->text;
        }
    }
    return "";
}

static int write_turns(const gb_turn_log_t *log, int take, char *out, size_t cap)
{
    size_t n = 0;
    if (cap < 3) {
        return -1;
    }
    out[n++] = '[';
    for (int age = take - 1; age >= 0; age--) {
        const gb_turn_t *t = turn_at(log, age);
        int w = snprintf(out + n, cap - n, "%s{\"role\":\"%s\",\"text\":\"", age == take - 1 ? "" : ",",
                         t->user ? "user" : "assistant");
        if (w < 0 || (size_t)w >= cap - n) {
            return -1;
        }
        n += (size_t)w;
        int e = tool_json_escape(t->text, out + n, cap - n);
        if (e < 0) {
            return -1;
        }
        n += (size_t)e;
        if (n + 3 >= cap) {
            return -1;
        }
        out[n++] = '"';
        out[n++] = '}';
    }
    if (n + 2 > cap) {
        return -1;
    }
    out[n++] = ']';
    out[n] = '\0';
    return (int)n;
}

int gb_turn_log_json(const gb_turn_log_t *log, int max_turns, char *out, size_t cap)
{
    if (out == NULL || cap < 3) {
        return -1;
    }
    out[0] = '\0';
    int take = log == NULL ? 0 : log->count;
    if (max_turns < take) {
        take = max_turns < 0 ? 0 : max_turns;
    }
    for (; take >= 0; take--) {
        int n = write_turns(log, take, out, cap);
        if (n >= 0) {
            return n;
        }
    }
    out[0] = '\0';
    return -1;
}

bool gb_device_name(const char *in, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return false;
    }
    size_t n = in == NULL ? 0 : strlen(in);
    bool ok = n > 0 && n < GB_DEVICE_NAME_MAX && n < cap && in[0] != ' ' && in[n - 1] != ' ';
    for (size_t i = 0; ok && i < n; i++) {
        char c = in[i];
        ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '-' ||
             c == '_' || c == '.';
    }
    snprintf(out, cap, "%s", ok ? in : "Groky");
    return ok;
}
