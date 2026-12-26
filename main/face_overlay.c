#include "face_overlay.h"

#include <string.h>

bool face_overlay_allowed(const char *type)
{
    if (type == NULL) {
        return false;
    }
    return strcmp(type, "card") != 0 && strcmp(type, "dial") != 0 &&
           strcmp(type, "notify") != 0 && strcmp(type, "caption") != 0;
}

bool face_idle_clock_enabled(void)
{
    /* The idle clock drew HH:MM, weather and calendar text. No words, ever. */
    return false;
}
