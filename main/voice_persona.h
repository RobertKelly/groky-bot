#pragma once

#include <stdbool.h>

extern const char VOICE_PERSONA_ASK_CONTRACT[];
extern const char VOICE_PERSONA_INSTANT_CONTRACT[];
extern const char VOICE_PERSONA_ASK_MARK[];
extern const char VOICE_PERSONA_ASK_TOOL_DESC[];
extern const char VOICE_PERSONA_ASK_TOOL_ARG[];
extern const char VOICE_PERSONA_ASK_ACK[];
extern const char VOICE_PERSONA_ASK_FAILED[];
extern const char VOICE_PERSONA_FOLLOWUP_FAILED[];
extern const char VOICE_PERSONA_CALLBACK_FAILED[];

bool voice_persona_spoken_ok(const char *line);
