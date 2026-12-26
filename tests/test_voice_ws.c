#include "local_mode.h"
#include "voice_endpoint.h"
#include "voice_warm.h"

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
    char url[VOICE_WS_URL_MAX];
    expect("the realtime URL uses api.grok.com",
           local_mode_xai_ws_url("grok-voice-latest", url, sizeof(url)) > 0 &&
               strcmp(url, "wss://api.grok.com/v1/realtime?model=grok-voice-latest") == 0);
    expect("the websocket port is 443", VOICE_WS_PORT == 443);
    expect("the warm host is api.grok.com", strcmp(VOICE_WARM_HOST, "api.grok.com") == 0);
    expect("a wss URL is not plain", !voice_endpoint_is_plain(url));
    expect("an empty model is refused", local_mode_xai_ws_url("", url, sizeof(url)) < 0);

    if (g_failed) {
        fprintf(stderr, "%d voice websocket checks failed\n", g_failed);
        return 1;
    }
    printf("voice websocket checks passed\n");
    return 0;
}
