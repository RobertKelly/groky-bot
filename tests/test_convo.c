#include "convo.h"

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

#define MS(x) ((int64_t)(x) * 1000)

/* Faint room noise (afe rms 19 peak 101) flickers the AFE VAD to speech.
 * It must not re-arm the follow-up deadline or keep the window open. */
static void test_ambient_vad(void)
{
    convo_t c;
    convo_init(&c, true);
    convo_note_user_turn(&c, MS(1000));
    convo_on_listen(&c, true, MS(10000));
    expect("window opens at now", c.window_us == MS(10000));

    /* AFE flickers once a second for a minute, server_vad hears nothing. */
    int moved = 0;
    for (int t = 10500; t < 70000; t += 1000) {
        moved += convo_on_vad_speech(&c, MS(t), false) ? 1 : 0;
    }
    expect("ambient flicker never moves the deadline", moved == 0);
    expect("ambient flicker is not heard speech", c.heard == 0);
    expect("ambient flicker does not refresh engagement", c.last_user_us == MS(1000));
    expect("ambient follow-up closes at its deadline",
           convo_followup_deadline(&c, MS(10000 + CONVO_FOLLOWUP_MS + 1), false, false) == CONVO_ACT_IDLE);
    expect("ambient follow-up still closes a minute on",
           convo_followup_deadline(&c, MS(70000), false, false) == CONVO_ACT_IDLE);

    /* Real speech: server_vad sent speech_started. */
    convo_init(&c, true);
    convo_on_listen(&c, true, MS(0));
    expect("server-confirmed speech moves the deadline", convo_on_vad_speech(&c, MS(2000), true));
    expect("server-confirmed speech is heard", c.heard == 1 && c.last_user_us == MS(2000));
    expect("extension is the window", convo_listen_extend_ms(&c, MS(2000), CONVO_FOLLOWUP_MS) == CONVO_FOLLOWUP_MS);
    expect("heard follow-up keeps listening for the commit",
           convo_followup_deadline(&c, MS(7001), true, false) == CONVO_ACT_FOLLOWUP);
    expect("the follow-up cap counts from the first speech", c.window_us == MS(2000));
    expect("extension never passes the cap",
           convo_listen_extend_ms(&c, MS(2000 + CONVO_LISTEN_MAX_MS - 1000), CONVO_FOLLOWUP_MS) == 1000);
    expect("no extension at the cap",
           convo_listen_extend_ms(&c, MS(2000 + CONVO_LISTEN_MAX_MS), CONVO_FOLLOWUP_MS) == 0);
    expect("uncommitted speech closes at the cap",
           convo_followup_deadline(&c, MS(2000 + CONVO_LISTEN_MAX_MS), true, false) == CONVO_ACT_IDLE);
    (void)convo_on_vad_speech(&c, MS(9000), true);
    expect("later speech does not move the cap again", c.window_us == MS(2000));

    convo_init(&c, true);
    convo_on_listen(&c, true, MS(0));
    int64_t late = MS(CONVO_FOLLOWUP_MS - 200);
    expect("speech late in the window is heard", convo_on_vad_speech(&c, late, true));
    expect("speech late in the window still gets the full cap to finish",
           convo_followup_deadline(&c, late + MS(CONVO_LISTEN_MAX_MS - 1000), true, false) == CONVO_ACT_FOLLOWUP);

    /* Simulate the state task: deadline re-armed only through the rules,
     * the server hearing "speech" in the noise forever, never committing. */
    convo_init(&c, true);
    convo_on_listen(&c, true, MS(0));
    int64_t deadline = MS(CONVO_FOLLOWUP_MS);
    int64_t closed = -1;
    for (int64_t t = MS(100); t < MS(120000); t += MS(100)) {
        if (convo_on_vad_speech(&c, t, true)) {
            int ms = convo_listen_extend_ms(&c, t, CONVO_FOLLOWUP_MS);
            if (ms > 0) {
                deadline = t + MS(ms);
            }
        }
        if (t > deadline) {
            if (convo_followup_deadline(&c, t, true, false) == CONVO_ACT_FOLLOWUP) {
                deadline = t + MS(convo_listen_extend_ms(&c, t, CONVO_FOLLOWUP_MS));
            } else {
                closed = t;
                break;
            }
        }
    }
    expect("endless uncommitted speech is cut at the hard cap",
           closed >= MS(CONVO_LISTEN_MAX_MS) && closed <= MS(CONVO_LISTEN_MAX_MS + 200));

    convo_init(&c, true);
    convo_on_listen(&c, false, MS(0));
    expect("listen timeout with server speech holds the window",
           convo_listen_hold_ms(&c, MS(8000), true, 8000) == 8000);
    expect("the hold never passes the cap", convo_listen_hold_ms(&c, MS(16000), true, 8000) == 4000);
    expect("at the cap the device commits", convo_listen_hold_ms(&c, MS(CONVO_LISTEN_MAX_MS), true, 8000) == 0);
    expect("without server speech nothing holds", convo_listen_hold_ms(&c, MS(8000), false, 8000) == 0);
    convo_init(&c, false);
    convo_on_listen(&c, false, MS(0));
    expect("outside conversation mode the timeout commits", convo_listen_hold_ms(&c, MS(8000), true, 8000) == 0);
    expect("null convo holds nothing", convo_listen_hold_ms(0, MS(8000), true, 8000) == 0);

    convo_init(&c, true);
    convo_on_listen(&c, false, MS(0));
    deadline = MS(8000);
    closed = -1;
    for (int64_t t = MS(100); t < MS(60000); t += MS(100)) {
        if (t > deadline) {
            int ms = convo_listen_hold_ms(&c, t, true, 8000);
            if (ms > 0) {
                deadline = t + MS(ms);
            } else {
                closed = t;
                break;
            }
        }
    }
    expect("a listen the server keeps hearing commits at the cap, not at 8 s",
           closed >= MS(CONVO_LISTEN_MAX_MS) && closed <= MS(CONVO_LISTEN_MAX_MS + 200));

    /* A Grok Bot answer still owed keeps listening; the cap starts over. */
    convo_init(&c, true);
    convo_on_listen(&c, true, MS(0));
    expect("owed answer keeps listening", convo_followup_deadline(&c, MS(30000), true, true) == CONVO_ACT_FOLLOWUP);
    expect("owed answer restarts the window", c.window_us == MS(30000));
    expect("owed answer re-arms a full window",
           convo_listen_extend_ms(&c, MS(30000), CONVO_FOLLOWUP_MS) == CONVO_FOLLOWUP_MS);

    /* Wake window: ambient alone does not move it either. */
    convo_init(&c, true);
    convo_on_listen(&c, false, MS(0));
    expect("wake window ignores ambient flicker", !convo_on_vad_speech(&c, MS(500), false));
    expect("wake window is not a follow-up deadline",
           convo_followup_deadline(&c, MS(9000), true, false) == CONVO_ACT_IDLE);
    expect("null convo is safe", !convo_on_vad_speech(0, MS(1), true) && convo_listen_extend_ms(0, MS(1), 5000) == 0);
}

