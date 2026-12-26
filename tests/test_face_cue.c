#include "face_cue.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "bot_style.h"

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

static void test_every_cue_is_a_look(void)
{
    expect("there are cues", face_cue_count() >= 8);
    for (int i = 0; i < face_cue_count(); i++) {
        const face_cue_t *cue = face_cue_at(i);
        uint32_t rgb = 0;
        char name[64];
        snprintf(name, sizeof(name), "cue %s has a valid colour", cue->name);
        expect(name, bot_style_parse_color(cue->color, &rgb) && rgb != 0);
        snprintf(name, sizeof(name), "cue %s shape is a face shape", cue->name);
        expect(name, cue->shape == NULL || bot_style_shape(cue->shape) >= 0);
        snprintf(name, sizeof(name), "cue %s is found by name", cue->name);
        expect(name, face_cue_find(cue->name) == cue);
    }
    expect("index out of range", face_cue_at(-1) == NULL && face_cue_at(face_cue_count()) == NULL);
}

static void test_names(void)
{
    const char *want[] = {"working", "done", "happy", "attention", "reminder", "question", "warning", "error"};
    for (size_t i = 0; i < sizeof(want) / sizeof(want[0]); i++) {
        char name[64];
        snprintf(name, sizeof(name), "cue %s exists", want[i]);
        expect(name, face_cue_find(want[i]) != NULL);
    }
    expect("unknown cue", face_cue_find("dance") == NULL);
    expect("NULL cue", face_cue_find(NULL) == NULL && face_cue_find("") == NULL);
    expect("names are case sensitive", face_cue_find("Done") == NULL);
}

static void test_look_json(void)
{
    char out[96];
    expect("done is green with a sparkle", face_cue_look_json("done", out, sizeof(out)) > 0 &&
                                               strcmp(out, "{\"color\":\"#3DDC84\",\"shape\":\"sparkle\"}") == 0);
    expect("working is a colour only", face_cue_look_json("working", out, sizeof(out)) > 0 &&
                                           strcmp(out, "{\"color\":\"#3DDCFF\"}") == 0);
    expect("no words in any look", strstr(out, "text") == NULL && strstr(out, "title") == NULL);
    expect("unknown cue gives nothing", face_cue_look_json("dance", out, sizeof(out)) == -1 && out[0] == '\0');
    expect("short buffer", face_cue_look_json("done", out, 10) == -1 && out[0] == '\0');
    expect("show type", face_cue_show_type("cue") && !face_cue_show_type("card") && !face_cue_show_type(NULL));
}

int main(void)
{
    test_every_cue_is_a_look();
    test_names();
    test_look_json();
    if (g_failed) {
        fprintf(stderr, "%d failed\n", g_failed);
        return 1;
    }
    printf("all face_cue tests passed\n");
    return 0;
}
