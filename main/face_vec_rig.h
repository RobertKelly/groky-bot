#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Parametric expression and motion rig for the vector face (pure C,
 * host-testable). It turns a mood and the passing time into one pose:
 * body scale / squash / offset / roll, eye gaze, eye size, lids, blink and
 * the working amount. The rasterizer (face_vec_raster.c) draws it (all but
 * the working dots, which it ignores).
 *
 * Timing follows the Grok Bot site clips: Idle_B breathing (0.6 -> 0.64 at
 * 1.605 s -> 0.6 at 3.842 s), a 0.26 s blink peaking at 0.117 s, expression
 * morph 0.28 s, lid morph 0.35 s, look over 0.5 s, the Done_B squash
 * keys, the Blocked_A scale dip, waking surprised for 1.6 s, and the wake
 * pop (1.0 -> 1.06 -> 1.0 over 160 ms). Stepping is ms-based and fully
 * deterministic for a given seed. */

typedef enum {
    FVR_MOOD_IDLE = 0,
    FVR_MOOD_LISTENING,
    FVR_MOOD_THINKING, /* also working */
    FVR_MOOD_SPEAKING,
    FVR_MOOD_HAPPY,
    FVR_MOOD_SLEEPY,
    FVR_MOOD_BLOCKED, /* also error */
    FVR_MOOD_SURPRISED,
    FVR_MOOD_COUNT,
} fvr_mood_t;

#define FVR_DOTS 3
#define FVR_BLINK_MS 260
#define FVR_EXPR_MS 280
#define FVR_LID_MS 350
#define FVR_DOTS_MS 350
/* Working dots: shown on top of any mood, not instead of the face.
 * Constants are the grok.com/product/bot engine's "dots" state, read from the
 * live site script (values only, no code taken) and checked against its
 * 30 fps renders. Site units convert at FVR_SITE_PX px each (dot spacing 62
 * units is 117.2 px at face scale 1.0). The rasterizer does not draw the
 * dots: the pose still carries them, the face ignores them.
 *   pulse  o = exp(-a^2 / 0.045), a = circular distance of
 *          frac(t / 1400 ms + 0.119) from dot / 3 (left 0, middle 1, right 2)
 *   radius 22 * 1.02 * (0.84 + 0.22 o) units, opacity 0.5 + 0.5 o,
 *   rise   9 o * amount units
 *   amount critically damped spring to 0 or 1, omega 14 / s
 *   reduced motion: no pulse, radius 22 * 1.02, opacity 1, no rise, and the
 *          amount jumps to its target. */
#define FVR_SITE_PX (117.2f / 62.0f)
#define FVR_WORK_PERIOD_MS 1400
#define FVR_WORK_PHASE 0.119f
#define FVR_WORK_SIGMA2 0.045f
#define FVR_WORK_OMEGA 14.0f
#define FVR_DOT_R_MIN (22.0f * 1.02f * 0.84f * FVR_SITE_PX)
#define FVR_DOT_R_MAX (22.0f * 1.02f * 1.06f * FVR_SITE_PX)
#define FVR_DOT_R_STEADY (22.0f * 1.02f * FVR_SITE_PX)
#define FVR_DOT_RISE (9.0f * FVR_SITE_PX)
#define FVR_DOT_ALPHA_MIN 0.5f
#define FVR_LOOK_MS 120
#define FVR_POP_MS 160
#define FVR_POP_PEAK_MS 80
#define FVR_POP_PEAK 1.06f
#define FVR_WAKE_SURPRISE_MS 1600
#define FVR_HAPPY_MS 3000
#define FVR_WAKE_FLASH_MS 1400
#define FVR_DONE_FLASH_MS 950
#define FVR_ATTEND_MS 220
#define FVR_PLAY_SETTLE_MS 3000
#define FVR_SPRING_OMEGA 20.0f
#define FVR_SPRING_ZETA 0.6f
#define FVR_CHANNELS 4
/* The polar silhouettes are the Idle_B breath peak (clip scale 0.64): the
 * A8 pack's idle_B frames match them at 1.605 s. Rest is clip scale 0.6. */
