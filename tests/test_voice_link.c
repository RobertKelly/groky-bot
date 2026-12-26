/* connect-on-wake: the rules for when the xAI Realtime session is open
 * (main/voice_link.c). xAI bills a server_vad session for every minute it is
 * open, so Groky opens none at boot or while idle, connects on a wake, a
 * tap or a /speak line, and closes once the conversation is over. */
#include "voice_link.h"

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

/* Idle, quiet past the grace, nothing pending. */
static voice_link_idle_t quiet_idle(void)
{
    voice_link_idle_t in;
    memset(&in, 0, sizeof(in));
    in.idle = true;
    in.quiet_ms = VOICE_LINK_IDLE_GRACE_MS;
    return in;
}

static void test_constants(void)
{
    expect("grace is a few hundred ms", VOICE_LINK_IDLE_GRACE_MS >= 200 && VOICE_LINK_IDLE_GRACE_MS <= 1000);
    expect("connect budget is 8 to 10 s",
           VOICE_LINK_CONNECT_BUDGET_MS >= 8000 && VOICE_LINK_CONNECT_BUDGET_MS <= 10000);
    expect("response wait outlasts the grace", VOICE_LINK_RESPONSE_WAIT_MS > VOICE_LINK_IDLE_GRACE_MS);
    /* The Grok Bot answer is given up after 60 s (AWAIT_ANSWER_MAX_US). */
    expect("idle cap outlasts the Grok Bot answer wait", VOICE_LINK_IDLE_MAX_MS > 60000);
    expect("idle cap outlasts the response wait", VOICE_LINK_IDLE_MAX_MS > VOICE_LINK_RESPONSE_WAIT_MS);
    expect("after a conversation the idle session is kept about 90 s", VOICE_LINK_IDLE_KEEP_MS == 90000);
    expect("the idle keep outlasts the Grok Bot answer wait and the grace",
           VOICE_LINK_IDLE_KEEP_MS > 60000 && VOICE_LINK_IDLE_KEEP_MS > VOICE_LINK_IDLE_GRACE_MS);
    expect("the idle keep stays under the idle cap", VOICE_LINK_IDLE_KEEP_MS < VOICE_LINK_IDLE_MAX_MS);
    expect("the token lives 300 s and is reused with a 60 s margin",
           VOICE_LINK_TOKEN_TTL_MS == 300000 && VOICE_LINK_TOKEN_MARGIN_MS == 60000);
    expect("the idle keep is shorter than the token's reuse window",
           VOICE_LINK_IDLE_KEEP_MS < VOICE_LINK_TOKEN_TTL_MS - VOICE_LINK_TOKEN_MARGIN_MS);
}

static void test_next(void)
{
    expect("boot without demand waits (no session at boot)",
           voice_link_next(VOICE_LINK_END_BOOT, false, false) == VOICE_LINK_WAIT);
    expect("boot with demand connects", voice_link_next(VOICE_LINK_END_BOOT, true, false) == VOICE_LINK_CONNECT);
    expect("after an idle close, waits", voice_link_next(VOICE_LINK_END_IDLE, false, false) == VOICE_LINK_WAIT);
    expect("after an idle close, a wake connects",
           voice_link_next(VOICE_LINK_END_IDLE, true, true) == VOICE_LINK_CONNECT);
    expect("a failed connect does not retry on its own",
           voice_link_next(VOICE_LINK_END_FAILED, false, false) == VOICE_LINK_WAIT);
    expect("a failed connect does not retry even mid-turn",
           voice_link_next(VOICE_LINK_END_FAILED, false, true) == VOICE_LINK_WAIT);
    expect("a failed connect retries on the next demand",
           voice_link_next(VOICE_LINK_END_FAILED, true, false) == VOICE_LINK_CONNECT);
    expect("a socket lost mid-conversation reconnects",
           voice_link_next(VOICE_LINK_END_LOST, false, true) == VOICE_LINK_RETRY);
    expect("a socket lost while idle waits", voice_link_next(VOICE_LINK_END_LOST, false, false) == VOICE_LINK_WAIT);
    expect("a socket lost with demand waiting connects now",
           voice_link_next(VOICE_LINK_END_LOST, true, true) == VOICE_LINK_CONNECT);
}

