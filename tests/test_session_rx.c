#include "bot_registry.h"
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

static int json_escape(char *out, size_t cap, const char *src)
{
    size_t n = 0;
    if (out == NULL || cap == 0) {
        return -1;
    }
    if (src == NULL) {
        src = "";
    }
    for (; *src != '\0'; src++) {
        unsigned char c = (unsigned char)*src;
        char piece[8];
        const char *rep = NULL;
        size_t r;
        if (c == '"' || c == '\\') {
            piece[0] = '\\';
            piece[1] = (char)c;
            piece[2] = '\0';
            rep = piece;
        } else if (c == '\n') {
            rep = "\\n";
        } else if (c == '\r') {
            rep = "\\r";
        } else if (c == '\t') {
            rep = "\\t";
        } else if (c < 0x20) {
            snprintf(piece, sizeof(piece), "\\u%04x", c);
            rep = piece;
        }
        if (rep != NULL) {
            r = strlen(rep);
            if (n + r >= cap) {
                return -1;
            }
            memcpy(out + n, rep, r);
            n += r;
        } else {
            if (n + 1 >= cap) {
                return -1;
            }
            out[n++] = (char)c;
        }
    }
    out[n] = '\0';
    return (int)n;
}

static int append(char *out, size_t cap, size_t *used, const char *text)
{
    size_t n = strlen(text);
    if (*used + n >= cap) {
        return -1;
    }
    memcpy(out + *used, text, n);
    *used += n;
    out[*used] = '\0';
    return 0;
}

static int append_tool(char *out, size_t cap, size_t *used, const char *name, const char *description,
                       const char *params)
{
    char desc[512];
    if (json_escape(desc, sizeof(desc), description) < 0) {
        return -1;
    }
    if (append(out, cap, used, "{\"type\":\"function\",\"name\":\"") < 0 ||
        append(out, cap, used, name) < 0 || append(out, cap, used, "\",\"description\":\"") < 0 ||
        append(out, cap, used, desc) < 0 || append(out, cap, used, "\",\"parameters\":") < 0 ||
        append(out, cap, used, params) < 0 || append(out, cap, used, "}") < 0) {
        return -1;
    }
    return 0;
}

static int build_instructions(const char *extra, char *out, size_t cap)
{
    const char *base =
        "You are Groky, a round desktop assistant. Speak in the first person as Groky. Answer in one or two spoken sentences.";
    size_t n = 0;
    out[0] = '\0';
    if (append(out, cap, &n, base) < 0 || append(out, cap, &n, VOICE_PERSONA_ASK_CONTRACT) < 0 ||
        append(out, cap, &n, VOICE_PERSONA_INSTANT_CONTRACT) < 0 ||
        append(out, cap, &n, LOCAL_TIMER_INSTRUCTIONS) < 0 || append(out, cap, &n, LOCAL_BOTS_RULE) < 0 ||
        append(out, cap, &n, LOCAL_BOTS_STATUS_RULE) < 0 || append(out, cap, &n, LOCAL_GROKBOT_NOTES_RULE) < 0) {
        return -1;
    }
    if (extra != NULL && extra[0] != '\0' && append(out, cap, &n, extra) < 0) {
        return -1;
    }
    return (int)n;
}

