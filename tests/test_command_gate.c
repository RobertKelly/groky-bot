#include "command_gate.h"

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

static int peak_of(const int16_t *pcm, size_t n)
{
    size_t i;
    int peak = 0;
    for (i = 0; i < n; i++) {
        int mag = pcm[i] < 0 ? -pcm[i] : pcm[i];
        if (mag > peak) {
            peak = mag;
        }
    }
    return peak;
}

static void test_low_prob_does_not_mute(void)
{
    speaker_state_t speaker;
    const char *why;
    speaker_state_init(&speaker, 70);
    why = command_gate_reject(COMMAND_ID_MUTE, 0.225f, false);
    printf("reject %s\n", why != NULL ? why : "");
    expect("0.225 mute is below threshold", why != NULL && strcmp(why, "mute below threshold") == 0);
    expect("0.225 mute is not accepted",
           command_gate(COMMAND_ID_MUTE, 0.225f, false) == COMMAND_ACT_NONE);
    speaker_state_apply(&speaker, command_gate(COMMAND_ID_MUTE, 0.225f, false));
    expect("speaker stays unmuted", !speaker.spk_mute);
    expect("volume stays put", speaker.volume == 70);
}

static void test_clear_prob_mutes_and_unmutes(void)
{
    speaker_state_t speaker;
    speaker_state_init(&speaker, 70);
    expect("0.60 mute is accepted",
           command_gate(COMMAND_ID_MUTE, 0.60f, false) == COMMAND_ACT_MUTE);
    expect("0.60 mute has no reject line",
           command_gate_reject(COMMAND_ID_MUTE, 0.60f, false) == NULL);
    speaker_state_apply(&speaker, COMMAND_ACT_MUTE);
    expect("speaker mutes", speaker.spk_mute);
    expect("0.225 unmute does nothing",
           command_gate(COMMAND_ID_UNMUTE, 0.225f, false) == COMMAND_ACT_NONE);
    expect("unmute reject line",
           strcmp(command_gate_reject(COMMAND_ID_UNMUTE, 0.225f, false), "unmute below threshold") == 0);
    speaker_state_apply(&speaker, command_gate(COMMAND_ID_UNMUTE, 0.225f, false));
    expect("speaker stays muted", speaker.spk_mute);
    speaker_state_apply(&speaker, command_gate(COMMAND_ID_UNMUTE, 0.60f, false));
    expect("0.60 unmute clears it", !speaker.spk_mute);
}

static void test_volume_needs_the_same_prob(void)
{
    speaker_state_t speaker;
    speaker_state_init(&speaker, 70);
    expect("quiet volume up is rejected",
           strcmp(command_gate_reject(COMMAND_ID_VOL_UP, 0.225f, false), "volume below threshold") == 0);
    speaker_state_apply(&speaker, command_gate(COMMAND_ID_VOL_UP, 0.225f, false));
    expect("volume up at 0.225 stays 70", speaker.volume == 70);
    speaker_state_apply(&speaker, command_gate(COMMAND_ID_VOL_UP, 0.60f, false));
    expect("volume up at 0.60 goes to 80", speaker.volume == 80);
    speaker_state_apply(&speaker, command_gate(COMMAND_ID_VOL_DOWN, 0.225f, false));
    expect("volume down at 0.225 stays 80", speaker.volume == 80);
    speaker_state_apply(&speaker, command_gate(COMMAND_ID_VOL_DOWN, 0.60f, false));
    expect("volume down at 0.60 goes to 70", speaker.volume == 70);
    expect("volume down reject line",
           strcmp(command_gate_reject(COMMAND_ID_VOL_DOWN, 0.20f, false), "volume below threshold") == 0);
}

static void test_reply_while_muted_then_recover(void)
{
    speaker_state_t speaker;
    int16_t in[8];
    int16_t out[8];
    char line[64];
    int i;
    speaker_state_init(&speaker, 70);
    speaker_state_apply(&speaker, COMMAND_ACT_MUTE);
    for (i = 0; i < 8; i++) {
        in[i] = (int16_t)(i & 1 ? -16000 : 16000);
    }
    speaker_state_play(&speaker, in, out, 8);
    speaker_state_format(&speaker, false, line, sizeof(line));
    printf("log %s\n", line);
    printf("playback peak %d\n", peak_of(out, 8));
    expect("muted reply logs spk_mute 1", strcmp(line, "mute 0 spk_mute 1") == 0);
    expect("muted reply does not reach the codec", peak_of(out, 8) == 0);

    speaker_state_apply(&speaker, COMMAND_ACT_UNMUTE);
    speaker_state_play(&speaker, in, out, 8);
    speaker_state_format(&speaker, false, line, sizeof(line));
    printf("log %s\n", line);
    printf("playback peak %d\n", peak_of(out, 8));
    expect("unmute logs spk_mute 0", strcmp(line, "mute 0 spk_mute 0") == 0);
    expect("unmute lets the reply out", peak_of(out, 8) == 16000);

    speaker_state_apply(&speaker, COMMAND_ACT_MUTE);
    speaker_state_reboot(&speaker);
    speaker_state_play(&speaker, in, out, 8);
    speaker_state_format(&speaker, false, line, sizeof(line));
    printf("reboot log %s\n", line);
    printf("reboot playback peak %d\n", peak_of(out, 8));
    expect("reboot clears speaker mute", strcmp(line, "mute 0 spk_mute 0") == 0);
    expect("reboot lets the reply out", peak_of(out, 8) == 16000);
}

