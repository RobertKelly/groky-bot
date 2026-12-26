#include "voice_endpoint.h"

#include <string.h>

const char *voice_endpoint_pick(const char *stored, const char *fallback)
{
    return (stored != NULL && stored[0] != '\0') ? stored : fallback;
}

bool voice_endpoint_is_plain(const char *url)
{
    return url != NULL && strncmp(url, "ws://", 5) == 0;
}
