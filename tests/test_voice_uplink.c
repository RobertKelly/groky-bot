#include "voice_uplink.h"
#include "voice_turn.h"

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

typedef struct {
    int json_appends;
    int binary_frames;
    int commits;
    int bytes;
} fake_peer_t;

static void send_frame(fake_peer_t *peer, const voice_uplink_t *up, const int16_t *pcm, size_t samples)
{
    if (voice_uplink_send_binary(up)) {
        peer->binary_frames++;
        peer->bytes += (int)(samples * sizeof(int16_t));
        return;
    }
    peer->json_appends++;
    peer->bytes += (int)(samples * sizeof(int16_t));
    (void)pcm;
}

int main(void)
{
    voice_uplink_t up;
    fake_peer_t peer;
    int16_t pcm[160];
    char json[128];
    size_t i;

    for (i = 0; i < 160; i++) {
        pcm[i] = (int16_t)i;
    }

    voice_uplink_init(&up);
    expect("request starts as binary", strcmp(voice_uplink_request_transport(&up), "binary") == 0);
    expect("send starts as binary", voice_uplink_send_binary(&up));

    memset(&peer, 0, sizeof(peer));
    voice_uplink_on_echo(&up, true, true);
    send_frame(&peer, &up, pcm, 160);
    expect("echoed binary sends a binary frame", peer.binary_frames == 1 && peer.json_appends == 0);
    expect("binary frame carries pcm bytes", peer.bytes == 320);
    expect("server vad still skips client commit", !voice_turn_send_commit(true));
    if (voice_turn_send_commit(false)) {
        peer.commits++;
    }
    expect("manual turn still commits after binary audio", peer.commits == 1);

    voice_uplink_init(&up);
    voice_uplink_on_echo(&up, true, false);
    memset(&peer, 0, sizeof(peer));
    send_frame(&peer, &up, pcm, 160);
    expect("echoed json falls back to append", peer.json_appends == 1 && peer.binary_frames == 0);
    expect("json request after json echo", strcmp(voice_uplink_request_transport(&up), "json") == 0);
    expect("json append wraps the payload",
           voice_uplink_json_append(json, sizeof(json), "abc") > 0 &&
               strcmp(json, "{\"type\":\"input_audio_buffer.append\",\"audio\":\"abc\"}") == 0);

    voice_uplink_init(&up);
    voice_uplink_on_echo(&up, false, false);
    expect("missing echo keeps the binary request", voice_uplink_send_binary(&up));

    voice_uplink_init(&up);
    expect("reject switches to json", voice_uplink_on_reject(&up));
    expect("reject is sticky", !voice_uplink_send_binary(&up) &&
                                   strcmp(voice_uplink_request_transport(&up), "json") == 0);
    voice_uplink_on_echo(&up, true, true);
    expect("later binary echo does not undo fallback", !voice_uplink_send_binary(&up));
    expect("second reject is ignored", !voice_uplink_on_reject(&up));
    expect("transport error is a binary reject",
           voice_uplink_error_rejects_binary("{\"error\":{\"message\":\"invalid transport\"}}"));
    expect("unrelated error is not a binary reject",
           !voice_uplink_error_rejects_binary("{\"error\":{\"message\":\"unknown field\"}}"));
    expect("short json buffer is refused", voice_uplink_json_append(json, 8, "abc") < 0);

    if (g_failed) {
        fprintf(stderr, "%d voice uplink checks failed\n", g_failed);
        return 1;
    }
    printf("voice uplink checks passed\n");
    return 0;
}
