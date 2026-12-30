#include "bot_avatar.h"
#include "bot_registry.h"

#include <stdio.h>
#include <string.h>

static int failures;

#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            fprintf(stderr, "%s:%d: FAIL %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                 \
        }                                                               \
    } while (0)

static const char k_list[] =
    "["
    "{\"id\":\"home-bot\",\"name\":\"Home\",\"aliases\":[\"house\",\"lights\"],"
    "\"persona\":\"You keep the house.\","
    "\"snapshot\":{\"text\":\"Kitchen light is on.\",\"updated_epoch\":1700000000},"
    "\"avatar_sha256\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\"},"
    "{\"id\":\"calendar-bot\",\"name\":\"Calendar\",\"aliases\":[\"schedule\"],"
    "\"persona\":\"You keep the calendar.\","
    "\"snapshot\":{\"text\":\"Standup at 10.\",\"updated_epoch\":1700003600},"
    "\"avatar_sha256\":\"\"}"
    "]";

static void test_parse_and_limits(void)
{
    bot_registry_t reg;
    char json[BOT_GET_JSON_MAX];
    bot_registry_init(&reg);
    CHECK(reg.count == 1);
    CHECK(strcmp(reg.bots[0].id, "groky") == 0);
    CHECK(bot_registry_parse_list(&reg, k_list, strlen(k_list)) == 0);
    CHECK(reg.count == 3);
    CHECK(strcmp(reg.bots[0].id, "groky") == 0);
    CHECK(strcmp(reg.bots[1].id, "home-bot") == 0);
    CHECK(strcmp(reg.bots[1].name, "Home") == 0);
    CHECK(reg.bots[1].alias_count == 2);
    CHECK(strcmp(reg.bots[1].aliases[0], "house") == 0);
    CHECK(strcmp(reg.bots[1].snapshot, "Kitchen light is on.") == 0);
    CHECK(reg.bots[1].updated_epoch == 1700000000);
    CHECK(bot_registry_get_json(&reg, json, sizeof(json)) > 0);
    CHECK(bot_registry_parse_saved(&reg, json, strlen(json)) == 0);
    CHECK(reg.count == 3);
    CHECK(strstr(json, "\"selected\":\"groky\"") != NULL);
    CHECK(strstr(json, "\"id\":\"home-bot\"") != NULL);
    CHECK(strstr(json, "\"id\":\"calendar-bot\"") != NULL);
    CHECK(bot_registry_parse_list(&reg, "[]", 2) == 0);
    CHECK(reg.count == 1);
    CHECK(bot_registry_parse_list(&reg, "[{\"id\":\"bad id\",\"name\":\"Nope\"}]", 32) < 0);
    CHECK(bot_registry_parse_list(&reg,
                                  "[{\"id\":\"home-bot\",\"name\":\"Home\"},{\"id\":\"home-bot\",\"name\":\"Again\"}]",
                                  80) < 0);
    {
        char big[BOT_GET_JSON_MAX + 8];
        memset(big, 'x', sizeof(big));
        big[0] = '[';
        big[sizeof(big) - 2] = ']';
        big[sizeof(big) - 1] = '\0';
        CHECK(bot_registry_parse_list(&reg, big, sizeof(big) - 1) < 0);
    }
    CHECK(bot_avatar_kind((const uint8_t *)"\x89PNG\r\n\x1a\nxxxx", 12) == BOT_AVATAR_PNG);
    CHECK(bot_avatar_kind((const uint8_t *)"\xff\xd8\xff\xe0", 4) == BOT_AVATAR_JPEG);
    CHECK(bot_avatar_kind((const uint8_t *)"GIF89a", 6) == BOT_AVATAR_NONE);
    CHECK(bot_avatar_size_ok(1));
    CHECK(bot_avatar_size_ok(BOT_AVATAR_MAX));
    CHECK(!bot_avatar_size_ok(0));
    CHECK(!bot_avatar_size_ok(BOT_AVATAR_MAX + 1));
}

