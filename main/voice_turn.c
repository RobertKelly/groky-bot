#include "voice_turn.h"

#include <stdio.h>
#include <string.h>

bool voice_turn_input_uses_binary(bool echoed_binary)
{
    return echoed_binary;
}

bool voice_turn_may_create_response(bool audio_confirmed, bool local_turn)
{
    return local_turn || audio_confirmed;
}

bool voice_turn_send_commit(bool server_vad)
{
    return !server_vad;
}

bool voice_turn_send_response_create(bool server_auto_responds, bool already_sent, bool local_turn)
{
    if (already_sent) {
        return false;
    }
    if (local_turn) {
        return true;
    }
    return !server_auto_responds;
}

bool voice_turn_commit_failed(bool commit_sent, bool audio_confirmed)
{
    return commit_sent && !audio_confirmed;
}

voice_speak_t voice_turn_classify_speak(const char *text)
{
    if (text != NULL && strncmp(text, "GROKY_SAY:", 10) == 0) {
        return VOICE_SPEAK_FORCE;
    }
    return VOICE_SPEAK_USER;
}

static void snprintf_copy(char *out, int out_len, const char *src)
{
    int i = 0;
    if (out_len <= 0) {
        return;
    }
    if (src == NULL) {
        out[0] = '\0';
        return;
    }
    while (src[i] != '\0' && i < out_len - 1) {
        out[i] = src[i];
        i++;
    }
    out[i] = '\0';
}

bool voice_turn_speak_line(const char *text, char *out, int out_len)
{
    const char *body;
    if (voice_turn_classify_speak(text) != VOICE_SPEAK_FORCE || out == NULL || out_len <= 0) {
        return false;
    }
    body = text + 10;
    while (*body == ' ') {
        body++;
    }
    snprintf_copy(out, out_len, body);
    return out[0] != '\0';
}

bool voice_turn_should_reconnect(bool idle, int64_t age_us, bool closed_or_error)
{
    if (closed_or_error) {
        return true;
    }
    return idle && age_us >= VOICE_SESSION_LIFETIME_US;
}

bool voice_turn_ready_timed_out(bool connected, bool session_ready, int64_t connected_age_us)
{
    if (!connected || session_ready) {
        return false;
    }
    return connected_age_us >= VOICE_READY_TIMEOUT_US;
}

bool voice_turn_send_should_reconnect(int sent_bytes)
{
    return sent_bytes < 0;
}

bool voice_turn_rx_live(int64_t now_us, int64_t last_rx_us)
{
    if (last_rx_us <= 0 || now_us < last_rx_us) {
        return false;
    }
    return now_us - last_rx_us < (int64_t)VOICE_RX_LIVE_MS * 1000;
}

voice_send_t voice_turn_send_verdict(int sent_bytes, bool ws_connected, bool loss_seen, int busy_tries,
                                     bool rx_live)
{
    if (sent_bytes >= 0) {
        return VOICE_SEND_DONE;
    }
    if (!ws_connected || loss_seen) {
        return VOICE_SEND_LOST;
    }
    if (busy_tries < 0) {
        busy_tries = 0;
    }
    if (busy_tries + 1 >= VOICE_SEND_BUSY_TRIES_MAX) {
        return rx_live ? VOICE_SEND_BUSY : VOICE_SEND_LOST;
    }
    return VOICE_SEND_RETRY;
}

bool voice_turn_send_busy_keeps_session(voice_send_t verdict)
{
    return verdict == VOICE_SEND_BUSY;
}

int voice_turn_next_backoff_ms(int backoff_ms)
{
    int next;
    if (backoff_ms < VOICE_BACKOFF_MIN_MS) {
        return VOICE_BACKOFF_MIN_MS;
    }
    next = backoff_ms * 2;
    if (next > VOICE_BACKOFF_MAX_MS) {
        return VOICE_BACKOFF_MAX_MS;
    }
    return next;
}

bool voice_turn_uplink_allowed(voice_phase_t phase)
{
    return phase == VOICE_PHASE_LISTENING;
}

bool voice_turn_cancel_unsolicited(voice_phase_t phase, bool local_turn)
{
    if (local_turn) {
        return false;
    }
    return phase == VOICE_PHASE_IDLE;
}

voice_act_t voice_turn_on_wake(voice_phase_t phase)
{
    if (phase == VOICE_PHASE_LISTENING) {
        return VOICE_ACT_NONE;
    }
    return VOICE_ACT_LISTEN;
}

voice_act_t voice_turn_on_tap(voice_phase_t phase, bool heard)
{
    if (phase == VOICE_PHASE_SPEAKING || phase == VOICE_PHASE_THINKING) {
        return VOICE_ACT_CANCEL;
    }
    if (phase == VOICE_PHASE_LISTENING) {
        return heard ? VOICE_ACT_COMMIT : VOICE_ACT_MISS;
    }
    return VOICE_ACT_LISTEN;
}

voice_act_t voice_turn_on_silence(voice_phase_t phase, bool heard)
{
    if (phase != VOICE_PHASE_LISTENING) {
        return VOICE_ACT_IDLE;
    }
    return heard ? VOICE_ACT_COMMIT : VOICE_ACT_MISS;
}

voice_act_t voice_turn_on_stop(voice_phase_t phase)
{
    if (phase == VOICE_PHASE_SPEAKING) {
        return VOICE_ACT_CANCEL;
    }
    return VOICE_ACT_NONE;
}