static void test_ended(void)
{
    expect("idle close", voice_link_ended(true, true) == VOICE_LINK_END_IDLE);
    expect("never ready is a failed connect", voice_link_ended(false, false) == VOICE_LINK_END_FAILED);
    expect("ready then dropped is lost", voice_link_ended(true, false) == VOICE_LINK_END_LOST);
}

static void test_idle_close(void)
{
    voice_link_idle_t in = quiet_idle();
    expect("idle and quiet past the grace closes", voice_link_idle_close(&in));
    expect("NULL keeps", !voice_link_idle_close(NULL));

    in = quiet_idle();
    in.quiet_ms = VOICE_LINK_IDLE_GRACE_MS - 1;
    expect("inside the grace keeps", !voice_link_idle_close(&in));

    in = quiet_idle();
    in.idle = false;
    expect("not idle (follow-up window, thinking, speaking) keeps", !voice_link_idle_close(&in));
    in.quiet_ms = VOICE_LINK_IDLE_MAX_MS * 10;
    expect("not idle keeps past the cap too", !voice_link_idle_close(&in));

    in = quiet_idle();
    in.demand = true;
    expect("a waiting demand keeps", !voice_link_idle_close(&in));
    in.quiet_ms = VOICE_LINK_IDLE_MAX_MS * 10;
    expect("a waiting demand keeps past the cap", !voice_link_idle_close(&in));

    in = quiet_idle();
    in.uplink_busy = true;
    expect("an open uplink (a wake starting) keeps", !voice_link_idle_close(&in));

    in = quiet_idle();
    in.playback_busy = true;
    expect("playback still busy keeps", !voice_link_idle_close(&in));

    in = quiet_idle();
    in.reply_owed = true;
    expect("a reply owed (tool or Grok Bot answer) keeps", !voice_link_idle_close(&in));

    in = quiet_idle();
    in.spoken_waiting = true;
    expect("a deferred /speak line keeps", !voice_link_idle_close(&in));

    in = quiet_idle();
    in.outbound_waiting = true;
    expect("unsent messages (on_idle cleanup) keep", !voice_link_idle_close(&in));

    in = quiet_idle();
    in.response_pending = true;
    expect("a response asked for keeps", !voice_link_idle_close(&in));
    in.quiet_ms = VOICE_LINK_RESPONSE_WAIT_MS - 1;
    expect("a response asked for keeps up to its wait", !voice_link_idle_close(&in));
    in.quiet_ms = VOICE_LINK_RESPONSE_WAIT_MS;
    expect("a response that never started stops holding", voice_link_idle_close(&in));

    /* The cap: no stuck flag bills an idle session for long. */
    in = quiet_idle();
    in.uplink_busy = true;
    in.playback_busy = true;
    in.reply_owed = true;
    in.spoken_waiting = true;
    in.outbound_waiting = true;
    in.response_pending = true;
    in.quiet_ms = VOICE_LINK_IDLE_MAX_MS - 1;
    expect("everything pending keeps under the cap", !voice_link_idle_close(&in));
    in.quiet_ms = VOICE_LINK_IDLE_MAX_MS;
    expect("idle past the cap closes whatever is pending", voice_link_idle_close(&in));

    /* The direct-voice self test: the device is IDLE and the quiet clock is
     * old when session.updated comes, and its text turn is queued only
     * after that. It must not be closed as idle under it. */
    in = quiet_idle();
    in.quiet_ms = 1937;
    in.test_running = true;
    expect("a running self test keeps (nothing else pending, quiet past the grace)", !voice_link_idle_close(&in));
    in.quiet_ms = VOICE_LINK_IDLE_MAX_MS * 10;
    expect("a running self test keeps past the cap (it has its own timeout)", !voice_link_idle_close(&in));
    in.test_running = false;
    expect("once the test ends the cap closes as before", voice_link_idle_close(&in));
    in = quiet_idle();
    in.test_running = false;
    expect("once the test ends and the grace passed, closes as before", voice_link_idle_close(&in));
    in.quiet_ms = VOICE_LINK_IDLE_GRACE_MS - 1;
    expect("once the test ends the grace still applies", !voice_link_idle_close(&in));
}

