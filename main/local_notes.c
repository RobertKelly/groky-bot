#include "local_notes.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- UTF-8 ---------------------------------------------------------------- */

/* Length of the sequence starting at p (1..4), or 1 for a stray byte. */
static size_t utf8_len(const unsigned char *p)
{
    if (p[0] < 0x80) {
        return 1;
    }
    size_t n = (p[0] & 0xE0) == 0xC0 ? 2 : (p[0] & 0xF0) == 0xE0 ? 3 : (p[0] & 0xF8) == 0xF0 ? 4 : 1;
    for (size_t i = 1; i < n; i++) {
        if ((p[i] & 0xC0) != 0x80) {
            return 1;
        }
    }
    return n;
}

/* Python str.strip() with no arguments strips every Unicode character
 * whose category is whitespace. The common ones are listed here. */
static bool is_py_space(const unsigned char *p, size_t n)
{
    if (n == 1) {
        return (p[0] >= 0x09 && p[0] <= 0x0D) || (p[0] >= 0x1C && p[0] <= 0x1F) || p[0] == 0x20;
    }
    if (n == 2 && p[0] == 0xC2 && p[1] == 0x85) {
        return true; /* NEXT LINE */
    }
    if (n == 2 && p[0] == 0xC2 && p[1] == 0xA0) {
        return true; /* NO-BREAK SPACE */
    }
    if (n == 3 && p[0] == 0xE1 && p[1] == 0x9A && p[2] == 0x80) {
        return true; /* OGHAM SPACE MARK */
    }
    if (n == 3 && p[0] == 0xE2 && p[1] == 0x80 &&
        ((p[2] >= 0x80 && p[2] <= 0x8A) || p[2] == 0xA8 || p[2] == 0xA9 || p[2] == 0xAF)) {
        return true;
    }
    if (n == 3 && p[0] == 0xE2 && p[1] == 0x81 && p[2] == 0x9F) {
        return true;
    }
    if (n == 3 && p[0] == 0xE3 && p[1] == 0x80 && p[2] == 0x80) {
        return true; /* IDEOGRAPHIC SPACE */
    }
    return false;
}

static bool ascii_control_drop(unsigned char c)
{
    return c <= 0x08 || c == 0x0B || c == 0x0C || (c >= 0x0E && c <= 0x1F) || c == 0x7F;
}

static bool ascii_space_map(unsigned char c)
{
    return c == '\r' || c == '\n' || c == '\t';
}

int local_note_clean(const char *raw, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return -1;
    }
    out[0] = '\0';
    if (raw == NULL) {
        return 0;
    }
    /* Map and drop, into out (never longer than raw). */
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)raw; *p != '\0'; p++) {
        if (ascii_control_drop(*p)) {
            continue;
        }
        if (n + 1 >= cap) {
            out[0] = '\0';
            return -1;
        }
        out[n++] = ascii_space_map(*p) ? ' ' : (char)*p;
    }
    out[n] = '\0';

    /* strip() */
    size_t start = 0;
    while (start < n) {
        size_t l = utf8_len((const unsigned char *)out + start);
        if (!is_py_space((const unsigned char *)out + start, l)) {
            break;
        }
        start += l;
    }
    size_t end = n;
    while (end > start) {
        size_t b = end - 1;
        while (b > start && ((unsigned char)out[b] & 0xC0) == 0x80) {
            b--;
        }
        if (!is_py_space((const unsigned char *)out + b, end - b)) {
            break;
        }
        end = b;
    }
    memmove(out, out + start, end - start);
    n = end - start;
    out[n] = '\0';

    /* [:NOTE_MAX] in code points */
    size_t pos = 0, cps = 0;
    while (pos < n && cps < LOCAL_NOTE_TEXT_MAX) {
        pos += utf8_len((const unsigned char *)out + pos);
        cps++;
    }
    if (pos > n) {
        pos = n;
    }
    n = pos;
    out[n] = '\0';

    /* .strip() again */
    end = n;
    while (end > 0) {
        size_t b = end - 1;
        while (b > 0 && ((unsigned char)out[b] & 0xC0) == 0x80) {
            b--;
        }
        if (!is_py_space((const unsigned char *)out + b, end - b)) {
            break;
        }
        end = b;
    }
    out[end] = '\0';
    start = 0;
    while (start < end) {
        size_t l = utf8_len((const unsigned char *)out + start);
        if (!is_py_space((const unsigned char *)out + start, l)) {
            break;
        }
        start += l;
    }
    memmove(out, out + start, end - start);
    out[end - start] = '\0';
    return (int)(end - start);
}

