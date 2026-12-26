#include "command_gate.h"

#include <stdio.h>

bool command_is_speaker(int cmd_id)
{
    return cmd_id == COMMAND_ID_MUTE || cmd_id == COMMAND_ID_UNMUTE ||
           cmd_id == COMMAND_ID_VOL_UP || cmd_id == COMMAND_ID_VOL_DOWN;
}

int command_engine_threshold_x10k(int configured_x10k)
{
    if (configured_x10k < 0) {
        return 0;
    }
    if (configured_x10k > 9999) {
        return 9999;
    }
    return configured_x10k;
}

bool command_accept(int cmd_id, float prob)
{
    (void)cmd_id;
    return prob * 10000.0f + 0.5f >= (float)COMMAND_MIN_X10K;
}

command_act_t command_gate(int cmd_id, float prob, bool speaking)
{
    return command_gate_speech(cmd_id, prob, speaking, false);
}

command_act_t command_gate_speech(int cmd_id, float prob, bool speaking, bool aec_speech)
{
    if (speaking) {
        float need = aec_speech ? COMMAND_STOP_SPEECH_MIN_PROB : COMMAND_STOP_MIN_PROB;
        if (cmd_id == COMMAND_ID_STOP && prob >= need) {
            return COMMAND_ACT_STOP;
        }
        return COMMAND_ACT_NONE;
    }
    if (prob < COMMAND_SPK_MIN_PROB) {
        return COMMAND_ACT_NONE;
    }
    switch (cmd_id) {
    case COMMAND_ID_MUTE:
        return COMMAND_ACT_MUTE;
    case COMMAND_ID_UNMUTE:
        return COMMAND_ACT_UNMUTE;
    case COMMAND_ID_VOL_UP:
        return COMMAND_ACT_VOL_UP;
    case COMMAND_ID_VOL_DOWN:
        return COMMAND_ACT_VOL_DOWN;
    default:
        return COMMAND_ACT_NONE;
    }
}

const char *command_gate_reject(int cmd_id, float prob, bool speaking)
{
    if (command_gate(cmd_id, prob, speaking) != COMMAND_ACT_NONE) {
        return NULL;
    }
    if (speaking && cmd_id == COMMAND_ID_STOP) {
        return "stop below threshold";
    }
    if (speaking || prob >= COMMAND_SPK_MIN_PROB) {
        return NULL;
    }
    switch (cmd_id) {
    case COMMAND_ID_MUTE:
        return "mute below threshold";
    case COMMAND_ID_UNMUTE:
        return "unmute below threshold";
    case COMMAND_ID_VOL_UP:
    case COMMAND_ID_VOL_DOWN:
        return "volume below threshold";
    default:
        return NULL;
    }
}

void speaker_state_init(speaker_state_t *state, int volume)
{
    if (state == NULL) {
        return;
    }
    if (volume < 0) {
        volume = 0;
    }
    if (volume > 100) {
        volume = 100;
    }
    state->spk_mute = false;
    state->volume = volume;
    state->boot_volume = volume;
}

static int clamp_volume(int volume)
{
    if (volume < 0) {
        return 0;
    }
    if (volume > 100) {
        return 100;
    }
    return volume;
}

void speaker_state_apply(speaker_state_t *state, command_act_t act)
{
    if (state == NULL) {
        return;
    }
    switch (act) {
    case COMMAND_ACT_MUTE:
        state->spk_mute = true;
        break;
    case COMMAND_ACT_UNMUTE:
        state->spk_mute = false;
        break;
    case COMMAND_ACT_VOL_UP:
        state->volume = clamp_volume(state->volume + 10);
        break;
    case COMMAND_ACT_VOL_DOWN:
        state->volume = clamp_volume(state->volume - 10);
        break;
    case COMMAND_ACT_STOP:
    case COMMAND_ACT_NONE:
    default:
        break;
    }
}

void speaker_state_reboot(speaker_state_t *state)
{
    if (state == NULL) {
        return;
    }
    state->spk_mute = false;
    state->volume = state->boot_volume;
}

void speaker_state_play(const speaker_state_t *state, const int16_t *in, int16_t *out, size_t n)
{
    size_t i;
    if (out == NULL || n == 0) {
        return;
    }
    for (i = 0; i < n; i++) {
        int16_t sample = 0;
        if (state != NULL && !state->spk_mute && in != NULL) {
            sample = in[i];
        }
        out[i] = sample;
    }
}

int speaker_state_format(const speaker_state_t *state, bool mic_mute, char *out, size_t out_len)
{
    int spk = (state != NULL && state->spk_mute) ? 1 : 0;
    if (out == NULL || out_len == 0) {
        return 0;
    }
    return snprintf(out, out_len, "mute %d spk_mute %d", mic_mute ? 1 : 0, spk);
}

command_feed_t command_feed_mode(bool listening, bool thinking, bool followup)
{
    if (thinking) {
        return COMMAND_FEED_OFF;
    }
    if (listening) {
        return followup ? COMMAND_FEED_STOP_ONLY : COMMAND_FEED_OFF;
    }
    return COMMAND_FEED_ALL;
}

command_act_t command_gate_followup(int cmd_id, float prob)
{
    if (cmd_id == COMMAND_ID_STOP && prob >= COMMAND_FOLLOWUP_STOP_MIN_PROB) {
        return COMMAND_ACT_STOP;
    }
    return COMMAND_ACT_NONE;
}
