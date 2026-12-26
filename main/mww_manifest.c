#include "mww_manifest.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *p;
    const char *end;
} json_t;

static void skip_ws(json_t *j)
{
    while (j->p < j->end && isspace((unsigned char)*j->p)) {
        j->p++;
    }
}

static bool peek(json_t *j, char c)
{
    skip_ws(j);
    return j->p < j->end && *j->p == c;
}

static bool take(json_t *j, char c)
{
    if (!peek(j, c)) {
        return false;
    }
    j->p++;
    return true;
}

static bool parse_string(json_t *j, char *out, size_t out_sz)
{
    size_t n = 0;
    if (!take(j, '"')) {
        return false;
    }
    while (j->p < j->end) {
        unsigned char c = (unsigned char)*j->p++;
        if (c == '"') {
            if (out != NULL) {
                if (n >= out_sz) {
                    return false;
                }
                out[n] = '\0';
            }
            return true;
        }
        if (c == '\\') {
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
            default:
                return false;
            }
        } else if (c < 0x20) {
            return false;
        }
        if (out != NULL) {
            if (n + 1 >= out_sz) {
                return false;
            }
            out[n++] = (char)c;
        }
    }
    return false;
}

static bool parse_number(json_t *j, double *out)
{
    char buf[64];
    size_t n = 0;
    skip_ws(j);
    if (j->p >= j->end) {
        return false;
    }
    if (*j->p == '-') {
        buf[n++] = *j->p++;
    }
    if (j->p >= j->end || !isdigit((unsigned char)*j->p)) {
        return false;
    }
    if (*j->p == '0') {
        buf[n++] = *j->p++;
    } else {
        while (j->p < j->end && isdigit((unsigned char)*j->p)) {
            if (n + 1 >= sizeof(buf)) {
                return false;
            }
            buf[n++] = *j->p++;
        }
    }
    if (j->p < j->end && *j->p == '.') {
        if (n + 1 >= sizeof(buf)) {
            return false;
        }
        buf[n++] = *j->p++;
        if (j->p >= j->end || !isdigit((unsigned char)*j->p)) {
            return false;
        }
        while (j->p < j->end && isdigit((unsigned char)*j->p)) {
            if (n + 1 >= sizeof(buf)) {
                return false;
            }
            buf[n++] = *j->p++;
        }
    }
    if (j->p < j->end && (*j->p == 'e' || *j->p == 'E')) {
        if (n + 1 >= sizeof(buf)) {
            return false;
        }
        buf[n++] = *j->p++;
        if (j->p < j->end && (*j->p == '+' || *j->p == '-')) {
            if (n + 1 >= sizeof(buf)) {
                return false;
            }
            buf[n++] = *j->p++;
        }
        if (j->p >= j->end || !isdigit((unsigned char)*j->p)) {
            return false;
        }
        while (j->p < j->end && isdigit((unsigned char)*j->p)) {
            if (n + 1 >= sizeof(buf)) {
                return false;
            }
            buf[n++] = *j->p++;
        }
    }
    buf[n] = '\0';
    if (out != NULL) {
        char *stop = NULL;
        *out = strtod(buf, &stop);
        if (stop == buf) {
            return false;
        }
    }
    return true;
}

static bool skip_value(json_t *j);

static bool skip_array(json_t *j)
{
    if (!take(j, '[')) {
        return false;
    }
    if (peek(j, ']')) {
        j->p++;
        return true;
    }
    for (;;) {
        if (!skip_value(j)) {
            return false;
        }
        if (take(j, ']')) {
            return true;
        }
        if (!take(j, ',')) {
            return false;
        }
    }
}

static bool skip_object(json_t *j)
{
    if (!take(j, '{')) {
        return false;
    }
    if (peek(j, '}')) {
        j->p++;
        return true;
    }
    for (;;) {
        if (!parse_string(j, NULL, 0) || !take(j, ':') || !skip_value(j)) {
            return false;
        }
        if (take(j, '}')) {
            return true;
        }
        if (!take(j, ',')) {
            return false;
        }
    }
}

static bool skip_value(json_t *j)
{
    skip_ws(j);
    if (j->p >= j->end) {
        return false;
    }
    if (*j->p == '"') {
        return parse_string(j, NULL, 0);
    }
    if (*j->p == '{') {
        return skip_object(j);
    }
    if (*j->p == '[') {
        return skip_array(j);
    }
    if (*j->p == '-' || isdigit((unsigned char)*j->p)) {
        return parse_number(j, NULL);
    }
    if ((size_t)(j->end - j->p) >= 4 && strncmp(j->p, "true", 4) == 0) {
        j->p += 4;
        return true;
    }
    if ((size_t)(j->end - j->p) >= 5 && strncmp(j->p, "false", 5) == 0) {
        j->p += 5;
        return true;
    }
    if ((size_t)(j->end - j->p) >= 4 && strncmp(j->p, "null", 4) == 0) {
        j->p += 4;
        return true;
    }
    return false;
}