/* ---- ids ------------------------------------------------------------------ */

bool local_note_id_ok(const char *id)
{
    if (id == NULL || strncmp(id, "note-", 5) != 0 || strlen(id) != LOCAL_NOTE_ID_MAX - 1) {
        return false;
    }
    for (const char *p = id + 5; *p != '\0'; p++) {
        if (!((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'f'))) {
            return false;
        }
    }
    return true;
}

void local_note_id(uint64_t rnd, char out[LOCAL_NOTE_ID_MAX])
{
    snprintf(out, LOCAL_NOTE_ID_MAX, "note-%012llx", (unsigned long long)(rnd & 0xFFFFFFFFFFFFULL));
}

static const local_note_t *find_id(const local_notes_t *s, const char *id)
{
    for (size_t i = 0; i < s->count; i++) {
        if (strcmp(s->items[i].id, id) == 0) {
            return &s->items[i];
        }
    }
    return NULL;
}

/* ---- store ---------------------------------------------------------------- */

void local_notes_init(local_notes_t *s)
{
    if (s != NULL) {
        memset(s, 0, sizeof(*s));
    }
}

void local_notes_free(local_notes_t *s)
{
    if (s == NULL) {
        return;
    }
    for (size_t i = 0; i < s->count; i++) {
        free(s->items[i].text);
    }
    memset(s, 0, sizeof(*s));
}

static void drop_oldest(local_notes_t *s)
{
    if (s->count == 0) {
        return;
    }
    free(s->items[0].text);
    memmove(&s->items[0], &s->items[1], (s->count - 1) * sizeof(s->items[0]));
    s->count--;
    memset(&s->items[s->count], 0, sizeof(s->items[0]));
}

static local_note_result_t push(local_notes_t *s, const char *id, const char *clean, int64_t at,
                                const local_note_t **added)
{
    char *copy = strdup(clean);
    if (copy == NULL) {
        return LOCAL_NOTE_MEMORY;
    }
    if (s->count >= LOCAL_NOTES_MAX) {
        drop_oldest(s);
    }
    local_note_t *n = &s->items[s->count++];
    snprintf(n->id, sizeof(n->id), "%s", id);
    n->created_at = at;
    n->text = copy;
    if (added != NULL) {
        *added = n;
    }
    return LOCAL_NOTE_OK;
}

local_note_result_t local_notes_add(local_notes_t *s, const char *text, int64_t now, uint64_t rnd,
                                   const local_note_t **added)
{
    if (added != NULL) {
        *added = NULL;
    }
    if (s == NULL) {
        return LOCAL_NOTE_MEMORY;
    }
    char *clean = malloc(LOCAL_NOTE_TEXT_BYTES + (text != NULL ? strlen(text) : 0) + 1);
    if (clean == NULL) {
        return LOCAL_NOTE_MEMORY;
    }
    int len = local_note_clean(text, clean, LOCAL_NOTE_TEXT_BYTES + (text != NULL ? strlen(text) : 0) + 1);
    if (len <= 0) {
        free(clean);
        return LOCAL_NOTE_EMPTY;
    }
    char id[LOCAL_NOTE_ID_MAX];
    local_note_id(rnd, id);
    for (int tries = 0; tries < 16 && find_id(s, id) != NULL; tries++) {
        local_note_id(rnd + (uint64_t)tries + 1, id);
    }
    local_note_result_t r = push(s, id, clean, now, added);
    free(clean);
    return r;
}

local_note_result_t local_notes_append(local_notes_t *s, const char *id, const char *text, int64_t created_at)
{
    if (s == NULL || !local_note_id_ok(id) || find_id(s, id) != NULL) {
        return LOCAL_NOTE_EMPTY;
    }
    size_t cap = LOCAL_NOTE_TEXT_BYTES + (text != NULL ? strlen(text) : 0) + 1;
    char *clean = malloc(cap);
    if (clean == NULL) {
        return LOCAL_NOTE_MEMORY;
    }
    int len = local_note_clean(text, clean, cap);
    if (len <= 0) {
        free(clean);
        return LOCAL_NOTE_EMPTY;
    }
    if (s->count >= LOCAL_NOTES_MAX) {
        free(clean);
        return LOCAL_NOTE_FULL;
    }
    local_note_result_t r = push(s, id, clean, created_at, NULL);
    free(clean);
    return r;
}

