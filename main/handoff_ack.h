#pragma once

#include <stdbool.h>
#include <stddef.h>

#define HANDOFF_ACK_MAX 96
#define HANDOFF_ACK_TOPIC_MAX 48

int handoff_ack_line(const char *heard, const char *request, char *out, size_t cap);
bool handoff_ack_should_speak(bool audio_playing, bool already_acked);
bool handoff_ack_blocks_dispatch(void);
bool handoff_ack_holds_answer(bool ack_queued, bool ack_started, bool ack_playing);
bool handoff_ack_clears_on_done(bool ack_started);
