#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Audio loop stall split (diagnostics only). Pure C so host tests can
 * compile it (tests/test_audio_prof.c).
 *
 * The speaker DMA holds 6 x 240 samples, 90 ms at 16 kHz. When the audio
 * task goes longer than that between speaker writes, the DMA queue
 * overflows (i2s_tx_ovf) and the reply drops samples. loop_max_us says how
 * long the worst loop was, not where the time went. This keeps, for the
 * worst loop since playback began:
 *   gap   previous loop end -> this loop start (the task was not running)
 *   pre   loop start -> speaker write starts (hush, ring read, convert)
 *   write speaker write (blocks while the DMA queue is full)
 *   mid   write done -> mic read starts (AEC reference)
 *   mic   mic read
 *   post  mic read done -> loop end (AFE feed)
 * plus the face state, the timer state (countdown arc showing, ringing)
 * and the flash reads/writes/erases that overlapped that loop.
 *
 * post is split further, for the same worst loop:
 *   pack  mic read done -> mic samples packed into the AFE feed buffer
 *   diag  the once-a-second mic diagnostic log (0 when it did not run)
 *   afe   afe feed (echo cancellation runs here; it can delay 10 ticks
 *         when the AFE feed ring is full)
 *   rest  after the feed -> loop end
 * and, from the core 0 sampler, how many of its samples during post saw
 * the audio task running and how many saw another task (preempted, or
 * blocked in a delay inside the feed). */

enum {
    AUDIO_PROF_GAP = 0,
    AUDIO_PROF_PRE,
    AUDIO_PROF_WRITE,
    AUDIO_PROF_MID,
    AUDIO_PROF_MIC,
    AUDIO_PROF_POST,
    AUDIO_PROF_PARTS,
};

enum {
    AUDIO_PROF_PACK = 0,
    AUDIO_PROF_DIAG,
    AUDIO_PROF_AFE,
    AUDIO_PROF_REST,
    AUDIO_PROF_SUBS,
};

/* Sub-stage times of one post stage, and the sampler counts for it. */
typedef struct {
    uint32_t sub_us[AUDIO_PROF_SUBS];
    uint16_t post_samples; /* core 0 samples taken during post */
    uint16_t post_other;   /* of those, samples where another task ran */
    uintptr_t post_other_id; /* the most common of those other tasks */
} audio_prof_post_t;

typedef struct {
    uint32_t part_max_us[AUDIO_PROF_PARTS];
    uint32_t loops;
    uint32_t worst_total_us; /* gap + loop of the worst iteration */
    uint32_t worst_part_us[AUDIO_PROF_PARTS];
    uint8_t worst_face;
    uint8_t worst_timers; /* bit 0 countdown arc showing, bit 1 ringing */
    uint16_t worst_flash_reads;
    uint16_t worst_flash_writes;
    uint32_t worst_flash_us;
    uint32_t flash_reads_total;
    uint32_t sub_max_us[AUDIO_PROF_SUBS];
    audio_prof_post_t worst_post;
    uint32_t post_other_loops; /* loops whose post saw another task */
} audio_prof_t;

static inline void audio_prof_reset(audio_prof_t *p)
{
    for (int i = 0; i < AUDIO_PROF_PARTS; i++) {
        p->part_max_us[i] = 0;
        p->worst_part_us[i] = 0;
    }
    p->loops = 0;
    p->worst_total_us = 0;
    p->worst_face = 0;
    p->worst_timers = 0;
    p->worst_flash_reads = 0;
    p->worst_flash_writes = 0;
    p->worst_flash_us = 0;
    p->flash_reads_total = 0;
    for (int i = 0; i < AUDIO_PROF_SUBS; i++) {
        p->sub_max_us[i] = 0;
        p->worst_post.sub_us[i] = 0;
    }
    p->worst_post.post_samples = 0;
    p->worst_post.post_other = 0;
    p->worst_post.post_other_id = 0;
    p->post_other_loops = 0;
}

static inline uint32_t audio_prof_delta(int64_t a, int64_t b)
{
    return b > a ? (uint32_t)(b - a) : 0;
}

/* Split post into pack, diag, afe and rest. q[0] is the mic read end,
 * q[1] packing done, q[2] diagnostic logging done, q[3] AFE feed done,
 * q[4] loop end. A stage that did not run has q[i] == q[i - 1]. */
static inline void audio_prof_split_post(const int64_t q[5], audio_prof_post_t *out)
{
    for (int i = 0; i < AUDIO_PROF_SUBS; i++) {
        out->sub_us[i] = audio_prof_delta(q[i], q[i + 1]);
    }
}

/* Record one iteration. t[0] is the previous loop end (0 if unknown),
 * t[1] this loop start, t[2] write start, t[3] write end, t[4] mic read
 * start, t[5] mic read end, t[6] loop end. flash_* count flash operations
 * that overlapped [t[0] or t[1], t[6]]. */
static inline void audio_prof_note(audio_prof_t *p, const int64_t t[7], uint8_t face, uint8_t timers,
                                   uint32_t flash_reads, uint32_t flash_writes, uint32_t flash_us,
                                   const audio_prof_post_t *post)
{
    uint32_t part[AUDIO_PROF_PARTS];
    part[AUDIO_PROF_GAP] = t[0] != 0 ? audio_prof_delta(t[0], t[1]) : 0;
    part[AUDIO_PROF_PRE] = audio_prof_delta(t[1], t[2]);
    part[AUDIO_PROF_WRITE] = audio_prof_delta(t[2], t[3]);
    part[AUDIO_PROF_MID] = audio_prof_delta(t[3], t[4]);
    part[AUDIO_PROF_MIC] = audio_prof_delta(t[4], t[5]);
    part[AUDIO_PROF_POST] = audio_prof_delta(t[5], t[6]);
    for (int i = 0; i < AUDIO_PROF_PARTS; i++) {
        if (part[i] > p->part_max_us[i]) {
            p->part_max_us[i] = part[i];
        }
    }
    p->loops++;
    p->flash_reads_total += flash_reads;
    if (post != NULL) {
        for (int i = 0; i < AUDIO_PROF_SUBS; i++) {
            if (post->sub_us[i] > p->sub_max_us[i]) {
                p->sub_max_us[i] = post->sub_us[i];
            }
        }
        if (post->post_other > 0) {
            p->post_other_loops++;
        }
    }
    uint32_t total = part[AUDIO_PROF_GAP] + audio_prof_delta(t[1], t[6]);
    if (p->loops == 1 || total > p->worst_total_us) {
        p->worst_total_us = total;
        for (int i = 0; i < AUDIO_PROF_PARTS; i++) {
            p->worst_part_us[i] = part[i];
        }
        p->worst_face = face;
        p->worst_timers = timers;
        p->worst_flash_reads = (uint16_t)(flash_reads > 0xffffu ? 0xffffu : flash_reads);
        p->worst_flash_writes = (uint16_t)(flash_writes > 0xffffu ? 0xffffu : flash_writes);
        p->worst_flash_us = flash_us;
        if (post != NULL) {
            p->worst_post = *post;
        } else {
            audio_prof_post_t none = {0};
            p->worst_post = none;
        }
    }
}