static void test_command_gate_floor(void)
{
    size_t i;
    expect("engine keeps the configured 0.20 threshold", command_engine_threshold_x10k(2000) == 2000);
    expect("engine keeps a lower configured value", command_engine_threshold_x10k(800) == 800);
    expect("engine threshold is never negative", command_engine_threshold_x10k(-5) == 0);
    expect("engine threshold caps at the API maximum", command_engine_threshold_x10k(10000) == 9999);
    expect("command gate is 0.20", COMMAND_MIN_X10K == 2000);
    static const int others[] = {22, 20, 101, 21, COMMAND_ID_STOP, COMMAND_ID_MUTE, 2, 23};
    int held = 1;
    int open = 1;
    for (i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
        held = held && !command_accept(others[i], 0.15f) && !command_accept(others[i], 0.199f);
        open = open && command_accept(others[i], 0.20f) && command_accept(others[i], 0.35f);
    }
    expect("commands below 0.20 are dropped", held);
    expect("commands from 0.20 pass the base gate", open);
    expect("stop while speaking still needs 0.85",
           command_gate(COMMAND_ID_STOP, 0.50f, true) == COMMAND_ACT_NONE);
}

/* commands_feed returned early in LISTENING, so "stop" in the follow-up
 * window never reached the CMD_STOP handler. */
static void test_followup_stop(void)
{
    /* Idle and speaking: neither listening nor thinking. */
    expect("idle and speaking feed every command", command_feed_mode(false, false, false) == COMMAND_FEED_ALL);
    expect("follow-up listening feeds stop only", command_feed_mode(true, false, true) == COMMAND_FEED_STOP_ONLY);
    expect("wake listening is realtime's", command_feed_mode(true, false, false) == COMMAND_FEED_OFF);
    expect("thinking is realtime's", command_feed_mode(false, true, false) == COMMAND_FEED_OFF);
    expect("thinking is realtime's with a stale follow-up", command_feed_mode(false, true, true) == COMMAND_FEED_OFF);

    expect("follow-up stop at 0.60", command_gate_followup(COMMAND_ID_STOP, 0.60f) == COMMAND_ACT_STOP);
    expect("follow-up stop at 0.70 (would miss the 0.85 speaking gate)",
           command_gate_followup(COMMAND_ID_STOP, 0.70f) == COMMAND_ACT_STOP &&
               command_gate(COMMAND_ID_STOP, 0.70f, true) == COMMAND_ACT_NONE);
    expect("follow-up stop below 0.60 ignored", command_gate_followup(COMMAND_ID_STOP, 0.59f) == COMMAND_ACT_NONE);
    expect("follow-up mute ignored", command_gate_followup(COMMAND_ID_MUTE, 0.99f) == COMMAND_ACT_NONE);
    expect("follow-up volume ignored", command_gate_followup(COMMAND_ID_VOL_UP, 0.99f) == COMMAND_ACT_NONE);
    expect("speaking stop gate is unchanged without AEC speech", COMMAND_STOP_MIN_PROB > 0.84f &&
                                                  command_gate(COMMAND_ID_STOP, 0.85f, true) == COMMAND_ACT_STOP);
    expect("speaking stop with AEC speech accepts 0.45",
           command_gate_speech(COMMAND_ID_STOP, 0.45f, true, true) == COMMAND_ACT_STOP);
    expect("speaking stop with AEC speech rejects 0.44",
           command_gate_speech(COMMAND_ID_STOP, 0.44f, true, true) == COMMAND_ACT_NONE);
    expect("speaking stop without AEC speech still needs 0.85",
           command_gate_speech(COMMAND_ID_STOP, 0.70f, true, false) == COMMAND_ACT_NONE);
    expect("stop speech rms floor is 20", COMMAND_STOP_SPEECH_RMS == 20);
    expect("desk speech at rms 25 counts", 25 >= COMMAND_STOP_SPEECH_RMS);
    expect("desk speech at rms 20 counts", 20 >= COMMAND_STOP_SPEECH_RMS);
    expect("quiet room under rms 20 does not count", 19 < COMMAND_STOP_SPEECH_RMS);
    expect("stop speech hold covers MultiNet decode", COMMAND_STOP_SPEECH_HOLD_MS == 1500);
}

int main(void)
{
    test_followup_stop();
    test_command_gate_floor();
    test_low_prob_does_not_mute();
    test_clear_prob_mutes_and_unmutes();
    test_volume_needs_the_same_prob();
    test_reply_while_muted_then_recover();
    if (g_failed) {
        fprintf(stderr, "%d command gate checks failed\n", g_failed);
        return 1;
    }
    printf("command gate checks passed\n");
    return 0;
}