static void test_restarts_quiet(void)
{
    voice_link_idle_t in = quiet_idle();
    expect("idle and no demand: the quiet clock runs", !voice_link_restarts_quiet(&in));
    in.idle = false;
    expect("not idle restarts the quiet clock", voice_link_restarts_quiet(&in));
    in = quiet_idle();
    in.demand = true;
    expect("a demand restarts the quiet clock", voice_link_restarts_quiet(&in));
    in = quiet_idle();
    in.playback_busy = true;
    in.reply_owed = true;
    in.response_pending = true;
    in.uplink_busy = true;
    expect("soft pending flags do not restart it (the cap still runs)", !voice_link_restarts_quiet(&in));
    expect("NULL does not restart", !voice_link_restarts_quiet(NULL));
    in = quiet_idle();
    in.test_running = true;
    expect("a running self test counts as activity (restarts the quiet clock)", voice_link_restarts_quiet(&in));
}

static void test_budget(void)
{
    expect("connect inside the budget", !voice_link_connect_expired(VOICE_LINK_CONNECT_BUDGET_MS - 1));
    expect("connect at the budget expires", voice_link_connect_expired(VOICE_LINK_CONNECT_BUDGET_MS));
}

/* The JSON voice_client.c queues (cJSON_PrintUnformatted keeps key order). */
static const char *TEXT_TURN =
    "{\"type\":\"conversation.item.create\",\"item\":{\"type\":\"message\",\"role\":\"user\","
    "\"content\":[{\"type\":\"input_text\",\"text\":\"hi\"}]}}";
static const char *SPOKEN =
    "{\"type\":\"conversation.item.create\",\"item\":{\"type\":\"force_message\",\"role\":\"assistant\","
    "\"interruptible\":false,\"content\":[{\"type\":\"output_text\",\"text\":\"Timer done.\"}]}}";
static const char *TOOL_OUT =
    "{\"type\":\"conversation.item.create\",\"item\":{\"type\":\"function_call_output\",\"call_id\":\"c1\","
    "\"output\":\"{\\\"type\\\":\\\"message\\\"}\"}}";
static const char *CREATE = "{\"type\":\"response.create\"}";
static const char *CANCEL = "{\"type\":\"response.cancel\"}";
static const char *CLEAR = "{\"type\":\"input_audio_buffer.clear\"}";
static const char *TRUNCATE =
    "{\"type\":\"conversation.item.truncate\",\"item_id\":\"i\",\"content_index\":0,\"audio_end_ms\":10}";
static const char *VOICE = "{\"type\":\"session.update\",\"session\":{\"voice\":\"eve\"}}";

static void test_msg_kind(void)
{
    expect("text turn", voice_link_msg_kind(TEXT_TURN) == VOICE_LINK_MSG_TEXT_TURN);
    expect("spoken line", voice_link_msg_kind(SPOKEN) == VOICE_LINK_MSG_SPOKEN);
    expect("tool output is other", voice_link_msg_kind(TOOL_OUT) == VOICE_LINK_MSG_OTHER);
    expect("response.create", voice_link_msg_kind(CREATE) == VOICE_LINK_MSG_RESPONSE);
    expect("response.cancel is other", voice_link_msg_kind(CANCEL) == VOICE_LINK_MSG_OTHER);
    expect("input_audio_buffer.clear is other", voice_link_msg_kind(CLEAR) == VOICE_LINK_MSG_OTHER);
    expect("truncate is other", voice_link_msg_kind(TRUNCATE) == VOICE_LINK_MSG_OTHER);
    expect("voice update is other", voice_link_msg_kind(VOICE) == VOICE_LINK_MSG_OTHER);
    expect("NULL is other", voice_link_msg_kind(NULL) == VOICE_LINK_MSG_OTHER);
    expect("a type that only starts like response.create is other",
           voice_link_msg_kind("{\"type\":\"response.create_extra\"}") == VOICE_LINK_MSG_OTHER);
}

