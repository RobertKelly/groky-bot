#include "wake_hist.h"

#include <pthread.h>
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

static void *writer(void *arg)
{
    int i;
    (void)arg;
    for (i = 0; i < 200; i++) {
        wake_hist_set_clock(1700000000 + i, (uint32_t)(1000 + i));
        wake_hist_add(WAKE_HIST_TAP, NULL, 0, 0, 0, 0);
    }
    return NULL;
}

static void *reader(void *arg)
{
    int i;
    (void)arg;
    for (i = 0; i < 200; i++) {
        wake_hist_entry_t snap[WAKE_HIST_CAP];
        int n = wake_hist_snapshot(snap, WAKE_HIST_CAP);
        int j;
        if (n < 0 || n > WAKE_HIST_CAP) {
            return (void *)1;
        }
        for (j = 0; j < n; j++) {
            if (snap[j].kind != WAKE_HIST_TAP && snap[j].kind != WAKE_HIST_WAKE) {
                return (void *)1;
            }
        }
    }
    return NULL;
}

int main(void)
{
    wake_hist_entry_t snap[WAKE_HIST_CAP];
    char json[WAKE_HIST_JSON_MAX];
    int n;
    int i;
    pthread_t tw;
    pthread_t tr;
    void *reader_rc = NULL;

    wake_hist_reset();
    expect("empty history has no entries", wake_hist_count() == 0);
    n = wake_hist_json_array(json, sizeof(json));
    expect("empty history json is an empty array", n == 2 && strcmp(json, "[]") == 0);

    expect("avg just under 85 percent of cutoff is not a near miss", !wake_hist_near_miss(815, 960));
    expect("avg at 85 percent of cutoff is a near miss", wake_hist_near_miss(816, 960));
    expect("avg at the cutoff is still a near miss until it fires", wake_hist_near_miss(960, 960));
    expect("a zero cutoff is not a near miss", !wake_hist_near_miss(900, 0));

    wake_hist_set_clock(1700000100, 4200);
    wake_hist_add(WAKE_HIST_WAKE, "Hey Groky", 980, 965, 960, 0);
    wake_hist_set_clock(1700000101, 5300);
    wake_hist_add(WAKE_HIST_TAP, NULL, 0, 0, 0, 0);
    n = wake_hist_snapshot(snap, WAKE_HIST_CAP);
    expect("two events are stored", n == 2 && wake_hist_count() == 2);
    expect("newest event is first", n == 2 && snap[0].kind == WAKE_HIST_TAP && snap[1].kind == WAKE_HIST_WAKE);
    expect("wake entry keeps the model label and scores",
           strcmp(snap[1].label, "Hey Groky") == 0 && snap[1].peak_milli == 980 && snap[1].avg_milli == 965 &&
               snap[1].cutoff_milli == 960);
    expect("wake entry keeps epoch and uptime", snap[1].epoch_s == 1700000100 && snap[1].uptime_ms == 4200);
    expect("tap entry has no model scores", snap[0].label[0] == '\0' && snap[0].peak_milli == 0);

    n = wake_hist_json_array(json, sizeof(json));
    expect("history json lists newest first",
           n > 0 && strstr(json, "\"kind\":\"tap\"") != NULL && strstr(json, "\"kind\":\"wake\"") != NULL &&
               strstr(json, "\"kind\":\"tap\"") < strstr(json, "\"kind\":\"wake\""));
    expect("history json includes wake scores and label",
           strstr(json, "\"label\":\"Hey Groky\"") != NULL && strstr(json, "\"peak\":980") != NULL &&
               strstr(json, "\"avg\":965") != NULL && strstr(json, "\"cutoff\":960") != NULL);
    expect("history json includes timestamps",
           strstr(json, "\"epoch\":1700000100") != NULL && strstr(json, "\"uptime_ms\":4200") != NULL);
    expect("a real wake is not flagged as a near miss", strstr(json, "\"near_miss\":false") != NULL);

    wake_hist_reset();
    wake_hist_set_clock(1700000200, 8000);
    wake_hist_observe(0, "Hey Grok Bot", 940, 830, 970, 0);
    expect("a near miss is stored as soon as the window avg crosses 85 percent", wake_hist_count() == 1);
    n = wake_hist_snapshot(snap, WAKE_HIST_CAP);
    expect("near miss keeps the model label and cutoff",
           n == 1 && snap[0].near_miss && strcmp(snap[0].label, "Hey Grok Bot") == 0 && snap[0].avg_milli == 830 &&
               snap[0].cutoff_milli == 970 && snap[0].peak_milli == 940);
    wake_hist_observe(0, "Hey Grok Bot", 955, 900, 970, 0);
    n = wake_hist_snapshot(snap, WAKE_HIST_CAP);
    expect("a louder near miss updates the same entry",
           wake_hist_count() == 1 && n == 1 && snap[0].avg_milli == 900 && snap[0].peak_milli == 955);
    wake_hist_observe(0, "Hey Grok Bot", 700, 400, 970, 0);
    expect("leaving the near miss band keeps the stored peak", wake_hist_count() == 1);
    n = wake_hist_json_array(json, sizeof(json));
    expect("near miss json is flagged", n > 0 && strstr(json, "\"near_miss\":true") != NULL &&
                                            strstr(json, "\"label\":\"Hey Grok Bot\"") != NULL);

    wake_hist_observe(0, "Hey Grok Bot", 950, 880, 970, 0);
    expect("a later near miss is a new entry", wake_hist_count() == 2);
    wake_hist_observe(0, "Hey Grok Bot", 990, 975, 970, 1);
    wake_hist_add(WAKE_HIST_WAKE, "Hey Grok Bot", 990, 975, 970, 0);
    n = wake_hist_snapshot(snap, WAKE_HIST_CAP);
    expect("a detection records the wake and drops the open near miss episode",
           n >= 1 && snap[0].kind == WAKE_HIST_WAKE && !snap[0].near_miss && snap[0].avg_milli == 975);

    wake_hist_reset();
    for (i = 0; i < 25; i++) {
        wake_hist_set_clock(1700000300 + i, (uint32_t)i);
        wake_hist_add(WAKE_HIST_BARGE, NULL, 0, 0, 0, 0);
    }
    n = wake_hist_snapshot(snap, WAKE_HIST_CAP);
    expect("the ring keeps the last 20 events", n == 20 && wake_hist_count() == 20);
    expect("after wrap the newest event is first", snap[0].uptime_ms == 24 && snap[19].uptime_ms == 5);

    wake_hist_reset();
    wake_hist_followup_open();
    wake_hist_followup_speech();
    wake_hist_followup_speech();
    n = wake_hist_snapshot(snap, WAKE_HIST_CAP);
    expect("follow-up speech records one turn", n == 1 && snap[0].kind == WAKE_HIST_FOLLOWUP);
    wake_hist_add(WAKE_HIST_FOLLOWUP, "Hey Groky", 970, 962, 960, 0);
    wake_hist_followup_speech();
    expect("a follow-up wake word is not recorded twice when speech starts", wake_hist_count() == 2);
    wake_hist_followup_close();
    wake_hist_followup_speech();
    expect("speech after the follow-up window is ignored", wake_hist_count() == 2);

    wake_hist_reset();
    wake_hist_set_clock(100, 10);
    wake_hist_add(WAKE_HIST_COMMAND, NULL, 0, 0, 0, 0);
    n = wake_hist_snapshot(snap, WAKE_HIST_CAP);
    expect("clock before SNTP stores epoch 0", n == 1 && snap[0].epoch_s == 0 && snap[0].kind == WAKE_HIST_COMMAND);
    wake_hist_add(WAKE_HIST_OTHER, "bad\"label", 0, 0, 0, 0);
    n = wake_hist_json_array(json, sizeof(json));
    expect("labels with quotes are sanitized", n > 0 && strstr(json, "bad_label") != NULL && strstr(json, "bad\"label") == NULL);

    expect("a short json buffer is refused", wake_hist_json_array(json, 2) < 0);
    expect("a null json buffer is refused", wake_hist_json_array(NULL, 16) < 0);

    wake_hist_reset();
    expect("history does not span a reboot after reset", wake_hist_spans_reboot() == 0);
    wake_hist_set_clock(1700000500, 11000);
    wake_hist_add(WAKE_HIST_WAKE, "Hey Groky", 980, 965, 960, 0);
    wake_hist_add(WAKE_HIST_TAP, NULL, 0, 0, 0, 0);
    {
        unsigned char blob[4096];
        unsigned char bad[4096];
        int packed = wake_hist_pack(blob, sizeof(blob));
        expect("packed history fits the store", packed > 0 && (size_t)packed == wake_hist_store_bytes() &&
                                                    (size_t)packed <= sizeof(blob));
        wake_hist_reset();
        expect("reset clears packed history from the live ring", wake_hist_count() == 0);
        expect("unpack restores the packed history", packed > 0 && wake_hist_unpack(blob, (size_t)packed) == 0);
        n = wake_hist_snapshot(snap, WAKE_HIST_CAP);
        expect("restored history keeps both events newest first",
               n == 2 && snap[0].kind == WAKE_HIST_TAP && snap[1].kind == WAKE_HIST_WAKE &&
                   strcmp(snap[1].label, "Hey Groky") == 0);
        expect("restored history reports that it spans a reboot", wake_hist_spans_reboot() == 1);
        memcpy(bad, blob, (size_t)packed);
        bad[packed - 1] ^= 0xff;
        expect("a corrupt packed history is rejected", wake_hist_unpack(bad, (size_t)packed) < 0);
        expect("a short packed history is rejected", wake_hist_unpack(blob, 8) < 0);
        expect("rejected unpack leaves the restored history in place", wake_hist_count() == 2);
        wake_hist_boot();
        expect("boot keeps a valid retained history and marks the reboot",
               wake_hist_count() == 2 && wake_hist_spans_reboot() == 1);
        wake_hist_reset();
        memset(blob, 0, sizeof(blob));
        expect("boot after a cold clear starts empty", wake_hist_unpack(blob, wake_hist_store_bytes()) < 0);
        wake_hist_boot();
        expect("boot with no retained history stays empty",
               wake_hist_count() == 0 && wake_hist_spans_reboot() == 0);
    }

    wake_hist_reset();
    expect("writer thread starts", pthread_create(&tw, NULL, writer, NULL) == 0);
    expect("reader thread starts", pthread_create(&tr, NULL, reader, NULL) == 0);
    pthread_join(tw, NULL);
    pthread_join(tr, &reader_rc);
    expect("concurrent snapshot stays consistent", reader_rc == NULL);
    expect("concurrent writes fill the ring", wake_hist_count() == WAKE_HIST_CAP);

    if (g_failed) {
        fprintf(stderr, "%d wake hist checks failed\n", g_failed);
        return 1;
    }
    printf("wake hist checks passed\n");
    return 0;
}
