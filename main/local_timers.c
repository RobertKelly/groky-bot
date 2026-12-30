#include "local_timers.h"

#include <stdio.h>
#include <string.h>

#include "tool_plan.h"

static bool is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

const char *local_timer_check(const char *label, int seconds, char *label_out, size_t cap)
{
    if (label_out != NULL && cap > 0) {
        label_out[0] = '\0';
    }
    if (seconds < LOCAL_TIMER_SECONDS_MIN || seconds > LOCAL_TIMER_SECONDS_MAX) {
        return "seconds";
    }
    if (label == NULL) {
        return "label";
    }
    while (is_space(*label)) {
        label++;
    }
    size_t n = strlen(label);
    while (n > 0 && is_space(label[n - 1])) {
        n--;
    }
    if (n == 0) {
        return "label";
    }
    if (label_out == NULL || cap == 0) {
        return "label";
    }
    size_t room = cap - 1 < LOCAL_TIMER_LABEL_MAX - 1 ? cap - 1 : LOCAL_TIMER_LABEL_MAX - 1;
    if (n > room) {
        n = room;
        /* Never cut a UTF-8 sequence: back off continuation bytes, then
         * the lead byte whose sequence no longer fits. */
        while (n > 0 && ((unsigned char)label[n] & 0xC0) == 0x80) {
            n--;
        }
        while (n > 0 && is_space(label[n - 1])) {
            n--;
        }
        if (n == 0) {
            return "label";
        }
    }
    memcpy(label_out, label, n);
    label_out[n] = '\0';
    return NULL;
}

void local_timer_id(uint32_t rnd, char out[LOCAL_TIMER_ID_MAX])
{
    snprintf(out, LOCAL_TIMER_ID_MAX, "%08x", (unsigned)rnd);
}

int local_timer_duration(int seconds, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return -1;
    }
    int n;
    if (seconds < 60) {
        n = snprintf(out, cap, "%d seconds", seconds);
    } else if (seconds % 60 == 0) {
        int m = seconds / 60;
        n = snprintf(out, cap, "%d %s", m, m == 1 ? "minute" : "minutes");
    } else {
        n = snprintf(out, cap, "%d minutes and %d seconds", seconds / 60, seconds % 60);
    }
    if (n < 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return -1;
    }
    return n;
}

/* ---- JSON ------------------------------------------------------------- */

typedef struct {
    char *out;
    size_t cap;
    size_t n;
    bool ok;
} buf_t;

static void put(buf_t *b, const char *s)
{
    size_t l = strlen(s);
    if (!b->ok || b->n + l >= b->cap) {
        b->ok = false;
        return;
    }
    memcpy(b->out + b->n, s, l + 1);
    b->n += l;
}

static void put_esc(buf_t *b, const char *s)
{
    if (!b->ok) {
        return;
    }
    int w = tool_json_escape(s, b->out + b->n, b->cap - b->n);
    if (w < 0) {
        b->ok = false;
        return;
    }
    b->n += (size_t)w;
}

static void put_qstr(buf_t *b, const char *s)
{
    put(b, "\"");
    put_esc(b, s);
    put(b, "\"");
}

static void put_i64(buf_t *b, int64_t v)
{
    char num[24];
    snprintf(num, sizeof(num), "%lld", (long long)v);
    put(b, num);
}

static int finish(buf_t *b)
{
    if (!b->ok) {
        if (b->out != NULL && b->cap > 0) {
            b->out[0] = '\0';
        }
        return -1;
    }
    return (int)b->n;
}

static bool start(buf_t *b, char *out, size_t cap)
{
    b->out = out;
    b->cap = cap;
    b->n = 0;
    b->ok = out != NULL && cap > 0;
    if (b->ok) {
        out[0] = '\0';
    }
    return b->ok;
}

/* The fields of Timer.show(), without the braces. */
static void put_show_fields(buf_t *b, const char *id, const char *label, int seconds, int64_t started_at)
{
    put(b, "\"v\":1,\"type\":\"timer\",\"id\":");
    put_qstr(b, id);
    put(b, ",\"label\":");
    put_qstr(b, label);
    put(b, ",\"seconds\":");
    put_i64(b, seconds);
    put(b, ",\"started_at\":");
    put_i64(b, started_at);
    put(b, ",\"priority\":\"normal\"");
}