/* Runs a queue through voice_link_keep_queued; out gets 'k' or 'd' each. */
static void purge(const char *const *queue, int n, char *out)
{
    bool after_text = false;
    for (int i = 0; i < n; i++) {
        out[i] = voice_link_keep_queued(voice_link_msg_kind(queue[i]), &after_text) ? 'k' : 'd';
    }
    out[n] = '\0';
}

static void test_keep_queued(void)
{
    char got[16];
    /* on_idle and cancel left their cleanup; a /speak line came after. */
    const char *stale[] = {CANCEL, CLEAR, TRUNCATE, TOOL_OUT, CREATE, TEXT_TURN, CREATE, SPOKEN, VOICE};
    purge(stale, 9, got);
    expect("only the /speak turn, its response.create and the spoken line survive", strcmp(got, "dddddkkkd") == 0);

    /* Another task queued a clear between a text turn and its create. */
    const char *split[] = {TEXT_TURN, CLEAR, CREATE};
    purge(split, 3, got);
    expect("a text turn keeps its create across an interleaved message", strcmp(got, "kdk") == 0);

    /* Two creates after one text turn: only one belongs to it. */
    const char *two[] = {TEXT_TURN, CREATE, CREATE};
    purge(two, 3, got);
    expect("one create per text turn", strcmp(got, "kkd") == 0);

    const char *turns[] = {TEXT_TURN, CREATE, TEXT_TURN, CREATE};
    purge(turns, 4, got);
    expect("two /speak turns both survive", strcmp(got, "kkkk") == 0);

    bool after = true;
    expect("NULL state is allowed", voice_link_keep_queued(VOICE_LINK_MSG_TEXT_TURN, NULL));
    expect("a create with no text before it is dropped",
           !voice_link_keep_queued(VOICE_LINK_MSG_RESPONSE, (after = false, &after)));
}

/* voice_task's lifecycle, driven only by the rules above, in 20 ms passes.
 * Models what voice_client.c does with them: the demand flag is taken at
 * connect and on each ready pass; the quiet clock restarts on
 * voice_link_restarts_quiet. */
typedef enum { SIM_WAIT, SIM_CONNECTING, SIM_READY } sim_link_t;

typedef struct {
    sim_link_t link;
    voice_link_end_t end;
    bool demand;
    bool idle;
    bool pending;       /* playback or a reply still owed */
    int64_t now_ms;
    int64_t active_ms;
    int64_t attempt_ms;
    int connect_ms;     /* how long a connect takes; < 0 never ready */
    int connects;
    int closes;
    int fails;
    bool conversed;
} sim_t;

static void sim_demand(sim_t *s)
{
    s->demand = true;
    s->active_ms = s->now_ms;
}

static void sim_pass(sim_t *s)
{
    s->now_ms += 20;
    if (s->link == SIM_WAIT) {
        bool demand = s->demand;
        s->demand = false;
        voice_link_next_t next = voice_link_next(s->end, demand, !s->idle);
        if (next == VOICE_LINK_CONNECT || next == VOICE_LINK_RETRY) {
            s->link = SIM_CONNECTING;
            s->attempt_ms = s->now_ms;
            s->connects++;
        }
        return;
    }
    if (s->link == SIM_CONNECTING) {
        if (s->connect_ms >= 0 && s->now_ms - s->attempt_ms >= s->connect_ms) {
            s->link = SIM_READY;
        } else if (voice_link_connect_expired(s->now_ms - s->attempt_ms)) {
            s->end = voice_link_ended(false, false);
            s->link = SIM_WAIT;
            s->fails++;
        }
        return;
    }
    voice_link_idle_t in;
    memset(&in, 0, sizeof(in));
    in.idle = s->idle;
    in.demand = s->demand;
    s->demand = false;
    in.playback_busy = s->pending;
    in.conversed = s->conversed;
    if (voice_link_restarts_quiet(&in)) {
        s->active_ms = s->now_ms;
    }
    in.quiet_ms = s->now_ms - s->active_ms;
    if (voice_link_idle_close(&in)) {
        s->end = voice_link_ended(true, true);
        s->link = SIM_WAIT;
        s->closes++;
    }
}

static void sim_run(sim_t *s, int ms)
{
    for (int t = 0; t < ms; t += 20) {
        sim_pass(s);
    }
}