bool local_notes_remove(local_notes_t *s, const char *id)
{
    if (s == NULL || id == NULL) {
        return false;
    }
    for (size_t i = 0; i < s->count; i++) {
        if (strcmp(s->items[i].id, id) == 0) {
            free(s->items[i].text);
            memmove(&s->items[i], &s->items[i + 1], (s->count - i - 1) * sizeof(s->items[0]));
            s->count--;
            memset(&s->items[s->count], 0, sizeof(s->items[0]));
            return true;
        }
    }
    return false;
}

/* ---- JSON ----------------------------------------------------------------- */

typedef struct {
    char *out;
    size_t cap;
    size_t n;
    bool ok;
} wr_t;

static void put(wr_t *w, const char *s)
{
    size_t len = strlen(s);
    if (!w->ok || w->n + len >= w->cap) {
        w->ok = false;
        return;
    }
    memcpy(w->out + w->n, s, len + 1);
    w->n += len;
}

static void put_json_str(wr_t *w, const char *s)
{
    put(w, "\"");
    for (const unsigned char *p = (const unsigned char *)s; w->ok && *p != '\0'; p++) {
        char esc[8];
        switch (*p) {
        case '"':
            put(w, "\\\"");
            break;
        case '\\':
            put(w, "\\\\");
            break;
        case '\n':
            put(w, "\\n");
            break;
        case '\r':
            put(w, "\\r");
            break;
        case '\t':
            put(w, "\\t");
            break;
        case '\b':
            put(w, "\\b");
            break;
        case '\f':
            put(w, "\\f");
            break;
        default:
            if (*p < 0x20) {
                snprintf(esc, sizeof(esc), "\\u%04x", *p);
                put(w, esc);
            } else {
                esc[0] = (char)*p;
                esc[1] = '\0';
                put(w, esc);
            }
        }
    }
    put(w, "\"");
}

static void put_note(wr_t *w, const local_note_t *n)
{
    char num[32];
    put(w, "{\"id\":");
    put_json_str(w, n->id);
    put(w, ",\"text\":");
    put_json_str(w, n->text);
    snprintf(num, sizeof(num), ",\"created_at\":%lld}", (long long)n->created_at);
    put(w, num);
}

static int finish(wr_t *w)
{
    if (!w->ok) {
        if (w->out != NULL && w->cap > 0) {
            w->out[0] = '\0';
        }
        return -1;
    }
    return (int)w->n;
}

static void wr_init(wr_t *w, char *out, size_t cap)
{
    w->out = out;
    w->cap = cap;
    w->n = 0;
    w->ok = out != NULL && cap > 0;
    if (out != NULL && cap > 0) {
        out[0] = '\0';
    }
}

int local_notes_add_json(const local_note_t *note, char *out, size_t cap)
{
    wr_t w;
    wr_init(&w, out, cap);
    if (note == NULL) {
        w.ok = false;
        return finish(&w);
    }
    put(&w, "{\"ok\":true,\"note\":");
    put_note(&w, note);
    put(&w, ",\"function_call_output\":\"Noted. Confirm in a few words.\"}");
    return finish(&w);
}

static void put_spoken(wr_t *w, const local_notes_t *s)
{
    if (s->count == 0) {
        put(w, "There are no notes. Say so in a few words.");
        return;
    }
    put(w, "Read these notes aloud, briefly: ");
    size_t first = s->count > LOCAL_NOTES_READ_LAST ? s->count - LOCAL_NOTES_READ_LAST : 0;
    for (size_t i = first; i < s->count; i++) {
        if (i > first) {
            put(w, " | ");
        }
        /* The spoken line is inside a JSON string in the list answer, and
         * plain text on its own; callers pick. */
        put(w, s->items[i].text);
    }
}

int local_notes_read_spoken(const local_notes_t *s, char *out, size_t cap)
{
    wr_t w;
    wr_init(&w, out, cap);
    if (s == NULL) {
        w.ok = false;
        return finish(&w);
    }
    put_spoken(&w, s);
    return finish(&w);
}