int local_timer_show_json(const char *id, const char *label, int seconds, int64_t started_at, char *out,
                          size_t cap)
{
    buf_t b;
    if (!start(&b, out, cap) || id == NULL || label == NULL || id[0] == '\0') {
        return -1;
    }
    put(&b, "{");
    put_show_fields(&b, id, label, seconds, started_at);
    put(&b, "}");
    return finish(&b);
}

int local_timer_clear_json(const char *id, char *out, size_t cap)
{
    buf_t b;
    if (!start(&b, out, cap) || id == NULL || id[0] == '\0') {
        return -1;
    }
    put(&b, "{\"v\":1,\"type\":\"clear\",\"id\":");
    put_qstr(&b, id);
    put(&b, "}");
    return finish(&b);
}

int local_timer_set_json(const char *id, const char *label, int seconds, int64_t started_at, int64_t now,
                         char *out, size_t cap)
{
    buf_t b;
    char dur[48];
    if (!start(&b, out, cap) || id == NULL || label == NULL || id[0] == '\0' ||
        local_timer_duration(seconds, dur, sizeof(dur)) < 0) {
        return -1;
    }
    int64_t remaining = started_at + seconds - now;
    if (remaining < 0) {
        remaining = 0;
    }
    if (remaining > seconds) {
        remaining = seconds;
    }
    put(&b, "{\"id\":");
    put_qstr(&b, id);
    put(&b, ",\"timer\":{");
    put_show_fields(&b, id, label, seconds, started_at);
    put(&b, ",\"remaining_s\":");
    put_i64(&b, remaining);
    put(&b, ",\"device\":\"groky\"},\"message\":{");
    put_show_fields(&b, id, label, seconds, started_at);
    put(&b, "},\"function_call_output\":\"Timer '");
    put_esc(&b, label);
    put(&b, "' is set for ");
    put(&b, dur);
    put(&b, ". Tell the person that, in one short sentence.\"}");
    return finish(&b);
}

int local_timer_cancel_json(const char *id, const char *label, char *out, size_t cap)
{
    buf_t b;
    if (!start(&b, out, cap) || id == NULL || label == NULL || id[0] == '\0') {
        return -1;
    }
    put(&b, "{\"ok\":true,\"id\":");
    put_qstr(&b, id);
    put(&b, ",\"function_call_output\":\"Cancelled the ");
    put_esc(&b, label);
    put(&b, " timer. Say that briefly.\"}");
    return finish(&b);
}

int local_timer_error_json(const char *error, char *out, size_t cap)
{
    buf_t b;
    if (!start(&b, out, cap) || error == NULL || error[0] == '\0') {
        return -1;
    }
    put(&b, "{\"error\":");
    put_qstr(&b, error);
    put(&b, "}");
    return finish(&b);
}

/* ---- table ------------------------------------------------------------ */

static bool id_ok(const char *id)
{
    return id != NULL && id[0] != '\0' && strlen(id) < LOCAL_TIMER_ID_MAX;
}

bool local_timer_table_add(local_timer_table_t *t, const char *id, const char *label, int64_t deadline)
{
    if (t == NULL || !id_ok(id) || label == NULL || local_timer_table_find(t, id) != NULL) {
        return false;
    }
    int pick = -1;
    for (int i = 0; i < LOCAL_TIMER_SLOTS; i++) {
        if (!t->slot[i].on) {
            pick = i;
            break;
        }
        if (pick < 0 || t->slot[i].deadline < t->slot[pick].deadline) {
            pick = i;
        }
    }
    local_timer_slot_t *s = &t->slot[pick];
    memset(s, 0, sizeof(*s));
    {
        size_t n = 0;
        while (id[n] != '\0' && n + 1 < sizeof(s->id)) {
            s->id[n] = id[n];
            n++;
        }
        s->id[n] = '\0';
    }
    char clipped[LOCAL_TIMER_LABEL_MAX];
    if (local_timer_check(label, LOCAL_TIMER_SECONDS_MIN, clipped, sizeof(clipped)) != NULL) {
        clipped[0] = '\0';
    }
    memcpy(s->label, clipped, sizeof(s->label));
    s->deadline = deadline;
    s->on = true;
    return true;
}

const local_timer_slot_t *local_timer_table_find(const local_timer_table_t *t, const char *id)
{
    if (t == NULL || !id_ok(id)) {
        return NULL;
    }
    for (int i = 0; i < LOCAL_TIMER_SLOTS; i++) {
        if (t->slot[i].on && strcmp(t->slot[i].id, id) == 0) {
            return &t->slot[i];
        }
    }
    return NULL;
}