voice_act_t voice_turn_on_speech_stopped(voice_phase_t phase)
{
    (void)phase;
    return VOICE_ACT_NONE;
}

voice_act_t voice_turn_on_committed(voice_phase_t phase)
{
    return phase == VOICE_PHASE_LISTENING ? VOICE_ACT_COMMIT : VOICE_ACT_NONE;
}

bool voice_turn_tool_wants_reply(const char *tool, bool accepted)
{
    if (tool != NULL && strcmp(tool, "ask_grok_bot") == 0 && accepted) {
        return false;
    }
    return true;
}

bool voice_turn_ask_accepted(int status, const char *body)
{
    if (status < 200 || status >= 300 || body == NULL) {
        return false;
    }
    const char *key = strstr(body, "\"status\"");
    if (key == NULL) {
        return false;
    }
    key = strchr(key + 8, ':');
    if (key == NULL) {
        return false;
    }
    key++;
    while (*key == ' ') {
        key++;
    }
    return strncmp(key, "\"pending\"", 9) == 0;
}

conv_act_t voice_turn_conv_on_reply_end(bool enabled, voice_phase_t phase, bool awaiting_answer)
{
    if (!enabled) {
        return CONV_ACT_NONE;
    }
    if (phase != VOICE_PHASE_SPEAKING && phase != VOICE_PHASE_THINKING) {
        return CONV_ACT_NONE;
    }
    return awaiting_answer ? CONV_ACT_WAIT_ANSWER : CONV_ACT_FOLLOWUP;
}

conv_act_t voice_turn_conv_on_window_timeout(bool followup, bool heard)
{
    if (!followup) {
        return CONV_ACT_NONE;
    }
    /* Speech in the window is a turn in progress; server_vad ends it. */
    return heard ? CONV_ACT_NONE : CONV_ACT_END;
}

conv_act_t voice_turn_conv_on_speech_started(bool enabled, voice_phase_t phase)
{
    if (enabled && phase == VOICE_PHASE_SPEAKING) {
        return CONV_ACT_BARGE_IN;
    }
    return CONV_ACT_NONE;
}

static char lower_ascii(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static bool word_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '\'';
}

/* Whole-phrase match after lowercasing and dropping punctuation, so
 * "Stop." and "That's all!" match but "bus stop" and "stopwatch" do not,
 * and "please stop the timer" does not end the conversation. */
/* "Thanks!" ends it too; "thanks for the help" is a sentence and does not. */
bool voice_turn_is_end_phrase(const char *transcript)
{
    static const char *const phrases[] = {
        "stop", "stop listening", "that's all", "thats all", "that is all",
        "that's it", "that is it", "goodbye", "bye", "bye bye", "never mind",
        "nevermind", "thank you thats all", "thanks thats all",
        /* Apostrophes are dropped before the match: "That's it." is this. */
        "thats it",
        /* A standalone thanks ends the conversation too. */
        "thanks", "thank you",
    };
    char norm[96];
    int n = 0;
    bool space = true;
    if (transcript == NULL) {
        return false;
    }
    for (const char *p = transcript; *p != '\0'; p++) {
        char c = lower_ascii(*p);
        if (c == '\'' || c == 0x19) {
            continue; /* apostrophe, including the UTF-8 right quote tail */
        }
        if ((unsigned char)*p >= 0x80) {
            continue;
        }
        if (word_char(c)) {
            if (n < (int)sizeof(norm) - 1) {
                norm[n++] = c;
            }
            space = false;
        } else if (!space) {
            if (n < (int)sizeof(norm) - 1) {
                norm[n++] = ' ';
            }
            space = true;
        }
    }
    while (n > 0 && norm[n - 1] == ' ') {
        n--;
    }
    norm[n] = '\0';
    for (size_t i = 0; i < sizeof(phrases) / sizeof(phrases[0]); i++) {
        if (strcmp(norm, phrases[i]) == 0) {
            return true;
        }
    }
    return false;
}

voice_act_t voice_turn_on_end_phrase(voice_phase_t phase)
{
    if (phase == VOICE_PHASE_LISTENING || phase == VOICE_PHASE_THINKING || phase == VOICE_PHASE_SPEAKING) {
        return VOICE_ACT_CANCEL;
    }
    return VOICE_ACT_NONE;
}

static bool sentence_end(const char *text, size_t i)
{
    char c = text[i];
    return (c == '.' || c == '!' || c == '?') && (text[i + 1] == ' ' || text[i + 1] == '\0');
}

int voice_turn_scrub_say(char *text)
{
    int removed = 0;
    if (text == NULL) {
        return 0;
    }
    char *hit;
    while ((hit = strstr(text, "GROKY_SAY")) != NULL) {
        size_t at = (size_t)(hit - text);
        /* Back to the start of this sentence. */
        size_t start = 0;
        for (size_t i = at; i > 0; i--) {
            if (sentence_end(text, i - 1)) {
                start = i;
                break;
            }
        }
        while (start < at && text[start] == ' ') {
            start++;
        }
        /* Forward past its end and the spaces after it. */
        size_t end = at;
        while (text[end] != '\0' && !sentence_end(text, end)) {
            end++;
        }
        if (text[end] != '\0') {
            end++;
        }
        while (text[end] == ' ') {
            end++;
        }
        memmove(text + start, text + end, strlen(text + end) + 1);
        removed++;
    }
    size_t n = strlen(text);
    while (n > 0 && text[n - 1] == ' ') {
        text[--n] = '\0';
    }
    return removed;
}
