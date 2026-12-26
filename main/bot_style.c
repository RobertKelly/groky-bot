#include "bot_style.h"

#include <stddef.h>
#include <string.h>

#include "face_gesture.h"

typedef struct {
    const char *name;
    uint32_t rgb;
} named_rgb_t;

/* Bot colour names that are not face colour names map onto the nearest
 * face swatch so Groky's body can show them. */
static const named_rgb_t k_alias[] = {
    {"amber", 0xF19D38},  /* yellow */
    {"purple", 0x885CF5}, /* violet */
    {"pink", 0xEB4699},   /* magenta */
};

static char lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static bool name_eq(const char *a, const char *b)
{
    while (*a != '\0' && *b != '\0') {
        if (lower(*a) != lower(*b)) {
            return false;
        }
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    c = lower(c);
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    return -1;
}

bool bot_style_parse_color(const char *s, uint32_t *rgb)
{
    if (s == NULL || rgb == NULL) {
        return false;
    }
    const char *hex = s[0] == '#' ? s + 1 : s;
    if (strlen(hex) == 6) {
        uint32_t v = 0;
        bool ok = true;
        for (int i = 0; i < 6; i++) {
            int d = hex_digit(hex[i]);
            if (d < 0) {
                ok = false;
                break;
            }
            v = (v << 4) | (uint32_t)d;
        }
        if (ok) {
            *rgb = v;
            return true;
        }
    }
    for (int i = 0; i < FACE_COLOR_COUNT; i++) {
        if (name_eq(s, face_color_name(i))) {
            *rgb = face_color_rgb(i);
            return true;
        }
    }
    for (size_t i = 0; i < sizeof(k_alias) / sizeof(k_alias[0]); i++) {
        if (name_eq(s, k_alias[i].name)) {
            *rgb = k_alias[i].rgb;
            return true;
        }
    }
    return false;
}

const char *bot_style_face_color(uint32_t rgb)
{
    int best = FACE_COLOR_COUNT - 1;
    long best_d = -1;
    int r = (int)((rgb >> 16) & 0xFF);
    int g = (int)((rgb >> 8) & 0xFF);
    int b = (int)(rgb & 0xFF);
    for (int i = 0; i < FACE_COLOR_COUNT; i++) {
        uint32_t c = face_color_rgb(i);
        long dr = r - (int)((c >> 16) & 0xFF);
        long dg = g - (int)((c >> 8) & 0xFF);
        long db = b - (int)(c & 0xFF);
        /* Weighted a little toward green, as the eye is. */
        long d = 2 * dr * dr + 4 * dg * dg + 3 * db * db;
        if (best_d < 0 || d < best_d) {
            best_d = d;
            best = i;
        }
    }
    return face_color_name(best);
}

int bot_style_shape(const char *s)
{
    if (s == NULL || s[0] == '\0') {
        return -1;
    }
    for (int i = 0; i < face_shape_canon_count(); i++) {
        if (name_eq(s, face_shape_name(i))) {
            return i;
        }
    }
    return -1;
}

void bot_pulse_init(bot_pulse_t *p)
{
    memset(p, 0, sizeof(*p));
    p->shape = -1;
}

void bot_pulse_begin(bot_pulse_t *p, uint32_t rgb, int shape, int64_t now_ms)
{
    p->phase = BOT_PULSE_ARMED;
    p->since_ms = now_ms;
    p->rgb = rgb;
    p->shape = shape;
    p->seen_busy = false;
}

bot_pulse_act_t bot_pulse_step(bot_pulse_t *p, int phase, int64_t now_ms)
{
    if (p->phase == BOT_PULSE_OFF) {
        return BOT_PULSE_KEEP;
    }
    if (now_ms - p->since_ms >= BOT_PULSE_MAX_MS) {
        p->phase = BOT_PULSE_OFF;
        return BOT_PULSE_RESTORE;
    }
    if (p->phase == BOT_PULSE_ARMED) {
        if (phase == 3) {
            p->phase = BOT_PULSE_SPEAKING;
            return BOT_PULSE_KEEP;
        }
        if (phase == 2) {
            p->seen_busy = true;
        } else if (p->seen_busy && phase == 0) {
            /* Thinking was cancelled (tap-to-stop) before any speech. */
            p->phase = BOT_PULSE_OFF;
            return BOT_PULSE_RESTORE;
        }
        if (now_ms - p->since_ms >= BOT_PULSE_START_MS) {
            p->phase = BOT_PULSE_OFF;
            return BOT_PULSE_RESTORE;
        }
        return BOT_PULSE_KEEP;
    }
    /* Speaking: the reply ends when Groky is idle or listening again. */
    if (phase == 0 || phase == 1) {
        p->phase = BOT_PULSE_OFF;
        return BOT_PULSE_RESTORE;
    }
    return BOT_PULSE_KEEP;
}

bot_pulse_act_t bot_pulse_cancel(bot_pulse_t *p)
{
    if (p->phase == BOT_PULSE_OFF) {
        return BOT_PULSE_KEEP;
    }
    p->phase = BOT_PULSE_OFF;
    return BOT_PULSE_RESTORE;
}

bool bot_pulse_active(const bot_pulse_t *p)
{
    return p->phase != BOT_PULSE_OFF;
}
