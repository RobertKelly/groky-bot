#include "handoff_pace.h"

#include <string.h>

bool handoff_http_reuse(const char *open_url, const char *want_url)
{
    if (open_url == NULL || want_url == NULL || open_url[0] == '\0' || want_url[0] == '\0') {
        return false;
    }
    return strcmp(open_url, want_url) == 0;
}

int64_t handoff_elapsed_ms(int64_t start_us, int64_t now_us)
{
    if (start_us <= 0 || now_us < start_us) {
        return 0;
    }
    return (now_us - start_us) / 1000;
}