bool local_timer_table_remove(local_timer_table_t *t, const char *id, char *label_out, size_t cap)
{
    if (label_out != NULL && cap > 0) {
        label_out[0] = '\0';
    }
    local_timer_slot_t *s = (local_timer_slot_t *)local_timer_table_find(t, id);
    if (s == NULL) {
        return false;
    }
    if (label_out != NULL && cap > 0) {
        snprintf(label_out, cap, "%s", s->label);
    }
    memset(s, 0, sizeof(*s));
    return true;
}

/* ---- cancel by name, list, and timer requests sent to Grok Bot --------- */

const char LOCAL_TIMER_INSTRUCTIONS[] =
    " Timers run on this device. Use set_timer to start one, cancel_timer to cancel one by its id or its"
    " name (leave out the id if only one timer is running), and list_timers to say which timers are"
    " running. Never use ask_grok_bot for timers.";

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
}

static bool word_char(char c)
{
    c = lower(c);
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || (unsigned char)c >= 0x80;
}

/* Whole word w (lowercase) in s, case-insensitive. */
static bool has_word(const char *s, const char *w)
{
    size_t n = strlen(w);
    for (const char *p = s; *p != '\0'; p++) {
        if (p == s || !word_char(p[-1])) {
            size_t i = 0;
            while (i < n && p[i] != '\0' && lower(p[i]) == w[i]) {
                i++;
            }
            if (i == n && !word_char(p[n])) {
                return true;
            }
        }
    }
    return false;
}

static bool is_hex8(const char *s)
{
    if (s == NULL || strlen(s) != 8) {
        return false;
    }
    for (int i = 0; i < 8; i++) {
        char c = lower(s[i]);
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
            return false;
        }
    }
    return true;
}

/* Lowercase words of s, punctuation dropped, single spaces: "The Pasta
 * Timer!" -> "the pasta timer". */
static void words_of(const char *s, char *out, size_t cap)
{
    size_t n = 0;
    bool gap = false;
    if (cap == 0) {
        return;
    }
    for (; s != NULL && *s != '\0'; s++) {
        if (!word_char(*s)) {
            gap = n > 0;
            continue;
        }
        if (gap && n + 1 < cap) {
            out[n++] = ' ';
        }
        gap = false;
        if (n + 1 < cap) {
            out[n++] = lower(*s);
        }
    }
    out[n] = '\0';
}

static bool drop_prefix(char *s, const char *pre)
{
    size_t n = strlen(pre);
    if (strncmp(s, pre, n) == 0) {
        memmove(s, s + n, strlen(s + n) + 1);
        return true;
    }
    return false;
}

static bool drop_suffix(char *s, const char *suf)
{
    size_t n = strlen(s), m = strlen(suf);
    if (n >= m && strcmp(s + n - m, suf) == 0) {
        s[n - m] = '\0';
        return true;
    }
    return false;
}

/* The name a cancel means: normalised words without "the"/"my"/"a" and
 * without "timer(s)". Empty when it names no particular timer. */
static void name_of(const char *s, char *out, size_t cap)
{
    words_of(s, out, cap);
    bool again = true;
    while (again) {
        again = drop_prefix(out, "the ") || drop_prefix(out, "my ") || drop_prefix(out, "a ") ||
                drop_prefix(out, "that ");
    }
    if (strcmp(out, "the") == 0 || strcmp(out, "my") == 0 || strcmp(out, "a") == 0) {
        out[0] = '\0';
    }
    (void)(drop_suffix(out, " timers") || drop_suffix(out, " timer"));
    /* "the timer called pasta" / "timer pasta": a leading "timer" names nothing. */
    (void)(drop_prefix(out, "timers ") || drop_prefix(out, "timer "));
    again = true;
    while (again) {
        again = drop_prefix(out, "the ") || drop_prefix(out, "my ") || drop_prefix(out, "a ") ||
                drop_prefix(out, "that ");
    }
    if (strcmp(out, "timers") == 0 || strcmp(out, "timer") == 0 || strcmp(out, "it") == 0 ||
        strcmp(out, "countdown") == 0) {
        out[0] = '\0';
    }
    while (drop_suffix(out, " ")) {
    }
}

static bool running(const local_timer_slot_t *s, int64_t now)
{
    return s->on && s->deadline > now;
}

int local_timer_table_running(const local_timer_table_t *t, int64_t now)
{
    int n = 0;
    for (int i = 0; t != NULL && i < LOCAL_TIMER_SLOTS; i++) {
        n += running(&t->slot[i], now);
    }
    return n;
}

