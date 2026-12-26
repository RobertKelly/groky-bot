#include "rim_clock.h"

#include <math.h>

int rim_clock_hour_deg10(int hour, int minute)
{
    int h = ((hour % 12) + 12) % 12;
    int m = ((minute % 60) + 60) % 60;
    /* 3600 tenths over 720 minutes: 5 tenths a minute. */
    return (h * 60 + m) * 5;
}

int rim_clock_minute_deg10(int minute, int second)
{
    int m = ((minute % 60) + 60) % 60;
    int s = ((second % 60) + 60) % 60;
    /* 3600 tenths over 3600 seconds. */
    return m * 60 + s;
}

int rim_clock_lv_deg(int clock_deg10)
{
    int deg = (clock_deg10 + 5) / 10;
    return ((deg + 270) % 360 + 360) % 360;
}

void rim_clock_point(int clock_deg10, int radius, int *x, int *y)
{
    double rad = (double)clock_deg10 * 3.14159265358979323846 / 1800.0;
    *x = RIM_CENTER + (int)lround(sin(rad) * radius);
    *y = RIM_CENTER - (int)lround(cos(rad) * radius);
}

rim_clock_mode_t rim_clock_mode(bool enabled, bool synced, bool idle, bool dimmed)
{
    if (!enabled || !synced || !idle) {
        return RIM_CLOCK_HIDDEN;
    }
    return dimmed ? RIM_CLOCK_DIM : RIM_CLOCK_FULL;
}

int rim_clock_opa(rim_clock_mode_t mode)
{
    switch (mode) {
    case RIM_CLOCK_FULL:
        return 200;
    case RIM_CLOCK_DIM:
        return 110;
    default:
        return 0;
    }
}

void rim_clock_split(long long seconds, int *hour, int *minute, int *second)
{
    long long t = ((seconds % 86400) + 86400) % 86400;
    *hour = (int)(t / 3600);
    *minute = (int)((t / 60) % 60);
    *second = (int)(t % 60);
}
