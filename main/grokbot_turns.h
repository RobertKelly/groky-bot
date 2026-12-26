#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    GB_KIND_ANSWER = 0,
    GB_KIND_PROGRESS,
    GB_KIND_QUESTION,
    GB_KIND_PUSH,
    GB_KIND_BAD,
} gb_kind_t;

gb_kind_t gb_kind_parse(const char *kind, bool push_flag);
const char *gb_kind_name(gb_kind_t kind);

#define GB_RID_MAX 65
bool gb_rid_ok(const char *rid);

#define GB_PROGRESS_MAX 3

typedef enum {
    GB_PROGRESS_SPEAK = 0,
    GB_PROGRESS_NOT_AWAITED,
    GB_PROGRESS_ANSWER_IN,
    GB_PROGRESS_LIMIT,
} gb_progress_act_t;

typedef struct {
    int64_t ask_us;
    int said;
} gb_progress_t;

void gb_progress_init(gb_progress_t *p);
gb_progress_act_t gb_progress_decide(gb_progress_t *p, bool awaiting, bool answer_in, int64_t ask_us);
const char *gb_progress_why(gb_progress_act_t act);

#define GB_QUESTION_MAX 3
#define GB_QUESTION_SPEAK_MS 30000
#define GB_QUESTION_REPLY_MS 20000
#define GB_QUESTION_TRANSCRIPT_MS 10000

typedef enum {
    GB_Q_IDLE = 0,
    GB_Q_ASKING,
    GB_Q_LISTEN,
    GB_Q_CAPTURE,
} gb_q_phase_t;

typedef struct {
    gb_q_phase_t phase;
    char rid[GB_RID_MAX];
    int asked;
    int64_t deadline_us;
} gb_question_t;

typedef enum {
    GB_Q_OK = 0,
    GB_Q_BAD_ID,
    GB_Q_LIMIT,
} gb_q_begin_t;

typedef enum {
    GB_HEARD_NONE = 0,
    GB_HEARD_EMPTY,
    GB_HEARD_REPLY,
} gb_heard_t;

void gb_question_init(gb_question_t *q);
gb_q_begin_t gb_question_begin(gb_question_t *q, const char *rid, int64_t now_us);
void gb_question_spoken(gb_question_t *q, int64_t now_us);
bool gb_question_commit(gb_question_t *q, int64_t now_us);
gb_heard_t gb_question_heard(gb_question_t *q, const char *transcript);
bool gb_question_expired(gb_question_t *q, int64_t now_us);
void gb_question_cancel(gb_question_t *q);
bool gb_question_active(const gb_question_t *q);

#define GB_WAIT_SLOTS 2

typedef enum {
    GB_WAIT_EMPTY = 0,
    GB_WAIT_PROGRESS,
    GB_WAIT_QUESTION,
} gb_wait_kind_t;

#define GB_WAIT_APPEND (-1)
#define GB_WAIT_REFUSE (-2)

int gb_wait_pick(const gb_wait_kind_t kinds[GB_WAIT_SLOTS], gb_wait_kind_t incoming);

#define GB_TURN_TEXT_MAX 241
#define GB_TURN_SLOTS 8
#define GB_HISTORY_JSON_MAX 4096
#define GB_DEVICE_NAME_MAX 33

typedef struct {
    bool user;
    char text[GB_TURN_TEXT_MAX];
} gb_turn_t;

typedef struct {
    gb_turn_t turns[GB_TURN_SLOTS];
    int count;
    int next;
} gb_turn_log_t;

void gb_turn_log_init(gb_turn_log_t *log);
void gb_turn_log_add(gb_turn_log_t *log, bool user, const char *text);
const char *gb_turn_log_last_user(const gb_turn_log_t *log);
int gb_turn_log_json(const gb_turn_log_t *log, int max_turns, char *out, size_t cap);

bool gb_device_name(const char *in, char *out, size_t cap);

#ifdef __cplusplus
}
#endif
