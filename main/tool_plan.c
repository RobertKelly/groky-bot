#include "tool_plan.h"

#include <stdio.h>
#include <string.h>

typedef struct {
    const char *name;
    tool_kind_t tool;
} tool_name_t;

static const tool_name_t k_tools[] = {
    {"ask_bot", TOOL_PLAN_ASK_BOT},         {"list_bots", TOOL_PLAN_LIST_BOTS},
    {"set_default_bot", TOOL_PLAN_SET_DEFAULT_BOT}, {"bot_status", TOOL_PLAN_BOT_STATUS},
    {"remind_me", TOOL_PLAN_REMIND_ME},     {"note", TOOL_PLAN_NOTE},
    {"read_notes", TOOL_PLAN_READ_NOTES},   {"get_briefing", TOOL_PLAN_GET_BRIEFING},
};

tool_kind_t tool_plan_lookup(const char *name)
{
    if (name == NULL) {
        return TOOL_PLAN_NONE;
    }
    for (size_t i = 0; i < sizeof(k_tools) / sizeof(k_tools[0]); i++) {
        if (strcmp(k_tools[i].name, name) == 0) {
            return k_tools[i].tool;
        }
    }
    return TOOL_PLAN_NONE;
}

int tool_json_escape(const char *in, char *out, size_t cap)
{
    size_t n = 0;
    if (out == NULL || cap == 0) {
        return -1;
    }
    for (const unsigned char *p = (const unsigned char *)(in != NULL ? in : ""); *p != '\0'; p++) {
        char esc[8];
        const char *piece = esc;
        size_t len = 1;
        switch (*p) {
        case '"':
            piece = "\\\"";
            len = 2;
            break;
        case '\\':
            piece = "\\\\";
            len = 2;
            break;
        case '\n':
            piece = "\\n";
            len = 2;
            break;
        case '\r':
            piece = "\\r";
            len = 2;
            break;
        case '\t':
            piece = "\\t";
            len = 2;
            break;
        default:
            if (*p < 0x20) {
                snprintf(esc, sizeof(esc), "\\u%04x", *p);
                len = 6;
            } else {
                esc[0] = (char)*p;
            }
            break;
        }
        if (n + len >= cap) {
            out[0] = '\0';
            return -1;
        }
        memcpy(out + n, piece, len);
        n += len;
    }
    out[n] = '\0';
    return (int)n;
}

/* The voice model may pass a bot by its spoken name ("Kitchen Lights",
 * "Morning Briefing Weekly Planning") even though the tool asks for an id.
 * A name with spaces or capitals is not a safe path segment, so it is
 * normalised: trim, lowercase, and turn each run of spaces, tabs or
 * underscores into one hyphen. Other characters are left alone so
 * tool_bot_id_ok still rejects anything unsafe for a path or query. */
bool tool_bot_slug(const char *in, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return false;
    }
    out[0] = '\0';
    if (in == NULL) {
        return false;
    }
    while (*in == ' ' || *in == '\t') {
        in++;
    }
    size_t n = 0;
    bool pending_sep = false;
    for (const char *p = in; *p != '\0'; p++) {
        char c = *p;
        if (c == ' ' || c == '\t' || c == '_') {
            pending_sep = n > 0;
            continue;
        }
        if (c >= 'A' && c <= 'Z') {
            c = (char)(c - 'A' + 'a');
        }
        if (pending_sep) {
            if (n + 1 >= cap) {
                out[0] = '\0';
                return false;
            }
            out[n++] = '-';
            pending_sep = false;
        }
        if (n + 1 >= cap) {
            out[0] = '\0';
            return false;
        }
        out[n++] = c;
    }
    out[n] = '\0';
    return n > 0;
}

bool tool_bot_id_ok(const char *id)
{
    if (id == NULL || id[0] == '\0' || strcmp(id, ".") == 0 || strcmp(id, "..") == 0) {
        return false;
    }
    size_t n = 0;
    for (const char *p = id; *p != '\0'; p++, n++) {
        char c = *p;
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
                  c == '_' || c == '.';
        if (!ok || n >= TOOL_BOT_ID_MAX) {
            return false;
        }
    }
    return true;
}

static bool present(const char *s)
{
    return s != NULL && s[0] != '\0';
}

/* Appends s to out at *n; false when it does not fit. */
static bool put(char *out, size_t cap, size_t *n, const char *s)
{
    size_t len = strlen(s);
    if (*n + len >= cap) {
        return false;
    }
    memcpy(out + *n, s, len + 1);
    *n += len;
    return true;
}

