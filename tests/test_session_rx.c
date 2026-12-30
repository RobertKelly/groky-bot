#include "bot_registry.h"
#include "cJSON.h"
#include "local_bots.h"
#include "local_settings.h"
#include "local_timers.h"
#include "voice_persona.h"
#include "voice_rx.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

static void check(const char *name, int cond)
{
    if (!cond) {
        fprintf(stderr, "FAIL %s\n", name);
        failures++;
    }
}

static void add_tool_json(cJSON *tools, const char *name, const char *description, const char *params)
{
    cJSON *tool = cJSON_CreateObject();
    cJSON_AddStringToObject(tool, "type", "function");
    cJSON_AddStringToObject(tool, "name", name);
    cJSON_AddStringToObject(tool, "description", description);
    cJSON *parsed = cJSON_Parse(params);
    if (parsed != NULL) {
        cJSON_AddItemToObject(tool, "parameters", parsed);
    }
    cJSON_AddItemToArray(tools, tool);
}

static cJSON *make_tool(const char *name, const char *description, const char *prop, const char *prop_type,
                        const char *prop_desc)
{
    cJSON *tool = cJSON_CreateObject();
    cJSON_AddStringToObject(tool, "type", "function");
    cJSON_AddStringToObject(tool, "name", name);
    cJSON_AddStringToObject(tool, "description", description);
    cJSON *params = cJSON_AddObjectToObject(tool, "parameters");
    cJSON_AddStringToObject(params, "type", "object");
    cJSON *props = cJSON_AddObjectToObject(params, "properties");
    cJSON *field = cJSON_AddObjectToObject(props, prop);
    cJSON_AddStringToObject(field, "type", prop_type);
    cJSON_AddStringToObject(field, "description", prop_desc);
    cJSON *required = cJSON_AddArrayToObject(params, "required");
    cJSON_AddItemToArray(required, cJSON_CreateString(prop));
    return tool;
}

static bool session_has_tool(void *ctx, const char *name)
{
    const cJSON *t = NULL;
    cJSON_ArrayForEach(t, (const cJSON *)ctx) {
        const cJSON *n = cJSON_GetObjectItemCaseSensitive(t, "name");
        if (cJSON_IsString(n) && n->valuestring != NULL && strcmp(n->valuestring, name) == 0) {
            return true;
        }
    }
    return false;
}

static void set_instructions(cJSON *session, const char *text)
{
    cJSON_DeleteItemFromObjectCaseSensitive(session, "instructions");
    cJSON_AddStringToObject(session, "instructions", text);
}

