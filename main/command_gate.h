#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Speaker-affecting MultiNet commands. Ids match commands.c. */
#define COMMAND_ID_STOP 1
#define COMMAND_ID_VOL_UP 3
#define COMMAND_ID_VOL_DOWN 4
#define COMMAND_ID_MUTE 5
#define COMMAND_ID_UNMUTE 6

/* "mute" at 0.225 turned the speaker off. These need a clearer match. */
#define COMMAND_SPK_MIN_PROB 0.60f
#define COMMAND_STOP_MIN_PROB 0.85f
#define COMMAND_STOP_SPEECH_MIN_PROB 0.45f
#define COMMAND_STOP_SPEECH_RMS 20
#define COMMAND_STOP_SPEECH_HOLD_MS 1500

#define COMMAND_MIN_X10K 2000

typedef enum {
    COMMAND_ACT_NONE = 0,
    COMMAND_ACT_STOP,
    COMMAND_ACT_MUTE,
    COMMAND_ACT_UNMUTE,
    COMMAND_ACT_VOL_UP,
    COMMAND_ACT_VOL_DOWN,
} command_act_t;

bool command_is_speaker(int cmd_id);

/* Stop is only accepted while speaking, and only at COMMAND_STOP_MIN_PROB.
 * Mute, unmute, and volume are accepted when not speaking, at
 * COMMAND_SPK_MIN_PROB. Anything weaker returns NONE. */
command_act_t command_gate(int cmd_id, float prob, bool speaking);
command_act_t command_gate_speech(int cmd_id, float prob, bool speaking, bool aec_speech);

/* Log line for a rejected stop or speaker command. NULL when the
 * command is accepted or is not one of those. */
const char *command_gate_reject(int cmd_id, float prob, bool speaking);

int command_engine_threshold_x10k(int configured_x10k);

bool command_accept(int cmd_id, float prob);

/* Which MultiNet results commands_feed may act on in a voice state.
 * Listening and thinking belong to realtime: a local match there played an
 * earcon and dropped the mic audio. The follow-up window (LISTENING after a
 * reply, no wake word) is the exception for stop alone: "stop" there ends
 * the conversation. Every other command is ignored in it, so normal speech
 * never plays an earcon or loses mic audio. */
typedef enum {
    COMMAND_FEED_OFF = 0, /* MultiNet is not fed */
    COMMAND_FEED_STOP_ONLY,
    COMMAND_FEED_ALL,
} command_feed_t;

command_feed_t command_feed_mode(bool listening, bool thinking, bool followup);

/* Stop in the follow-up window. The speaker is quiet there (the reply has
 * drained), so the echo margin of COMMAND_STOP_MIN_PROB is not needed: the
 * clear-match gate of the speaker commands is used. A false fire only
 * closes a window that was going to close anyway. */
#define COMMAND_FOLLOWUP_STOP_MIN_PROB COMMAND_SPK_MIN_PROB

/* STOP for a stop at COMMAND_FOLLOWUP_STOP_MIN_PROB or better, else NONE. */
command_act_t command_gate_followup(int cmd_id, float prob);

typedef struct {
    bool spk_mute;
    int volume;
    int boot_volume;
} speaker_state_t;

void speaker_state_init(speaker_state_t *state, int volume);
void speaker_state_apply(speaker_state_t *state, command_act_t act);
/* Mute is RAM-only. A reboot clears it. */
void speaker_state_reboot(speaker_state_t *state);
/* Muted playback is silence. Otherwise the samples reach the codec. */
void speaker_state_play(const speaker_state_t *state, const int16_t *in, int16_t *out, size_t n);
/* "mute %d spk_mute %d". mic mute and speaker mute are separate. */
int speaker_state_format(const speaker_state_t *state, bool mic_mute, char *out, size_t out_len);
