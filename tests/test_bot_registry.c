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
        char big[BOT_LIST_JSON_MAX + 8];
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
    CHECK(bot_picker_top_swipe(10, 4, 90));
    CHECK(!bot_picker_top_swipe(200, 4, 90));
    CHECK(!bot_picker_top_swipe(10, 4, 20));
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

int main(void)
{
    test_parse_and_limits();
    test_alias_matching();
    test_status_and_select_revert();
    test_instructions();
    if (failures) {
        fprintf(stderr, "%d bot registry checks failed\n", failures);
        return 1;
    }
    printf("bot registry checks passed\n");
    return 0;
}