static sim_t sim_boot(void)
{
    sim_t s;
    memset(&s, 0, sizeof(s));
    s.end = VOICE_LINK_END_BOOT;
    s.idle = true;
    s.connect_ms = 400;
    return s;
}

static void test_lifecycle(void)
{
    /* Boot and a long idle: never a session. */
    sim_t s = sim_boot();
    sim_run(&s, 600000);
    expect("ten idle minutes after boot open no session", s.connects == 0 && s.link == SIM_WAIT);

    /* "Hey Grok Bot": connect, talk, follow-up, back to idle, close. */
    sim_demand(&s);
    s.idle = false;
    sim_run(&s, 100);
    expect("a wake connects at once", s.connects == 1 && s.link == SIM_CONNECTING);
    sim_run(&s, 400);
    expect("the session is ready after the handshake", s.link == SIM_READY);
    sim_run(&s, 15000);
    expect("the conversation (listening, thinking, speaking, follow-up) holds it", s.link == SIM_READY);
    s.idle = true;
    s.pending = true;
    sim_run(&s, 3000);
    expect("idle with playback still draining holds it", s.link == SIM_READY);
    s.pending = false;
    sim_run(&s, 20);
    expect("then it closes", s.link == SIM_WAIT && s.closes == 1);
    sim_run(&s, 600000);
    expect("and stays closed while idle", s.connects == 1 && s.link == SIM_WAIT);

    /* Back-to-back wakes: one right after idle, inside the grace. */
    sim_demand(&s);
    s.idle = false;
    sim_run(&s, 1000);
    s.idle = true;
    sim_run(&s, VOICE_LINK_IDLE_GRACE_MS / 2);
    sim_demand(&s);
    s.idle = false;
    sim_run(&s, VOICE_LINK_IDLE_GRACE_MS * 2);
    expect("a wake inside the grace keeps the same session", s.link == SIM_READY && s.connects == 2);

    /* A wake as the session closes: the demand is not lost. */
    s.idle = true;
    int64_t idle_at = s.now_ms;
    while (s.link == SIM_READY && s.now_ms - idle_at < 5000) {
        sim_pass(&s);
    }
    expect("idle closes it", s.link == SIM_WAIT && s.closes == 2);
    sim_demand(&s);
    s.idle = false;
    sim_run(&s, 40);
    expect("a wake during teardown reconnects on the next pass", s.connects == 3 && s.link == SIM_CONNECTING);
    sim_run(&s, 1000);
    s.idle = true;
    sim_run(&s, 2000);

    /* POST /speak while idle: connect, speak, close once idle again. */
    int connects = s.connects;
    sim_demand(&s);
    s.pending = true; /* the text turn and its response.create are queued */
    sim_run(&s, 500);
    expect("/speak while idle connects", s.connects == connects + 1 && s.link == SIM_READY);
    s.idle = false;
    sim_run(&s, 4000);
    s.idle = true;
    sim_run(&s, 1000);
    expect("/speak holds it while its reply plays", s.link == SIM_READY);
    s.pending = false;
    sim_run(&s, 40);
    expect("/speak closes once playback is done and idle", s.link == SIM_WAIT);

    /* A connect that never comes up: one attempt, error, wait. */
    s.connect_ms = -1;
    connects = s.connects;
    sim_demand(&s);
    s.idle = false;
    sim_run(&s, VOICE_LINK_CONNECT_BUDGET_MS + 200);
    expect("a dead connect fails within the budget", s.fails == 1 && s.link == SIM_WAIT);
    s.idle = true;
    sim_run(&s, 600000);
    expect("no reconnect loop after a failed connect", s.connects == connects + 1 && s.fails == 1);
    s.connect_ms = 400;
    sim_demand(&s);
    s.idle = false;
    sim_run(&s, 600);
    expect("the next wake tries again", s.connects == connects + 2 && s.link == SIM_READY);
}