int main(void)
{
    convo_t c;

    /* Follow-up after a voice turn whose audio already drained. */
    convo_init(&c, true);
    convo_note_user_turn(&c, MS(1000));
    expect("drained reply opens follow-up", convo_on_speak_end(&c, MS(4000), false, false) == CONVO_ACT_FOLLOWUP);

    /* response.done arrives while the ring still plays: wait, then open. */
    convo_init(&c, true);
    convo_note_user_turn(&c, MS(1000));
    expect("busy playback defers follow-up", convo_on_speak_end(&c, MS(4000), true, false) == CONVO_ACT_NONE);
    expect("still waiting while audio plays", convo_tick(&c, MS(4500), true, false) == CONVO_ACT_NONE);
    expect("follow-up once the ring drains", convo_tick(&c, MS(4600), false, false) == CONVO_ACT_FOLLOWUP);
    expect("tick after follow-up is quiet", convo_tick(&c, MS(4700), false, false) == CONVO_ACT_NONE);

    /* A stuck playback gate does not hold Groky in SPEAKING forever. */
    convo_init(&c, true);
    convo_note_user_turn(&c, MS(0));
    (void)convo_on_speak_end(&c, MS(2000), true, false);
    expect("drain wait is capped",
           convo_tick(&c, MS(2000 + CONVO_DRAIN_WAIT_MAX_MS), true, false) == CONVO_ACT_FOLLOWUP);

    /* No follow-up for an unsolicited line (timer, notification). */
    convo_init(&c, true);
    expect("unprompted speech goes idle", convo_on_speak_end(&c, MS(5000), false, false) == CONVO_ACT_IDLE);

    /* Grok Bot answer through /speak 40 s after the ask still counts. */
    convo_init(&c, true);
    convo_note_user_turn(&c, MS(1000));
    expect("late Grok Bot answer opens follow-up",
           convo_on_speak_end(&c, MS(41000), false, false) == CONVO_ACT_FOLLOWUP);
    expect("stale conversation goes idle",
           convo_on_speak_end(&c, MS(1000 + CONVO_ENGAGED_MS + 1), false, false) == CONVO_ACT_IDLE);

    convo_init(&c, false);
    convo_note_user_turn(&c, MS(1000));
    expect("disabled follow-up goes idle", convo_on_speak_end(&c, MS(2000), false, false) == CONVO_ACT_IDLE);

    /* A reply still owed (tool call out, Grok Bot has the question). */
    /* "Let me check with Grok Bot." then ask_grok_bot: the ask is not
     * accepted yet at response.done, so owed holds thinking through the
     * drain instead of opening the follow-up mic. */
    convo_init(&c, true);
    convo_note_user_turn(&c, MS(509390));
    expect("owed ack while playing waits for the drain",
           convo_on_speak_end(&c, MS(510400), true, true) == CONVO_ACT_NONE);
    expect("owed: no follow-up while audio drains", convo_tick(&c, MS(511000), true, true) == CONVO_ACT_NONE);
    expect("owed: drained ack goes to thinking, not follow-up",
           convo_tick(&c, MS(511470), false, true) == CONVO_ACT_THINK);
    expect("tick after thinking is quiet", convo_tick(&c, MS(511600), false, false) == CONVO_ACT_NONE);
    expect("owed with drain timeout still thinks",
           (convo_on_speak_end(&c, MS(520000), true, true),
            convo_tick(&c, MS(520000 + CONVO_DRAIN_WAIT_MAX_MS), true, true)) == CONVO_ACT_THINK);
    expect("owed and already drained thinks at once", convo_on_speak_end(&c, MS(530000), false, true) == CONVO_ACT_THINK);
    /* The Grok Bot answer plays at 553 s, 44 s after the question: follow-up. */
    expect("answer spoken within the engaged window follows up",
           convo_on_speak_end(&c, MS(556750), false, false) == CONVO_ACT_FOLLOWUP);
    /* Owed wins with conversation mode off and outside the engaged window. */
    convo_init(&c, false);
    expect("owed thinks with conversation off", convo_on_speak_end(&c, MS(1000), false, true) == CONVO_ACT_THINK);
    convo_init(&c, true);
    convo_note_user_turn(&c, MS(1000));
    expect("owed thinks after the engaged window",
           convo_on_speak_end(&c, MS(1000 + CONVO_ENGAGED_MS + 5000), true, true) == CONVO_ACT_NONE &&
           convo_tick(&c, MS(1000 + CONVO_ENGAGED_MS + 6000), false, true) == CONVO_ACT_THINK);
    expect("drain that ends not owed and not engaged idles",
           (convo_on_speak_end(&c, MS(1000 + CONVO_ENGAGED_MS + 7000), true, true),
            convo_tick(&c, MS(1000 + CONVO_ENGAGED_MS + 8000), false, false)) == CONVO_ACT_IDLE);
    /* response.done of the get_time call arrives in THINKING. */
    expect("tool-call response end keeps thinking", convo_on_think_end(true) == CONVO_ACT_THINK);
    expect("empty response end with nothing owed idles", convo_on_think_end(false) == CONVO_ACT_IDLE);
    expect("null convo with owed thinks", convo_on_speak_end(0, MS(1), false, true) == CONVO_ACT_THINK);
    expect("tool wait is bounded", CONVO_TOOL_REPLY_MAX_MS >= 5000 && CONVO_TOOL_REPLY_MAX_MS <= 30000);
    expect("answer wait is bounded", CONVO_ANSWER_WAIT_MS >= 30000 && CONVO_ANSWER_WAIT_MS <= 120000);

    /* Quiet timeout: a silent follow-up window ends with no miss earcon,
     * a wake with no speech is still a miss. */
    convo_init(&c, true);
    convo_on_listen(&c, true, MS(0));
    expect("silent follow-up ends quietly", convo_quiet_timeout(&c, false));
    expect("follow-up with server speech is not quiet", !convo_quiet_timeout(&c, true));
    convo_on_speech(&c, MS(100));
    expect("follow-up with local speech is not quiet", !convo_quiet_timeout(&c, false));
    expect("speech in follow-up refreshes engagement", c.last_user_us == MS(100));
    convo_on_listen(&c, false, MS(0));
    expect("wake window without speech is a miss", !convo_quiet_timeout(&c, false));
    convo_on_listen(&c, true, MS(0));
    convo_reset(&c);
    expect("reset clears follow-up", !convo_quiet_timeout(&c, false) && c.draining == 0);

    /* No wake chime API can call into an open capture. */
#ifdef CONVO_CHIME_MAX_MS
    expect("wake chime constants are gone", 0);
#endif

    /* Uplink burst: drains faster than real time, never zero. */
    expect("empty backlog sends one pass", convo_uplink_burst(0, 640) == 1);
    expect("small backlog sends what is there", convo_uplink_burst(640 * 5, 640) == 5);
    expect("burst is capped", convo_uplink_burst(640 * 400, 640) == CONVO_UPLINK_BURST_FRAMES);
    expect("burst beats real time at 20 ms loops", CONVO_UPLINK_BURST_FRAMES >= 4);
    expect("zero frame size is safe", convo_uplink_burst(1000, 0) == 1);

    /* VAD tuning backs off after a rejection. */
    expect("vad tune on by default", convo_vad_tune_allowed(0));
    expect("vad tune off after a reject", !convo_vad_tune_allowed(1));
    expect("silence window is in xAI's range", CONVO_VAD_SILENCE_MS > 0 && CONVO_VAD_SILENCE_MS <= 10000);
    expect("silence window is 900 ms so a mid-sentence pause is not the end", CONVO_VAD_SILENCE_MS == 900);
    expect("wake pre-roll floor is 600 ms", CONVO_PREROLL_MS == 600);
    expect("wake hold fits the pre-roll ring", CONVO_WAKE_HOLD_MAX_MS < CONVO_PREROLL_RING_MS);
    expect("pre-roll fits the ring", CONVO_PREROLL_MS < CONVO_PREROLL_RING_MS &&
                                         CONVO_BARGE_PREROLL_MS < CONVO_PREROLL_RING_MS);
    expect("follow-up window is 15 s", CONVO_FOLLOWUP_MS == 15000);
    expect("listen cap is longer than the window", CONVO_LISTEN_MAX_MS > CONVO_FOLLOWUP_MS);

    test_ambient_vad();

    /* Issue 4: a reply that streams faster than real time must fit the ring,
     * and nothing that waits on playback may give up while it is still
     * playing a whole ring. */
    expect("playback ring holds a 30 s reply", CONVO_PLAY_RING_MS >= 30000);
    expect("drain wait covers a full ring", CONVO_DRAIN_WAIT_MAX_MS > CONVO_PLAY_RING_MS);
    expect("reply write wait stays short next to the send wait",
           CONVO_PLAY_WRITE_MS >= 200 && CONVO_PLAY_WRITE_MS * 4 <= CONVO_WS_SEND_WAIT_MS);
    expect("speaking deadline below its hard cap", CONVO_SPEAK_DEADLINE_MS < CONVO_SPEAK_MAX_MS);
    expect("hard cap covers a full ring after the deadline",
           CONVO_SPEAK_MAX_MS >= CONVO_SPEAK_DEADLINE_MS + CONVO_PLAY_RING_MS);
    expect("idle speaker ends SPEAKING at the deadline", convo_speak_expired(false, MS(60000)));
    expect("a reply still playing keeps SPEAKING", !convo_speak_expired(true, MS(60000)));
    expect("a reply still playing keeps SPEAKING near the cap", !convo_speak_expired(true, MS(CONVO_SPEAK_MAX_MS - 1)));
    expect("a stuck playback gate ends at the hard cap", convo_speak_expired(true, MS(CONVO_SPEAK_MAX_MS)));

    /* Issue 2: keep talking while it works. */
    expect("speech while thinking continues the turn", convo_may_continue(true, false, false));
    expect("no continuation with the mic closed (tap, tool wait)", !convo_may_continue(false, false, false));
    expect("no continuation once the reply is audible", !convo_may_continue(true, true, false));
    expect("no continuation with a tool out", !convo_may_continue(true, false, true));
    expect("a reply opens the uplink when no turn is closing",
           convo_reply_uplink(false, false, false) == CONVO_UPLINK_OPEN &&
               convo_reply_uplink(false, false, true) == CONVO_UPLINK_OPEN);
    expect("a committed conversation turn opens it once its closing silence is out",
           convo_reply_uplink(true, false, true) == CONVO_UPLINK_AFTER_FINISH &&
               convo_reply_uplink(true, true, true) == CONVO_UPLINK_AFTER_FINISH);
    expect("a closing turn outside a conversation keeps it shut",
           convo_reply_uplink(true, false, false) == CONVO_UPLINK_SHUT &&
               convo_reply_uplink(true, true, false) == CONVO_UPLINK_SHUT &&
               convo_reply_uplink(false, true, false) == CONVO_UPLINK_SHUT &&
               convo_reply_uplink(false, true, true) == CONVO_UPLINK_SHUT);
    expect("a pending Grok Bot answer keeps listening", convo_listen_while_owed(true, false, true));
    expect("a tool reply keeps the mic closed", !convo_listen_while_owed(true, true, true) &&
                                                  !convo_listen_while_owed(true, true, false));
    expect("no listening wait outside conversation mode", !convo_listen_while_owed(false, false, true));
    expect("nothing owed is not a wait", !convo_listen_while_owed(true, false, false));
    expect("/speak waits while the person talks", convo_defer_spoken(true, false, false, false));
    expect("/speak waits while thinking", convo_defer_spoken(false, true, false, false));
    expect("/speak waits while Groky speaks", convo_defer_spoken(false, false, true, false));
    expect("/speak waits for a live response", convo_defer_spoken(false, false, false, true));
    expect("/speak goes at once when clear", !convo_defer_spoken(false, false, false, false));
    expect("an empty continuation still gets its reply", convo_on_miss(true) == CONVO_ACT_THINK);
    expect("a plain miss idles", convo_on_miss(false) == CONVO_ACT_IDLE);

    /* wake-duplex-barge: a backlog drains without a 20 ms sleep per burst. */
    expect("catch-up with a pre-roll backlog", convo_uplink_catching_up(true, 640 * 150, 640));
    expect("catch-up from two queued frames", convo_uplink_catching_up(true, 640 * CONVO_UPLINK_CATCHUP_FRAMES, 640));
    expect("one live frame is not a backlog", !convo_uplink_catching_up(true, 640, 640));
    expect("empty is not a backlog", !convo_uplink_catching_up(true, 0, 640));
    expect("no catch-up while the socket cannot send", !convo_uplink_catching_up(false, 640 * 150, 640));
    expect("zero frame size is safe", !convo_uplink_catching_up(true, 640 * 150, 0));

    if (g_failed) {
        fprintf(stderr, "%d convo checks failed\n", g_failed);
        return 1;
    }
    printf("convo checks passed\n");
    return 0;
}