static void test_alias_matching(void)
{
    bot_registry_t reg;
    bot_registry_init(&reg);
    CHECK(bot_registry_parse_list(&reg, k_list, strlen(k_list)) == 0);
    CHECK(bot_registry_match(&reg, "Home") == 1);
    CHECK(bot_registry_match(&reg, "house") == 1);
    CHECK(bot_registry_match(&reg, "LIGHTS") == 1);
    CHECK(bot_registry_match(&reg, "home-bot") == 1);
    CHECK(bot_registry_match(&reg, "Calendar") == 2);
    CHECK(bot_registry_match(&reg, "schedule") == 2);
    CHECK(bot_registry_match(&reg, "Groky") == 0);
    CHECK(bot_registry_match(&reg, "missing") < 0);
    CHECK(bot_registry_select_spoken(&reg, "house", 1000));
    CHECK(reg.selected == 1);
    CHECK(strcmp(bot_registry_webhook_bot(&reg), "home-bot") == 0);
    CHECK(bot_registry_select_spoken(&reg, "Groky", 2000));
    CHECK(reg.selected == 0);
    CHECK(bot_registry_webhook_bot(&reg) == NULL);
}

static void test_status_and_select_revert(void)
{
    bot_registry_t reg;
    char text[BOT_SNAPSHOT_MAX];
    int64_t epoch = 0;
    bot_picker_t picker;
    bot_registry_init(&reg);
    CHECK(bot_registry_parse_list(&reg, k_list, strlen(k_list)) == 0);
    {
        const char *st = "{\"text\":\"Door locked.\",\"updated_epoch\":1700007200}";
        CHECK(bot_registry_parse_status(st, strlen(st), text, sizeof(text), &epoch) == 0);
    }
    CHECK(strcmp(text, "Door locked.") == 0);
    CHECK(epoch == 1700007200);
    CHECK(bot_registry_update_status(&reg, "home-bot", text, epoch));
    CHECK(strcmp(reg.bots[1].snapshot, "Door locked.") == 0);
    CHECK(!bot_registry_update_status(&reg, "groky", "nope", 1));
    CHECK(bot_registry_select_index(&reg, 2, 1000));
    CHECK(!bot_registry_tick(&reg, 1000 + BOT_REVERT_MS - 1, false));
    CHECK(reg.selected == 2);
    CHECK(!bot_registry_tick(&reg, 1000 + 1000, true));
    CHECK(reg.selected == 2);
    CHECK(bot_registry_tick(&reg, 2000 + BOT_REVERT_MS, false));
    CHECK(reg.selected == 0);

    bot_picker_init(&picker);
    CHECK(bot_registry_parse_list(&reg, k_list, strlen(k_list)) == 0);
    CHECK(bot_picker_open(&picker, &reg, 5000));
    CHECK(bot_picker_is_open(&picker));
    bot_picker_rotate(&picker, &reg, 1, 5100);
    CHECK(picker.highlight == 1);
    CHECK(bot_picker_press(&picker, &reg, 5200));
    CHECK(!bot_picker_is_open(&picker));
    CHECK(reg.selected == 1);
    CHECK(bot_picker_open(&picker, &reg, 6000));
    CHECK(!bot_picker_tick(&picker, 6000 + BOT_PICKER_IDLE_MS - 1));
    CHECK(bot_picker_is_open(&picker));
    CHECK(bot_picker_tick(&picker, 6000 + BOT_PICKER_IDLE_MS));
    CHECK(!bot_picker_is_open(&picker));
    CHECK(bot_picker_in_top_band(10));
    CHECK(bot_picker_in_top_band(60));
    CHECK(!bot_picker_in_top_band(61));
    CHECK(!bot_picker_in_top_band(200));
    CHECK(bot_picker_top_swipe(10, 4, 90));
    CHECK(!bot_picker_top_swipe(70, 4, 90));
    CHECK(!bot_picker_top_swipe(200, 4, 90));
    CHECK(!bot_picker_top_swipe(10, 4, 20));
    CHECK(!bot_picker_top_swipe(10, 100, 90));
    CHECK(bot_picker_close_swipe(2, -90));
    CHECK(!bot_picker_close_swipe(2, 90));
    CHECK(bot_picker_hit(3, 360, 40, 720) >= 0);
}

