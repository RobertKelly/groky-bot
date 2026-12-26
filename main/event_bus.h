#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    GROKY_EVT_WAKE = 1,
    GROKY_EVT_TALK,
    GROKY_EVT_VAD_SPEECH,
    GROKY_EVT_THINK,
    GROKY_EVT_SPEAK_START,
    GROKY_EVT_SPEAK_END,
    GROKY_EVT_WIFI_UP,
    GROKY_EVT_ERROR,
    GROKY_EVT_LOCAL_DONE,
    GROKY_EVT_MISS,
    /* Conversation mode: the person said stop or that's all. */
    GROKY_EVT_FOLLOWUP_END,
    /* The person spoke again while Groky was thinking: continue the turn. */
    GROKY_EVT_CONTINUE,
    GROKY_EVT_ANSWER_WAIT,
} groky_evt_type_t;

#define GROKY_EVT_TEXT_LEN 48

typedef struct {
    groky_evt_type_t type;
    int32_t arg;
    char text[GROKY_EVT_TEXT_LEN];
} groky_event_t;

void event_bus_init(void);
void event_bus_post(groky_evt_type_t type, int32_t arg, const char *text);
bool event_bus_receive(groky_event_t *evt, uint32_t timeout_ms);