local_timer_pick_t local_timer_table_pick(const local_timer_table_t *t, const char *query, int64_t now,
                                         char id_out[LOCAL_TIMER_ID_MAX], char *label_out, size_t cap)
{
    if (id_out != NULL) {
        id_out[0] = '\0';
    }
    if (label_out != NULL && cap > 0) {
        label_out[0] = '\0';
    }
    if (t == NULL) {
        return LOCAL_TIMER_PICK_NONE;
    }
    char q[LOCAL_TIMER_LABEL_MAX * 2];
    snprintf(q, sizeof(q), "%s", query != NULL ? query : "");
    /* trim */
    char *qs = q;
    while (is_space(*qs)) {
        qs++;
    }
    size_t ql = strlen(qs);
    while (ql > 0 && is_space(qs[ql - 1])) {
        qs[--ql] = '\0';
    }
    const local_timer_slot_t *hit = NULL;
    if (is_hex8(qs)) {
        /* Ids are handed out in lowercase hex. */
        for (char *c = qs; *c != '\0'; c++) {
            *c = lower(*c);
        }
        hit = local_timer_table_find(t, qs);
        if (hit == NULL) {
            return LOCAL_TIMER_PICK_NOT_LOCAL;
        }
    } else {
        char want[LOCAL_TIMER_LABEL_MAX * 2];
        name_of(qs, want, sizeof(want));
        int matches = 0;
        int live = 0;
        const local_timer_slot_t *only = NULL;
        for (int i = 0; i < LOCAL_TIMER_SLOTS; i++) {
            const local_timer_slot_t *s = &t->slot[i];
            if (!running(s, now)) {
                continue;
            }
            live++;
            only = s;
            if (want[0] != '\0') {
                char have[LOCAL_TIMER_LABEL_MAX * 2];
                name_of(s->label, have, sizeof(have));
                if (strcmp(have, want) == 0) {
                    matches++;
                    hit = s;
                }
            }
        }
        if (want[0] == '\0') {
            if (live == 1) {
                hit = only;
            } else if (live > 1) {
                return LOCAL_TIMER_PICK_MANY;
            }
        } else if (matches > 1) {
            return LOCAL_TIMER_PICK_MANY;
        }
    }
    if (hit == NULL) {
        return LOCAL_TIMER_PICK_NONE;
    }
    if (id_out != NULL) {
        snprintf(id_out, LOCAL_TIMER_ID_MAX, "%s", hit->id);
    }
    if (label_out != NULL && cap > 0) {
        snprintf(label_out, cap, "%s", hit->label);
    }
    return LOCAL_TIMER_PICK_ONE;
}

/* "the pasta timer (3 minutes left)" ... joined with commas. */
static void put_running_names(buf_t *b, const local_timer_table_t *t, int64_t now)
{
    int n = local_timer_table_running(t, now);
    int k = 0;
    for (int i = 0; t != NULL && i < LOCAL_TIMER_SLOTS; i++) {
        const local_timer_slot_t *s = &t->slot[i];
        if (!running(s, now)) {
            continue;
        }
        char dur[48];
        int64_t left = s->deadline - now;
        if (k > 0) {
            put(b, k == n - 1 ? " and " : ", ");
        }
        put(b, "the ");
        put_esc(b, s->label);
        put(b, " timer (");
        if (local_timer_duration((int)(left > 86400 ? 86400 : left), dur, sizeof(dur)) > 0) {
            put(b, dur);
        }
        put(b, " left)");
        k++;
    }
}

int local_timer_list_json(const local_timer_table_t *t, int64_t now, char *out, size_t cap)
{
    buf_t b;
    if (!start(&b, out, cap)) {
        return -1;
    }
    int n = local_timer_table_running(t, now);
    put(&b, "{\"timers\":[");
    int k = 0;
    for (int i = 0; t != NULL && i < LOCAL_TIMER_SLOTS; i++) {
        const local_timer_slot_t *s = &t->slot[i];
        if (!running(s, now)) {
            continue;
        }
        put(&b, k++ > 0 ? ",{" : "{");
        put(&b, "\"id\":");
        put_qstr(&b, s->id);
        put(&b, ",\"label\":");
        put_qstr(&b, s->label);
        put(&b, ",\"remaining_s\":");
        put_i64(&b, s->deadline - now);
        put(&b, "}");
    }
    put(&b, "],\"function_call_output\":\"");
    if (n == 0) {
        put(&b, "No timers are running. Say that briefly.");
    } else {
        put_running_names(&b, t, now);
        put(&b, n == 1 ? " is running. Say that briefly." : " are running. Say that briefly.");
    }
    put(&b, "\"}");
    return finish(&b);
}