int local_notes_list_json(const local_notes_t *s, char *out, size_t cap)
{
    wr_t w;
    wr_init(&w, out, cap);
    if (s == NULL) {
        w.ok = false;
        return finish(&w);
    }
    put(&w, "{\"ok\":true,\"notes\":[");
    for (size_t i = 0; i < s->count; i++) {
        if (i > 0) {
            put(&w, ",");
        }
        put_note(&w, &s->items[i]);
    }
    put(&w, "],\"function_call_output\":");
    /* Build the spoken line separately so it can be JSON-escaped. */
    size_t need = 64;
    for (size_t i = 0; i < s->count; i++) {
        need += strlen(s->items[i].text) + 3;
    }
    char *spoken = malloc(need);
    if (spoken == NULL) {
        w.ok = false;
        return finish(&w);
    }
    wr_t sw;
    wr_init(&sw, spoken, need);
    put_spoken(&sw, s);
    if (!sw.ok) {
        w.ok = false;
    } else {
        put_json_str(&w, spoken);
    }
    free(spoken);
    put(&w, "}");
    return finish(&w);
}

int local_notes_delete_json(const char *id, char *out, size_t cap)
{
    wr_t w;
    wr_init(&w, out, cap);
    if (id == NULL) {
        w.ok = false;
        return finish(&w);
    }
    put(&w, "{\"ok\":true,\"id\":");
    put_json_str(&w, id);
    put(&w, "}");
    return finish(&w);
}

/* ---- file ----------------------------------------------------------------- */

static uint32_t crc32_of(const uint8_t *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) {
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
        }
    }
    return c ^ 0xFFFFFFFFu;
}

static void put_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)(v >> 8);
}

static uint16_t get_u16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

size_t local_notes_encode(const local_notes_t *s, uint8_t *out, size_t cap)
{
    if (s == NULL || out == NULL || cap < 10) {
        return 0;
    }
    size_t n = 0;
    memcpy(out, "GN01", 4);
    n = 4;
    put_u16(out + n, (uint16_t)s->count);
    n += 2;
    for (size_t i = 0; i < s->count; i++) {
        const local_note_t *it = &s->items[i];
        size_t id_len = strlen(it->id);
        size_t t_len = strlen(it->text);
        if (t_len > 0xFFFF || n + 2 + id_len + 8 + 2 + t_len + 4 > cap) {
            return 0;
        }
        put_u16(out + n, (uint16_t)id_len);
        n += 2;
        memcpy(out + n, it->id, id_len);
        n += id_len;
        uint64_t at = (uint64_t)it->created_at;
        for (int b = 0; b < 8; b++) {
            out[n + (size_t)b] = (uint8_t)(at >> (8 * b));
        }
        n += 8;
        put_u16(out + n, (uint16_t)t_len);
        n += 2;
        memcpy(out + n, it->text, t_len);
        n += t_len;
    }
    uint32_t crc = crc32_of(out, n);
    for (int b = 0; b < 4; b++) {
        out[n + (size_t)b] = (uint8_t)(crc >> (8 * b));
    }
    return n + 4;
}

static int decode_impl(local_notes_t *s, const uint8_t *in, size_t len, bool *oom);

bool local_notes_decode(local_notes_t *s, const uint8_t *in, size_t len)
{
    return decode_impl(s, in, len, NULL) == 1;
}

/* 1 decoded, 0 bad file, -1 out of memory (s empty either way). A file that
 * is fine but could not be loaded for lack of memory must not be treated as
 * bad, or recovery would replace it with an older copy. */
static int decode_impl(local_notes_t *s, const uint8_t *in, size_t len, bool *oom)
{
    if (oom != NULL) {
        *oom = false;
    }
    if (s == NULL) {
        return 0;
    }
    local_notes_free(s);
    if (in == NULL || len < 10 || memcmp(in, "GN01", 4) != 0) {
        return false;
    }
    uint32_t want = 0;
    for (int b = 0; b < 4; b++) {
        want |= (uint32_t)in[len - 4 + (size_t)b] << (8 * b);
    }
    if (crc32_of(in, len - 4) != want) {
        return false;
    }
    size_t count = get_u16(in + 4);
    if (count > LOCAL_NOTES_MAX) {
        return false;
    }
    size_t p = 6;
    size_t end = len - 4;
    for (size_t i = 0; i < count; i++) {
        if (p + 2 > end) {
            goto bad;
        }
        size_t id_len = get_u16(in + p);
        p += 2;
        if (id_len >= LOCAL_NOTE_ID_MAX || p + id_len + 8 + 2 > end) {
            goto bad;
        }
        char id[LOCAL_NOTE_ID_MAX];
        memcpy(id, in + p, id_len);
        id[id_len] = '\0';
        p += id_len;
        uint64_t at = 0;
        for (int b = 0; b < 8; b++) {
            at |= (uint64_t)in[p + (size_t)b] << (8 * b);
        }
        p += 8;
        size_t t_len = get_u16(in + p);
        p += 2;
        if (t_len == 0 || p + t_len > end) {
            goto bad;
        }
        char *text = malloc(t_len + 1);
        if (text == NULL) {
            if (oom != NULL) {
                *oom = true;
            }
            goto bad;
        }
        memcpy(text, in + p, t_len);
        text[t_len] = '\0';
        p += t_len;
        local_note_result_t r = local_notes_append(s, id, text, (int64_t)at);
        free(text);
        if (r != LOCAL_NOTE_OK) {
            if (r == LOCAL_NOTE_MEMORY && oom != NULL) {
                *oom = true;
            }
            goto bad;
        }
    }
    if (p != end) {
        goto bad;
    }
    return 1;
bad:
    local_notes_free(s);
    return oom != NULL && *oom ? -1 : 0;
}

