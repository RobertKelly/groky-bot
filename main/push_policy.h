#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PUSH_SLOTS 4
#define PUSH_TEXT_MAX 1024
#define PUSH_TTL_DEFAULT_S 600
#define PUSH_TTL_MIN_S 30
#define PUSH_TTL_MAX_S 3600
#define PUSH_IDLE_GAP_MS 3000
#define PUSH_CHIME_LEAD_MS 700
#define PUSH_QUIET_START_DEFAULT (22 * 60)
#define PUSH_QUIET_END_DEFAULT (7 * 60)

typedef struct {
    bool on;
    int start_min;
    int end_min;
} push_quiet_t;

typedef struct {
    bool has_on;
    bool on;
    bool has_start;
    int start_min;
    bool has_end;
    int end_min;
} push_quiet_edit_t;

void push_quiet_default(push_quiet_t *q);
bool push_quiet_valid(const push_quiet_t *q);
bool push_quiet_edit_any(const push_quiet_edit_t *e);
bool push_quiet_edit(const push_quiet_t *cur, const push_quiet_edit_t *e, push_quiet_t *out);
bool push_quiet_now(const push_quiet_t *q, bool clock_valid, int minute_of_day);
bool push_hhmm_parse(const char *s, int *minutes);
int push_hhmm_format(int minutes, char *out, size_t cap);

typedef struct {
    bool used;
    bool urgent;
    int64_t arrived_ms;
    int64_t expires_ms;
    int64_t chimed_ms;
    char text[PUSH_TEXT_MAX];
} push_item_t;

typedef struct {
    push_item_t items[PUSH_SLOTS];
    int64_t busy_ms;
} push_queue_t;

typedef enum {
    PUSH_ADMIT_OK = 0,
    PUSH_ADMIT_QUIET,
    PUSH_ADMIT_FULL,
    PUSH_ADMIT_BAD,
} push_admit_t;

typedef struct {
    bool conversation;
    bool quiet;
} push_in_t;

typedef enum {
    PUSH_ACT_NONE = 0,
    PUSH_ACT_CHIME,
    PUSH_ACT_SPEAK,
    PUSH_ACT_DROP_STALE,
    PUSH_ACT_DROP_QUIET,
} push_act_t;

void push_queue_init(push_queue_t *pq);
int push_ttl_s(int requested_s);
push_admit_t push_admit(push_queue_t *pq, const char *text, bool urgent, bool quiet, int ttl_s, int64_t now_ms);
push_act_t push_step(push_queue_t *pq, const push_in_t *in, int64_t now_ms, char *out, size_t cap);
push_act_t push_step_take(push_queue_t *pq, const push_in_t *in, int64_t now_ms, push_item_t *taken);
bool push_put_back(push_queue_t *pq, const push_item_t *taken, int64_t now_ms);
int push_pending(const push_queue_t *pq);
const char *push_admit_name(push_admit_t a);

#ifdef __cplusplus
}
#endif
