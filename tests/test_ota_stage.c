#include "ota_policy.h"
#include "ota_stage.h"

#include <stdio.h>
#include <string.h>

static int g_failed;

static void expect(const char *name, int cond)
{
    if (!cond) {
        fprintf(stderr, "FAIL %s\n", name);
        g_failed++;
    } else {
        printf("ok %s\n", name);
    }
}

int main(void)
{
    ota_stage_t stage;
    uint8_t sha[32];
    uint8_t other[32];
    char json[OTA_STAGE_JSON_MAX];
    char hex[65];
    uint8_t image[96];
    char version[32];
    size_t i;

    memset(sha, 0x11, sizeof(sha));
    memset(other, 0x22, sizeof(other));
    ota_stage_init(&stage);
    expect("a fresh stage is idle", stage.status == OTA_STAGE_IDLE && !ota_stage_busy(&stage) && !ota_stage_ready(&stage));
    expect("idle progress is hidden", ota_stage_progress(&stage) < 0);
    expect("idle json is idle", ota_stage_json(&stage, json, sizeof(json)) > 0 && strstr(json, "\"status\":\"idle\"") != NULL);

    expect("zero size is refused", !ota_stage_begin(&stage, 0, OTA_STORE_PSRAM, false));
    expect("an oversized image is refused", !ota_stage_begin(&stage, (size_t)OTA_SLOT_BYTES + 1, OTA_STORE_PSRAM, false));
    expect("a missing store is refused", !ota_stage_begin(&stage, 100, OTA_STORE_NONE, false));
    expect("psram staging starts receiving", ota_stage_begin(&stage, 100, OTA_STORE_PSRAM, false) &&
                                                stage.status == OTA_STAGE_RECEIVING && ota_stage_busy(&stage));
    expect("receiving progress starts at 0", ota_stage_progress(&stage) == 0);
    expect("a second begin is refused while receiving", !ota_stage_begin(&stage, 50, OTA_STORE_STORAGE, true));
    expect("bytes accumulate", ota_stage_add(&stage, 40) && stage.received == 40);
    expect("progress follows received bytes", ota_stage_progress(&stage) == 400);
    expect("bytes past the declared size are refused", !ota_stage_add(&stage, 61) && stage.received == 40);
    expect("the rest of the image can arrive", ota_stage_add(&stage, 60) && stage.received == 100);
    expect("finish without a full body fails", !ota_stage_finish(&(ota_stage_t){0}, sha, "v1"));
    expect("a complete image stages", ota_stage_finish(&stage, sha, "v20261224-abcdef0") && ota_stage_ready(&stage) &&
                                          !ota_stage_busy(&stage));
    expect("staged progress is hidden", ota_stage_progress(&stage) < 0);
    ota_sha256_hex(sha, hex);
    expect("staged json reports size sha store and version",
           ota_stage_json(&stage, json, sizeof(json)) > 0 && strstr(json, "\"status\":\"staged\"") != NULL &&
               strstr(json, "\"size\":100") != NULL && strstr(json, hex) != NULL &&
               strstr(json, "\"store\":\"psram\"") != NULL && strstr(json, "\"version\":\"v20261224-abcdef0\"") != NULL &&
               strstr(json, "\"auto_apply\":false") != NULL);
    expect("apply starts from a staged image", ota_stage_apply(&stage) && stage.status == OTA_STAGE_APPLYING &&
                                                  ota_stage_busy(&stage) && !ota_stage_ready(&stage));
    expect("apply progress restarts at 0", ota_stage_progress(&stage) == 0);
    expect("apply can count written bytes", ota_stage_add(&stage, 25) && stage.received == 25);
    expect("applying progress follows written bytes", ota_stage_progress(&stage) == 250);
    ota_stage_discard(&stage);
    expect("discard returns to idle", stage.status == OTA_STAGE_IDLE && !ota_stage_ready(&stage));

    expect("storage staging can auto-apply", ota_stage_begin(&stage, 80, OTA_STORE_STORAGE, true) && stage.auto_apply);
    expect("a short receive cannot finish", ota_stage_add(&stage, 20) && !ota_stage_finish(&stage, sha, NULL) &&
                                               stage.status == OTA_STAGE_IDLE);
    expect("fail clears a receive", ota_stage_begin(&stage, 16, OTA_STORE_PSRAM, false));
    ota_stage_fail(&stage);
    expect("fail returns to idle", stage.status == OTA_STAGE_IDLE);

    expect("a staged image can be replaced after discard", ota_stage_begin(&stage, 32, OTA_STORE_PSRAM, false) &&
                                                              ota_stage_add(&stage, 32) &&
                                                              ota_stage_finish(&stage, other, "") && ota_stage_ready(&stage));
    expect("apply is refused when idle", !ota_stage_apply(&(ota_stage_t){0}));
    expect("json refuses a short buffer", ota_stage_json(&stage, json, 8) < 0);
    expect("null json inputs are refused", ota_stage_json(&stage, NULL, 32) < 0);

    expect("auto-apply text accepts true forms", ota_auto_apply_text("1") && ota_auto_apply_text("true") &&
                                                    ota_auto_apply_text("yes") && ota_auto_apply_text("on"));
    expect("auto-apply text rejects empty and false", !ota_auto_apply_text(NULL) && !ota_auto_apply_text("") &&
                                                         !ota_auto_apply_text("0") && !ota_auto_apply_text("false"));

    memset(image, 0, sizeof(image));
    image[8] = 0x32;
    image[9] = 0x54;
    image[10] = 0xcd;
    image[11] = 0xab;
    memcpy(image + 24, "v20261224-stage", 16);
    expect("an app version is read from the image descriptor",
           ota_image_app_version(image, sizeof(image), version, sizeof(version)) &&
               strcmp(version, "v20261224-stage") == 0);
    expect("unknown length can seal to the received size",
           ota_stage_begin(&stage, (size_t)OTA_SLOT_BYTES, OTA_STORE_PSRAM, false) && ota_stage_add(&stage, 64) &&
               ota_stage_close_input(&stage) && stage.size == 64 && ota_stage_finish(&stage, sha, NULL) &&
               ota_stage_ready(&stage));
    ota_stage_discard(&stage);
    expect("a missing descriptor yields no version",
           !ota_image_app_version(other, sizeof(other), version, sizeof(version)) && version[0] == '\0');
    expect("sha hex formats 32 bytes", ota_sha256_hex_parse(hex, sha) && sha[0] == 0x11);

    for (i = 0; i < sizeof(sha); i++) {
        sha[i] = (uint8_t)i;
    }
    ota_sha256_hex(sha, hex);
    expect("sha hex round-trips", ota_sha256_hex_parse(hex, other) && ota_sha256_eq(sha, other));

    if (g_failed) {
        fprintf(stderr, "%d ota stage checks failed\n", g_failed);
        return 1;
    }
    printf("ota stage checks passed\n");
    return 0;
}