#define FVR_REST_SCALE (0.6f / 0.64f)
/* Reduced motion keeps this share of every movement (state cues stay). */
#define FVR_REDUCED_MOTION 0.25f

typedef struct {
    float scale;          /* uniform, 1 = the polar silhouette (breath peak) */
    float sx;             /* squash and stretch about the body bottom */
    float sy;
    float dx;             /* body offset, px at face scale 1.0 */
    float dy;
    float roll;           /* radians */
    float look_x;         /* eye offset (gaze / parallax), px */
    float look_y;
    float eye_scale;      /* eye size */
    float eye_sy;         /* extra vertical eye stretch */
    float lid_top[2];     /* 0 open .. 1 closed from the top, per eye */
    float lid_bottom[2];  /* 0 .. 1 raised from the bottom (happy cheeks) */
    float blink;          /* 0 open .. 1 closed */
    float dots;           /* 0 .. 1 working (not drawn by the rasterizer) */
    float dot_alpha[FVR_DOTS];
    float dot_dy[FVR_DOTS]; /* rise, site px at scale 1.0 (negative is up) */
    float dot_r[FVR_DOTS];  /* radius, px at scale 1.0, before the reveal */
    float yaw;
    float pitch;
} fvr_pose_t;

typedef enum {
    FVR_CLIP_NONE = 0,
    FVR_CLIP_GLANCE,
    FVR_CLIP_TILT,
    FVR_CLIP_TURN,
    FVR_CLIP_SPIN,
    FVR_CLIP_FLIP,
    FVR_CLIP_LEAN,
    FVR_CLIP_PONDER,
    FVR_CLIP_HOP,
    FVR_CLIP_COUNT,
} fvr_clip_t;

typedef struct {
    float t_ms;
    float yaw;
    float pitch;
    float roll;
    float lift;
} fvr_key_t;

typedef struct {
    float eye_scale;
    float eye_sy;
    float lid_top[2];
    float lid_bottom[2];
    float dots;
    float look_x;
    float look_y;
    float scale;
    float roll;
} fvr_expr_t;

typedef struct {
    uint32_t now_ms;
    uint32_t rng;
    int mood;
    int prev_mood;
    uint32_t mood_at;
    fvr_expr_t expr_from; /* expression on screen when the mood changed */
    bool reduced;
    float motion; /* 1 full .. FVR_REDUCED_MOTION, eased */
    float energy_in;
    uint32_t energy_at;
    bool energy_seen;
    float energy;
    float breath_ms;
    float speak_ms;
    float dots_ms;
    bool working;
    float work_x; /* working amount, spring position (may overshoot 0..1 by a hair) */
    float work_v; /* and its speed, per second */
    float sway_ms;
    uint32_t blink_next;
    uint32_t blink_start;
    bool blinking;
    float look_x0;
    float look_y0;
    float look_x1;
    float look_y1;
    uint32_t look_start;
    uint32_t look_next;
    bool popping;
    uint32_t pop_start;
    uint32_t frames;
    int clip;
    float clip_dir;
    uint32_t clip_start;
    float sp_x[FVR_CHANNELS];
    float sp_v[FVR_CHANNELS];
    uint32_t play_next;
    int look_burst;
    bool blink_double;
    int flash_then;
    uint32_t flash_ms;
    bool attentive;
    float attend;
    float listen_in;
    uint32_t listen_at;
    float listen;
} fvr_rig_t;

