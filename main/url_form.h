#pragma once

#include <stdbool.h>
#include <stddef.h>

/* application/x-www-form-urlencoded helpers for the SoftAP setup page.
 * Pure C, host tested. */

/* In place: '+' is a space, %XX is a byte. A broken escape is kept as is. */
void url_form_decode(char *text);
/* Copy and decode the value of key from body (a=1&b=2). The key must
 * match a whole field name. out is always terminated; a long value is cut
 * at out_len - 1 bytes before decoding. Returns false when the key is
 * missing (out is then ""). */
bool url_form_value(const char *body, const char *key, char *out, size_t out_len);
/* Escape & < > " ' for HTML text and attribute values. */
void url_form_html_escape(const char *in, char *out, size_t out_len);