/* ---- slice 2: routing ---------------------------------------------------- */

local_notes_call_t local_notes_voice_call(bool notes_local, bool get, const char *path)
{
    if (!notes_local || path == NULL || strcmp(path, "/v1/notes") != 0) {
        return LOCAL_NOTES_CALL_NONE;
    }
    return get ? LOCAL_NOTES_CALL_LIST : LOCAL_NOTES_CALL_ADD;
}

/* ---- a small JSON reader for POST bodies -------------------------------- */

typedef struct {
    const unsigned char *p;
    const unsigned char *end;
    bool ok;
} jr_t;

static void jr_ws(jr_t *j)
{
    while (j->p < j->end && (*j->p == ' ' || *j->p == '\t' || *j->p == '\n' || *j->p == '\r')) {
        j->p++;
    }
}

static bool jr_lit(jr_t *j, const char *word)
{
    size_t n = strlen(word);
    if ((size_t)(j->end - j->p) < n || memcmp(j->p, word, n) != 0) {
        return false;
    }
    j->p += n;
    return true;
}

static int hex4(const unsigned char *p)
{
    int v = 0;
    for (int i = 0; i < 4; i++) {
        unsigned char c = p[i];
        int d = (c >= '0' && c <= '9') ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10
                : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
        if (d < 0) {
            return -1;
        }
        v = v * 16 + d;
    }
    return v;
}

static void sb_put(char **buf, size_t *n, size_t *cap, const unsigned char *s, size_t len, bool *ok)
{
    if (!*ok) {
        return;
    }
    if (*n + len + 1 > *cap) {
        size_t want = (*cap == 0 ? 64 : *cap * 2);
        while (want < *n + len + 1) {
            want *= 2;
        }
        char *nb = realloc(*buf, want);
        if (nb == NULL) {
            *ok = false;
            return;
        }
        *buf = nb;
        *cap = want;
    }
    memcpy(*buf + *n, s, len);
    *n += len;
    (*buf)[*n] = '\0';
}

static void put_cp(char **buf, size_t *n, size_t *cap, unsigned cp, bool *ok)
{
    unsigned char u[4];
    size_t len;
    if (cp < 0x80) {
        u[0] = (unsigned char)cp;
        len = 1;
    } else if (cp < 0x800) {
        u[0] = (unsigned char)(0xC0 | (cp >> 6));
        u[1] = (unsigned char)(0x80 | (cp & 0x3F));
        len = 2;
    } else if (cp < 0x10000) {
        u[0] = (unsigned char)(0xE0 | (cp >> 12));
        u[1] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
        u[2] = (unsigned char)(0x80 | (cp & 0x3F));
        len = 3;
    } else {
        u[0] = (unsigned char)(0xF0 | (cp >> 18));
        u[1] = (unsigned char)(0x80 | ((cp >> 12) & 0x3F));
        u[2] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
        u[3] = (unsigned char)(0x80 | (cp & 0x3F));
        len = 4;
    }
    sb_put(buf, n, cap, u, len, ok);
}

/* A JSON string starting at the quote. When out != NULL the decoded text is
 * appended to *out (malloc'd, grown). */
