/* Voice WebSocket endpoint pick. gcc -Wall -Werror -Wextra -I main tests/test_voice_endpoint.c main/voice_endpoint.c */
#include "voice_endpoint.h"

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

#define DEFAULT_URI "wss://api.grok.com/v1/realtime?model=grok-voice-latest"
#define STORED_URI "wss://api.grok.com/v1/realtime?model=grok-voice-other"

int main(void)
{
    expect("a stored URL is picked", strcmp(voice_endpoint_pick(STORED_URI, DEFAULT_URI), STORED_URI) == 0);
    expect("an empty stored URL picks the default", strcmp(voice_endpoint_pick("", DEFAULT_URI), DEFAULT_URI) == 0);
    expect("NULL stored picks the default", strcmp(voice_endpoint_pick(NULL, DEFAULT_URI), DEFAULT_URI) == 0);
    expect("no stored URL and no default is NULL", voice_endpoint_pick(NULL, NULL) == NULL);

    expect("ws:// is plain", voice_endpoint_is_plain("ws://192.168.1.10:8787/v1/realtime"));
    expect("wss:// is not plain", !voice_endpoint_is_plain(DEFAULT_URI));
    expect("NULL is not plain", !voice_endpoint_is_plain(NULL));

    if (g_failed) {
        fprintf(stderr, "%d failure(s)\n", g_failed);
        return 1;
    }
    printf("all voice_endpoint tests passed\n");
    return 0;
}
