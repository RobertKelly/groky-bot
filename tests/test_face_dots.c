/* Working dots state: when the face shows the site's thinking dots. */
#include <stdio.h>
#include <string.h>

#include "face_dots.h"

static int failures;

static void expect(const char *name, bool got, bool want)
{
    if (got != want) {
        printf("FAIL %s: got %d want %d\n", name, got, want);
        failures++;
    } else {
        printf("ok %s\n", name);
    }
}

static bool show(face_dots_t *d, int64_t t)
{
    face_dots_tick(d, t);
    return face_dots_show(d);
}

int main(void)
{
    face_dots_t d;

    face_dots_init(&d);
    expect("idle shows no dots", show(&d, 0), false);

    /* A first try, times in ms from committed. */
    face_dots_event(&d, FACE_DOTS_EV_LISTENING, 0);
    expect("listening shows no dots", show(&d, 0), false);
    face_dots_event(&d, FACE_DOTS_EV_COMMITTED, 1000);
    expect("committed: model thinking shows dots", show(&d, 1000), true);
    face_dots_event(&d, FACE_DOTS_EV_AUDIO_START, 1110);
    expect("reply audio: talking face", show(&d, 1110), false);
    face_dots_event(&d, FACE_DOTS_EV_AUDIO_END, 1650);
    expect("reply ended, nothing pending: idle", show(&d, 1660), false);

    /* ask_grok_bot happens during the first reply. */
    face_dots_init(&d);
    face_dots_event(&d, FACE_DOTS_EV_COMMITTED, 1000);
    face_dots_event(&d, FACE_DOTS_EV_AUDIO_START, 1110);
    face_dots_event(&d, FACE_DOTS_EV_ASK_START, 1200);
    expect("ask while talking keeps the talking face", show(&d, 1300), false);
    face_dots_event(&d, FACE_DOTS_EV_AUDIO_END, 1650);
    expect("gap before 'checking' line: dots", show(&d, 1700), true);
    face_dots_event(&d, FACE_DOTS_EV_AUDIO_START, 3050);
    expect("'checking' line: talking face", show(&d, 3060), false);
    face_dots_event(&d, FACE_DOTS_EV_AUDIO_END, 3600);
    expect("waiting for /speak: dots", show(&d, 3610), true);
    expect("still waiting 13 s later: dots", show(&d, 17000), true);
    face_dots_event(&d, FACE_DOTS_EV_SPEAK_ARRIVED, 17500);
    expect("/speak arrived, audio not started yet: dots", show(&d, 17600), true);
    face_dots_event(&d, FACE_DOTS_EV_AUDIO_START, 18100);
    expect("answer audio: talking face", show(&d, 18100), false);
    face_dots_event(&d, FACE_DOTS_EV_AUDIO_END, 30000);
    expect("answer finished: idle, no dots", show(&d, 30010), false);

    /* Direct answer with no Grok Bot ask. */
    face_dots_init(&d);
    face_dots_event(&d, FACE_DOTS_EV_COMMITTED, 0);
    face_dots_event(&d, FACE_DOTS_EV_SPEAK_ARRIVED, 10);
    expect("still thinking before the direct answer audio", show(&d, 10), true);
    face_dots_event(&d, FACE_DOTS_EV_AUDIO_START, 500);
    face_dots_event(&d, FACE_DOTS_EV_AUDIO_END, 2000);
    expect("direct answer ends idle", show(&d, 2001), false);

    /* Cancel, new wake, failure. */
    face_dots_init(&d);
    face_dots_event(&d, FACE_DOTS_EV_ASK_START, 0);
    face_dots_event(&d, FACE_DOTS_EV_CANCEL, 100);
    expect("cancel clears dots", show(&d, 100), false);
    face_dots_init(&d);
    face_dots_event(&d, FACE_DOTS_EV_ASK_START, 0);
    face_dots_event(&d, FACE_DOTS_EV_ASK_FAILED, 1);
    expect("failed ask clears dots", show(&d, 2), false);
    face_dots_init(&d);
    face_dots_event(&d, FACE_DOTS_EV_ASK_START, 0);
    face_dots_event(&d, FACE_DOTS_EV_LISTENING, 5000);
    /* A new wake keeps the pending ask; the answer still comes, so the
     * dots stay under the listening face. */
    expect("new wake keeps a pending ask: dots under listening", show(&d, 5000), true);
    expect("its view is on", face_dots_view(&d) == FACE_DOTS_ON, true);

    /* Timeouts. */
    face_dots_init(&d);
    face_dots_event(&d, FACE_DOTS_EV_ASK_START, 0);
    expect("ask pending before timeout", show(&d, FACE_DOTS_ASK_TIMEOUT_MS), true);
    expect("ask gives up with the voice client, after 60 s", show(&d, FACE_DOTS_ASK_TIMEOUT_MS + 1), false);
    expect("dots and voice client give up together", FACE_DOTS_ASK_TIMEOUT_MS == CONVO_ANSWER_WAIT_MS, true);
    face_dots_init(&d);
    face_dots_event(&d, FACE_DOTS_EV_COMMITTED, 0);
    expect("thinking gives up after 30 s", show(&d, FACE_DOTS_THINK_TIMEOUT_MS + 1), false);

    /* A /speak that lands while the checking line still plays. */
    face_dots_init(&d);
    face_dots_event(&d, FACE_DOTS_EV_ASK_START, 0);
    face_dots_event(&d, FACE_DOTS_EV_AUDIO_START, 100);
    face_dots_event(&d, FACE_DOTS_EV_SPEAK_ARRIVED, 200);
    expect("speak during checking: still talking", show(&d, 300), false);
    face_dots_event(&d, FACE_DOTS_EV_AUDIO_END, 900);
    expect("checking ended, answer not started: dots", show(&d, 901), true);
    face_dots_event(&d, FACE_DOTS_EV_AUDIO_START, 1200);
    face_dots_event(&d, FACE_DOTS_EV_AUDIO_END, 4000);
    expect("answer done: idle", show(&d, 4001), false);


    /* Item 4: Grok Bot could not be reached. The model's reply ends
     * with response.done, and the dots end with it. */
    face_dots_init(&d);
    face_dots_event(&d, FACE_DOTS_EV_COMMITTED, 0);
    face_dots_event(&d, FACE_DOTS_EV_AUDIO_START, 200);
    face_dots_event(&d, FACE_DOTS_EV_ASK_START, 300);
    face_dots_event(&d, FACE_DOTS_EV_ASK_RESULT_FAILED, 900);
    face_dots_event(&d, FACE_DOTS_EV_AUDIO_END, 1500);
    expect("failed ask, reply audio ended: dots until the reply is done", show(&d, 1600), true);
    face_dots_event(&d, FACE_DOTS_EV_AUDIO_START, 2500);
    expect("could-not-reach line: talking face", show(&d, 2600), false);
    face_dots_event(&d, FACE_DOTS_EV_AUDIO_END, 5000);
    face_dots_event(&d, FACE_DOTS_EV_RESPONSE_DONE, 5100);
    expect("failed ask: dots cleared when the reply ends", show(&d, 5110), false);

    /* Item 4: Grok Bot accepted the ask; response.done must not clear it. */
    face_dots_init(&d);
    face_dots_event(&d, FACE_DOTS_EV_COMMITTED, 0);
    face_dots_event(&d, FACE_DOTS_EV_ASK_START, 300);
    face_dots_event(&d, FACE_DOTS_EV_ASK_RESULT_PENDING, 900);
    face_dots_event(&d, FACE_DOTS_EV_AUDIO_START, 1200);
    face_dots_event(&d, FACE_DOTS_EV_AUDIO_END, 3000);
    face_dots_event(&d, FACE_DOTS_EV_RESPONSE_DONE, 3100);
    expect("accepted ask keeps dots after the checking reply ends", show(&d, 3200), true);

    /* Follow-up window and barge-in both show LISTENING. */
    face_dots_init(&d);
    face_dots_event(&d, FACE_DOTS_EV_COMMITTED, 0);
    face_dots_event(&d, FACE_DOTS_EV_AUDIO_START, 300);
    face_dots_event(&d, FACE_DOTS_EV_ASK_START, 400);
    face_dots_event(&d, FACE_DOTS_EV_LISTENING, 800);
    /* The voice client keeps the ask too. */
    expect("barge-in during a pending ask keeps the dots", show(&d, 810), true);
    face_dots_event(&d, FACE_DOTS_EV_COMMITTED, 2000);
    face_dots_event(&d, FACE_DOTS_EV_AUDIO_START, 2300);
    expect("the new reply speaks over them", show(&d, 2310), false);
    face_dots_event(&d, FACE_DOTS_EV_AUDIO_END, 3000);
    expect("then the dots are back while the ask waits", show(&d, 3010), true);
    face_dots_init(&d);
    face_dots_event(&d, FACE_DOTS_EV_COMMITTED, 0);
    face_dots_event(&d, FACE_DOTS_EV_LISTENING, 2000);
    expect("follow-up window listening shows no dots", show(&d, 2100), false);
    expect("follow-up window view is off", face_dots_view(&d) == FACE_DOTS_OFF, true);

    /* Item 3: resume window. */
    expect("dots back after 2 s resume the saved loop frame", face_dots_resume_frame(1000, 3000, 25) == 25, true);
    expect("dots back at 4 s still resume", face_dots_resume_frame(1000, 5000, 25) == 25, true);
    expect("dots back after 4 s replay the entry", face_dots_resume_frame(1000, 5001, 25) == -1, true);
    expect("no earlier dots: entry", face_dots_resume_frame(-1, 100, 25) == -1, true);
    expect("unknown phase: entry", face_dots_resume_frame(1000, 1500, -1) == -1, true);

    /* Item 2: phase mapping for the exit. */
    expect("loop frame phase is frame mod 42", face_dots_phase(1, 50) == 8, true);
    expect("entry frame 40 is loop frame 7", face_dots_phase(0, 40) == 7, true);
    expect("entry frame 44 is loop frame 11", face_dots_phase(0, 44) == 11, true);
    expect("entry before the dots form has no phase", face_dots_phase(0, 20) == -1, true);

    if (failures) {
        printf("%d failures\n", failures);
        return 1;
    }
    printf("face_dots tests passed\n");
    return 0;
}