static void jr_string(jr_t *j, char **out, size_t *n, size_t *cap, bool *mem_ok)
{
    if (j->p >= j->end || *j->p != '"') {
        j->ok = false;
        return;
    }
    j->p++;
    while (j->p < j->end) {
        unsigned char c = *j->p;
        if (c == '"') {
            j->p++;
            return;
        }
        if (c < 0x20) {
            break;
        }
        if (c != '\\') {
            if (out != NULL) {
                sb_put(out, n, cap, &c, 1, mem_ok);
            }
            j->p++;
            continue;
        }
        j->p++;
        if (j->p >= j->end) {
            break;
        }
        unsigned char e = *j->p++;
        unsigned char lit = 0;
        switch (e) {
        case '"': lit = '"'; break;
        case '\\': lit = '\\'; break;
        case '/': lit = '/'; break;
        case 'b': lit = '\b'; break;
        case 'f': lit = '\f'; break;
        case 'n': lit = '\n'; break;
        case 'r': lit = '\r'; break;
        case 't': lit = '\t'; break;
        case 'u': {
            if ((size_t)(j->end - j->p) < 4) {
                j->ok = false;
                return;
            }
            int cp = hex4(j->p);
            if (cp < 0) {
                j->ok = false;
                return;
            }
            j->p += 4;
            if (cp >= 0xD800 && cp <= 0xDBFF && (size_t)(j->end - j->p) >= 6 && j->p[0] == '\\' &&
                j->p[1] == 'u') {
                int lo = hex4(j->p + 2);
                if (lo >= 0xDC00 && lo <= 0xDFFF) {
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    j->p += 6;
                }
            }
            if (cp >= 0xD800 && cp <= 0xDFFF) {
                cp = 0xFFFD; /* lone surrogate */
            }
            if (out != NULL) {
                if (cp == 0) {
                    /* Python keeps NUL; a C string cannot. Keep it as \0 byte? */
                    unsigned char z = 0;
                    sb_put(out, n, cap, &z, 1, mem_ok);
                } else {
                    put_cp(out, n, cap, (unsigned)cp, mem_ok);
                }
            }
            continue;
        }
        default:
            j->ok = false;
            return;
        }
        if (out != NULL) {
            sb_put(out, n, cap, &lit, 1, mem_ok);
        }
    }
    j->ok = false;
}

static void jr_value(jr_t *j, int depth);

static void jr_number(jr_t *j)
{
    if (j->p < j->end && *j->p == '-') {
        j->p++;
    }
    if (j->p < j->end && *j->p == '0') {
        j->p++;
    } else if (j->p < j->end && *j->p >= '1' && *j->p <= '9') {
        while (j->p < j->end && *j->p >= '0' && *j->p <= '9') {
            j->p++;
        }
    } else {
        j->ok = false;
        return;
    }
    if (j->p < j->end && *j->p == '.') {
        j->p++;
        if (j->p >= j->end || *j->p < '0' || *j->p > '9') {
            j->ok = false;
            return;
        }
        while (j->p < j->end && *j->p >= '0' && *j->p <= '9') {
            j->p++;
        }
    }
    if (j->p < j->end && (*j->p == 'e' || *j->p == 'E')) {
        j->p++;
        if (j->p < j->end && (*j->p == '+' || *j->p == '-')) {
            j->p++;
        }
        if (j->p >= j->end || *j->p < '0' || *j->p > '9') {
            j->ok = false;
            return;
        }
        while (j->p < j->end && *j->p >= '0' && *j->p <= '9') {
            j->p++;
        }
    }
}

static void jr_value(jr_t *j, int depth)
{
    if (depth > 32) {
        j->ok = false;
        return;
    }
    jr_ws(j);
    if (j->p >= j->end) {
        j->ok = false;
        return;
    }
    unsigned char c = *j->p;
    if (c == '"') {
        jr_string(j, NULL, NULL, NULL, NULL);
    } else if (c == '{') {
        j->p++;
        jr_ws(j);
        if (j->p < j->end && *j->p == '}') {
            j->p++;
            return;
        }
        while (j->ok) {
            jr_ws(j);
            jr_string(j, NULL, NULL, NULL, NULL);
            jr_ws(j);
            if (!j->ok || j->p >= j->end || *j->p != ':') {
                j->ok = false;
                return;
            }
            j->p++;
            jr_value(j, depth + 1);
            jr_ws(j);
            if (!j->ok || j->p >= j->end) {
                j->ok = false;
                return;
            }
            if (*j->p == ',') {
                j->p++;
                continue;
            }
            if (*j->p == '}') {
                j->p++;
                return;
            }
            j->ok = false;
            return;
        }
    } else if (c == '[') {
        j->p++;
        jr_ws(j);
        if (j->p < j->end && *j->p == ']') {
            j->p++;
            return;
        }
        while (j->ok) {
            jr_value(j, depth + 1);
            jr_ws(j);
            if (!j->ok || j->p >= j->end) {
                j->ok = false;
                return;
            }
            if (*j->p == ',') {
                j->p++;
                continue;
            }
            if (*j->p == ']') {
                j->p++;
                return;
            }
            j->ok = false;
            return;
        }
    } else if (c == 't') {
        j->ok = jr_lit(j, "true");
    } else if (c == 'f') {
        j->ok = jr_lit(j, "false");
    } else if (c == 'n') {
        j->ok = jr_lit(j, "null");
    } else {
        jr_number(j);
    }
}

