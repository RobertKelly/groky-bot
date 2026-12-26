#include "afe_pcm.h"

#include <stdio.h>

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
    int16_t data[4] = {9, 9, 9, 9};
    int16_t raw[12] = {1, 40, 70, 2, 50, 80, 3, 60, 90, 4, 65, 95};
    int16_t mono[4] = {0};

    expect("channel 0 keeps fetch data", afe_pcm_frame(data, raw, 3, 0, 4, mono, 4) == data);
    const int16_t *pcm = afe_pcm_frame(data, raw, 3, 2, 4, mono, 4);
    expect("later trigger deinterleaves channel 0", pcm == mono);
    expect("channel 0 sample 0", pcm[0] == 1);
    expect("channel 0 sample 1", pcm[1] == 2);
    expect("channel 0 sample 2", pcm[2] == 3);
    expect("channel 0 sample 3", pcm[3] == 4);
    expect("channel 1 is not copied", pcm[1] != 40);
    expect("missing raw data keeps fetch data", afe_pcm_frame(data, NULL, 3, 2, 4, mono, 4) == data);
    expect("single raw channel keeps fetch data", afe_pcm_frame(data, raw, 1, 2, 4, mono, 4) == data);
    expect("short mono buffer keeps fetch data", afe_pcm_frame(data, raw, 3, 2, 4, mono, 3) == data);
    expect("missing mono buffer keeps fetch data", afe_pcm_frame(data, raw, 3, 2, 4, NULL, 4) == data);
    expect("empty frame keeps fetch data", afe_pcm_frame(data, raw, 3, 2, 0, mono, 4) == data);
    expect("null fetch data stays null", afe_pcm_frame(NULL, NULL, 3, 0, 4, mono, 4) == NULL);

    if (g_failed) {
        fprintf(stderr, "%d afe pcm checks failed\n", g_failed);
        return 1;
    }
    printf("afe pcm checks passed\n");
    return 0;
}