static cJSON *build_tuned_session(const char *extra)
{
    const char *base =
        "You are Groky, a round desktop assistant. Speak in the first person as Groky. Answer in one or two spoken sentences.";
    size_t n = strlen(base) + strlen(VOICE_PERSONA_ASK_CONTRACT) + strlen(VOICE_PERSONA_INSTANT_CONTRACT) + 1;
    char *instructions = malloc(n);
    cJSON *root;
    cJSON *session;
    cJSON *tools;
    cJSON *ins;
    const char *cur;
    char *merged;
    local_bots_extras_t extras;

    snprintf(instructions, n, "%s%s%s", base, VOICE_PERSONA_ASK_CONTRACT, VOICE_PERSONA_INSTANT_CONTRACT);
    root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "type", "session.update");
    session = cJSON_AddObjectToObject(root, "session");
    cJSON_AddStringToObject(session, "voice", "eve");
    cJSON_AddStringToObject(session, "instructions", instructions);
    free(instructions);
    cJSON *reasoning = cJSON_AddObjectToObject(session, "reasoning");
    cJSON_AddStringToObject(reasoning, "effort", "none");
    cJSON *turn = cJSON_AddObjectToObject(session, "turn_detection");
    cJSON_AddStringToObject(turn, "type", "server_vad");
    cJSON_AddNumberToObject(turn, "silence_duration_ms", 700);
    cJSON *audio = cJSON_AddObjectToObject(session, "audio");
    cJSON *input = cJSON_AddObjectToObject(audio, "input");
    cJSON *in_fmt = cJSON_AddObjectToObject(input, "format");
    cJSON_AddStringToObject(in_fmt, "type", "audio/pcm");
    cJSON_AddNumberToObject(in_fmt, "rate", 16000);
    cJSON_AddStringToObject(input, "transport", "binary");
    cJSON *output = cJSON_AddObjectToObject(audio, "output");
    cJSON *out_fmt = cJSON_AddObjectToObject(output, "format");
    cJSON_AddStringToObject(out_fmt, "type", "audio/pcm");
    cJSON_AddNumberToObject(out_fmt, "rate", 16000);
    cJSON_AddStringToObject(output, "transport", "binary");
    tools = cJSON_AddArrayToObject(session, "tools");
    cJSON_AddItemToArray(tools, make_tool("ask_grok_bot", VOICE_PERSONA_ASK_TOOL_DESC, "request", "string",
                                          VOICE_PERSONA_ASK_TOOL_ARG));
    add_tool_json(tools, "get_time", "Get the current local time. Call it only when the person asks what time it is.",
                  "{\"type\":\"object\",\"properties\":{}}");
    cJSON_AddItemToArray(tools, make_tool("set_volume", "Set Groky's speaker volume. 0 is silent, 100 is full.", "level",
                                          "integer", "Volume from 0 to 100."));
    cJSON_AddItemToArray(tools, make_tool(
                                    "set_voice",
                                    "Switch Groky's speaking voice to one of the 28 built-in xAI Realtime voices.",
                                    "voice", "string",
                                    "Voice name (case-insensitive, e.g. ara, eve, leo, rex, sal, luna, orion)."));
    add_tool_json(tools, "list_voices", "List all 28 available xAI Realtime voices and the currently active voice.",
                  "{\"type\":\"object\",\"properties\":{}}");
    add_tool_json(tools, "set_timer", "Start a countdown ring on Groky.",
                  "{\"type\":\"object\",\"properties\":{\"label\":{\"type\":\"string\"},\"seconds\":{\"type\":\"integer\"}},"
                  "\"required\":[\"label\",\"seconds\"]}");
    add_tool_json(tools, "cancel_timer",
                  "Cancel a countdown by its id or its name. Leave out the id to cancel the only running timer.",
                  "{\"type\":\"object\",\"properties\":{\"id\":{\"type\":\"string\","
                  "\"description\":\"Timer id from set_timer, or the timer's name. Optional if only one timer is running.\"},"
                  "\"label\":{\"type\":\"string\",\"description\":\"The timer's name, if the id is not known.\"}}}");
    add_tool_json(tools, "list_timers", "List the countdown timers that are running, with their names and ids.",
                  "{\"type\":\"object\",\"properties\":{}}");
    {
        cJSON *web = cJSON_CreateObject();
        cJSON_AddStringToObject(web, "type", "web_search");
        cJSON_AddItemToArray(tools, web);
        cJSON *xs = cJSON_CreateObject();
        cJSON_AddStringToObject(xs, "type", "x_search");
        cJSON_AddItemToArray(tools, xs);
    }

    ins = cJSON_GetObjectItemCaseSensitive(session, "instructions");
    cur = ins->valuestring;
    n = strlen(cur) + strlen(LOCAL_TIMER_INSTRUCTIONS) + 1;
    merged = malloc(n);
    snprintf(merged, n, "%s%s", cur, LOCAL_TIMER_INSTRUCTIONS);
    set_instructions(session, merged);
    free(merged);

    ins = cJSON_GetObjectItemCaseSensitive(session, "instructions");
    cur = ins->valuestring;
    local_bots_grokbot_extras(false, session_has_tool, tools, cur, &extras);
    for (size_t i = 0; i < extras.tool_count; i++) {
        add_tool_json(tools, extras.tools[i]->name, extras.tools[i]->description, extras.tools[i]->parameters);
    }
    if (extras.rule_count > 0) {
        n = strlen(cur) + 1;
        for (size_t i = 0; i < extras.rule_count; i++) {
            n += strlen(extras.rules[i]);
        }
        merged = malloc(n);
        size_t at = (size_t)snprintf(merged, n, "%s", cur);
        for (size_t i = 0; i < extras.rule_count && at < n; i++) {
            at += (size_t)snprintf(merged + at, n - at, "%s", extras.rules[i]);
        }
        set_instructions(session, merged);
        free(merged);
    }

    add_tool_json(tools, "talk_to_bot",
                  "Switch Groky to another bot so the live voice session talks as that bot. "
                  "Use it when the person says talk to a bot by name or alias.",
                  "{\"type\":\"object\",\"properties\":{\"name\":{\"type\":\"string\","
                  "\"description\":\"Bot name, alias or id.\"}},\"required\":[\"name\"]}");
    add_tool_json(tools, "back_to_groky", "Switch the live voice session back to Groky.",
                  "{\"type\":\"object\",\"properties\":{}}");
    if (extra != NULL && extra[0] != '\0') {
        ins = cJSON_GetObjectItemCaseSensitive(session, "instructions");
        cur = ins->valuestring;
        n = strlen(cur) + strlen(extra) + 1;
        merged = malloc(n);
        snprintf(merged, n, "%s%s", cur, extra);
        set_instructions(session, merged);
        free(merged);
    }
    return root;
}

