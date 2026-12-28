#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "groky_panel.h"

/* Touch gestures on the round face. Pure C, host tested.
 *
 *   one finger, right rim (x >= TG_RIGHT_EDGE_X), held 1.0 s  -> volume mode:
 *       drag up and down for 0..100, soft ticks per 5 % (rate limited), the
 *       rim arc fades 1.0 s after the finger lifts and the level is saved then
 *   two fingers anywhere, held 0.9 s                -> settings, with a rim
 *       fill cue while the fingers stay down
 *   one finger elsewhere, held 2.0 s                -> settings (fallback
 *       when the panel reports one point)
 *   tap                                             -> stop a ringing timer,
 *       a pending Grok Bot wait, a reply or a listening turn at once;
 *       otherwise wait 350 ms for a second tap
 *   double tap                                      -> mic mute / DND toggle
 *   stroke of TG_SWIPE_PX or more                   -> swipe (colour/shape)
 *
 * A right-edge hold never opens settings, and a two-finger hold never
 * becomes volume, a tap or a swipe. Pixel distances follow the panel. */

#define TG_SCREEN_PX GROKY_PANEL_PX
#define TG_RIGHT_EDGE_X GROKY_PX(610)
#define TG_VOLUME_HOLD_MS 1000
#define TG_SETTINGS_HOLD_MS 900
#define TG_SETTINGS_CUE_MS 150   /* no fill for a second finger that only brushes */
#define TG_LONG_HOLD_MS 2000
#define TG_LONG_CUE_MS 600       /* one-finger fill starts here */
#define TG_DOUBLE_TAP_MS 350
#define TG_SLOP_PX GROKY_PX(24)            /* a hold that moves further is not a hold */
#define TG_MULTI_SLOP_PX GROKY_PX(72)      /* pinch or two-finger stroke cancels the hold */
#define TG_SWIPE_PX GROKY_PX(80)           /* same as FACE_SWIPE_PX */
#define TG_VOLUME_TRAVEL_PX GROKY_PX(400)  /* finger travel for the whole 0..100 range */
#define TG_VOLUME_STEP 5         /* one tick earcon per step */
#define TG_TICK_GAP_MS 90        /* at most ~11 ticks a second */
#define TG_VOLUME_SHOW_MS 1000   /* arc stays after release */
#define TG_VOLUME_FADE_MS 300    /* then fades out */

typedef enum {
    TG_MODE_NONE = 0,
    TG_MODE_PRESS,  /* one finger down, not decided */
    TG_MODE_VOLUME, /* right-edge hold reached */
    TG_MODE_MULTI,  /* two or more fingers */
    TG_MODE_SPENT,  /* decided (settings opened or hold cancelled); ignore until lift */
} tg_mode_t;

enum {
    TG_F_VOLUME_ENTER = 1u << 0,
    TG_F_VOLUME_SET = 1u << 1,
    TG_F_VOLUME_TICK = 1u << 2,
    TG_F_VOLUME_EXIT = 1u << 3, /* finger lifted: save, start the fade */
    TG_F_HOLD_CUE = 1u << 4,    /* hold_permille is the rim fill */
    TG_F_HOLD_CANCEL = 1u << 5, /* hide the rim fill */
    TG_F_SETTINGS = 1u << 6,    /* open settings now */
    TG_F_PRESS = 1u << 7,       /* finger went down */
    TG_F_TAP = 1u << 8,         /* release that is a tap (first or second) */
    TG_F_SINGLE = 1u << 9,      /* a tap with no second tap inside 350 ms */
    TG_F_DOUBLE = 1u << 10,     /* second tap whose press landed inside 350 ms */
    TG_F_SWIPE = 1u << 11,      /* dx, dy hold the stroke */
    TG_F_CONSUMED = 1u << 12,   /* volume or multi-touch owns this touch */
    TG_F_MULTI = 1u << 13,      /* a second finger arrived */
};

typedef struct {
    tg_mode_t mode;
    int64_t down_ms;
    int64_t multi_ms;
    int x0, y0, x, y;
    int max_points;
    bool right_edge;
    bool moved;
    int volume;
    int vol_y0;
    int vol_v0;
    int tick_step;
    int64_t tick_ms;
    int64_t release_ms; /* volume release, for the fade */
    bool wait_tap;
    bool second_armed;
    bool single_done;
    int64_t tap_ms;
    int tap_x, tap_y;
} touch_gesture_t;

typedef struct {
    unsigned flags;
    int volume;        /* with TG_F_VOLUME_* */
    int hold_permille; /* with TG_F_HOLD_CUE, 0..1000 */
    int dx, dy;        /* with TG_F_SWIPE */
    int x, y;          /* where it happened */
} tg_out_t;

void tg_init(touch_gesture_t *g, int volume);
/* Keep the start level in step with voice, settings and NVS. */
void tg_set_volume(touch_gesture_t *g, int volume);
bool tg_in_right_edge(int x, int y);
/* One poll. points is the controller's finger count (GT911 touch_cnt). */
tg_out_t tg_step(touch_gesture_t *g, bool down, int x, int y, int points, int64_t now_ms);
void tg_cancel_wait(touch_gesture_t *g);
void tg_consume_single(touch_gesture_t *g);
/* Opacity 0..255 of the volume rim arc. */
int tg_volume_alpha(const touch_gesture_t *g, int64_t now_ms);

/* What a single tap does. A ringing timer is silenced and never starts
 * listening; a pending Grok Bot wait, a reply and a listening turn are
 * stopped. Those act on release, without waiting out the double-tap
 * window. The window stays open so a second tap can still toggle DND. */
typedef enum {
    TG_TAP_TALK = 0,      /* start listening from idle */
    TG_TAP_STOP_TIMER,    /* silence and clear the ringing timer */
    TG_TAP_CANCEL_WAIT,   /* drop the pending Grok Bot answer */
    TG_TAP_CANCEL_REPLY,  /* stop speaking or thinking */
    TG_TAP_STOP_LISTEN,   /* end the listening turn and go idle */
    TG_TAP_MUTED,         /* DND: only a small reaction */
} tg_tap_t;

typedef struct {
    bool timer_ringing;
    bool awaiting_answer;
    int phase; /* voice_phase_t: 0 idle, 1 listening, 2 thinking, 3 speaking */
    bool muted;
} tg_tap_ctx_t;

tg_tap_t tg_resolve_tap(const tg_tap_ctx_t *ctx);
bool tg_tap_is_instant(tg_tap_t tap);
bool tg_double_tap_stops_turn(const tg_tap_ctx_t *ctx);
