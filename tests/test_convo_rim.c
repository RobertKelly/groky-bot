#include <stdio.h>
#include <string.h>

#include "face_present.h"
#include "rim_clock.h"
#include "rim_cue.h"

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

static face_rim_view_t quiet_view(void)
{
    face_rim_view_t v;
    memset(&v, 0, sizeof(v));
    v.hold_permille = -1;
    v.ota_permille = -1;
    v.clock_mode = RIM_CLOCK_HIDDEN;
    return v;
}

static int gate_stays_on(const face_rim_view_t *view)
{
    rim_cue_shown_t shown;
    fpr_gate_t g;
    int i;
    int on = 0;
    rim_cue_shown(view, &shown);
    if (rim_cue_shown_any(&shown)) {
        return 0;
    }
    fpr_gate_init(&g);
    for (i = 0; i < FPR_ENTER_TICKS; i++) {
        on = fpr_gate_update(&g, 1);
    }
    if (!on) {
        return 0;
    }
    for (i = 0; i < 30; i++) {
        if (fpr_gate_update(&g, !rim_cue_shown_any(&shown)) != 1) {
            return 0;
        }
    }
    return 1;
}

static void expect_conversation(const char *state, face_rim_view_t view)
{
    rim_cue_shown_t shown;
    char name[96];
    rim_cue_shown(&view, &shown);
    snprintf(name, sizeof(name), "%s shows no ring", state);
    expect(name, !shown.ring);
    snprintf(name, sizeof(name), "%s shows no halo or other rim cue", state);
    expect(name, !shown.volume && !shown.hold && !shown.ota && !shown.clock && !rim_cue_shown_any(&shown));
    snprintf(name, sizeof(name), "%s keeps the PPA path gate on", state);
    expect(name, gate_stays_on(&view));
}

static void test_conversation_states(void)
{
    face_rim_view_t v = quiet_view();
    expect_conversation("listening", v);
    expect_conversation("follow-up window", v);
    expect_conversation("thinking", v);
    expect_conversation("Grok Bot ask pending", v);
    expect_conversation("speaking", v);
    expect_conversation("named bot reply", v);
}

static void test_kept_cues(void)
{
    face_rim_view_t v = quiet_view();
    rim_cue_shown_t shown;
    fpr_gate_t g;
    int i;

    v.ringing = true;
    rim_cue_shown(&v, &shown);
    expect("a ringing alarm or timer still shows the ring", shown.ring && rim_cue_shown_any(&shown));

    v = quiet_view();
    v.volume_alpha = 200;
    v.volume = 40;
    rim_cue_shown(&v, &shown);
    expect("the volume arc still shows", shown.volume && !shown.ring);

    v = quiet_view();
    v.hold_permille = 400;
    rim_cue_shown(&v, &shown);
    expect("the settings hold arc still shows", shown.hold && !shown.ring);

    v = quiet_view();
    v.ota_permille = 250;
    rim_cue_shown(&v, &shown);
    expect("the OTA arc still shows", shown.ota && !shown.ring);

    v = quiet_view();
    v.clock_mode = RIM_CLOCK_FULL;
    rim_cue_shown(&v, &shown);
    expect("the idle clock still shows", shown.clock && !shown.ring);

    v = quiet_view();
    v.ringing = true;
    rim_cue_shown(&v, &shown);
    fpr_gate_init(&g);
    for (i = 0; i < FPR_ENTER_TICKS; i++) {
        fpr_gate_update(&g, 1);
    }
    expect("a visible ringing ring leaves the PPA path",
           rim_cue_shown_any(&shown) && fpr_gate_update(&g, !rim_cue_shown_any(&shown)) == 0);
}

int main(void)
{
    test_conversation_states();
    test_kept_cues();
    if (g_failed) {
        fprintf(stderr, "%d failed\n", g_failed);
        return 1;
    }
    printf("conversation rim tests passed\n");
    return 0;
}
