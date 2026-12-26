/* Host tests for xAI Realtime 28-voice registry & helpers (voice_prefs.c). */
#include <stdio.h>
#include <string.h>

#include "voice_prefs.h"

static int g_failed;

static void expect(const char *name, int cond)
{
    if (cond) {
        printf("ok %s\n", name);
        return;
    }
    fprintf(stderr, "FAIL %s\n", name);
    g_failed++;
}

int main(void)
{
    static const char *k_expected[28] = {
        "ara", "eve", "leo", "rex", "sal", "carina", "zagan", "helix",
        "orion", "luna", "iris", "altair", "zenith", "perseus", "helios",
        "lux", "kepler", "rigel", "cosmo", "celeste", "ursa", "sirius",
        "lumen", "castor", "naksh", "atlas", "aurora", "liora",
    };

    expect("exactly 28 built-in xAI Realtime voices", voice_prefs_count() == 28);

    int all_match = 1;
    for (int i = 0; i < 28; i++) {
        const char *got = voice_prefs_name(i);
        if (got == NULL || strcmp(got, k_expected[i]) != 0) {
            all_match = 0;
        }
        if (voice_prefs_find(k_expected[i]) != i) {
            all_match = 0;
        }
    }
    expect("all 28 voices match exact order and lookup", all_match);
    expect("out-of-range index returns NULL",
           voice_prefs_name(-1) == NULL && voice_prefs_name(28) == NULL);

    /* Case-insensitive & whitespace-trimmed validation */
    expect("case-insensitive EVE -> eve", strcmp(voice_prefs_canonical("EVE"), "eve") == 0);
    expect("mixed case OrIoN -> orion", strcmp(voice_prefs_canonical("OrIoN"), "orion") == 0);
    expect("trimmed whitespace '  Liora \\n' -> liora",
           strcmp(voice_prefs_canonical("  Liora \n"), "liora") == 0);
    expect("unknown voice rejected", voice_prefs_canonical("alloy") == NULL);
    expect("empty and NULL rejected",
           voice_prefs_canonical("") == NULL && voice_prefs_canonical("   ") == NULL &&
           voice_prefs_canonical(NULL) == NULL);

    /* Next cycling wraps cleanly across all 28 voices */
    expect("next(eve) -> leo", strcmp(voice_prefs_next("eve"), "leo") == 0);
    expect("next(liora) wraps to ara", strcmp(voice_prefs_next("liora"), "ara") == 0);
    expect("next(unknown) starts at ara", strcmp(voice_prefs_next("unknown"), "ara") == 0);

    /* Display formatting (title case) */
    char disp[32];
    voice_prefs_display("eve", disp, sizeof(disp));
    expect("display('eve') -> 'Eve'", strcmp(disp, "Eve") == 0);
    voice_prefs_display("CELESTE", disp, sizeof(disp));
    expect("display('CELESTE') -> 'Celeste'", strcmp(disp, "Celeste") == 0);

    /* Mid-session session.update payload */
    char msg[128];
    size_t n = voice_prefs_format_session_update("Orion", msg, sizeof(msg));
    expect("session.update JSON formatted with canonical lowercase voice",
           n > 0 && strcmp(msg, "{\"type\":\"session.update\",\"session\":{\"voice\":\"orion\"}}") == 0);
    expect("session.update rejects invalid voice",
           voice_prefs_format_session_update("bogus", msg, sizeof(msg)) == 0);

    /* Comma list & list_voices JSON output */
    char list[256];
    size_t ln = voice_prefs_format_list(list, sizeof(list));
    expect("format_list starts with ara and ends with liora",
           ln > 0 && strncmp(list, "ara, eve, leo", 13) == 0 &&
           strstr(list, "atlas, aurora, liora") != NULL);

    char jout[512];
    size_t jn = voice_prefs_format_list_json("LUNA", jout, sizeof(jout));
    expect("list_voices JSON has current and all voices",
           jn > 0 && strstr(jout, "\"current\":\"luna\"") != NULL &&
           strstr(jout, "\"voices\":[\"ara\",\"eve\",") != NULL &&
           strstr(jout, "\"liora\"]}") != NULL);

    if (g_failed) {
        fprintf(stderr, "%d voice_prefs checks failed\n", g_failed);
        return 1;
    }
    printf("voice_prefs checks passed\n");
    return 0;
}
