#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "audio_prof.h"

int main(void)
{
    audio_prof_t p;
    memset(&p, 0xff, sizeof(p));
    audio_prof_reset(&p);
    assert(p.loops == 0 && p.worst_total_us == 0);

    /* Normal loop: 15 ms, first one has no previous end. */
    int64_t a[7] = {0, 1000, 2000, 12000, 12500, 14000, 16000};
    audio_prof_note(&p, a, 3, 0, 0, 0, 0, NULL);
    assert(p.loops == 1);
    assert(p.worst_total_us == 15000);
    assert(p.worst_part_us[AUDIO_PROF_GAP] == 0);
    assert(p.worst_part_us[AUDIO_PROF_WRITE] == 10000);

    /* Stalled in the mic read, with a countdown arc showing. */
    int64_t b[7] = {16000, 16500, 17500, 27500, 28000, 148000, 150000};
    audio_prof_note(&p, b, 2, 1, 0, 0, 0, NULL);
    assert(p.worst_total_us == 134000);
    assert(p.worst_part_us[AUDIO_PROF_MIC] == 120000);
    assert(p.worst_face == 2 && p.worst_timers == 1);

    /* Shorter loop afterwards does not replace the worst one, but the
     * per-part maxima keep the largest value seen in each part. */
    int64_t c[7] = {150000, 150100, 190100, 200100, 200200, 201000, 202000};
    audio_prof_note(&p, c, 0, 0, 0, 0, 0, NULL);
    assert(p.worst_total_us == 134000 && p.worst_part_us[AUDIO_PROF_MIC] == 120000);
    assert(p.part_max_us[AUDIO_PROF_PRE] == 40000);

    /* Task not scheduled between loops, flash read overlapped, ringing. */
    int64_t d[7] = {202000, 402000, 403000, 413000, 413500, 415000, 416000};
    audio_prof_note(&p, d, 3, 2, 4, 1, 90000, NULL);
    assert(p.worst_total_us == 214000);
    assert(p.worst_part_us[AUDIO_PROF_GAP] == 200000);
    assert(p.worst_timers == 2 && p.worst_flash_reads == 4 && p.worst_flash_writes == 1);
    assert(p.worst_flash_us == 90000 && p.flash_reads_total == 4);

    /* Clock going backwards never underflows. */
    int64_t e[7] = {500000, 499000, 498000, 498000, 498000, 498000, 498000};
    audio_prof_note(&p, e, 0, 0, 0, 0, 0, NULL);
    assert(p.worst_total_us == 214000);

    /* Post split: pack, diag log, AFE feed, rest. */
    audio_prof_reset(&p);
    audio_prof_post_t post = {0};
    int64_t q[5] = {1000, 1800, 1900, 103900, 104000};
    audio_prof_split_post(q, &post);
    assert(post.sub_us[AUDIO_PROF_PACK] == 800);
    assert(post.sub_us[AUDIO_PROF_DIAG] == 100);
    assert(post.sub_us[AUDIO_PROF_AFE] == 102000);
    assert(post.sub_us[AUDIO_PROF_REST] == 100);
    post.post_samples = 14;
    post.post_other = 13;
    post.post_other_id = 0x1234;
    /* Worst loop stalled in post, inside the AFE feed, while another task ran. */
    int64_t f[7] = {0, 100, 300, 32000, 32100, 34000, 138000};
    audio_prof_note(&p, f, 3, 0, 0, 0, 0, &post);
    assert(p.worst_part_us[AUDIO_PROF_POST] == 104000);
    assert(p.worst_post.sub_us[AUDIO_PROF_AFE] == 102000);
    assert(p.worst_post.post_samples == 14 && p.worst_post.post_other == 13);
    assert(p.worst_post.post_other_id == 0x1234 && p.post_other_loops == 1);

    /* A later shorter loop keeps the worst split, but raises the sub-stage maxima. */
    audio_prof_post_t post2 = {0};
    int64_t q2[5] = {200000, 203000, 203000, 206000, 206100}; /* diag did not run */
    audio_prof_split_post(q2, &post2);
    assert(post2.sub_us[AUDIO_PROF_DIAG] == 0);
    int64_t g[7] = {138000, 138100, 138300, 170000, 170100, 200000, 206100};
    audio_prof_note(&p, g, 3, 0, 0, 0, 0, &post2);
    assert(p.worst_post.sub_us[AUDIO_PROF_AFE] == 102000 && p.worst_post.post_other == 13);
    assert(p.sub_max_us[AUDIO_PROF_PACK] == 3000 && p.sub_max_us[AUDIO_PROF_AFE] == 102000);
    assert(p.post_other_loops == 1);

    /* Backwards clock in post never underflows. */
    int64_t q3[5] = {5000, 4000, 4000, 4000, 4000};
    audio_prof_split_post(q3, &post2);
    assert(post2.sub_us[AUDIO_PROF_PACK] == 0);

    /* A worst loop recorded without a split clears the previous split. */
    int64_t h[7] = {206100, 500000, 500100, 500200, 500300, 500400, 900000};
    audio_prof_note(&p, h, 0, 0, 0, 0, 0, NULL);
    assert(p.worst_total_us == 693900);
    assert(p.worst_post.sub_us[AUDIO_PROF_AFE] == 0 && p.worst_post.post_other == 0);

    puts("audio_prof ok");
    return 0;
}
