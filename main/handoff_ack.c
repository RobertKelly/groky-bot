#include "handoff_ack.h"

#include <stdio.h>
#include <string.h>

#include "voice_persona.h"

static bool blank(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static char lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static const char *skip_blank(const char *s)
{
    if (s == NULL) {
        return "";
    }
    while (blank(*s)) {
        s++;
    }
    return s;
}

static bool starts_ci(const char *s, const char *prefix)
{
    s = skip_blank(s);
    while (*prefix != '\0') {
        if (lower(*s) != lower(*prefix)) {
            return false;
        }
        s++;
        prefix++;
    }
    return *s == '\0' || blank(*s) || *s == '\'' ;
}

static const char *skip_lead(const char *s)
{
    static const char *const leads[] = {
        "please", "can you", "could you", "would you", "will you",
        "what's", "whats", "what is", "what are", "how's", "how is",
        "check on", "check", "look up", "look at", "tell me",
    };
    size_t i;
    s = skip_blank(s);
    for (i = 0; i < sizeof(leads) / sizeof(leads[0]); i++) {
        if (starts_ci(s, leads[i])) {
            s = skip_blank(s + strlen(leads[i]));
            break;
        }
    }
    return s;
}

static size_t trimmed_len(const char *s)
{
    size_t n;
    s = skip_lead(s);
    n = strlen(s);
    while (n > 0 && (blank(s[n - 1]) || s[n - 1] == '.' || s[n - 1] == '?' || s[n - 1] == '!')) {
        n--;
    }
    return n;
}

static bool topic_ok(const char *s)
{
    size_t n = trimmed_len(s);
    const char *topic;
    if (n < 4 || n > HANDOFF_ACK_TOPIC_MAX) {
        return false;
    }
    topic = skip_lead(s);
    if (!voice_persona_spoken_ok(topic)) {
        return false;
    }
    return true;
}

static int write_topic(const char *topic, char *out, size_t cap)
{
    size_t n = trimmed_len(topic);
    topic = skip_lead(topic);
    if (n + 14 >= cap) {
        return -1;
    }
    memcpy(out, "Checking on ", 12);
    memcpy(out + 12, topic, n);
    out[12 + n] = '.';
    out[13 + n] = '\0';
    return (int)(13 + n);
}

int handoff_ack_line(const char *heard, const char *request, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return -1;
    }
    out[0] = '\0';
    if (topic_ok(request)) {
        return write_topic(request, out, cap);
    }
    if (topic_ok(heard)) {
        return write_topic(heard, out, cap);
    }
    if (cap < 18) {
        return -1;
    }
    memcpy(out, "Checking on that.", 18);
    return 17;
}

bool handoff_ack_should_speak(bool audio_playing, bool already_acked)
{
    return !audio_playing && !already_acked;
}

bool handoff_ack_blocks_dispatch(void)
{
    return false;
}

bool handoff_ack_holds_answer(bool ack_queued, bool ack_started, bool ack_playing)
{
    return ack_queued || ack_started || ack_playing;
}

bool handoff_ack_clears_on_done(bool ack_started)
{
    return ack_started;
}