int local_notes_body_text(const char *body, size_t len, char **text)
{
    if (text != NULL) {
        *text = NULL;
    }
    if (body == NULL) {
        body = "";
        len = 0;
    }
    jr_t j = {(const unsigned char *)body, (const unsigned char *)body + len, true};
    jr_ws(&j);
    if (j.p >= j.end || *j.p != '{') {
        return 400;
    }
    j.p++;
    char *found = NULL;
    bool mem_ok = true;
    jr_ws(&j);
    if (j.p < j.end && *j.p == '}') {
        j.p++;
    } else {
        while (j.ok) {
            jr_ws(&j);
            /* key */
            char *key = NULL;
            size_t kn = 0, kc = 0;
            bool km = true;
            jr_string(&j, &key, &kn, &kc, &km);
            jr_ws(&j);
            if (!j.ok || j.p >= j.end || *j.p != ':') {
                free(key);
                j.ok = false;
                break;
            }
            j.p++;
            jr_ws(&j);
            bool is_text = km && key != NULL && strcmp(key, "text") == 0;
            free(key);
            if (is_text && j.p < j.end && *j.p == '"') {
                char *val = NULL;
                size_t vn = 0, vc = 0;
                bool vm = true;
                jr_string(&j, &val, &vn, &vc, &vm);
                if (!vm) {
                    mem_ok = false;
                }
                if (val == NULL && vm) {
                    val = calloc(1, 1);
                    if (val == NULL) {
                        mem_ok = false;
                    }
                }
                free(found);
                found = val;
            } else {
                jr_value(&j, 1);
                if (is_text) {
                    /* "text" is not a string: like payload.get, not a string */
                    free(found);
                    found = NULL;
                }
            }
            jr_ws(&j);
            if (!j.ok || j.p >= j.end) {
                j.ok = false;
                break;
            }
            if (*j.p == ',') {
                j.p++;
                continue;
            }
            if (*j.p == '}') {
                j.p++;
                break;
            }
            j.ok = false;
            break;
        }
    }
    jr_ws(&j);
    if (!j.ok || j.p != j.end || !mem_ok) {
        free(found);
        return mem_ok ? 400 : -1;
    }
    if (text != NULL) {
        *text = found;
    } else {
        free(found);
    }
    return 0;
}

/* ---- tailnet route matching --------------------------------------------- */

static int pct_decode(const char *in, size_t len, char *out, size_t cap)
{
    size_t n = 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)in[i];
        if (c == '%' && i + 2 < len) {
            char h[5] = {'0', '0', in[i + 1], in[i + 2], 0};
            int v = hex4((const unsigned char *)h);
            if (v >= 0) {
                c = (unsigned char)v;
                i += 2;
            }
        }
        if (n + 1 >= cap) {
            return -1;
        }
        out[n++] = (char)c;
    }
    if (cap == 0) {
        return -1;
    }
    out[n] = '\0';
    return (int)n;
}

local_notes_http_t local_notes_http_route(const char *method, const char *uri, char *id, size_t id_cap)
{
    if (id != NULL && id_cap > 0) {
        id[0] = '\0';
    }
    if (method == NULL || uri == NULL) {
        return LOCAL_NOTES_HTTP_NONE;
    }
    static const char base[] = "/v1/local/notes";
    size_t bl = sizeof(base) - 1;
    if (strncmp(uri, base, bl) != 0) {
        return LOCAL_NOTES_HTTP_NONE;
    }
    const char *rest = uri + bl;
    const char *q = strchr(rest, '?');
    size_t rl = q != NULL ? (size_t)(q - rest) : strlen(rest);
    if (rl == 0) {
        if (strcmp(method, "GET") == 0) {
            return LOCAL_NOTES_HTTP_LIST;
        }
        if (strcmp(method, "POST") == 0) {
            return LOCAL_NOTES_HTTP_ADD;
        }
        return LOCAL_NOTES_HTTP_NONE;
    }
    if (rest[0] == '/' && rl > 1 && strcmp(method, "DELETE") == 0) {
        if (id == NULL || pct_decode(rest + 1, rl - 1, id, id_cap) < 0) {
            return LOCAL_NOTES_HTTP_NONE;
        }
        if (strchr(id, '/') != NULL) {
            id[0] = '\0';
            return LOCAL_NOTES_HTTP_NONE;
        }
        return LOCAL_NOTES_HTTP_DELETE;
    }
    return LOCAL_NOTES_HTTP_NONE;
}

