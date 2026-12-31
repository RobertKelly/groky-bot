#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CRASH_TASK_MAX 16
#define CRASH_REASON_MAX 96
#define CRASH_NAME_MAX 16
#define CRASH_VERSION_MAX 32
#define CRASH_SHA_MAX 65
#define CRASH_BT_MAX 16
#define CRASH_JSON_MAX 1024
#define CRASH_STORE_MAGIC 0x47524348u

typedef struct {
    uint32_t magic;
    uint32_t crc;
    int32_t reset_reason;
    char reset_name[CRASH_NAME_MAX];
    char panic_reason[CRASH_REASON_MAX];
    char task[CRASH_TASK_MAX];
    uint32_t pc;
    uint32_t backtrace[CRASH_BT_MAX];
    int32_t backtrace_len;
    int32_t backtrace_corrupted;
    char version[CRASH_VERSION_MAX];
    char git_sha[CRASH_SHA_MAX];
    uint32_t uptime_s;
    uint32_t boot_count;
    int64_t epoch_s;
    uint32_t seq;
} crash_record_t;

void crash_record_clear(crash_record_t *r);
void crash_record_seal(crash_record_t *r);
bool crash_record_valid(const crash_record_t *r);
int crash_record_json(char *out, size_t cap, const crash_record_t *r);
const char *reset_reason_name(int reason);
bool crash_addr_is_code(uint32_t addr);
int crash_backtrace_scan(uint32_t pc, uint32_t ra, const uint32_t *stack, int stack_words, uint32_t *out, int cap);
typedef bool (*crash_read_u32_fn)(uint32_t addr, uint32_t *out);
int crash_backtrace_fp(uint32_t pc, uint32_t fp, crash_read_u32_fn read_u32, uint32_t *out, int cap);
void crash_record_fill_identity(crash_record_t *r, const char *version, const char *git_sha);
void crash_record_boot_identity(crash_record_t *r);
void crash_store_reset(void);
void crash_store_set(const crash_record_t *r);
bool crash_store_get(crash_record_t *out);
int crash_store_json(char *out, size_t cap);
void crash_store_boot(void);
void crash_store_note_identity(const char *version, const char *git_sha, uint32_t boot_count);

#ifdef __cplusplus
}
#endif
