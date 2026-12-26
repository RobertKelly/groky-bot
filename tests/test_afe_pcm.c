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
    int16_t raw[8] = {1, 2, 3, 4, 50, 60, 70, 80};

    expect("channel 0 keeps fetch data", afe_pcm_frame(data, raw, 0, 4) == data);
    expect("raw last channel uses processed channel 0", afe_pcm_frame(data, raw, 2, 4) == raw);
    expect("processed channel 0 sample", afe_pcm_frame(data, raw, 2, 4)[0] == 1);
    expect("missing raw data keeps fetch data", afe_pcm_frame(data, NULL, 2, 4) == data);
    expect("empty frame keeps fetch data", afe_pcm_frame(data, raw, 2, 0) == data);
    expect("null fetch data stays null", afe_pcm_frame(NULL, NULL, 0, 4) == NULL);

    if (g_failed) {
        fprintf(stderr, "%d afe pcm checks failed\n", g_failed);
        return 1;
    }
    printf("afe pcm checks passed\n");
    return 0;
}
