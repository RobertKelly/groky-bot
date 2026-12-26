#include "face_overlay.h"

#include <stdio.h>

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
    expect("a card is not drawn", !face_overlay_allowed("card"));
    expect("a dial is not drawn", !face_overlay_allowed("dial"));
    expect("a notification is not drawn", !face_overlay_allowed("notify"));
    expect("a caption is not drawn", !face_overlay_allowed("caption"));
    expect("a missing type is not drawn", !face_overlay_allowed(NULL));
    expect("clear still applies", face_overlay_allowed("clear"));
    expect("idle still applies", face_overlay_allowed("idle"));
    expect("timer arcs carry no words and still apply", face_overlay_allowed("timer"));
    expect("a card prefix is not a card", face_overlay_allowed("cardx"));
    expect("the idle clock never draws text", !face_idle_clock_enabled());
    if (g_failed) {
        return 1;
    }
    printf("face overlay checks passed\n");
    return 0;
}