static void test_instructions(void)
{
    bot_registry_t reg;
    char ins[BOT_INSTR_MAX];
    bot_registry_init(&reg);
    CHECK(bot_registry_parse_list(&reg, k_list, strlen(k_list)) == 0);
    CHECK(bot_registry_instructions(&reg, 1700000000, ins, sizeof(ins)) > 0);
    CHECK(strstr(ins, "talk_to_bot") != NULL);
    CHECK(strstr(ins, "back_to_groky") != NULL);
    CHECK(bot_registry_select_index(&reg, 1, 1));
    CHECK(bot_registry_instructions(&reg, 1700000000 + 60, ins, sizeof(ins)) > 0);
    CHECK(strstr(ins, "You are Home") != NULL);
    CHECK(strstr(ins, "You keep the house.") != NULL);
    CHECK(strstr(ins, "Kitchen light is on.") != NULL);
    CHECK(strstr(ins, "more than 30 minutes old") == NULL);
    CHECK(bot_registry_instructions(&reg, 1700000000 + BOT_STALE_S + 5, ins, sizeof(ins)) > 0);
    CHECK(strstr(ins, "more than 30 minutes old") != NULL);
    CHECK(bot_registry_snapshot_stale(&reg.bots[1], 1700000000 + BOT_STALE_S + 1));
    CHECK(!bot_registry_snapshot_stale(&reg.bots[1], 1700000000 + 10));
}

static void fill_repeat(char *out, size_t n, char c)
{
    memset(out, c, n);
    out[n] = '\0';
}