static size_t printed_len(cJSON *root)
{
    char *printed = cJSON_PrintUnformatted(root);
    size_t n = printed != NULL ? strlen(printed) : 0;
    cJSON_free(printed);
    return n;
}

static size_t updated_len(cJSON *update)
{
    cJSON *session = cJSON_GetObjectItemCaseSensitive(update, "session");
    cJSON *event = cJSON_CreateObject();
    char *printed;
    size_t n;
    cJSON_AddStringToObject(event, "type", "session.updated");
    cJSON_AddStringToObject(event, "event_id", "event_0123456789abcdef");
    cJSON_AddItemToObject(event, "session", cJSON_Duplicate(session, true));
    printed = cJSON_PrintUnformatted(event);
    n = printed != NULL ? strlen(printed) : 0;
    cJSON_free(printed);
    cJSON_Delete(event);
    return n;
}

int main(void)
{
    bot_registry_t reg;
    char extra[BOT_INSTR_MAX];
    cJSON *root;
    cJSON *parsed;
    char *printed;
    size_t n;

    bot_registry_init(&reg);
    check("groky picker instructions fit", bot_registry_instructions(&reg, 0, extra, sizeof(extra)) > 0);
    root = build_tuned_session(extra);
    n = printed_len(root);
    check("groky picker session.update fits the receive buffer", n > 0 && n < VOICE_JSON_RX_MAX);
    check("groky picker session.updated fits the receive buffer", updated_len(root) < VOICE_JSON_RX_MAX);
    printed = cJSON_PrintUnformatted(root);
    parsed = printed != NULL ? cJSON_Parse(printed) : NULL;
    check("groky picker session.update is valid json", parsed != NULL);
    cJSON_Delete(parsed);
    cJSON_free(printed);
    cJSON_Delete(root);

    memset(&reg.bots[1], 0, sizeof(reg.bots[1]));
    snprintf(reg.bots[1].id, sizeof(reg.bots[1].id), "home-bot");
    snprintf(reg.bots[1].name, sizeof(reg.bots[1].name), "Home");
    snprintf(reg.bots[1].persona, sizeof(reg.bots[1].persona), "Say \"hello\".\nKeep it short.");
    snprintf(reg.bots[1].snapshot, sizeof(reg.bots[1].snapshot), "Door \"locked\".\nLights off.");
    reg.bots[1].updated_epoch = 1700000000;
    reg.count = 2;
    reg.selected = 1;
    check("selected bot instructions fit", bot_registry_instructions(&reg, 1700000100, extra, sizeof(extra)) > 0);
    check("selected bot instructions keep the quote", strstr(extra, "\"hello\"") != NULL);
    check("selected bot instructions keep the newline", strchr(extra, '\n') != NULL);
    root = build_tuned_session(extra);
    printed = cJSON_PrintUnformatted(root);
    parsed = printed != NULL ? cJSON_Parse(printed) : NULL;
    check("quoted snapshot session.update is valid json", parsed != NULL);
    if (parsed != NULL) {
        cJSON *session = cJSON_GetObjectItemCaseSensitive(parsed, "session");
        cJSON *ins = cJSON_IsObject(session) ? cJSON_GetObjectItemCaseSensitive(session, "instructions") : NULL;
        check("quoted snapshot survives json round trip",
              cJSON_IsString(ins) && ins->valuestring != NULL && strstr(ins->valuestring, "Door \"locked\".") != NULL);
    }
    cJSON_Delete(parsed);
    cJSON_free(printed);
    cJSON_Delete(root);

    memset(reg.bots[1].persona, 'p', BOT_PERSONA_MAX - 1);
    reg.bots[1].persona[BOT_PERSONA_MAX - 1] = '\0';
    memset(reg.bots[1].snapshot, 's', BOT_SNAPSHOT_MAX - 1);
    reg.bots[1].snapshot[BOT_SNAPSHOT_MAX - 1] = '\0';
    check("max selected bot instructions fit", bot_registry_instructions(&reg, 1700004000, extra, sizeof(extra)) > 0);
    root = build_tuned_session(extra);
    check("max selected bot session.update fits the receive buffer", printed_len(root) < VOICE_JSON_RX_MAX);
    check("max selected bot session.updated fits the receive buffer", updated_len(root) + 512 < VOICE_JSON_RX_MAX);
    cJSON_Delete(root);

    if (failures) {
        fprintf(stderr, "%d session receive checks failed\n", failures);
        return 1;
    }
    printf("session receive checks passed\n");
    return 0;
}
