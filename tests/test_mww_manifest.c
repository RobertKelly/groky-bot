#include "mww_manifest.h"

#include <stdio.h>
#include <stdlib.h>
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

static int read_file(const char *path, char *buf, size_t buf_sz, size_t *out_n)
{
    FILE *fp = fopen(path, "rb");
    size_t n;
    if (fp == NULL) {
        return 0;
    }
    n = fread(buf, 1, buf_sz - 1, fp);
    if (ferror(fp) || n == 0 || n >= buf_sz - 1) {
        fclose(fp);
        return -1;
    }
    fclose(fp);
    buf[n] = '\0';
    *out_n = n;
    return 1;
}

static const char *k_valid =
    "{\n"
    "  \"type\": \"micro\",\n"
    "  \"wake_word\": \"Hey Groky\",\n"
    "  \"author\": \"trainer\",\n"
    "  \"website\": \"\",\n"
    "  \"model\": \"./hey_groky.tflite\",\n"
    "  \"trained_languages\": [\"en\"],\n"
    "  \"version\": 2,\n"
    "  \"micro\": {\n"
    "    \"probability_cutoff\": 0.97,\n"
    "    \"sliding_window_size\": 5,\n"
    "    \"feature_step_size\": 10,\n"
    "    \"tensor_arena_size\": 32000,\n"
    "    \"minimum_esphome_version\": \"2024.7.0\"\n"
    "  }\n"
    "}\n";

int main(void)
{
    mww_manifest_t m;
    char missing_cutoff[] =
        "{"
        "\"type\":\"micro\","
        "\"wake_word\":\"Hey Groky\","
        "\"model\":\"hey_groky.tflite\","
        "\"version\":2,"
        "\"micro\":{"
        "\"sliding_window_size\":5,"
        "\"feature_step_size\":10,"
        "\"tensor_arena_size\":32000"
        "}"
        "}";
    char bad_step[] =
        "{"
        "\"type\":\"micro\","
        "\"wake_word\":\"Hey Grok Bot\","
        "\"model\":\"hey_grok_bot.tflite\","
        "\"version\":2,"
        "\"micro\":{"
        "\"probability_cutoff\":0.91,"
        "\"sliding_window_size\":5,"
        "\"feature_step_size\":20,"
        "\"tensor_arena_size\":32000"
        "}"
        "}";
    char bad_type[] =
        "{"
        "\"type\":\"tflite\","
        "\"wake_word\":\"Hey Grok\","
        "\"model\":\"hey_grok.tflite\","
        "\"version\":2,"
        "\"micro\":{"
        "\"probability_cutoff\":0.9,"
        "\"sliding_window_size\":5,"
        "\"feature_step_size\":10,"
        "\"tensor_arena_size\":32000"
        "}"
        "}";

    expect("a complete microWakeWord manifest parses",
           mww_manifest_parse(k_valid, strlen(k_valid), &m));
    expect("wake_word comes from the manifest", strcmp(m.wake_word, "Hey Groky") == 0);
    expect("model basename drops the directory", strcmp(m.model_file, "hey_groky.tflite") == 0);
    expect("probability_cutoff 0.97 becomes 970 thousandths", m.probability_cutoff_milli == 970);
    expect("sliding_window_size comes from the manifest", m.sliding_window_size == 5);
    expect("tensor_arena_size comes from the manifest", m.tensor_arena_size == 32000);
    expect("feature_step_size comes from the manifest", m.feature_step_size == 10);
    expect("the matching tflite name is accepted", mww_manifest_model_matches(&m, "hey_groky.tflite"));
    expect("a different tflite name is rejected", !mww_manifest_model_matches(&m, "hey_grok_bot.tflite"));
    expect("a missing probability_cutoff is rejected",
           !mww_manifest_parse(missing_cutoff, strlen(missing_cutoff), &m));
    expect("a feature_step_size other than 10 is rejected",
           !mww_manifest_parse(bad_step, strlen(bad_step), &m));
    expect("a non-micro type is rejected", !mww_manifest_parse(bad_type, strlen(bad_type), &m));
    expect("empty JSON is rejected", !mww_manifest_parse("", 0, &m));
    expect("truncated JSON is rejected", !mww_manifest_parse("{", 1, &m));

    {
        char buf[1024];
        size_t n = 0;
        int got = read_file("assets/wake/hey_groky.json", buf, sizeof(buf), &n);
        if (got != 0) {
            expect("shipped hey_groky.json can be read", got > 0);
            if (got > 0) {
                expect("shipped hey_groky.json parses", mww_manifest_parse(buf, n, &m));
                expect("shipped Hey Groky label is Hey Groky", strcmp(m.wake_word, "Hey Groky") == 0);
                expect("shipped hey_groky model file matches", strcmp(m.model_file, "hey_groky.tflite") == 0);
                expect("shipped Hey Groky cutoff is 915 thousandths", m.probability_cutoff_milli == 915);
                expect("shipped Hey Groky window is 5", m.sliding_window_size == 5);
                expect("shipped Hey Groky arena is 32000", m.tensor_arena_size == 32000);
            }
        }
        got = read_file("assets/wake/hey_grok_bot.json", buf, sizeof(buf), &n);
        if (got != 0) {
            expect("shipped hey_grok_bot.json can be read", got > 0);
            if (got > 0) {
                expect("shipped hey_grok_bot.json parses", mww_manifest_parse(buf, n, &m));
                expect("shipped Hey Grok Bot label is Hey Grok Bot", strcmp(m.wake_word, "Hey Grok Bot") == 0);
                expect("shipped Hey Grok Bot cutoff stays 970 thousandths", m.probability_cutoff_milli == 970);
            }
        }
    }

    if (g_failed) {
        fprintf(stderr, "%d failed\n", g_failed);
        return 1;
    }
    printf("all passed\n");
    return 0;
}
