/* Named-bot identity: colour / shape parsing and the reply look
 * lifecycle (apply, restore on idle, cancel and timeout).
 * gcc -Wall -Werror -Wextra -I main tests/test_bot_style.c main/bot_style.c main/face_gesture.c */
#include "bot_style.h"
#include "face_gesture.h"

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

static void test_colors(void)
{
    uint32_t rgb = 0;
    expect("hex with #", bot_style_parse_color("#3C82F6", &rgb) && rgb == 0x3C82F6);
    expect("hex without # and lower case", bot_style_parse_color("ff8800", &rgb) && rgb == 0xFF8800);
    expect("face swatch names", bot_style_parse_color("cyan", &rgb) && rgb == face_color_rgb(face_color_index("cyan")));
    expect("color aliases", bot_style_parse_color("Amber", &rgb) && rgb == 0xF19D38 &&
                                bot_style_parse_color("purple", &rgb) && rgb == 0x885CF5 &&
                                bot_style_parse_color("PINK", &rgb) && rgb == 0xEB4699);
    expect("all named swatches parse", bot_style_parse_color("blue", &rgb) && bot_style_parse_color("green", &rgb) &&
                                           bot_style_parse_color("red", &rgb) && bot_style_parse_color("white", &rgb));
    rgb = 7;
    expect("junk is refused and leaves rgb", !bot_style_parse_color("#12345", &rgb) &&
                                                 !bot_style_parse_color("#GG0000", &rgb) &&
                                                 !bot_style_parse_color("chartreuse", &rgb) &&
                                                 !bot_style_parse_color(NULL, &rgb) && rgb == 7);
    expect("nearest face colour", strcmp(bot_style_face_color(0x3A80F0), "blue") == 0 &&
                                      strcmp(bot_style_face_color(0xFFFFFF), "white") == 0 &&
                                      strcmp(bot_style_face_color(0xF19D38), "yellow") == 0);
    expect("shapes are the canonical names", bot_style_shape("squircle") == face_shape_index("squircle") &&
                                                 bot_style_shape("Pebble") == face_shape_index("pebble") &&
                                                 bot_style_shape("hexagon") == -1 && bot_style_shape(NULL) == -1);
    expect("the site shapes match by name too", bot_style_shape("Star") == face_shape_index("star") &&
                                                    bot_style_shape("HEX") == face_shape_index("hex") &&
                                                    bot_style_shape("bean") == 8 && bot_style_shape("star") == 24);
}

static void test_pulse(void)
{
    bot_pulse_t p;
    bot_pulse_init(&p);
    expect("idle pulse keeps", !bot_pulse_active(&p) && bot_pulse_step(&p, 0, 0) == BOT_PULSE_KEEP);
    bot_pulse_begin(&p, 0x3C82F6, 2, 1000);
    expect("armed while the reply has not started", bot_pulse_step(&p, 0, 1500) == BOT_PULSE_KEEP && bot_pulse_active(&p));
    expect("speaking keeps the look", bot_pulse_step(&p, 3, 2000) == BOT_PULSE_KEEP && p.phase == BOT_PULSE_SPEAKING);
    expect("reply over: restore", bot_pulse_step(&p, 0, 9000) == BOT_PULSE_RESTORE && !bot_pulse_active(&p));
    expect("restore once", bot_pulse_step(&p, 0, 9100) == BOT_PULSE_KEEP);

    bot_pulse_begin(&p, 0x3C82F6, -1, 0);
    expect("never speaks: restore after the start window",
           bot_pulse_step(&p, 0, BOT_PULSE_START_MS - 1) == BOT_PULSE_KEEP &&
               bot_pulse_step(&p, 0, BOT_PULSE_START_MS) == BOT_PULSE_RESTORE);

    bot_pulse_begin(&p, 0x3C82F6, -1, 0);
    bot_pulse_step(&p, 2, 100);
    expect("thinking cancelled by a tap: restore", bot_pulse_step(&p, 0, 200) == BOT_PULSE_RESTORE);

    bot_pulse_begin(&p, 0x3C82F6, -1, 0);
    bot_pulse_step(&p, 3, 100);
    expect("tap-to-stop cancel restores", bot_pulse_cancel(&p) == BOT_PULSE_RESTORE && bot_pulse_cancel(&p) == BOT_PULSE_KEEP);

    bot_pulse_begin(&p, 0x3C82F6, -1, 0);
    bot_pulse_step(&p, 3, 100);
    expect("a stuck reply is capped", bot_pulse_step(&p, 3, BOT_PULSE_MAX_MS) == BOT_PULSE_RESTORE);
}

int main(void)
{
    test_colors();
    test_pulse();
    if (g_failed) {
        fprintf(stderr, "%d failed\n", g_failed);
        return 1;
    }
    printf("bot style ok\n");
    return 0;
}