void fvr_init(fvr_rig_t *rig, uint32_t seed);
/* Change mood. The expression morphs over FVR_EXPR_MS (lids FVR_LID_MS). */
void fvr_set_mood(fvr_rig_t *rig, fvr_mood_t mood);
fvr_mood_t fvr_mood(const fvr_rig_t *rig);
void fvr_set_reduced_motion(fvr_rig_t *rig, bool on);
/* Speech level 0..1 (for example the speaker RMS). Without a level for a
 * while, speaking uses its own pulse. */
void fvr_set_energy(fvr_rig_t *rig, float level);
/* Wake pop: 1.0 -> 1.06 -> 1.0 over 160 ms; nothing with reduced motion. */
void fvr_pop(fvr_rig_t *rig);
/* Blink now (unless already blinking). */
void fvr_blink(fvr_rig_t *rig);
/* Working on or off, whatever the mood. The face does not draw it.
 * The amount follows the site's
 * critically damped spring (FVR_WORK_OMEGA, stepped at 1/120 s like the
 * site); a change mid-way carries on from what is on screen. */
void fvr_set_working(fvr_rig_t *rig, bool on);
/* Working amount on screen now, 0..1. */
float fvr_work_amount(const fvr_rig_t *rig);
/* Dot pulse (0..1) at phase_ms into the 1400 ms loop: the site Gaussian,
 * 1 at the dot's peak. dot is 0 left, 1 middle, 2 right. */
float fvr_dot_pulse(int dot, float phase_ms);
/* Site reveal of a dot as the amount comes in: size and opacity
 * (easeOutCubic) and spread from the centre (easeOutBack, overshoots 1).
 * The right dot lags by 12% of the amount, as on the site; the left and
 * middle dots share the site's first-dot timing. */
float fvr_dot_reveal(int dot, float amount);
float fvr_dot_spread(int dot, float amount);
void fvr_flash_mood(fvr_rig_t *rig, fvr_mood_t mood, int hold_ms, fvr_mood_t then);
bool fvr_mood_transient(const fvr_rig_t *rig);
void fvr_play(fvr_rig_t *rig, fvr_clip_t clip, float dir);
fvr_clip_t fvr_clip(const fvr_rig_t *rig);
int fvr_clip_length_ms(fvr_clip_t clip);
bool fvr_clip_holds(fvr_clip_t clip);
void fvr_clip_sample(fvr_clip_t clip, float t_ms, fvr_key_t *out);
const char *fvr_clip_name(fvr_clip_t clip);
int fvr_clip_from_name(const char *name);
void fvr_set_listen_level(fvr_rig_t *rig, float level);
void fvr_set_attentive(fvr_rig_t *rig, bool on);
void fvr_touch(fvr_rig_t *rig, float nx, float ny);
void fvr_double_blink(fvr_rig_t *rig);
/* Advance by dt milliseconds (clamped to 0..250). */
void fvr_step(fvr_rig_t *rig, int dt_ms);
void fvr_pose(const fvr_rig_t *rig, fvr_pose_t *pose);

/* Neutral pose (idle silhouette, eyes open). */
void fvr_pose_neutral(fvr_pose_t *pose);
/* Every field finite and inside the bounds the rasterizer accepts. */
bool fvr_pose_valid(const fvr_pose_t *pose);

const char *fvr_mood_name(fvr_mood_t mood);
/* Accepts mood names and the pack's sequence names (idle_B, listening,
 * thinking, working_b, streaming_a, done_b, finished, expr_sleepy,
 * blocked_a, error, waking, expr_surprised, ...). -1 when unknown. */
int fvr_mood_from_name(const char *name);

/* Breathing multiplier for a mood at phase_ms into its cycle, on top of
 * FVR_REST_SCALE (1 at rest; idle peaks at 0.64/0.6 at 1.605 s). */
float fvr_breath_scale(fvr_mood_t mood, float phase_ms);
/* CSS cubic-bezier(x1, y1, x2, y2) at time t (0..1). */
float fvr_cubic_bezier(float x1, float y1, float x2, float y2, float t);

size_t face_vec_rig_footprint_bytes(void);
