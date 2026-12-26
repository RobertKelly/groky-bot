/* Countdown arc visibility while a timer rings.
 * gcc -Wall -Werror -I main tests/test_timer_arc.c -o /tmp/test_timer_arc */
#include "timer_arc.h"

#include <stdio.h>
#include <string.h>

static int g_failed;

static void expect(const char *name, int cond)
{
    if (!cond) {
        fprintf(stderr, "FAIL %s\n", name);
        g_failed++;
    } else {
        printf("ok %s\n", name);
    }
}

int main(void)
{
    expect("running timer shows its arc", timer_arc_visible(true, 20, false));
    expect("ringing (fired) timer hides its arc", !timer_arc_visible(true, 20, true));
    expect("off slot hides its arc", !timer_arc_visible(false, 20, false));
    expect("off fired slot hides its arc", !timer_arc_visible(false, 20, true));
    expect("zero length hides its arc", !timer_arc_visible(true, 0, false));
    expect("negative length hides its arc", !timer_arc_visible(true, -1, false));

    if (g_failed) {
        fprintf(stderr, "%d failed\n", g_failed);
        return 1;
    }
    printf("timer_arc tests passed\n");
    return 0;
}