/* ---- files ------------------------------------------------------------ */

#include <sys/stat.h>

static void fpath(char *out, size_t cap, const char *dir, const char *name)
{
    snprintf(out, cap, "%s/%s", dir, name);
}

static bool file_exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

/* 1 decoded, 0 missing, -1 present but bad, -2 I/O or memory trouble. */
static int read_notes_file(const char *path, local_notes_t *s)
{
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        return file_exists(path) ? -2 : 0;
    }
    uint8_t *buf = malloc(LOCAL_NOTES_FILE_MAX);
    if (buf == NULL) {
        fclose(f);
        return -2;
    }
    size_t n = fread(buf, 1, LOCAL_NOTES_FILE_MAX, f);
    bool too_big = n == LOCAL_NOTES_FILE_MAX && fgetc(f) != EOF;
    bool err = ferror(f) != 0;
    fclose(f);
    int rc;
    if (err) {
        rc = -2;
    } else if (too_big) {
        rc = -1;
    } else {
        bool oom = false;
        int d = decode_impl(s, buf, n, &oom);
        rc = d == 1 ? 1 : (oom ? -2 : -1);
    }
    free(buf);
    return rc;
}

local_notes_file_t local_notes_file_load(const char *dir, local_notes_t *s)
{
    if (dir == NULL || s == NULL) {
        return LOCAL_NOTES_FILE_IO;
    }
    char bin[96], bak[96], tmp[96];
    fpath(bin, sizeof(bin), dir, "notes.bin");
    fpath(bak, sizeof(bak), dir, "notes.bak");
    fpath(tmp, sizeof(tmp), dir, "notes.tmp");
    int rc = read_notes_file(bin, s);
    if (rc == 1) {
        return LOCAL_NOTES_FILE_OK;
    }
    if (rc == -2) {
        return LOCAL_NOTES_FILE_IO;
    }
    bool bin_bad = rc == -1;
    rc = read_notes_file(tmp, s);
    if (rc == 1) {
        /* A save cut after notes.bin became notes.bak: keep the newer copy. */
        (void)remove(bin);
        (void)rename(tmp, bin);
        return LOCAL_NOTES_FILE_OK;
    }
    if (rc == -2) {
        return LOCAL_NOTES_FILE_IO;
    }
    bool tmp_bad = rc == -1;
    rc = read_notes_file(bak, s);
    if (rc == 1) {
        (void)remove(bin);
        (void)rename(bak, bin);
        return LOCAL_NOTES_FILE_OK;
    }
    if (rc == -2) {
        return LOCAL_NOTES_FILE_IO;
    }
    local_notes_free(s);
    return (bin_bad || tmp_bad || rc == -1) ? LOCAL_NOTES_FILE_BAD : LOCAL_NOTES_FILE_MISSING;
}

bool local_notes_file_save(const char *dir, const local_notes_t *s)
{
    if (dir == NULL || s == NULL) {
        return false;
    }
    char bin[96], bak[96], tmp[96];
    fpath(bin, sizeof(bin), dir, "notes.bin");
    fpath(bak, sizeof(bak), dir, "notes.bak");
    fpath(tmp, sizeof(tmp), dir, "notes.tmp");
    uint8_t *buf = malloc(LOCAL_NOTES_FILE_MAX);
    if (buf == NULL) {
        return false;
    }
    size_t n = local_notes_encode(s, buf, LOCAL_NOTES_FILE_MAX);
    bool ok = n > 0;
    if (ok) {
        FILE *f = fopen(tmp, "wb");
        ok = f != NULL;
        if (ok) {
            ok = fwrite(buf, 1, n, f) == n;
            ok = fflush(f) == 0 && ok;
            ok = fclose(f) == 0 && ok;
        }
    }
    free(buf);
    if (!ok) {
        (void)remove(tmp);
        return false;
    }
    if (file_exists(bin)) {
        (void)remove(bak);
        if (rename(bin, bak) != 0) {
            (void)remove(tmp);
            return false;
        }
    }
    if (rename(tmp, bin) != 0) {
        /* Put the old copy back so the next load finds it as notes.bin. */
        if (!file_exists(bin)) {
            (void)rename(bak, bin);
        }
        return false;
    }
    return true;
}