static int build_session_update(const char *extra, char *out, size_t cap)
{
    char instructions[8192];
    char escaped[16384];
    size_t used = 0;
    if (build_instructions(extra, instructions, sizeof(instructions)) < 0 ||
        json_escape(escaped, sizeof(escaped), instructions) < 0) {
        return -1;
    }
    out[0] = '\0';
    if (append(out, cap, &used, "{\"type\":\"session.update\",\"session\":{\"voice\":\"eve\",\"instructions\":\"") < 0 ||
        append(out, cap, &used, escaped) < 0 ||
        append(out, cap, &used,
               "\",\"reasoning\":{\"effort\":\"none\"},\"turn_detection\":{\"type\":\"server_vad\",\"silence_duration_ms\":700},"
               "\"audio\":{\"input\":{\"format\":{\"type\":\"audio/pcm\",\"rate\":16000},\"transport\":\"binary\"},"
               "\"output\":{\"format\":{\"type\":\"audio/pcm\",\"rate\":16000},\"transport\":\"binary\"}},\"tools\":[") < 0) {
        return -1;
    }
    if (append_tool(out, cap, &used, "ask_grok_bot", VOICE_PERSONA_ASK_TOOL_DESC,
                    "{\"type\":\"object\",\"properties\":{\"request\":{\"type\":\"string\",\"description\":\"What to look up, in one sentence.\"}},\"required\":[\"request\"]}") < 0 ||
        append(out, cap, &used, ",") < 0 ||
        append_tool(out, cap, &used, "get_time",
                    "Get the current local time. Call it only when the person asks what time it is.",
                    "{\"type\":\"object\",\"properties\":{}}") < 0 ||
        append(out, cap, &used, ",") < 0 ||
        append_tool(out, cap, &used, "set_volume", "Set Groky's speaker volume. 0 is silent, 100 is full.",
                    "{\"type\":\"object\",\"properties\":{\"level\":{\"type\":\"integer\",\"description\":\"Volume from 0 to 100.\"}},\"required\":[\"level\"]}") < 0 ||
        append(out, cap, &used, ",") < 0 ||
        append_tool(out, cap, &used, "set_voice",
                    "Switch Groky's speaking voice to one of the 28 built-in xAI Realtime voices.",
                    "{\"type\":\"object\",\"properties\":{\"voice\":{\"type\":\"string\",\"description\":\"Voice name (case-insensitive, e.g. ara, eve, leo, rex, sal, luna, orion).\"}},\"required\":[\"voice\"]}") < 0 ||
        append(out, cap, &used, ",") < 0 ||
        append_tool(out, cap, &used, "list_voices",
                    "List all 28 available xAI Realtime voices and the currently active voice.",
                    "{\"type\":\"object\",\"properties\":{}}") < 0 ||
        append(out, cap, &used, ",") < 0 ||
        append_tool(out, cap, &used, "set_timer", "Start a countdown ring on Groky.",
                    "{\"type\":\"object\",\"properties\":{\"label\":{\"type\":\"string\"},\"seconds\":{\"type\":\"integer\"}},\"required\":[\"label\",\"seconds\"]}") < 0 ||
        append(out, cap, &used, ",") < 0 ||
        append_tool(out, cap, &used, "cancel_timer",
                    "Cancel a countdown by its id or its name. Leave out the id to cancel the only running timer.",
                    "{\"type\":\"object\",\"properties\":{\"id\":{\"type\":\"string\",\"description\":\"Timer id from set_timer, or the timer's name. Optional if only one timer is running.\"},\"label\":{\"type\":\"string\",\"description\":\"The timer's name, if the id is not known.\"}}}") < 0 ||
        append(out, cap, &used, ",") < 0 ||
        append_tool(out, cap, &used, "list_timers",
                    "List the countdown timers that are running, with their names and ids.",
                    "{\"type\":\"object\",\"properties\":{}}") < 0 ||
        append(out, cap, &used, ",{\"type\":\"web_search\"},{\"type\":\"x_search\"},") < 0 ||
        append_tool(out, cap, &used, LOCAL_ASK_BOT_TOOL.name, LOCAL_ASK_BOT_TOOL.description,
                    LOCAL_ASK_BOT_TOOL.parameters) < 0 ||
        append(out, cap, &used, ",") < 0 ||
        append_tool(out, cap, &used, LOCAL_LIST_BOTS_TOOL.name, LOCAL_LIST_BOTS_TOOL.description,
                    LOCAL_LIST_BOTS_TOOL.parameters) < 0 ||
        append(out, cap, &used, ",") < 0 ||
        append_tool(out, cap, &used, LOCAL_SET_DEFAULT_BOT_TOOL.name, LOCAL_SET_DEFAULT_BOT_TOOL.description,
                    LOCAL_SET_DEFAULT_BOT_TOOL.parameters) < 0 ||
        append(out, cap, &used, ",") < 0 ||
        append_tool(out, cap, &used, LOCAL_BOT_STATUS_TOOL.name, LOCAL_BOT_STATUS_TOOL.description,
                    LOCAL_BOT_STATUS_TOOL.parameters) < 0 ||
        append(out, cap, &used, ",") < 0 ||
        append_tool(out, cap, &used, LOCAL_REMIND_ME_TOOL.name, LOCAL_REMIND_ME_TOOL.description,
                    LOCAL_REMIND_ME_TOOL.parameters) < 0 ||
        append(out, cap, &used, ",") < 0 ||
        append_tool(out, cap, &used, LOCAL_NOTE_TOOL.name, LOCAL_NOTE_TOOL.description, LOCAL_NOTE_TOOL.parameters) < 0 ||
        append(out, cap, &used, ",") < 0 ||
        append_tool(out, cap, &used, LOCAL_READ_NOTES_TOOL.name, LOCAL_READ_NOTES_TOOL.description,
                    LOCAL_READ_NOTES_TOOL.parameters) < 0 ||
        append(out, cap, &used, ",") < 0 ||
        append_tool(out, cap, &used, LOCAL_GET_BRIEFING_TOOL.name, LOCAL_GET_BRIEFING_TOOL.description,
                    LOCAL_GET_BRIEFING_TOOL.parameters) < 0 ||
        append(out, cap, &used, ",") < 0 ||
        append_tool(out, cap, &used, "talk_to_bot",
                    "Switch Groky to another bot so the live voice session talks as that bot. "
                    "Use it when the person says talk to a bot by name or alias.",
                    "{\"type\":\"object\",\"properties\":{\"name\":{\"type\":\"string\",\"description\":\"Bot name, alias or id.\"}},\"required\":[\"name\"]}") < 0 ||
        append(out, cap, &used, ",") < 0 ||
        append_tool(out, cap, &used, "back_to_groky", "Switch the live voice session back to Groky.",
                    "{\"type\":\"object\",\"properties\":{}}") < 0 ||
        append(out, cap, &used, "]}}") < 0) {
        return -1;
    }
    return (int)used;
}