static void test_idle_keep(void)
{
    voice_link_idle_t in = quiet_idle();
    in.conversed = true;
    expect("after a conversation the grace alone does not close it", !voice_link_idle_close(&in));
    in.quiet_ms = VOICE_LINK_IDLE_KEEP_MS - 1;
    expect("after a conversation it stays open just under the keep", !voice_link_idle_close(&in));
    in.quiet_ms = VOICE_LINK_IDLE_KEEP_MS;
    expect("after a conversation it closes at the keep", voice_link_idle_close(&in));
    in.reply_owed = true;
    expect("pending work still holds it past the keep", !voice_link_idle_close(&in));
    in.quiet_ms = VOICE_LINK_IDLE_MAX_MS;
    expect("the idle cap still closes it whatever is pending", voice_link_idle_close(&in));
    in = quiet_idle();
    in.conversed = true;
    in.quiet_ms = VOICE_LINK_IDLE_KEEP_MS;
    in.demand = true;
    expect("a demand at the keep holds it", !voice_link_idle_close(&in));
    in.demand = false;
    in.idle = false;
    expect("outside IDLE it never closes", !voice_link_idle_close(&in));
    in = quiet_idle();
    expect("a session nobody talked in still closes after the grace", voice_link_idle_close(&in));

    sim_t s = sim_boot();
    s.conversed = true;
    sim_demand(&s);
    s.idle = false;
    sim_run(&s, 500);
    sim_run(&s, 20000);
    s.idle = true;
    sim_run(&s, 60000);
    expect("a minute after the conversation the session is still open", s.link == SIM_READY && s.closes == 0);
    sim_demand(&s);
    s.idle = false;
    sim_run(&s, 100);
    expect("the next wake inside the keep reuses it, no connect", s.connects == 1 && s.link == SIM_READY);
    sim_run(&s, 10000);
    s.idle = true;
    sim_run(&s, VOICE_LINK_IDLE_KEEP_MS - 200);
    expect("it is still open just before the keep runs out", s.link == SIM_READY);
    sim_run(&s, 400);
    expect("it closes once the keep runs out", s.link == SIM_WAIT && s.closes == 1);
    s.conversed = false;
    sim_demand(&s);
    sim_run(&s, 500);
    s.pending = true;
    sim_run(&s, VOICE_LINK_IDLE_MAX_MS + 200);
    expect("a stuck pending flag still closes at the idle cap", s.link == SIM_WAIT && s.closes == 2);
}

static void test_token_cache(void)
{
    expect("no token, nothing to reuse", voice_link_token_left_ms(false, 0, true) == 0);
    expect("a fresh token is reusable for 240 s",
           voice_link_token_left_ms(true, 0, true) == VOICE_LINK_TOKEN_TTL_MS - VOICE_LINK_TOKEN_MARGIN_MS);
    expect("a 100 s old token has 140 s left", voice_link_token_left_ms(true, 100000, true) == 140000);
    expect("just under 240 s it is still reusable", voice_link_token_left_ms(true, 239999, true) == 1);
    expect("at 240 s it is fetched fresh", voice_link_token_left_ms(true, 240000, true) == 0);
    expect("past its 300 s life it is never reused", voice_link_token_left_ms(true, 300000, true) == 0);
    expect("a changed xAI key makes it unusable", voice_link_token_left_ms(true, 1000, false) == 0);
    expect("a clock that went backwards is not trusted", voice_link_token_left_ms(true, -1, true) == 0);
    expect("a session kept 90 s after a conversation still reconnects on the cached token",
           voice_link_token_left_ms(true, 30000 + VOICE_LINK_IDLE_KEEP_MS + 1000, true) > 0);

    expect("a failed connect on a cached token retries once with a fresh one", voice_link_token_retry(true, false, false));
    expect("only once", !voice_link_token_retry(true, false, true));
    expect("a fresh token that fails is not retried here", !voice_link_token_retry(false, false, false));
    expect("a connect that worked is not retried", !voice_link_token_retry(true, true, false));
}

int main(void)
{
    test_constants();
    test_next();
    test_ended();
    test_idle_close();
    test_restarts_quiet();
    test_budget();
    test_msg_kind();
    test_keep_queued();
    test_lifecycle();
    test_idle_keep();
    test_token_cache();
    if (g_failed) {
        fprintf(stderr, "%d voice link checks failed\n", g_failed);
        return 1;
    }
    puts("voice link checks passed");
    return 0;
}
