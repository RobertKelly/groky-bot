/*
 * ml_dns_name: see ml_dns_name.h. Pure C, no ESP-IDF.
 */
#include "ml_dns_name.h"

#include <string.h>

static bool ldh(char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
}

bool ml_dns_name_normalize(const char *in, char *out, size_t cap) {
    if (!out || cap == 0) return false;
    out[0] = '\0';
    if (!in) return false;
    size_t n = strnlen(in, ML_DNS_NAME_MAX + 1);
    if (n > 0 && in[n - 1] == '.') n--;          /* the FQDN's root dot */
    if (n == 0 || n > ML_DNS_NAME_MAX - 1 || n >= cap) return false;

    size_t label = 0;       /* length of the current label */
    size_t labels = 0;
    bool last_numeric = true;
    for (size_t i = 0; i < n; i++) {
        char c = in[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (c == '.') {
            if (label == 0 || out[i - 1] == '-') goto bad;  /* empty label, or ends in '-' */
            labels++;
            label = 0;
            last_numeric = true;
        } else {
            if (!ldh(c)) goto bad;
            if (label == 0 && c == '-') goto bad;           /* starts with '-' */
            if (++label > 63) goto bad;
            if (c < '0' || c > '9') last_numeric = false;
        }
        out[i] = c;
    }
    if (label == 0 || out[n - 1] == '-') goto bad;
    labels++;
    /* A name, not an address: at least one dot, and the top label is not
     * all digits (so "100.64.0.1" is refused). */
    if (labels < 2 || last_numeric) goto bad;
    out[n] = '\0';
    return true;
bad:
    out[0] = '\0';
    return false;
}
