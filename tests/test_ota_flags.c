#include "ota_flags.h"
#include "ota_stage.h"

#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <string.h>

static int g_failed;
static ota_flags_t g_flags;
static atomic_bool g_stop;
static atomic_int g_reads;
static atomic_int g_race;

static void expect(const char *name, int cond)
{
    if (!cond) {
        fprintf(stderr, "FAIL %s\n", name);
        g_failed++;
    } else {
        printf("ok %s\n", name);
    }
}

static void *reader(void *arg)
{
    (void)arg;
    while (!atomic_load(&g_stop)) {
        int bits = ota_flags_bits(&g_flags);
        if ((bits & OTA_FLAG_BUSY) != 0 && (bits & OTA_FLAG_STAGED) != 0) {
            atomic_fetch_add(&g_race, 1);
        }
        atomic_fetch_add(&g_reads, 1);
    }
    return NULL;
}

int main(void)
{
    ota_stage_t stage;
    uint8_t sha[32];
    pthread_t threads[4];
    int i;

    memset(sha, 0x5a, sizeof(sha));
    ota_flags_init(&g_flags);
    ota_stage_init(&stage);
    expect("idle flags start clear", !ota_flags_busy(&g_flags) && !ota_flags_staged(&g_flags) &&
                                        ota_flags_progress(&g_flags) < 0 &&
                                        ota_flags_status(&g_flags) == OTA_STAGE_IDLE);

    expect("receive publishes busy", ota_stage_begin(&stage, 64, OTA_STORE_PSRAM, false));
    ota_flags_publish(&g_flags, &stage, ota_stage_progress(&stage), false);
    expect("busy readers see receiving", ota_flags_busy(&g_flags) && !ota_flags_staged(&g_flags) &&
                                            ota_flags_status(&g_flags) == OTA_STAGE_RECEIVING);

    expect("a full body can stage", ota_stage_add(&stage, 64) && ota_stage_finish(&stage, sha, "v1"));
    ota_flags_publish(&g_flags, &stage, ota_stage_progress(&stage), false);
    expect("staged readers see ready and not busy", ota_flags_staged(&g_flags) && !ota_flags_busy(&g_flags) &&
                                                       ota_flags_status(&g_flags) == OTA_STAGE_STAGED);

    atomic_store(&g_stop, false);
    atomic_store(&g_reads, 0);
    atomic_store(&g_race, 0);
    for (i = 0; i < 4; i++) {
        expect("reader thread starts", pthread_create(&threads[i], NULL, reader, NULL) == 0);
    }
    while (atomic_load(&g_reads) == 0) {
        sched_yield();
    }
    for (i = 0; i < 2000; i++) {
        ota_stage_discard(&stage);
        ota_flags_publish(&g_flags, &stage, -1, false);
        if (!ota_stage_begin(&stage, 32, OTA_STORE_PSRAM, i & 1)) {
            g_failed++;
            break;
        }
        ota_flags_publish(&g_flags, &stage, ota_stage_progress(&stage), false);
        if (!ota_stage_add(&stage, 32) || !ota_stage_finish(&stage, sha, NULL)) {
            g_failed++;
            break;
        }
        ota_flags_publish(&g_flags, &stage, ota_stage_progress(&stage), false);
        if (!ota_stage_apply(&stage)) {
            g_failed++;
            break;
        }
        ota_flags_publish(&g_flags, &stage, 0, true);
        ota_stage_discard(&stage);
        ota_flags_publish(&g_flags, &stage, -1, false);
    }
    atomic_store(&g_stop, true);
    for (i = 0; i < 4; i++) {
        pthread_join(threads[i], NULL);
    }
    expect("concurrent readers completed", atomic_load(&g_reads) > 0);
    expect("concurrent readers never saw busy and staged together", atomic_load(&g_race) == 0);
    expect("null flags stay idle", !ota_flags_busy(NULL) && !ota_flags_staged(NULL) &&
                                      ota_flags_progress(NULL) < 0);

    if (g_failed) {
        fprintf(stderr, "%d ota flags checks failed\n", g_failed);
        return 1;
    }
    printf("ota flags checks passed\n");
    return 0;
}