static void test_max_list_and_status(void)
{
    bot_registry_t reg;
    bot_registry_t before;
    char json[BOT_LIST_JSON_MAX];
    char saved[BOT_GET_JSON_MAX];
    char id[BOT_ID_MAX];
    char name[BOT_NAME_MAX];
    char alias[BOT_ALIAS_LEN];
    char persona[BOT_PERSONA_MAX];
    char snapshot[BOT_SNAPSHOT_MAX];
    char sha[BOT_SHA_HEX];
    char text[BOT_SNAPSHOT_MAX];
    char status[BOT_STATUS_JSON_MAX];
    int64_t epoch = 0;
    size_t used = 0;
    int i;
    int a;
    bot_registry_init(&reg);
    json[used++] = '[';
    for (i = 0; i < BOT_REG_MAX - 1; i++) {
        int n;
        snprintf(id, sizeof(id), "bot-%02d-xxxxxxxxxxxxxxxxxxxxxxxxx", i);
        CHECK(strlen(id) == 32);
        fill_repeat(name, BOT_NAME_MAX - 1, (char)('A' + i));
        fill_repeat(persona, BOT_PERSONA_MAX - 1, 'p');
        fill_repeat(snapshot, BOT_SNAPSHOT_MAX - 1, 's');
        fill_repeat(sha, BOT_SHA_HEX - 1, 'a');
        n = snprintf(json + used, sizeof(json) - used,
                     "%s{\"id\":\"%s\",\"name\":\"%s\",\"aliases\":[", i == 0 ? "" : ",", id, name);
        CHECK(n > 0 && (size_t)n < sizeof(json) - used);
        used += (size_t)n;
        for (a = 0; a < BOT_ALIAS_MAX; a++) {
            fill_repeat(alias, BOT_ALIAS_LEN - 1, (char)('a' + a));
            n = snprintf(json + used, sizeof(json) - used, "%s\"%s\"", a == 0 ? "" : ",", alias);
            CHECK(n > 0 && (size_t)n < sizeof(json) - used);
            used += (size_t)n;
        }
        n = snprintf(json + used, sizeof(json) - used,
                     "],\"persona\":\"%s\",\"snapshot\":{\"text\":\"%s\",\"updated_epoch\":1700000000},"
                     "\"avatar_sha256\":\"%s\"}",
                     persona, snapshot, sha);
        CHECK(n > 0 && (size_t)n < sizeof(json) - used);
        used += (size_t)n;
    }
    CHECK(used + 2 < sizeof(json));
    json[used++] = ']';
    json[used] = '\0';
    CHECK(used < BOT_LIST_JSON_MAX);
    CHECK(bot_registry_parse_list(&reg, json, used) == 0);
    CHECK(reg.count == BOT_REG_MAX);
    CHECK(strcmp(reg.bots[0].id, "groky") == 0);
    CHECK(strlen(reg.bots[1].id) == 32);
    CHECK(strlen(reg.bots[1].name) == BOT_NAME_MAX - 1);
    CHECK(reg.bots[1].alias_count == BOT_ALIAS_MAX);
    CHECK(strlen(reg.bots[1].aliases[0]) == BOT_ALIAS_LEN - 1);
    CHECK(strlen(reg.bots[1].persona) == BOT_PERSONA_MAX - 1);
    CHECK(strlen(reg.bots[1].snapshot) == BOT_SNAPSHOT_MAX - 1);
    CHECK(strlen(reg.bots[BOT_REG_MAX - 1].id) == 32);
    CHECK(bot_registry_get_json(&reg, saved, sizeof(saved)) > 0);
    CHECK(bot_registry_parse_saved(&reg, saved, strlen(saved)) == 0);
    CHECK(reg.count == BOT_REG_MAX);
    CHECK(strlen(reg.bots[2].snapshot) == BOT_SNAPSHOT_MAX - 1);
    before = reg;
    CHECK(bot_registry_parse_list(&reg, "[{\"id\":\"bad id\",\"name\":\"Nope\"}]", 32) < 0);
    CHECK(reg.count == before.count);
    CHECK(strcmp(reg.bots[1].id, before.bots[1].id) == 0);
    fill_repeat(snapshot, BOT_SNAPSHOT_MAX - 1, 't');
    snprintf(status, sizeof(status), "{\"text\":\"%s\",\"updated_epoch\":1700009999}", snapshot);
    CHECK(bot_registry_parse_status(status, strlen(status), text, sizeof(text), &epoch) == 0);
    CHECK(strlen(text) == BOT_SNAPSHOT_MAX - 1);
    CHECK(epoch == 1700009999);
    CHECK(bot_registry_update_status(&reg, reg.bots[1].id, text, epoch));
    CHECK(strcmp(reg.bots[1].snapshot, snapshot) == 0);
    CHECK(reg.bots[1].updated_epoch == 1700009999);
    CHECK(!bot_registry_update_status(&reg, "groky", text, epoch));
}

