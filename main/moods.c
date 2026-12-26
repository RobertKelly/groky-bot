#include "moods.h"

static bool s_asleep;

bool moods_asleep(void)
{
    return s_asleep;
}

void moods_set_asleep(bool asleep)
{
    s_asleep = asleep;
}