int local_timer_cancel_miss_json(const local_timer_table_t *t, int64_t now, bool many, char *out, size_t cap)
{
    buf_t b;
    if (!start(&b, out, cap)) {
        return -1;
    }
    int n = local_timer_table_running(t, now);
    put(&b, "{\"ok\":false,\"error\":");
    put(&b, many ? "\"ambiguous\"" : "\"not found\"");
    put(&b, ",\"function_call_output\":\"");
    if (n == 0) {
        put(&b, "No timers are running. Say that briefly.");
    } else if (many) {
        put(&b, "Several timers are running: ");
        put_running_names(&b, t, now);
        put(&b, ". Ask which one to cancel.");
    } else {
        put(&b, "No timer by that name is running. Running: ");
        put_running_names(&b, t, now);
        put(&b, ". Say that briefly.");
    }
    put(&b, "\"}");
    return finish(&b);
}

local_timer_req_t local_timer_request_kind(const char *request, char *target, size_t cap)
{
    if (target != NULL && cap > 0) {
        target[0] = '\0';
    }
    if (request == NULL) {
        return LOCAL_TIMER_REQ_NONE;
    }
    char w[200];
    words_of(request, w, sizeof(w));
    if (strlen(request) >= sizeof(w) - 1 || w[0] == '\0') {
        return LOCAL_TIMER_REQ_NONE;
    }
    if (!has_word(w, "timer") && !has_word(w, "timers") && !has_word(w, "countdown")) {
        return LOCAL_TIMER_REQ_NONE;
    }
    /* A request that also asks for something else ("... and the weather")
     * goes to Grok Bot as before. */
    if (has_word(w, "and") || has_word(w, "then") || has_word(w, "also")) {
        return LOCAL_TIMER_REQ_NONE;
    }
    /* Other things Grok Bot may own that happen to mention a timer. */
    static const char *const others[] = {"alarm",   "alarms", "remind",  "reminder", "reminders",
                                         "calendar", "set",   "start",   "create",   "add",
                                         "schedule", "note",  "notes"};
    for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
        if (has_word(w, others[i])) {
            return LOCAL_TIMER_REQ_NONE;
        }
    }
    bool cancel = has_word(w, "cancel") || has_word(w, "stop") || has_word(w, "delete") ||
                  has_word(w, "remove") || has_word(w, "dismiss") || has_word(w, "clear") ||
                  has_word(w, "turn off") || has_word(w, "silence");
    if (cancel) {
        /* "cancel all timers": not handled here; let it go as before. */
        if (has_word(w, "all") || has_word(w, "every") || has_word(w, "both")) {
            return LOCAL_TIMER_REQ_NONE;
        }
        if (target != NULL && cap > 0) {
            /* The name: drop the verb phrase and filler words. */
            char name[200];
            snprintf(name, sizeof(name), "%s", w);
            static const char *const drop[] = {"please", "can you", "could you", "cancel", "stop",
                                               "delete", "remove", "dismiss", "clear", "turn off",
                                               "silence", "called", "named", "for"};
            for (size_t i = 0; i < sizeof(drop) / sizeof(drop[0]); i++) {
                char *p = name;
                size_t n = strlen(drop[i]);
                while ((p = strstr(p, drop[i])) != NULL) {
                    bool lb = p == name || p[-1] == ' ';
                    bool rb = p[n] == '\0' || p[n] == ' ';
                    if (lb && rb) {
                        memmove(p, p[n] == ' ' ? p + n + 1 : p + n, strlen(p + n) + 1);
                    } else {
                        p++;
                    }
                }
            }
            char norm[200];
            name_of(name, norm, sizeof(norm));
            snprintf(target, cap, "%s", norm);
        }
        return LOCAL_TIMER_REQ_CANCEL;
    }
    bool list = has_word(w, "list") || has_word(w, "what") || has_word(w, "which") ||
                has_word(w, "running") || has_word(w, "active") || has_word(w, "how many") ||
                has_word(w, "show") || has_word(w, "any") || has_word(w, "left") ||
                has_word(w, "remaining") || has_word(w, "status") || has_word(w, "check");
    return list ? LOCAL_TIMER_REQ_LIST : LOCAL_TIMER_REQ_NONE;
}
