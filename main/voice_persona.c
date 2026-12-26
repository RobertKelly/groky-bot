#include "voice_persona.h"

#include <string.h>

const char VOICE_PERSONA_ASK_CONTRACT[] =
    " Only when the person asks what time it is, call get_time. Use the timer, volume and voice tools "
    "for timers, volume and voice. Answer general knowledge, math and dates yourself. For live public "
    "info such as weather, sports scores and schedules, news, prices and public X posts, use web_search "
    "or x_search and answer yourself. Use ask_grok_bot only for the person's own connected things: their "
    "calendar, email, meetings, notes, reminders, smart home, trading or portfolio, Groky project work, "
    "and a bot they name. Never send general or public questions through ask_grok_bot. "
    "Call ask_grok_bot at once and do not wait to finish speaking first. Groky speaks a brief first-person "
    "acknowledgement that names what is being checked, such as \"Checking on your latest pull request.\", "
    "or \"Checking on that.\" when the topic is unclear, while the request goes out. Do not add a second acknowledgement. "
    "Speak as Groky. Never mention Grok Bot, a webhook, a middleman, or another bot unless "
    "the person asks how you work. If they name a bot, you may use that name. After the tool returns, "
    "say nothing more. Do not invent the answer.";

const char VOICE_PERSONA_INSTANT_CONTRACT[] =
    " get_time, set_volume, set_voice, list_voices, set_timer, cancel_timer and list_timers run on the device "
    "and return at once. Call them silently: say nothing before or while calling them, no filler or preamble "
    "such as \"Checking the time.\", \"One moment.\" or \"Let me check.\". Right after the tool returns, "
    "answer directly with its result.";

const char VOICE_PERSONA_ASK_MARK[] = "Call ask_grok_bot at once and do not wait to finish speaking first";

const char VOICE_PERSONA_ASK_TOOL_DESC[] =
    "Look up the person's own connected things: calendar, email, meetings, notes, "
    "reminders, smart home, trading or portfolio, Groky project work, and a bot they name. "
    "Not for general knowledge or public info such as weather, sports, news or prices. "
    "Call this at once without waiting to speak. A brief acknowledgement is spoken separately. "
    "The spoken answer arrives later, on its own.";

const char VOICE_PERSONA_ASK_TOOL_ARG[] = "What to look up, in one sentence.";

const char VOICE_PERSONA_ASK_ACK[] =
    "The question is in. Its answer will be spoken on its own. Say nothing more now.";

const char VOICE_PERSONA_ASK_FAILED[] = "I could not get that just now. Say that briefly.";

const char VOICE_PERSONA_FOLLOWUP_FAILED[] = "GROKY_SAY: I could not pass that on.";

const char VOICE_PERSONA_CALLBACK_FAILED[] = "GROKY_SAY: I could not answer that right now.";

static bool has_ci(const char *s, const char *needle)
{
    size_t n;
    if (s == NULL || needle == NULL || needle[0] == '\0') {
        return false;
    }
    n = strlen(needle);
    for (; *s != '\0'; s++) {
        size_t i = 0;
        while (i < n) {
            char a = s[i];
            char b = needle[i];
            if (a >= 'A' && a <= 'Z') {
                a = (char)(a + 32);
            }
            if (b >= 'A' && b <= 'Z') {
                b = (char)(b + 32);
            }
            if (a != b) {
                break;
            }
            i++;
        }
        if (i == n) {
            return true;
        }
    }
    return false;
}

bool voice_persona_spoken_ok(const char *line)
{
    if (line == NULL || line[0] == '\0') {
        return false;
    }
    if (has_ci(line, "grok bot") || has_ci(line, "webhook") || has_ci(line, "groky bot") ||
        has_ci(line, "middleman")) {
        return false;
    }
    return true;
}