static int json_text_ok(const char *json)
{
    int depth = 0;
    int in_string = 0;
    int escape = 0;
    if (json == NULL || json[0] != '{') {
        return 0;
    }
    for (; *json != '\0'; json++) {
        unsigned char c = (unsigned char)*json;
        if (in_string) {
            if (escape) {
                escape = 0;
                continue;
            }
            if (c == '\\') {
                escape = 1;
                continue;
            }
            if (c == '"') {
                in_string = 0;
                continue;
            }
            if (c < 0x20) {
                return 0;
            }
            continue;
        }
        if (c == '"') {
            in_string = 1;
        } else if (c == '{' || c == '[') {
            depth++;
        } else if (c == '}' || c == ']') {
            depth--;
            if (depth < 0) {
                return 0;
            }
        }
    }
    return !in_string && !escape && depth == 0;
}

static size_t updated_len(const char *update)
{
    const char *session = strstr(update, "\"session\":");
    size_t n;
    if (session == NULL) {
        return 0;
    }
    session += strlen("\"session\":");
    n = strlen("{\"type\":\"session.updated\",\"event_id\":\"event_0123456789abcdef\",\"session\":");
    n += strlen(session);
    return n;
}

int main(void)
{
    bot_registry_t reg;
    char extra[BOT_INSTR_MAX];
    char payload[VOICE_JSON_RX_MAX + 2048];
    int n;

    bot_registry_init(&reg);
    check("groky picker instructions fit", bot_registry_instructions(&reg, 0, extra, sizeof(extra)) > 0);
    n = build_session_update(extra, payload, sizeof(payload));
    check("groky picker session.update is built", n > 0);
    check("groky picker session.update is valid json", json_text_ok(payload));
    check("groky picker session.update fits the receive buffer", n > 0 && (size_t)n < VOICE_JSON_RX_MAX);
    check("groky picker session.updated fits the receive buffer", updated_len(payload) < VOICE_JSON_RX_MAX);
    check("a server session.updated with extra fields exceeds the old 8192 receive buffer",
          updated_len(payload) + 64 > 8192);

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
    n = build_session_update(extra, payload, sizeof(payload));
    check("quoted snapshot session.update is valid json", n > 0 && json_text_ok(payload));
    check("quoted snapshot is escaped in session.update", strstr(payload, "Door \\\"locked\\\".\\nLights off.") != NULL);
    check("quoted snapshot session.update fits the receive buffer", n > 0 && (size_t)n < VOICE_JSON_RX_MAX);

    memset(reg.bots[1].persona, 'p', BOT_PERSONA_MAX - 1);
    reg.bots[1].persona[BOT_PERSONA_MAX - 1] = '\0';
    memset(reg.bots[1].snapshot, 's', BOT_SNAPSHOT_MAX - 1);
    reg.bots[1].snapshot[BOT_SNAPSHOT_MAX - 1] = '\0';
    check("max selected bot instructions fit", bot_registry_instructions(&reg, 1700004000, extra, sizeof(extra)) > 0);
    n = build_session_update(extra, payload, sizeof(payload));
    check("max selected bot session.update fits the receive buffer", n > 0 && (size_t)n < VOICE_JSON_RX_MAX);
    check("max selected bot session.updated fits the receive buffer", updated_len(payload) + 512 < VOICE_JSON_RX_MAX);

    if (failures) {
        fprintf(stderr, "%d session receive checks failed\n", failures);
        return 1;
    }
    printf("session receive checks passed\n");
    return 0;
}