static bool parse_micro(json_t *j, mww_manifest_t *out, unsigned *seen)
{
    if (!take(j, '{')) {
        return false;
    }
    if (peek(j, '}')) {
        return false;
    }
    for (;;) {
        char key[40];
        if (!parse_string(j, key, sizeof(key)) || !take(j, ':')) {
            return false;
        }
        if (strcmp(key, "probability_cutoff") == 0) {
            double v = 0;
            if (!parse_number(j, &v) || v <= 0.0 || v > 1.0) {
                return false;
            }
            out->probability_cutoff_milli = (int)lround(v * 1000.0);
            if (out->probability_cutoff_milli < 1 || out->probability_cutoff_milli > 1000) {
                return false;
            }
            *seen |= 1u;
        } else if (strcmp(key, "sliding_window_size") == 0) {
            double v = 0;
            if (!parse_number(j, &v) || v != floor(v) || v < 1.0 || v > 16.0) {
                return false;
            }
            out->sliding_window_size = (int)v;
            *seen |= 2u;
        } else if (strcmp(key, "tensor_arena_size") == 0) {
            double v = 0;
            if (!parse_number(j, &v) || v != floor(v) || v < (double)MWW_MANIFEST_ARENA_MIN ||
                v > (double)MWW_MANIFEST_ARENA_MAX) {
                return false;
            }
            out->tensor_arena_size = (int)v;
            *seen |= 4u;
        } else if (strcmp(key, "feature_step_size") == 0) {
            double v = 0;
            if (!parse_number(j, &v) || v != floor(v) || (int)v != 10) {
                return false;
            }
            out->feature_step_size = (int)v;
            *seen |= 8u;
        } else if (!skip_value(j)) {
            return false;
        }
        if (take(j, '}')) {
            return true;
        }
        if (!take(j, ',')) {
            return false;
        }
    }
}

static const char *basename_of(const char *path)
{
    const char *slash = strrchr(path, '/');
    const char *bslash = strrchr(path, '\\');
    const char *base = path;
    if (slash != NULL && slash + 1 > base) {
        base = slash + 1;
    }
    if (bslash != NULL && bslash + 1 > base) {
        base = bslash + 1;
    }
    return base;
}

bool mww_manifest_parse(const char *json, size_t len, mww_manifest_t *out)
{
    json_t j;
    unsigned seen = 0;
    unsigned micro_seen = 0;
    char type[16];

    if (json == NULL || out == NULL || len == 0) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    j.p = json;
    j.end = json + len;
    if (j.end > j.p && j.end[-1] == '\0') {
        j.end--;
    }
    if (!take(&j, '{') || peek(&j, '}')) {
        return false;
    }
    for (;;) {
        char key[40];
        if (!parse_string(&j, key, sizeof(key)) || !take(&j, ':')) {
            return false;
        }
        if (strcmp(key, "type") == 0) {
            if (!parse_string(&j, type, sizeof(type)) || strcmp(type, "micro") != 0) {
                return false;
            }
            seen |= 1u;
        } else if (strcmp(key, "wake_word") == 0) {
            if (!parse_string(&j, out->wake_word, sizeof(out->wake_word)) || out->wake_word[0] == '\0') {
                return false;
            }
            seen |= 2u;
        } else if (strcmp(key, "model") == 0) {
            char model[96];
            const char *base;
            if (!parse_string(&j, model, sizeof(model))) {
                return false;
            }
            base = basename_of(model);
            if (base[0] == '\0' || strlen(base) >= sizeof(out->model_file)) {
                return false;
            }
            memcpy(out->model_file, base, strlen(base) + 1);
            seen |= 4u;
        } else if (strcmp(key, "version") == 0) {
            double v = 0;
            if (!parse_number(&j, &v) || v != floor(v) || (int)v != 2) {
                return false;
            }
            out->version = 2;
            seen |= 8u;
        } else if (strcmp(key, "micro") == 0) {
            if (!parse_micro(&j, out, &micro_seen)) {
                return false;
            }
            seen |= 16u;
        } else if (!skip_value(&j)) {
            return false;
        }
        if (take(&j, '}')) {
            break;
        }
        if (!take(&j, ',')) {
            return false;
        }
    }
    skip_ws(&j);
    if (j.p != j.end) {
        return false;
    }
    return seen == 31u && micro_seen == 15u;
}

bool mww_manifest_model_matches(const mww_manifest_t *m, const char *tflite_name)
{
    const char *base;
    size_t n;
    if (m == NULL || tflite_name == NULL) {
        return false;
    }
    base = basename_of(tflite_name);
    n = strlen(base);
    if (n < 8 || strcmp(base + n - 7, ".tflite") != 0) {
        return false;
    }
    return strcmp(m->model_file, base) == 0;
}
