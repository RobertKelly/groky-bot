#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WAKE_HIST_CAP 20
#define WAKE_HIST_LABEL_MAX 48
#define WAKE_HIST_NEAR_PCT 85
#define WAKE_HIST_MODELS 3
#define WAKE_HIST_JSON_MAX 4096
#define WAKE_HIST_CLOCK_MIN 1700000000LL
#define WAKE_HIST_STORE_MAGIC 0x47574853u

typedef enum {
    WAKE_HIST_WAKE = 0,
    WAKE_HIST_FOLLOWUP,
    WAKE_HIST_TAP,
    WAKE_HIST_BARGE,
    WAKE_HIST_COMMAND,
    WAKE_HIST_OTHER,
} wake_hist_kind_t;

typedef struct {
    wake_hist_kind_t kind;
    char label[WAKE_HIST_LABEL_MAX];
    int peak_milli;
    int avg_milli;
    int cutoff_milli;
    int64_t epoch_s;
    uint32_t uptime_ms;
    int near_miss;
} wake_hist_entry_t;

void wake_hist_reset(void);
void wake_hist_boot(void);
int wake_hist_spans_reboot(void);
size_t wake_hist_store_bytes(void);
int wake_hist_pack(void *out, size_t cap);
int wake_hist_unpack(const void *in, size_t len);
void wake_hist_set_clock(int64_t epoch_s, uint32_t uptime_ms);
void wake_hist_add(wake_hist_kind_t kind, const char *label, int peak_milli, int avg_milli, int cutoff_milli,
                   int near_miss);
void wake_hist_observe(int slot, const char *label, int peak_milli, int avg_milli, int cutoff_milli, int detected);
void wake_hist_followup_open(void);
void wake_hist_followup_close(void);
void wake_hist_followup_speech(void);
int wake_hist_count(void);
int wake_hist_snapshot(wake_hist_entry_t *out, int cap);
int wake_hist_json_array(char *out, size_t cap);
const char *wake_hist_kind_name(wake_hist_kind_t kind);
bool wake_hist_near_miss(int avg_milli, int cutoff_milli);

#ifdef __cplusplus
}
#endif
