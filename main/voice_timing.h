#pragma once

#include <stddef.h>
#include <stdint.h>

typedef struct {
    char trigger[8];
    int token_ms;
    int dns_ms;
    int tcp_ms;
    int tls_ms;
    int tls_resumed;
    int ws_ms;
    int update_ms;
    int ready_ms;
    int first_mic_ms;
    int first_play_ms;
    int live;
} voice_timing_snap_t;

void voice_timing_begin(const char *trigger, int64_t now_us);
void voice_timing_note_connect(int token_ms, int dns_ms, int tcp_ms, int tls_ms, int tls_resumed,
                               int ws_ms, int update_ms, int ready_ms);
void voice_timing_note_first_mic(int64_t now_us);
void voice_timing_note_first_play(int64_t now_us);
void voice_timing_end(void);
void voice_timing_snapshot(voice_timing_snap_t *out);
int voice_timing_format(char *out, size_t cap, const voice_timing_snap_t *snap);
