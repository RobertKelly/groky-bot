#include "preroll.h"

#include <string.h>

void preroll_init(preroll_t *ring, int16_t *buf, size_t cap)
{
    if (ring == NULL) {
        return;
    }
    ring->buf = buf;
    ring->cap = buf != NULL ? cap : 0;
    ring->head = 0;
    ring->count = 0;
}

void preroll_reset(preroll_t *ring)
{
    if (ring == NULL) {
        return;
    }
    ring->head = 0;
    ring->count = 0;
}

void preroll_write(preroll_t *ring, const int16_t *pcm, size_t n)
{
    if (ring == NULL || ring->buf == NULL || ring->cap == 0 || pcm == NULL || n == 0) {
        return;
    }
    if (n >= ring->cap) {
        /* Only the newest cap samples can survive. */
        memcpy(ring->buf, pcm + (n - ring->cap), ring->cap * sizeof(int16_t));
        ring->head = 0;
        ring->count = ring->cap;
        return;
    }
    size_t first = ring->cap - ring->head;
    if (first > n) {
        first = n;
    }
    memcpy(ring->buf + ring->head, pcm, first * sizeof(int16_t));
    if (n > first) {
        memcpy(ring->buf, pcm + first, (n - first) * sizeof(int16_t));
    }
    ring->head = (ring->head + n) % ring->cap;
    ring->count += n;
    if (ring->count > ring->cap) {
        ring->count = ring->cap;
    }
}

size_t preroll_tail(const preroll_t *ring, size_t want, int16_t *out, size_t out_cap)
{
    if (ring == NULL || ring->buf == NULL || out == NULL || out_cap == 0) {
        return 0;
    }
    size_t n = want;
    if (n > ring->count) {
        n = ring->count;
    }
    if (n > out_cap) {
        n = out_cap;
    }
    if (n == 0) {
        return 0;
    }
    size_t start = (ring->head + ring->cap - n) % ring->cap;
    size_t first = ring->cap - start;
    if (first > n) {
        first = n;
    }
    memcpy(out, ring->buf + start, first * sizeof(int16_t));
    if (n > first) {
        memcpy(out + first, ring->buf, (n - first) * sizeof(int16_t));
    }
    return n;
}

void preroll_onset_init(preroll_onset_t *o)
{
    if (o == NULL) {
        return;
    }
    memset(o, 0, sizeof(*o));
}

void preroll_onset_feed(preroll_onset_t *o, size_t n, bool vad_speech, size_t gap_samples)
{
    if (o == NULL || n == 0) {
        return;
    }
    if (vad_speech) {
        if (!o->in_speech && (!o->have || o->silence >= gap_samples)) {
            o->onset = o->total;
            o->have = true;
        }
        o->in_speech = true;
        o->silence = 0;
        o->total += n;
        o->speech_end = o->total;
        return;
    }
    o->in_speech = false;
    o->silence += n;
    o->total += n;
}

size_t preroll_onset_want(const preroll_onset_t *o, size_t min_samples, size_t lead_samples,
                          size_t max_samples, size_t stale_samples)
{
    if (max_samples < min_samples) {
        max_samples = min_samples;
    }
    if (o == NULL || !o->have || o->total - o->speech_end > stale_samples) {
        return min_samples;
    }
    /* The speech span (with its lead-in) is capped; the quiet after it is
     * always kept, so server_vad sees the end of the phrase. It is at most
     * stale_samples long. */
    uint64_t span = o->speech_end - o->onset + lead_samples;
    if (span > max_samples) {
        span = max_samples;
    }
    uint64_t want = span + (o->total - o->speech_end);
    if (want < min_samples) {
        return min_samples;
    }
    return (size_t)want;
}

size_t preroll_range(const preroll_t *ring, size_t skip_newest, size_t want, int16_t *out, size_t out_cap)
{
    if (ring == NULL || ring->buf == NULL || out == NULL || skip_newest >= ring->count) {
        return 0;
    }
    size_t avail = ring->count - skip_newest;
    size_t n = want;
    if (n > avail) {
        n = avail;
    }
    if (n > out_cap) {
        n = out_cap;
    }
    if (n == 0) {
        return 0;
    }
    size_t start = (ring->head + 2 * ring->cap - skip_newest - n) % ring->cap;
    size_t first = ring->cap - start;
    if (first > n) {
        first = n;
    }
    memcpy(out, ring->buf + start, first * sizeof(int16_t));
    if (n > first) {
        memcpy(out + first, ring->buf, (n - first) * sizeof(int16_t));
    }
    return n;
}

preroll_wake_plan_t preroll_wake_plan(const preroll_onset_t *o, size_t min_samples, size_t lead_samples,
                                      size_t max_samples, size_t stale_samples, size_t phrase_max,
                                      size_t talking_gap, size_t keep_quiet)
{
    preroll_wake_plan_t plan = {
        .send = preroll_onset_want(o, min_samples, lead_samples, max_samples, stale_samples),
        .skip = 0,
        .hold = false,
    };
    if (o == NULL || !o->have || o->total - o->speech_end > stale_samples) {
        return plan;
    }
    uint64_t quiet = o->total - o->speech_end;
    uint64_t spoken = o->speech_end - o->onset;
    if (o->in_speech || quiet <= talking_gap || spoken > phrase_max || quiet <= keep_quiet) {
        /* Still talking, or more than the phrase was said: as before. */
        return plan;
    }
    uint64_t span = spoken + lead_samples;
    if (span > max_samples) {
        span = max_samples;
    }
    plan.send = (size_t)(span + keep_quiet);
    plan.skip = (size_t)(quiet - keep_quiet);
    plan.hold = true;
    return plan;
}

void wake_hold_start(wake_hold_t *h, size_t max_samples)
{
    if (h == NULL) {
        return;
    }
    h->active = true;
    h->held = 0;
    h->max = max_samples;
}

void wake_hold_cancel(wake_hold_t *h)
{
    if (h != NULL) {
        h->active = false;
        h->held = 0;
    }
}

size_t wake_hold_feed(wake_hold_t *h, size_t n, bool vad_speech, size_t lead_samples)
{
    if (h == NULL || !h->active) {
        return n;
    }
    if (vad_speech) {
        size_t back = h->held < lead_samples ? h->held : lead_samples;
        wake_hold_cancel(h);
        return back + n;
    }
    if (h->held + n > h->max) {
        size_t flush = h->held + n;
        wake_hold_cancel(h);
        return flush;
    }
    h->held += n;
    return 0;
}

void echo_catch_init(echo_catch_t *c)
{
    if (c != NULL) {
        memset(c, 0, sizeof(*c));
    }
}

size_t echo_catch_feed(echo_catch_t *c, size_t n, bool guarded, bool speaker_busy, bool vad_speech,
                       size_t lead_samples)
{
    if (c == NULL) {
        return guarded ? 0 : n;
    }
    if (guarded) {
        if (speaker_busy) {
            /* Groky is still talking: nothing from here is the person. */
            c->quiet_dropped = 0;
            c->speech_run = 0;
        } else {
            c->quiet_dropped += n;
            c->speech_run = vad_speech ? c->speech_run + n : 0;
        }
        c->was_guarded = true;
        return 0;
    }
    size_t out = n;
    if (c->was_guarded && vad_speech && c->speech_run > 0) {
        size_t back = c->speech_run + lead_samples;
        if (back > c->quiet_dropped) {
            back = c->quiet_dropped;
        }
        out += back;
    }
    c->was_guarded = false;
    c->quiet_dropped = 0;
    c->speech_run = 0;
    return out;
}
