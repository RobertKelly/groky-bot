#include "url_form.h"

#include <string.h>

static int hex_nibble(char c)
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

void url_form_decode(char *text)
{
    char *write = text;
    if (text == NULL) {
        return;
    }
    for (char *read = text; *read != '\0'; read++) {
        if (*read == '+') {
            *write++ = ' ';
        } else if (*read == '%' && hex_nibble(read[1]) >= 0 && hex_nibble(read[2]) >= 0) {
            *write++ = (char)((hex_nibble(read[1]) << 4) | hex_nibble(read[2]));
            read += 2;
        } else {
            *write++ = *read;
        }
    }
    *write = '\0';
}

bool url_form_value(const char *body, const char *key, char *out, size_t out_len)
{
    if (out == NULL || out_len == 0) {
        return false;
    }
    out[0] = '\0';
    if (body == NULL || key == NULL || key[0] == '\0') {
        return false;
    }
    size_t key_len = strlen(key);
    const char *cursor = body;
    while (*cursor != '\0') {
        if (strncmp(cursor, key, key_len) == 0 && cursor[key_len] == '=') {
            cursor += key_len + 1;
            size_t n = 0;
            while (*cursor != '\0' && *cursor != '&' && n + 1 < out_len) {
                out[n++] = *cursor++;
            }
            out[n] = '\0';
            url_form_decode(out);
            return true;
        }
        cursor = strchr(cursor, '&');
        if (cursor == NULL) {
            break;
        }
        cursor++;
    }
    return false;
}

void url_form_html_escape(const char *in, char *out, size_t out_len)
{
    size_t used = 0;
    if (out == NULL || out_len == 0) {
        return;
    }
    if (in == NULL) {
        out[0] = '\0';
        return;
    }
    for (; *in != '\0'; in++) {
        const char *rep = NULL;
        switch (*in) {
        case '&':
            rep = "&amp;";
            break;
        case '<':
            rep = "&lt;";
            break;
        case '>':
            rep = "&gt;";
            break;
        case '"':
            rep = "&quot;";
            break;
        case '\'':
            rep = "&#39;";
            break;
        default:
            break;
        }
        size_t n = rep != NULL ? strlen(rep) : 1;
        if (used + n + 1 > out_len) {
            break;
        }
        if (rep != NULL) {
            memcpy(out + used, rep, n);
        } else {
            out[used] = *in;
        }
        used += n;
    }
    out[used] = '\0';
}
