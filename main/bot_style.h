#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Named-bot identity: the colour and shape a bot's reply or notification
 * carries. Pure C, host tested. No words: a bot is told apart on the face
 * only by colour, shape and the rim. */

/* "#RRGGBB", "RRGGBB" or a swatch name (blue, cyan, green, amber, purple,
 * pink, red, white and the face colours: brown, orange, yellow, violet,
 * magenta). Case-insensitive. False for anything else. */
bool bot_style_parse_color(const char *s, uint32_t *rgb);
/* The face swatch name (face_gesture.c) nearest to rgb. */
const char *bot_style_face_color(uint32_t rgb);
/* Canonical shape index (face_gesture.c face_shape_name) or -1. */
int bot_style_shape(const char *s);

/* A bot's look lasts for its reply. Started when a speak / answer with a
 * colour or shape arrives; ends when that reply is over (idle again after
 * speaking), is cancelled, or never starts speaking within
 * BOT_PULSE_START_MS. Phases are voice_phase_t (0 idle .. 3 speaking). */
#define BOT_PULSE_START_MS 20000
#define BOT_PULSE_MAX_MS 180000

typedef enum {
    BOT_PULSE_OFF = 0,
    BOT_PULSE_ARMED,   /* look applied, reply not started yet */
    BOT_PULSE_SPEAKING,
} bot_pulse_phase_t;

typedef struct {
    bot_pulse_phase_t phase;
    int64_t since_ms;
    uint32_t rgb;
    int shape; /* -1 keeps the user's shape */
    bool seen_busy; /* thinking was seen while armed */
} bot_pulse_t;

typedef enum {
    BOT_PULSE_KEEP = 0,
    BOT_PULSE_RESTORE, /* put the user's saved colour and shape back */
} bot_pulse_act_t;

void bot_pulse_init(bot_pulse_t *p);
void bot_pulse_begin(bot_pulse_t *p, uint32_t rgb, int shape, int64_t now_ms);
/* Once per face tick with the voice phase. */
bot_pulse_act_t bot_pulse_step(bot_pulse_t *p, int phase, int64_t now_ms);
/* Tap-to-stop or any cancel: restore now if a look is on. */
bot_pulse_act_t bot_pulse_cancel(bot_pulse_t *p);
bool bot_pulse_active(const bot_pulse_t *p);
