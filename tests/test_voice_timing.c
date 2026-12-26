#include "voice_timing.h"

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

int main(void)
{
    voice_timing_snap_t snap;
    char line[192];

    voice_timing_snapshot(&snap);
    expect("empty snapshot has no trigger", snap.trigger[0] == '\0' && snap.first_mic_ms == 0);

    voice_timing_note_connect(12, 3, 40, 80, 1, 95, 110, 180);
    voice_timing_begin("wake", 1000000);
    voice_timing_note_first_mic(1210000);
    voice_timing_note_first_play(2450000);
    voice_timing_snapshot(&snap);
    expect("wake trigger is kept", strcmp(snap.trigger, "wake") == 0);
    expect("connect phases are copied", snap.token_ms == 12 && snap.dns_ms == 3 && snap.tcp_ms == 40 &&
                                            snap.tls_ms == 80 && snap.tls_resumed == 1 && snap.ws_ms == 95 &&
                                            snap.update_ms == 110 && snap.ready_ms == 180);
    expect("first mic is measured from the trigger", snap.first_mic_ms == 210);
    expect("first play is measured from the trigger", snap.first_play_ms == 1450);
    expect("live snapshot stays live", snap.live == 1);

    voice_timing_note_first_mic(3000000);
    voice_timing_note_first_play(4000000);
    voice_timing_snapshot(&snap);
    expect("later frames do not move the first mic", snap.first_mic_ms == 210);
    expect("later playback does not move the first play", snap.first_play_ms == 1450);

    voice_timing_begin("speak", 9000000);
    voice_timing_snapshot(&snap);
    expect("a live turn ignores a second begin", strcmp(snap.trigger, "wake") == 0);

    voice_timing_end();
    voice_timing_snapshot(&snap);
    expect("ended snapshot is retained", strcmp(snap.trigger, "wake") == 0 && snap.first_mic_ms == 210 &&
                                             snap.first_play_ms == 1450 && snap.live == 0);
    expect("format writes the retained table",
           voice_timing_format(line, sizeof(line), &snap) > 0 && strstr(line, "trigger wake") != NULL &&
               strstr(line, "mic 210") != NULL && strstr(line, "play 1450") != NULL);

    voice_timing_begin("speak", 5000000);
    voice_timing_note_first_play(5600000);
    voice_timing_end();
    voice_timing_snapshot(&snap);
    expect("a later speak turn replaces the table", strcmp(snap.trigger, "speak") == 0 && snap.first_play_ms == 600 &&
                                                        snap.first_mic_ms == 0);

    expect("short format buffer is refused", voice_timing_format(line, 8, &snap) < 0);

    if (g_failed) {
        fprintf(stderr, "%d voice timing checks failed\n", g_failed);
        return 1;
    }
    printf("voice timing checks passed\n");
    return 0;
}