static bool put_str(char *out, size_t cap, size_t *n, const char *v)
{
    if (!put(out, cap, n, "\"")) {
        return false;
    }
    int w = tool_json_escape(v, out + *n, cap - *n);
    if (w < 0) {
        return false;
    }
    *n += (size_t)w;
    return put(out, cap, n, "\"");
}

/* {"k1":"v1"} or {"k1":"v1","k2":"v2"}, escaped in place (no big stack
 * copies: this runs on the voice socket task). */
static bool body2(char *out, size_t cap, const char *k1, const char *v1, const char *k2, const char *v2)
{
    size_t n = 0;
    out[0] = '\0';
    bool ok = put(out, cap, &n, "{\"") && put(out, cap, &n, k1) && put(out, cap, &n, "\":") &&
              put_str(out, cap, &n, v1);
    if (ok && k2 != NULL) {
        ok = put(out, cap, &n, ",\"") && put(out, cap, &n, k2) && put(out, cap, &n, "\":") &&
             put_str(out, cap, &n, v2);
    }
    ok = ok && put(out, cap, &n, "}");
    if (!ok) {
        out[0] = '\0';
    }
    return ok;
}

static bool fail(tool_plan_t *out, const char *error)
{
    out->error = error;
    return false;
}

bool tool_plan_make(const char *name, const tool_args_t *args, tool_plan_t *out)
{
    static const tool_args_t none = {0};
    if (out == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->tool = tool_plan_lookup(name);
    const tool_args_t *a = args != NULL ? args : &none;
    tool_args_t norm = *a;
    char bot_slug[TOOL_BOT_ID_MAX + 1];
    if (a->bot != NULL && tool_bot_slug(a->bot, bot_slug, sizeof(bot_slug))) {
        norm.bot = bot_slug;
    }
    a = &norm;
    switch (out->tool) {
    case TOOL_PLAN_ASK_BOT:
        if (!tool_bot_id_ok(a->bot)) {
            return fail(out, "{\"ok\":false,\"error\":\"missing bot\"}");
        }
        if (!present(a->request)) {
            return fail(out, "{\"ok\":false,\"error\":\"missing request\"}");
        }
        snprintf(out->path, sizeof(out->path), "/v1/bots/%s/ask", a->bot);
        out->ask = true;
        return body2(out->body, sizeof(out->body), "request", a->request, NULL, NULL) ||
               fail(out, "{\"ok\":false,\"error\":\"request too long\"}");
    case TOOL_PLAN_LIST_BOTS:
        out->get = true;
        snprintf(out->path, sizeof(out->path), "/v1/bots");
        return true;
    case TOOL_PLAN_SET_DEFAULT_BOT:
        if (!tool_bot_id_ok(a->bot)) {
            return fail(out, "{\"ok\":false,\"error\":\"missing bot\"}");
        }
        snprintf(out->path, sizeof(out->path), "/v1/bots/default");
        return body2(out->body, sizeof(out->body), "bot", a->bot, NULL, NULL);
    case TOOL_PLAN_BOT_STATUS:
        out->get = true;
        if (present(a->bot)) {
            if (!tool_bot_id_ok(a->bot)) {
                return fail(out, "{\"ok\":false,\"error\":\"unknown bot\"}");
            }
            snprintf(out->path, sizeof(out->path), "/v1/bots/status?bot=%s", a->bot);
        } else {
            snprintf(out->path, sizeof(out->path), "/v1/bots/status");
        }
        return true;
    case TOOL_PLAN_REMIND_ME:
        if (!present(a->text) || !present(a->when)) {
            return fail(out, "{\"ok\":false,\"error\":\"say what and when\"}");
        }
        snprintf(out->path, sizeof(out->path), "/v1/reminders");
        return body2(out->body, sizeof(out->body), "text", a->text, "when", a->when) ||
               fail(out, "{\"ok\":false,\"error\":\"reminder too long\"}");
    case TOOL_PLAN_NOTE:
        if (!present(a->text)) {
            return fail(out, "{\"ok\":false,\"error\":\"missing text\"}");
        }
        snprintf(out->path, sizeof(out->path), "/v1/notes");
        return body2(out->body, sizeof(out->body), "text", a->text, NULL, NULL) ||
               fail(out, "{\"ok\":false,\"error\":\"note too long\"}");
    case TOOL_PLAN_READ_NOTES:
        out->get = true;
        snprintf(out->path, sizeof(out->path), "/v1/notes");
        return true;
    case TOOL_PLAN_GET_BRIEFING:
        out->get = true;
        snprintf(out->path, sizeof(out->path), "/v1/briefings/latest");
        return true;
    default:
        return false;
    }
}