static void test_face_paint_on_change(void)
{
    bot_face_seen_t seen;
    uint8_t a[16 * 16 * 3];
    uint8_t b[16 * 16 * 3];
    static const uint8_t png[] = {
        0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52,
        0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x08, 0x08, 0x06, 0x00, 0x00, 0x00, 0xc4, 0x0f, 0xbe,
        0x8b, 0x00, 0x00, 0x00, 0x1a, 0x49, 0x44, 0x41, 0x54, 0x78, 0xda, 0x63, 0xf8, 0xcf, 0xc0, 0xc0,
        0x80, 0x0f, 0x43, 0x88, 0x2d, 0x01, 0xff, 0xb1, 0xe1, 0xa1, 0xa5, 0x00, 0x1f, 0x06, 0x00, 0xb8,
        0x59, 0x64, 0x51, 0x5f, 0xe9, 0x49, 0xf6, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae,
        0x42, 0x60, 0x82,
    };
    uint8_t decoded[8 * 8 * 3];
    bot_face_seen_init(&seen);
    CHECK(bot_face_seen_update(&seen, BOT_FACE_GROKY, 0, 0, 1, 0, false) == BOT_PAINT_HIDE);
    CHECK(bot_face_seen_update(&seen, BOT_FACE_GROKY, 0, 0, 1, 0, false) == BOT_PAINT_NONE);
    CHECK(bot_face_seen_update(&seen, BOT_FACE_GROKY, 0, 0, 1, 1, false) == BOT_PAINT_NONE);
    CHECK(bot_face_seen_update(&seen, BOT_FACE_PICKER, 0, 0, 3, 0, false) == (BOT_PAINT_RING | BOT_PAINT_HIDE));
    CHECK(bot_face_seen_update(&seen, BOT_FACE_PICKER, 0, 0, 3, 0, false) == BOT_PAINT_NONE);
    CHECK(bot_face_seen_update(&seen, BOT_FACE_PICKER, 0, 1, 3, 0, false) == BOT_PAINT_RING);
    CHECK(bot_face_seen_update(&seen, BOT_FACE_PICKER, 0, 1, 3, 0, false) == BOT_PAINT_NONE);
    CHECK(bot_face_seen_update(&seen, BOT_FACE_BOT, 1, 0, 3, 0, false) == BOT_PAINT_FACE);
    CHECK(bot_face_seen_update(&seen, BOT_FACE_BOT, 1, 0, 3, 0, false) == BOT_PAINT_NONE);
    CHECK(bot_face_seen_update(&seen, BOT_FACE_BOT, 1, 0, 3, 2, false) == BOT_PAINT_FACE);
    CHECK(bot_face_seen_update(&seen, BOT_FACE_GROKY, 0, 0, 3, 0, false) == BOT_PAINT_HIDE);
    CHECK(bot_face_seen_update(&seen, BOT_FACE_GROKY, 0, 0, 3, 0, false) == BOT_PAINT_NONE);
    CHECK(bot_avatar_rgb565(0x54, 0xB9, 0xA6) ==
          (uint16_t)(((0x54u >> 3) << 11) | ((0xB9u >> 2) << 5) | (0xA6u >> 3)));
    CHECK(bot_avatar_rgb565(0xFF, 0xFF, 0xFF) == 0xFFFF);
    CHECK(bot_avatar_rgb565(0x00, 0x00, 0x00) == 0);
    CHECK(bot_avatar_rgb565(0x00, 0xFF, 0xFF) == 0x07FF);
    bot_avatar_placeholder(a, 16, 'G');
    bot_avatar_placeholder(b, 16, 'G');
    CHECK(memcmp(a, b, sizeof(a)) == 0);
    CHECK(a[16 * 16 * 2] == 0);
    CHECK(a[16 * 16 * 2 + 8 * 16 + 8] == 255);
    {
        int letter = 0;
        uint16_t ink = bot_avatar_rgb565(0xF4, 0xF1, 0xEA);
        for (int i = 0; i < 16 * 16; i++) {
            if (((uint16_t *)a)[i] == ink) {
                letter++;
            }
        }
        CHECK(letter > 8);
    }
    CHECK(bot_avatar_ink('G') != bot_avatar_ink('A'));
    CHECK(bot_avatar_decode(png, sizeof(png), decoded, 8));
    CHECK(decoded[8 * 8 * 2] == 0);
    CHECK(decoded[8 * 8 * 2 + 4 * 8 + 4] > 200);
    CHECK(((uint16_t *)decoded)[4 * 8 + 4] == bot_avatar_rgb565(0, 180, 80));
}

int main(void)
{
    test_parse_and_limits();
    test_alias_matching();
    test_status_and_select_revert();
    test_instructions();
    test_max_list_and_status();
    test_face_paint_on_change();
    if (failures) {
        fprintf(stderr, "%d bot registry checks failed\n", failures);
        return 1;
    }
    printf("bot registry checks passed\n");
    return 0;
}
