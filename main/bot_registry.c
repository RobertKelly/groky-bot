#include "bot_registry.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "groky_panel.h"
#include "tool_plan.h"

#if defined(ESP_PLATFORM)
#include "esp_heap_caps.h"
#endif

#define BOT_JSON_DEPTH 8

static void *bot_scratch(size_t n)
{
#if defined(ESP_PLATFORM)
    void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p != NULL) {
        return p;
    }
#endif
    return malloc(n);
}

static const bot_entry_t k_groky = {
    .id = BOT_GROKY_ID,
    .name = BOT_GROKY_NAME,
    .aliases = {"groky"},
    .alias_count = 1,
};

static char lower_ch(char c)
{
    if (c >= 'A' && c <= 'Z') {
        return (char)(c - 'A' + 'a');
    }
    return c;
}

static bool eq_ci(const char *a, const char *b)
{
    if (a == NULL || b == NULL) {
        return false;
    }
    while (*a != '\0' && *b != '\0') {
        if (lower_ch(*a) != lower_ch(*b)) {
            return false;
        }
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static bool copy_fit(char *dst, size_t cap, const char *src)
{
    size_t n;
    if (dst == NULL || cap == 0) {
        return false;
    }
    dst[0] = '\0';
    if (src == NULL) {
        return true;
    }
    n = strlen(src);
    if (n >= cap) {
        return false;
    }
    memcpy(dst, src, n + 1);
    return true;
}

static void trim_copy(char *dst, size_t cap, const char *src)
{
    size_t n;
    if (dst == NULL || cap == 0) {
        return;
    }
    dst[0] = '\0';
    if (src == NULL) {
        return;
    }
    while (*src == ' ' || *src == '\t') {
        src++;
    }
    n = strlen(src);
    while (n > 0 && (src[n - 1] == ' ' || src[n - 1] == '\t')) {
        n--;
    }
    if (n >= cap) {
        n = cap - 1;
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}

bool bot_id_ok(const char *id)
{
    return tool_bot_id_ok(id);
}

bool bot_name_ok(const char *name)
{
    size_t n;
    if (name == NULL || name[0] == '\0') {
        return false;
    }
    n = strlen(name);
    if (n >= BOT_NAME_MAX) {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)name[i];
        if (c < 0x20) {
            return false;
        }
    }
    return true;
}

bot_avatar_kind_t bot_avatar_kind(const uint8_t *data, size_t n)
{
    if (data == NULL || n < 3) {
        return BOT_AVATAR_NONE;
    }
    if (n >= 8 && data[0] == 0x89 && data[1] == 'P' && data[2] == 'N' && data[3] == 'G' && data[4] == 0x0d &&
        data[5] == 0x0a && data[6] == 0x1a && data[7] == 0x0a) {
        return BOT_AVATAR_PNG;
    }
    if (data[0] == 0xff && data[1] == 0xd8 && data[2] == 0xff) {
        return BOT_AVATAR_JPEG;
    }
    return BOT_AVATAR_NONE;
}

bool bot_avatar_size_ok(size_t n)
{
    return n > 0 && n <= BOT_AVATAR_MAX;
}

const bot_entry_t *bot_registry_groky(void)
{
    return &k_groky;
}

void bot_registry_init(bot_registry_t *reg)
{
    if (reg == NULL) {
        return;
    }
    memset(reg, 0, sizeof(*reg));
    reg->bots[0] = k_groky;
    reg->count = 1;
    reg->selected = 0;
}

static void ensure_groky(bot_registry_t *reg)
{
    if (reg->count < 1 || strcmp(reg->bots[0].id, BOT_GROKY_ID) != 0) {
        if (reg->count >= BOT_REG_MAX) {
            reg->count = BOT_REG_MAX - 1;
        }
        memmove(&reg->bots[1], &reg->bots[0], (size_t)reg->count * sizeof(reg->bots[0]));
        reg->bots[0] = k_groky;
        reg->count++;
        if (reg->selected >= 0) {
            reg->selected++;
        }
    }
    if (reg->selected < 0 || reg->selected >= reg->count) {
        reg->selected = 0;
    }
}

int bot_registry_find(const bot_registry_t *reg, const char *id)
{
    if (reg == NULL || id == NULL || id[0] == '\0') {
        return -1;
    }
    for (int i = 0; i < reg->count; i++) {
        if (strcmp(reg->bots[i].id, id) == 0) {
            return i;
        }
    }
    return -1;
}

static bool alias_hit(const bot_entry_t *bot, const char *spoken)
{
    if (eq_ci(bot->id, spoken) || eq_ci(bot->name, spoken)) {
        return true;
    }
    for (int i = 0; i < bot->alias_count; i++) {
        if (eq_ci(bot->aliases[i], spoken)) {
            return true;
        }
    }
    return false;
}

int bot_registry_match(const bot_registry_t *reg, const char *spoken)
{
    char key[BOT_NAME_MAX];
    if (reg == NULL) {
        return -1;
    }
    trim_copy(key, sizeof(key), spoken);
    if (key[0] == '\0') {
        return -1;
    }
    if (eq_ci(key, "groky") || eq_ci(key, BOT_GROKY_NAME)) {
        return 0;
    }
    for (int i = 0; i < reg->count; i++) {
        if (alias_hit(&reg->bots[i], key)) {
            return i;
        }
    }
    return -1;
}

bool bot_registry_select_index(bot_registry_t *reg, int index, int64_t now_ms)
{
    if (reg == NULL || index < 0 || index >= reg->count) {
        return false;
    }
    reg->selected = index;
    bot_registry_note_talk(reg, now_ms);
    return true;
}

bool bot_registry_select_spoken(bot_registry_t *reg, const char *spoken, int64_t now_ms)
{
    int index = bot_registry_match(reg, spoken);
    if (index < 0) {
        return false;
    }
    return bot_registry_select_index(reg, index, now_ms);
}

void bot_registry_note_talk(bot_registry_t *reg, int64_t now_ms)
{
    if (reg == NULL) {
        return;
    }
    reg->last_talk_ms = now_ms > 0 ? now_ms : 1;
}

bool bot_registry_tick(bot_registry_t *reg, int64_t now_ms, bool talking)
{
    if (reg == NULL || reg->selected == 0) {
        return false;
    }
    if (talking) {
        bot_registry_note_talk(reg, now_ms);
        return false;
    }
    if (reg->last_talk_ms == 0) {
        bot_registry_note_talk(reg, now_ms);
        return false;
    }
    if (now_ms - reg->last_talk_ms < BOT_REVERT_MS) {
        return false;
    }
    reg->selected = 0;
    return true;
}

const bot_entry_t *bot_registry_selected(const bot_registry_t *reg)
{
    if (reg == NULL || reg->selected < 0 || reg->selected >= reg->count) {
        return &k_groky;
    }
    return &reg->bots[reg->selected];
}

bool bot_registry_is_groky(const bot_registry_t *reg)
{
    return bot_registry_selected(reg) == &k_groky ||
           (reg != NULL && reg->selected == 0);
}

const char *bot_registry_webhook_bot(const bot_registry_t *reg)
{
    const bot_entry_t *bot = bot_registry_selected(reg);
    if (bot == NULL || strcmp(bot->id, BOT_GROKY_ID) == 0) {
        return NULL;
    }
    return bot->id;
}

bool bot_registry_snapshot_stale(const bot_entry_t *bot, int64_t now_epoch)
{
    int64_t age;
    if (bot == NULL || bot->updated_epoch <= 0 || now_epoch <= 0) {
        return bot != NULL && bot->snapshot[0] != '\0';
    }
    age = now_epoch - bot->updated_epoch;
    return age > BOT_STALE_S;
}

int bot_registry_age_phrase(int64_t age_s, char *out, size_t cap)
{
    int n;
    if (out == NULL || cap == 0) {
        return -1;
    }
    if (age_s < 0) {
        age_s = 0;
    }
    if (age_s < 60) {
        n = snprintf(out, cap, "just now");
    } else if (age_s < 3600) {
        n = snprintf(out, cap, "%lld minutes ago", (long long)(age_s / 60));
    } else if (age_s < 86400) {
        n = snprintf(out, cap, "%lld hours ago", (long long)(age_s / 3600));
    } else {
        n = snprintf(out, cap, "%lld days ago", (long long)(age_s / 86400));
    }
    if (n < 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return -1;
    }
    return n;
}

int bot_registry_instructions(const bot_registry_t *reg, int64_t now_epoch, char *out, size_t cap)
{
    const bot_entry_t *bot;
    char age[48];
    int64_t age_s = 0;
    int n;
    if (out == NULL || cap == 0) {
        return -1;
    }
    out[0] = '\0';
    bot = bot_registry_selected(reg);
    if (bot == NULL || strcmp(bot->id, BOT_GROKY_ID) == 0) {
        n = snprintf(out, cap,
                     " Use talk_to_bot when the person says talk to a bot by name or alias. "
                     "Use back_to_groky when they say back to Groky. "
                     "talk_to_bot and back_to_groky run on the device and return at once.");
        if (n < 0 || (size_t)n >= cap) {
            out[0] = '\0';
            return -1;
        }
        return n;
    }
    if (bot->updated_epoch > 0 && now_epoch > 0) {
        age_s = now_epoch - bot->updated_epoch;
        if (age_s < 0) {
            age_s = 0;
        }
    }
    if (bot_registry_age_phrase(age_s, age, sizeof(age)) < 0) {
        snprintf(age, sizeof(age), "at an unknown time");
    }
    n = snprintf(out, cap,
                 " You are %s. Speak in the first person as %s. %s "
                 "Latest snapshot%s%s: %s "
                 "%s"
                 "Answer status questions from the snapshot at once in this voice. "
                 "If the snapshot cannot answer, or the person wants work done, call ask_grok_bot. "
                 "Use talk_to_bot when they say talk to another bot by name or alias. "
                 "Use back_to_groky when they say back to Groky.",
                 bot->name, bot->name, bot->persona[0] != '\0' ? bot->persona : "",
                 bot->snapshot[0] != '\0' ? " (" : "",
                 bot->snapshot[0] != '\0' ? age : "",
                 bot->snapshot[0] != '\0' ? bot->snapshot : "none yet.",
                 bot_registry_snapshot_stale(bot, now_epoch)
                     ? "The snapshot is more than 30 minutes old: say when it was last updated. "
                     : "");
    if (n < 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return -1;
    }
    return n;
}

typedef struct {
    const char *p;
    const char *end;
} js_t;

static void js_skip(js_t *j)
{
    while (j->p < j->end && (*j->p == ' ' || *j->p == '\t' || *j->p == '\n' || *j->p == '\r')) {
        j->p++;
    }
}

static bool js_eat(js_t *j, char c)
{
    js_skip(j);
    if (j->p < j->end && *j->p == c) {
        j->p++;
        return true;
    }
    return false;
}

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static bool js_string(js_t *j, char *out, size_t cap)
{
    size_t n = 0;
    js_skip(j);
    if (j->p >= j->end || *j->p != '"') {
        return false;
    }
    j->p++;
    while (j->p < j->end) {
        unsigned char c = (unsigned char)*j->p++;
        if (c == '"') {
            if (out != NULL && cap > 0) {
                if (n >= cap) {
                    return false;
                }
                out[n] = '\0';
            }
            return true;
        }
        if (c == '\\') {
            int h0, h1, h2, h3;
            unsigned cp;
            if (j->p >= j->end) {
                return false;
            }
            c = (unsigned char)*j->p++;
            switch (c) {
            case '"':
            case '\\':
            case '/':
                break;
            case 'b':
                c = '\b';
                break;
            case 'f':
                c = '\f';
                break;
            case 'n':
                c = '\n';
                break;
            case 'r':
                c = '\r';
                break;
            case 't':
                c = '\t';
                break;
            case 'u':
                if (j->end - j->p < 4) {
                    return false;
                }
                h0 = hex_val(j->p[0]);
                h1 = hex_val(j->p[1]);
                h2 = hex_val(j->p[2]);
                h3 = hex_val(j->p[3]);
                if (h0 < 0 || h1 < 0 || h2 < 0 || h3 < 0) {
                    return false;
                }
                cp = (unsigned)((h0 << 12) | (h1 << 8) | (h2 << 4) | h3);
                j->p += 4;
                c = cp < 0x80 ? (unsigned char)cp : '?';
                break;
            default:
                return false;
            }
        }
        if (out != NULL && cap > 0) {
            if (n + 1 >= cap) {
                return false;
            }
            out[n++] = (char)c;
        }
    }
    return false;
}

static bool js_int64(js_t *j, int64_t *out)
{
    int64_t v = 0;
    int sign = 1;
    bool any = false;
    js_skip(j);
    if (j->p < j->end && *j->p == '-') {
        sign = -1;
        j->p++;
    }
    while (j->p < j->end && *j->p >= '0' && *j->p <= '9') {
        any = true;
        if (v > (INT64_MAX - 9) / 10) {
            return false;
        }
        v = v * 10 + (*j->p - '0');
        j->p++;
    }
    if (!any) {
        return false;
    }
    if (out != NULL) {
        *out = v * sign;
    }
    return true;
}

static bool js_skip_value(js_t *j, int depth);

static bool js_skip_object(js_t *j, int depth)
{
    if (depth > BOT_JSON_DEPTH || !js_eat(j, '{')) {
        return false;
    }
    js_skip(j);
    if (js_eat(j, '}')) {
        return true;
    }
    for (;;) {
        if (!js_string(j, NULL, 0) || !js_eat(j, ':') || !js_skip_value(j, depth)) {
            return false;
        }
        js_skip(j);
        if (js_eat(j, '}')) {
            return true;
        }
        if (!js_eat(j, ',')) {
            return false;
        }
    }
}

static bool js_skip_array(js_t *j, int depth)
{
    if (depth > BOT_JSON_DEPTH || !js_eat(j, '[')) {
        return false;
    }
    js_skip(j);
    if (js_eat(j, ']')) {
        return true;
    }
    for (;;) {
        if (!js_skip_value(j, depth)) {
            return false;
        }
        js_skip(j);
        if (js_eat(j, ']')) {
            return true;
        }
        if (!js_eat(j, ',')) {
            return false;
        }
    }
}

static bool js_skip_value(js_t *j, int depth)
{
    js_skip(j);
    if (j->p >= j->end) {
        return false;
    }
    if (*j->p == '"') {
        return js_string(j, NULL, 0);
    }
    if (*j->p == '{') {
        return js_skip_object(j, depth + 1);
    }
    if (*j->p == '[') {
        return js_skip_array(j, depth + 1);
    }
    if (*j->p == '-' || (*j->p >= '0' && *j->p <= '9')) {
        return js_int64(j, NULL);
    }
    if (j->end - j->p >= 4 && strncmp(j->p, "true", 4) == 0) {
        j->p += 4;
        return true;
    }
    if (j->end - j->p >= 5 && strncmp(j->p, "false", 5) == 0) {
        j->p += 5;
        return true;
    }
    if (j->end - j->p >= 4 && strncmp(j->p, "null", 4) == 0) {
        j->p += 4;
        return true;
    }
    return false;
}

static bool parse_aliases(js_t *j, bot_entry_t *bot)
{
    bot->alias_count = 0;
    if (!js_eat(j, '[')) {
        return false;
    }
    js_skip(j);
    if (js_eat(j, ']')) {
        return true;
    }
    for (;;) {
        char alias[BOT_ALIAS_LEN];
        if (!js_string(j, alias, sizeof(alias))) {
            return false;
        }
        if (alias[0] != '\0' && bot->alias_count < BOT_ALIAS_MAX) {
            if (!copy_fit(bot->aliases[bot->alias_count], BOT_ALIAS_LEN, alias)) {
                return false;
            }
            bot->alias_count++;
        } else if (alias[0] != '\0' && bot->alias_count >= BOT_ALIAS_MAX) {
            return false;
        }
        js_skip(j);
        if (js_eat(j, ']')) {
            return true;
        }
        if (!js_eat(j, ',')) {
            return false;
        }
    }
}

static bool parse_snapshot(js_t *j, bot_entry_t *bot)
{
    if (!js_eat(j, '{')) {
        return false;
    }
    js_skip(j);
    if (js_eat(j, '}')) {
        return true;
    }
    for (;;) {
        char key[24];
        if (!js_string(j, key, sizeof(key)) || !js_eat(j, ':')) {
            return false;
        }
        if (strcmp(key, "text") == 0) {
            if (!js_string(j, bot->snapshot, sizeof(bot->snapshot))) {
                return false;
            }
        } else if (strcmp(key, "updated_epoch") == 0) {
            if (!js_int64(j, &bot->updated_epoch)) {
                return false;
            }
        } else if (!js_skip_value(j, 1)) {
            return false;
        }
        js_skip(j);
        if (js_eat(j, '}')) {
            return true;
        }
        if (!js_eat(j, ',')) {
            return false;
        }
    }
}

static bool parse_bot(js_t *j, bot_entry_t *bot)
{
    bool have_id = false;
    bool have_name = false;
    memset(bot, 0, sizeof(*bot));
    if (!js_eat(j, '{')) {
        return false;
    }
    js_skip(j);
    if (js_eat(j, '}')) {
        return false;
    }
    for (;;) {
        char key[24];
        if (!js_string(j, key, sizeof(key)) || !js_eat(j, ':')) {
            return false;
        }
        if (strcmp(key, "id") == 0) {
            if (!js_string(j, bot->id, sizeof(bot->id)) || !bot_id_ok(bot->id)) {
                return false;
            }
            have_id = true;
        } else if (strcmp(key, "name") == 0) {
            if (!js_string(j, bot->name, sizeof(bot->name)) || !bot_name_ok(bot->name)) {
                return false;
            }
            have_name = true;
        } else if (strcmp(key, "aliases") == 0) {
            if (!parse_aliases(j, bot)) {
                return false;
            }
        } else if (strcmp(key, "persona") == 0) {
            if (!js_string(j, bot->persona, sizeof(bot->persona))) {
                return false;
            }
        } else if (strcmp(key, "snapshot") == 0) {
            if (!parse_snapshot(j, bot)) {
                return false;
            }
        } else if (strcmp(key, "avatar_sha256") == 0) {
            if (!js_string(j, bot->avatar_sha256, sizeof(bot->avatar_sha256))) {
                return false;
            }
        } else if (!js_skip_value(j, 1)) {
            return false;
        }
        js_skip(j);
        if (js_eat(j, '}')) {
            break;
        }
        if (!js_eat(j, ',')) {
            return false;
        }
    }
    return have_id && have_name;
}

int bot_registry_parse_list(bot_registry_t *reg, const char *json, size_t len)
{
    js_t j;
    bot_registry_t *next;
    bot_entry_t *bot;
    char selected_id[BOT_ID_MAX];
    int rc = -1;
    if (reg == NULL || json == NULL || len == 0 || len >= BOT_GET_JSON_MAX) {
        return -1;
    }
    next = bot_scratch(sizeof(*next));
    bot = bot_scratch(sizeof(*bot));
    if (next == NULL || bot == NULL) {
        free(next);
        free(bot);
        return -1;
    }
    snprintf(selected_id, sizeof(selected_id), "%s", bot_registry_selected(reg)->id);
    bot_registry_init(next);
    j.p = json;
    j.end = json + len;
    if (!js_eat(&j, '[')) {
        goto done;
    }
    js_skip(&j);
    if (!js_eat(&j, ']')) {
        for (;;) {
            if (!parse_bot(&j, bot)) {
                goto done;
            }
            if (strcmp(bot->id, BOT_GROKY_ID) != 0) {
                if (next->count >= BOT_REG_MAX) {
                    goto done;
                }
                if (bot_registry_find(next, bot->id) >= 0) {
                    goto done;
                }
                next->bots[next->count++] = *bot;
            }
            js_skip(&j);
            if (js_eat(&j, ']')) {
                break;
            }
            if (!js_eat(&j, ',')) {
                goto done;
            }
        }
    }
    js_skip(&j);
    if (j.p < j.end && *j.p == '}') {
        j.p++;
        js_skip(&j);
    }
    if (j.p != j.end) {
        goto done;
    }
    next->selected = bot_registry_find(next, selected_id);
    if (next->selected < 0) {
        next->selected = 0;
    }
    next->last_talk_ms = reg->last_talk_ms;
    *reg = *next;
    ensure_groky(reg);
    rc = 0;
done:
    free(next);
    free(bot);
    return rc;
}

int bot_registry_parse_saved(bot_registry_t *reg, const char *json, size_t len)
{
    const char *bots;
    if (json == NULL || len == 0) {
        return -1;
    }
    if (json[0] == '[') {
        return bot_registry_parse_list(reg, json, len);
    }
    bots = strstr(json, "\"bots\":");
    if (bots == NULL) {
        return -1;
    }
    bots += 7;
    while (*bots == ' ') {
        bots++;
    }
    return bot_registry_parse_list(reg, bots, strlen(bots));
}

int bot_registry_parse_status(const char *json, size_t len, char *text, size_t text_cap, int64_t *updated_epoch)
{
    js_t j;
    bool have_text = false;
    if (json == NULL || len == 0 || len >= BOT_STATUS_JSON_MAX || text == NULL || text_cap == 0) {
        return -1;
    }
    text[0] = '\0';
    if (updated_epoch != NULL) {
        *updated_epoch = 0;
    }
    j.p = json;
    j.end = json + len;
    if (!js_eat(&j, '{')) {
        return -1;
    }
    js_skip(&j);
    if (js_eat(&j, '}')) {
        return -1;
    }
    for (;;) {
        char key[24];
        if (!js_string(&j, key, sizeof(key)) || !js_eat(&j, ':')) {
            return -1;
        }
        if (strcmp(key, "text") == 0) {
            if (!js_string(&j, text, text_cap)) {
                return -1;
            }
            have_text = true;
        } else if (strcmp(key, "updated_epoch") == 0) {
            int64_t epoch = 0;
            if (!js_int64(&j, &epoch)) {
                return -1;
            }
            if (updated_epoch != NULL) {
                *updated_epoch = epoch;
            }
        } else if (strcmp(key, "snapshot") == 0) {
            if (!js_eat(&j, '{')) {
                return -1;
            }
            have_text = true;
            js_skip(&j);
            if (!js_eat(&j, '}')) {
                for (;;) {
                    char snap_key[24];
                    if (!js_string(&j, snap_key, sizeof(snap_key)) || !js_eat(&j, ':')) {
                        return -1;
                    }
                    if (strcmp(snap_key, "text") == 0) {
                        if (!js_string(&j, text, text_cap)) {
                            return -1;
                        }
                        have_text = true;
                    } else if (strcmp(snap_key, "updated_epoch") == 0) {
                        int64_t epoch = 0;
                        if (!js_int64(&j, &epoch)) {
                            return -1;
                        }
                        if (updated_epoch != NULL) {
                            *updated_epoch = epoch;
                        }
                    } else if (!js_skip_value(&j, 1)) {
                        return -1;
                    }
                    js_skip(&j);
                    if (js_eat(&j, '}')) {
                        break;
                    }
                    if (!js_eat(&j, ',')) {
                        return -1;
                    }
                }
            }
        } else if (!js_skip_value(&j, 1)) {
            return -1;
        }
        js_skip(&j);
        if (js_eat(&j, '}')) {
            break;
        }
        if (!js_eat(&j, ',')) {
            return -1;
        }
    }
    js_skip(&j);
    if (j.p != j.end || !have_text) {
        return -1;
    }
    return 0;
}

static bool put_json_str(char *out, size_t cap, size_t *n, const char *s)
{
    int w;
    if (*n + 1 >= cap) {
        return false;
    }
    out[(*n)++] = '"';
    w = tool_json_escape(s != NULL ? s : "", out + *n, cap - *n);
    if (w < 0) {
        return false;
    }
    *n += (size_t)w;
    if (*n + 1 >= cap) {
        return false;
    }
    out[(*n)++] = '"';
    out[*n] = '\0';
    return true;
}

int bot_registry_get_json(const bot_registry_t *reg, char *out, size_t cap)
{
    size_t n = 0;
    const bot_entry_t *sel;
    if (reg == NULL || out == NULL || cap == 0) {
        return -1;
    }
    sel = bot_registry_selected(reg);
    if (snprintf(out, cap, "{\"selected\":") < 0) {
        return -1;
    }
    n = strlen(out);
    if (!put_json_str(out, cap, &n, sel->id) || n + 10 >= cap) {
        return -1;
    }
    memcpy(out + n, ",\"bots\":[", 9);
    n += 9;
    out[n] = '\0';
    for (int i = 0; i < reg->count; i++) {
        const bot_entry_t *b = &reg->bots[i];
        int w;
        if (i > 0) {
            if (n + 1 >= cap) {
                return -1;
            }
            out[n++] = ',';
        }
        w = snprintf(out + n, cap - n, "{\"id\":");
        if (w < 0 || (size_t)w >= cap - n) {
            return -1;
        }
        n += (size_t)w;
        if (!put_json_str(out, cap, &n, b->id)) {
            return -1;
        }
        w = snprintf(out + n, cap - n, ",\"name\":");
        if (w < 0 || (size_t)w >= cap - n) {
            return -1;
        }
        n += (size_t)w;
        if (!put_json_str(out, cap, &n, b->name)) {
            return -1;
        }
        w = snprintf(out + n, cap - n, ",\"aliases\":[");
        if (w < 0 || (size_t)w >= cap - n) {
            return -1;
        }
        n += (size_t)w;
        for (int a = 0; a < b->alias_count; a++) {
            if (a > 0) {
                if (n + 1 >= cap) {
                    return -1;
                }
                out[n++] = ',';
            }
            if (!put_json_str(out, cap, &n, b->aliases[a])) {
                return -1;
            }
        }
        w = snprintf(out + n, cap - n, "],\"persona\":");
        if (w < 0 || (size_t)w >= cap - n) {
            return -1;
        }
        n += (size_t)w;
        if (!put_json_str(out, cap, &n, b->persona)) {
            return -1;
        }
        w = snprintf(out + n, cap - n, ",\"snapshot\":{\"text\":");
        if (w < 0 || (size_t)w >= cap - n) {
            return -1;
        }
        n += (size_t)w;
        if (!put_json_str(out, cap, &n, b->snapshot)) {
            return -1;
        }
        w = snprintf(out + n, cap - n, ",\"updated_epoch\":%lld},\"avatar_sha256\":", (long long)b->updated_epoch);
        if (w < 0 || (size_t)w >= cap - n) {
            return -1;
        }
        n += (size_t)w;
        if (!put_json_str(out, cap, &n, b->avatar_sha256)) {
            return -1;
        }
        w = snprintf(out + n, cap - n, ",\"has_avatar\":%s}", b->has_avatar ? "true" : "false");
        if (w < 0 || (size_t)w >= cap - n) {
            return -1;
        }
        n += (size_t)w;
    }
    if (n + 2 >= cap) {
        return -1;
    }
    out[n++] = ']';
    out[n++] = '}';
    out[n] = '\0';
    return (int)n;
}

bool bot_registry_update_status(bot_registry_t *reg, const char *id, const char *text, int64_t updated_epoch)
{
    int index;
    if (reg == NULL || text == NULL) {
        return false;
    }
    index = bot_registry_find(reg, id);
    if (index <= 0) {
        return false;
    }
    if (!copy_fit(reg->bots[index].snapshot, BOT_SNAPSHOT_MAX, text)) {
        return false;
    }
    reg->bots[index].updated_epoch = updated_epoch;
    return true;
}

bool bot_registry_set_avatar_sha(bot_registry_t *reg, const char *id, const char *sha_hex, bool has_avatar)
{
    int index = bot_registry_find(reg, id);
    if (index <= 0) {
        return false;
    }
    if (sha_hex == NULL) {
        sha_hex = "";
    }
    if (!copy_fit(reg->bots[index].avatar_sha256, BOT_SHA_HEX, sha_hex)) {
        return false;
    }
    reg->bots[index].has_avatar = has_avatar;
    return true;
}

void bot_picker_init(bot_picker_t *picker)
{
    if (picker == NULL) {
        return;
    }
    memset(picker, 0, sizeof(*picker));
}

bool bot_picker_open_at(bot_picker_t *picker, int count, int selected, int64_t now_ms)
{
    if (picker == NULL || count < 1) {
        return false;
    }
    picker->open = true;
    picker->highlight = selected;
    if (picker->highlight < 0 || picker->highlight >= count) {
        picker->highlight = 0;
    }
    picker->idle_ms = now_ms;
    return true;
}

bool bot_picker_open(bot_picker_t *picker, const bot_registry_t *reg, int64_t now_ms)
{
    if (reg == NULL) {
        return false;
    }
    return bot_picker_open_at(picker, reg->count, reg->selected, now_ms);
}

void bot_picker_close(bot_picker_t *picker)
{
    if (picker != NULL) {
        picker->open = false;
    }
}

bool bot_picker_is_open(const bot_picker_t *picker)
{
    return picker != NULL && picker->open;
}

void bot_picker_note(bot_picker_t *picker, int64_t now_ms)
{
    if (picker != NULL && picker->open) {
        picker->idle_ms = now_ms;
    }
}

bool bot_picker_tick(bot_picker_t *picker, int64_t now_ms)
{
    if (picker == NULL || !picker->open) {
        return false;
    }
    if (now_ms - picker->idle_ms >= BOT_PICKER_IDLE_MS) {
        picker->open = false;
        return true;
    }
    return false;
}

void bot_picker_rotate_n(bot_picker_t *picker, int count, int delta, int64_t now_ms)
{
    if (picker == NULL || !picker->open || delta == 0 || count < 1) {
        return;
    }
    picker->highlight = (picker->highlight + delta) % count;
    if (picker->highlight < 0) {
        picker->highlight += count;
    }
    picker->idle_ms = now_ms;
}

void bot_picker_rotate(bot_picker_t *picker, const bot_registry_t *reg, int delta, int64_t now_ms)
{
    if (reg == NULL) {
        return;
    }
    bot_picker_rotate_n(picker, reg->count, delta, now_ms);
}

void bot_face_seen_init(bot_face_seen_t *seen)
{
    if (seen == NULL) {
        return;
    }
    seen->mode = -1;
    seen->sel = -1;
    seen->highlight = -1;
    seen->count = -1;
    seen->voice = -1;
    seen->primed = false;
}

int bot_face_seen_update(bot_face_seen_t *seen, int mode, int sel, int highlight, int count, int voice,
                         bool pixels_dirty)
{
    int paint = BOT_PAINT_NONE;
    if (seen == NULL) {
        return BOT_PAINT_NONE;
    }
    if (!seen->primed || seen->mode != mode) {
        if (mode == BOT_FACE_GROKY) {
            paint |= BOT_PAINT_HIDE;
        } else if (mode == BOT_FACE_PICKER) {
            paint |= BOT_PAINT_RING | BOT_PAINT_HIDE;
        } else {
            paint |= BOT_PAINT_FACE;
        }
    } else if (mode == BOT_FACE_PICKER &&
               (seen->highlight != highlight || seen->count != count || pixels_dirty)) {
        paint |= BOT_PAINT_RING;
    } else if (mode == BOT_FACE_BOT && (seen->sel != sel || seen->voice != voice || pixels_dirty)) {
        paint |= BOT_PAINT_FACE;
    }
    seen->mode = mode;
    seen->sel = sel;
    seen->highlight = highlight;
    seen->count = count;
    seen->voice = voice;
    seen->primed = true;
    return paint;
}

bool bot_picker_press(bot_picker_t *picker, bot_registry_t *reg, int64_t now_ms)
{
    if (picker == NULL || reg == NULL || !picker->open) {
        return false;
    }
    if (!bot_registry_select_index(reg, picker->highlight, now_ms)) {
        return false;
    }
    picker->open = false;
    return true;
}

bool bot_picker_tap_index(bot_picker_t *picker, bot_registry_t *reg, int index, int64_t now_ms)
{
    if (picker == NULL || !picker->open) {
        return false;
    }
    picker->highlight = index;
    return bot_picker_press(picker, reg, now_ms);
}

bool bot_picker_in_top_band(int y0)
{
    return y0 >= 0 && y0 <= GROKY_PX(60);
}

bool bot_picker_top_swipe(int y0, int dx, int dy)
{
    int swipe = GROKY_PX(80);
    if (!bot_picker_in_top_band(y0)) {
        return false;
    }
    if (dy < swipe) {
        return false;
    }
    if (dy < (dx < 0 ? -dx : dx)) {
        return false;
    }
    return true;
}

bool bot_picker_close_swipe(int dx, int dy)
{
    int swipe = GROKY_PX(80);
    if (dy > -swipe) {
        return false;
    }
    if (-dy < (dx < 0 ? -dx : dx)) {
        return false;
    }
    return true;
}

void bot_picker_slot(int count, int index, int panel_px, int *x, int *y)
{
    int cx = panel_px / 2;
    int cy = panel_px / 2;
    int radius = panel_px / 2 - panel_px / 8;
    double ang;
    if (count < 1) {
        count = 1;
    }
    ang = -1.57079632679 + (6.28318530718 * (double)index) / (double)count;
    if (x != NULL) {
        *x = cx + (int)(radius * cos(ang) + (radius * cos(ang) >= 0 ? 0.5 : -0.5));
    }
    if (y != NULL) {
        *y = cy + (int)(radius * sin(ang) + (radius * sin(ang) >= 0 ? 0.5 : -0.5));
    }
}

int bot_picker_hit(int count, int x, int y, int panel_px)
{
    int best = -1;
    int best_d = 0;
    int hit_r = panel_px / 10;
    if (hit_r < GROKY_PX(36)) {
        hit_r = GROKY_PX(36);
    }
    for (int i = 0; i < count; i++) {
        int sx, sy, dx, dy, d;
        bot_picker_slot(count, i, panel_px, &sx, &sy);
        dx = x - sx;
        dy = y - sy;
        d = dx * dx + dy * dy;
        if (d <= hit_r * hit_r && (best < 0 || d < best_d)) {
            best = i;
            best_d = d;
        }
    }
    return best;
}
