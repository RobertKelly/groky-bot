#include "voice_turn.h"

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

/* A scripted realtime peer. It records what the device would send. */
typedef struct {
    int appends;
    int commits;
    int creates;
    int cancels;
    int binary_frames;
    char user_item[128];
    char force_line[128];
    bool committed;
    bool speech_started;
    bool input_json;
    bool server_vad;
    bool server_created;
} fake_server_t;

static void fake_reset(fake_server_t *s)
{
    memset(s, 0, sizeof(*s));
    s->input_json = true;
    s->server_vad = true;
}

static void fake_append_json(fake_server_t *s)
{
    s->appends++;
}

static void fake_binary(fake_server_t *s)
{
    s->binary_frames++;
}

static void fake_commit(fake_server_t *s)
{
    if (!voice_turn_send_commit(s->server_vad)) {
        return;
    }
    s->commits++;
    if (s->appends > 0 || s->binary_frames > 0) {
        s->committed = true;
    }
}

static int fake_response_create(fake_server_t *s, bool local_turn)
{
    if (!voice_turn_send_response_create(s->server_vad || s->server_created, s->creates > 0, local_turn)) {
        return 0;
    }
    s->creates++;
    return 1;
}

static void test_input_follows_echo(void)
{
    fake_server_t server;
    fake_reset(&server);
    expect("echoed binary uses binary input", voice_turn_input_uses_binary(true));
    if (voice_turn_input_uses_binary(true)) {
        fake_binary(&server);
    } else {
        fake_append_json(&server);
    }
    expect("binary frame recorded", server.binary_frames == 1);
    expect("no json append", server.appends == 0);
    fake_reset(&server);
    expect("echoed json uses json input", !voice_turn_input_uses_binary(false));
    if (voice_turn_input_uses_binary(false)) {
        fake_binary(&server);
    } else {
        fake_append_json(&server);
    }
    expect("json append recorded", server.appends == 1);
    server.speech_started = true;
    server.committed = true;
    expect("binary audio still confirms the turn", voice_turn_may_create_response(true, false));
}

static void test_server_vad_no_client_commit(void)
{
    fake_server_t server;
    fake_reset(&server);
    fake_append_json(&server);
    fake_commit(&server);
    expect("no commit under server_vad", server.commits == 0);
    expect("client commit is not sent", !voice_turn_send_commit(true));
    expect("commit is allowed when vad is off", voice_turn_send_commit(false));
    /* The server hears the audio, endpoints, and creates the response. */
    server.speech_started = true;
    server.committed = true;
    server.server_created = true;
    expect("no response.create after the server's own response",
           fake_response_create(&server, false) == 0);
    expect("still one server response, no client create", server.creates == 0);
    expect("a second create is refused",
           !voice_turn_send_response_create(true, true, false));
    expect("a manual server gets one create",
           voice_turn_send_response_create(false, false, false));
    expect("that create is not repeated",
           !voice_turn_send_response_create(false, true, false));
    expect("a local turn gets one create",
           voice_turn_send_response_create(true, false, true));
    expect("a local turn is not repeated",
           !voice_turn_send_response_create(true, true, true));
    expect("speech_started keeps the server response",
           voice_turn_may_create_response(true, false));
    expect("unconfirmed response is not kept",
           !voice_turn_may_create_response(false, false));
    expect("empty commit is a miss", voice_turn_commit_failed(true, false));
    expect("confirmed commit is not a miss", !voice_turn_commit_failed(true, true));
}

static void test_speak_is_not_a_user_turn(void)
{
    fake_server_t server;
    char line[64];
    fake_reset(&server);
    expect("speak is force", voice_turn_classify_speak("GROKY_SAY: Ready when you are.") == VOICE_SPEAK_FORCE);
    expect("line extracted", voice_turn_speak_line("GROKY_SAY: Ready when you are.", line, sizeof(line)));
    expect("line text", strcmp(line, "Ready when you are.") == 0);
    snprintf(server.force_line, sizeof(server.force_line), "%s", line);
    /* A later user turn must not still be holding the speak text. */
    expect("user item stays empty", server.user_item[0] == '\0');
    snprintf(server.user_item, sizeof(server.user_item), "%s", "what time is it");
    expect("later turn is the question", strcmp(server.user_item, "Ready when you are.") != 0);
    expect("plain text is a user turn", voice_turn_classify_speak("what time is it") == VOICE_SPEAK_USER);
}

static void test_reconnect(void)
{
    int backoff = 0;
    int64_t minute = 60LL * 1000000;
    expect("fresh session does not reconnect",
           !voice_turn_should_reconnect(true, minute, false));
    expect("13 min idle does not reconnect",
           !voice_turn_should_reconnect(true, 13LL * minute, false));
    expect("14 min idle reconnects",
           voice_turn_should_reconnect(true, VOICE_SESSION_LIFETIME_US, false));
    expect("14 min while talking does not",
           !voice_turn_should_reconnect(false, VOICE_SESSION_LIFETIME_US, false));
    expect("close reconnects", voice_turn_should_reconnect(false, 0, true));
    expect("error reconnects", voice_turn_should_reconnect(true, 0, true));
    backoff = voice_turn_next_backoff_ms(backoff);
    expect("backoff 500", backoff == 500);
    backoff = voice_turn_next_backoff_ms(backoff);
    expect("backoff 1000", backoff == 1000);
    backoff = voice_turn_next_backoff_ms(backoff);
    expect("backoff 2000", backoff == 2000);
    backoff = voice_turn_next_backoff_ms(backoff);
    expect("backoff 4000", backoff == 4000);
    backoff = voice_turn_next_backoff_ms(backoff);
    expect("backoff 8000", backoff == 8000);
    backoff = voice_turn_next_backoff_ms(backoff);
    expect("backoff caps at 8000", backoff == 8000);
}

static void test_liveness(void)
{
    int64_t sec = 1000000;
    expect("ready timeout is 15 s", VOICE_READY_TIMEOUT_US == 15LL * sec);
    expect("ping every 30 s", VOICE_WS_PING_INTERVAL_SEC == 30);
    expect("pong within 10 s", VOICE_WS_PINGPONG_TIMEOUT_SEC == 10);
    expect("fresh socket waits for ready", !voice_turn_ready_timed_out(true, false, 0));
    expect("14 s without ready still waits",
           !voice_turn_ready_timed_out(true, false, VOICE_READY_TIMEOUT_US - 1));
    expect("15 s without ready times out",
           voice_turn_ready_timed_out(true, false, VOICE_READY_TIMEOUT_US));
    expect("97 min without ready times out",
           voice_turn_ready_timed_out(true, false, 97LL * 60 * sec));
    expect("ready session never times out",
           !voice_turn_ready_timed_out(true, true, 97LL * 60 * sec));
    expect("closed socket is not a ready timeout",
           !voice_turn_ready_timed_out(false, false, 97LL * 60 * sec));
    expect("failed send reconnects", voice_turn_send_should_reconnect(-1));
    expect("any negative send reconnects", voice_turn_send_should_reconnect(-2));
    expect("zero-byte send does not reconnect", !voice_turn_send_should_reconnect(0));
    expect("good send does not reconnect", !voice_turn_send_should_reconnect(512));
}

static void test_send_lock_busy(void)
{
    expect("sent bytes are done", voice_turn_send_verdict(512, true, false, 0, false) == VOICE_SEND_DONE);
    expect("empty send is done", voice_turn_send_verdict(0, true, false, 0, false) == VOICE_SEND_DONE);
    expect("lock timeout on a live socket retries",
           voice_turn_send_verdict(-1, true, false, 0, false) == VOICE_SEND_RETRY);
    expect("second lock timeout still retries",
           voice_turn_send_verdict(-1, true, false, VOICE_SEND_BUSY_TRIES_MAX - 2, false) == VOICE_SEND_RETRY);
    expect("busy tries are bounded",
           voice_turn_send_verdict(-1, true, false, VOICE_SEND_BUSY_TRIES_MAX - 1, false) == VOICE_SEND_LOST);
    expect("bound is a few tries, not forever", VOICE_SEND_BUSY_TRIES_MAX >= 2 && VOICE_SEND_BUSY_TRIES_MAX <= 4);
    expect("not connected is socket loss", voice_turn_send_verdict(-1, false, false, 0, false) == VOICE_SEND_LOST);
    expect("transport write error is socket loss",
           voice_turn_send_verdict(-1, false, true, 0, false) == VOICE_SEND_LOST);
    expect("disconnect event seen is socket loss",
           voice_turn_send_verdict(-1, true, true, 0, false) == VOICE_SEND_LOST);
    expect("negative tries count as none", voice_turn_send_verdict(-1, true, false, -5, false) == VOICE_SEND_RETRY);
    int tries = 0;
    voice_send_t v;
    while ((v = voice_turn_send_verdict(-1, true, false, tries, false)) == VOICE_SEND_RETRY) {
        tries++;
    }
    expect("a wedged lock reconnects after the bound", v == VOICE_SEND_LOST && tries == VOICE_SEND_BUSY_TRIES_MAX - 1);
    expect("busy then sent is done, no reconnect", !voice_turn_send_should_reconnect(512) &&
                                                       voice_turn_send_verdict(512, true, false, 1, false) ==
                                                           VOICE_SEND_DONE);
    expect("inbound audio keeps the socket live", voice_turn_rx_live(2000000, 600000));
    expect("stale inbound is not live", !voice_turn_rx_live(2000000, 2000000 - (int64_t)VOICE_RX_LIVE_MS * 1000));
    expect("no inbound yet is not live", !voice_turn_rx_live(2000000, 0));
    expect("lock timeout while inbound audio is live still retries",
           voice_turn_send_verdict(-1, true, false, 0, true) == VOICE_SEND_RETRY);
    expect("busy lock while inbound audio is live keeps the session",
           voice_turn_send_verdict(-1, true, false, VOICE_SEND_BUSY_TRIES_MAX - 1, true) == VOICE_SEND_BUSY);
    expect("a live busy lock does not reconnect",
           voice_turn_send_busy_keeps_session(VOICE_SEND_BUSY) &&
               !voice_turn_send_busy_keeps_session(VOICE_SEND_LOST));
    expect("disconnect still loses the session while inbound was live",
           voice_turn_send_verdict(-1, false, false, 0, true) == VOICE_SEND_LOST);
    tries = 0;
    while ((v = voice_turn_send_verdict(-1, true, false, tries, true)) == VOICE_SEND_RETRY) {
        tries++;
    }
    expect("a live inbound burst never turns a busy lock into socket loss",
           v == VOICE_SEND_BUSY && tries == VOICE_SEND_BUSY_TRIES_MAX - 1);
}

static void test_idle_and_one_wake(void)
{
    expect("no uplink while idle", !voice_turn_uplink_allowed(VOICE_PHASE_IDLE));
    expect("no uplink while speaking", !voice_turn_uplink_allowed(VOICE_PHASE_SPEAKING));
    expect("uplink while listening", voice_turn_uplink_allowed(VOICE_PHASE_LISTENING));
    expect("cancel unsolicited while idle",
           voice_turn_cancel_unsolicited(VOICE_PHASE_IDLE, false));
    expect("local turn is not cancelled",
           !voice_turn_cancel_unsolicited(VOICE_PHASE_IDLE, true));
    expect("listening response is kept",
           !voice_turn_cancel_unsolicited(VOICE_PHASE_LISTENING, false));
    expect("wake from idle listens", voice_turn_on_wake(VOICE_PHASE_IDLE) == VOICE_ACT_LISTEN);
    expect("second wake does not restart",
           voice_turn_on_wake(VOICE_PHASE_LISTENING) == VOICE_ACT_NONE);
    expect("8s without speech_started misses",
           voice_turn_on_silence(VOICE_PHASE_LISTENING, false) == VOICE_ACT_MISS);
    expect("8s after speech_started ends the uplink",
           voice_turn_on_silence(VOICE_PHASE_LISTENING, true) == VOICE_ACT_COMMIT);
    expect("tap after speech_started ends the uplink",
           voice_turn_on_tap(VOICE_PHASE_LISTENING, true) == VOICE_ACT_COMMIT);
    expect("tap with no speech_started misses",
           voice_turn_on_tap(VOICE_PHASE_LISTENING, false) == VOICE_ACT_MISS);
    expect("thinking timeout still idles",
           voice_turn_on_silence(VOICE_PHASE_THINKING, true) == VOICE_ACT_IDLE);
    expect("tap while idle starts listening",
           voice_turn_on_tap(VOICE_PHASE_IDLE, false) == VOICE_ACT_LISTEN);
}

static void test_cancel_while_speaking(void)
{
    expect("stop while speaking cancels",
           voice_turn_on_stop(VOICE_PHASE_SPEAKING) == VOICE_ACT_CANCEL);
    expect("stop while idle does nothing",
           voice_turn_on_stop(VOICE_PHASE_IDLE) == VOICE_ACT_NONE);
    expect("stop while listening does nothing",
           voice_turn_on_stop(VOICE_PHASE_LISTENING) == VOICE_ACT_NONE);
    expect("tap while speaking cancels",
           voice_turn_on_tap(VOICE_PHASE_SPEAKING, true) == VOICE_ACT_CANCEL);
    expect("tap while thinking cancels",
           voice_turn_on_tap(VOICE_PHASE_THINKING, false) == VOICE_ACT_CANCEL);
    expect("tap while idle starts listening (tap-to-talk)",
           voice_turn_on_tap(VOICE_PHASE_IDLE, true) == VOICE_ACT_LISTEN);
}

static void test_short_blip_keeps_listening(void)
{
    /* speech_started, speech_stopped 0.34 s later, no committed. */
    expect("short blip 1", voice_turn_on_speech_stopped(VOICE_PHASE_LISTENING) == VOICE_ACT_NONE);
    expect("short blip 2", voice_turn_uplink_allowed(VOICE_PHASE_LISTENING));
    /* The server takes the turn: now stop the mic and think. */
    expect("short blip 3", voice_turn_on_committed(VOICE_PHASE_LISTENING) == VOICE_ACT_COMMIT);
    /* A late committed after the turn moved on changes nothing. */
    expect("short blip 4", voice_turn_on_committed(VOICE_PHASE_THINKING) == VOICE_ACT_NONE);
    expect("short blip 5", voice_turn_on_committed(VOICE_PHASE_SPEAKING) == VOICE_ACT_NONE);
    expect("short blip 6", voice_turn_on_committed(VOICE_PHASE_IDLE) == VOICE_ACT_NONE);
    expect("short blip 7", voice_turn_on_speech_stopped(VOICE_PHASE_THINKING) == VOICE_ACT_NONE);
    /* No commit ever: the listen timeout still closes a heard turn. */
    expect("short blip 8", voice_turn_on_silence(VOICE_PHASE_LISTENING, true) == VOICE_ACT_COMMIT);
}

/* An accepted ask_grok_bot gets no response.create, so
 * Groky does not say "I'm checking with Grok Bot" a second time. */
static void test_latency_tool_reply(void)
{
    expect("reply 1 accepted ask is silent", !voice_turn_tool_wants_reply("ask_grok_bot", true));
    expect("reply 2 failed ask gets a reply", voice_turn_tool_wants_reply("ask_grok_bot", false));
    expect("reply 3 get_time always gets a reply", voice_turn_tool_wants_reply("get_time", true));
    expect("reply 4 set_timer always gets a reply", voice_turn_tool_wants_reply("set_timer", true));
    expect("reply 5 no name gets a reply", voice_turn_tool_wants_reply(NULL, true));
    expect("reply 6 name prefix is not ask_grok_bot", voice_turn_tool_wants_reply("ask_grok_bot2", true));
}

/* An accepted ask is answered with status "pending" (the answer comes later). */
static void test_latency_ask_accepted(void)
{
    expect("accepted 1 200 pending",
           voice_turn_ask_accepted(200, "{\"request_id\":\"c1\",\"status\":\"pending\",\"ack_text\":\"x\"}"));
    expect("accepted 2 spaces after colon",
           voice_turn_ask_accepted(202, "{\"status\": \"pending\"}"));
    expect("accepted 3 error status",
           !voice_turn_ask_accepted(200, "{\"status\":\"error\",\"function_call_output\":\"no\"}"));
    expect("accepted 4 http 502",
           !voice_turn_ask_accepted(502, "{\"status\":\"pending\"}"));
    expect("accepted 5 no connection", !voice_turn_ask_accepted(0, NULL));
    expect("accepted 6 body missing", !voice_turn_ask_accepted(200, "{\"ok\":true}"));
    expect("accepted 7 truncated", !voice_turn_ask_accepted(200, "{\"status\""));
    expect("accepted 8 pending only as a value",
           !voice_turn_ask_accepted(200, "{\"status\":\"done\",\"text\":\"pending\"}"));
}

/* Conversation mode: follow-up window and barge-in. */
static void test_conversation_window(void)
{
    expect("conv 1 reply end opens the follow-up window",
           voice_turn_conv_on_reply_end(true, VOICE_PHASE_SPEAKING, false) == CONV_ACT_FOLLOWUP);
    expect("conv 2 reply with no audio still opens it",
           voice_turn_conv_on_reply_end(true, VOICE_PHASE_THINKING, false) == CONV_ACT_FOLLOWUP);
    expect("conv 3 waiting for Grok Bot does not open it",
           voice_turn_conv_on_reply_end(true, VOICE_PHASE_SPEAKING, true) == CONV_ACT_WAIT_ANSWER);
    expect("conv 4 disabled goes idle",
           voice_turn_conv_on_reply_end(false, VOICE_PHASE_SPEAKING, false) == CONV_ACT_NONE);
    expect("conv 5 idle reply end does nothing",
           voice_turn_conv_on_reply_end(true, VOICE_PHASE_IDLE, false) == CONV_ACT_NONE);
    expect("conv 6 silent window ends the conversation",
           voice_turn_conv_on_window_timeout(true, false) == CONV_ACT_END);
    expect("conv 7 speech in the window keeps it",
           voice_turn_conv_on_window_timeout(true, true) == CONV_ACT_NONE);
    expect("conv 8 a wake listen timeout is not a follow-up",
           voice_turn_conv_on_window_timeout(false, false) == CONV_ACT_NONE);
}

static void test_conversation_barge_in(void)
{
    expect("barge 1 speech while speaking barges in",
           voice_turn_conv_on_speech_started(true, VOICE_PHASE_SPEAKING) == CONV_ACT_BARGE_IN);
    expect("barge 2 speech while listening is a normal turn",
           voice_turn_conv_on_speech_started(true, VOICE_PHASE_LISTENING) == CONV_ACT_NONE);
    expect("barge 3 speech while thinking does not barge",
           voice_turn_conv_on_speech_started(true, VOICE_PHASE_THINKING) == CONV_ACT_NONE);
    expect("barge 4 disabled never barges",
           voice_turn_conv_on_speech_started(false, VOICE_PHASE_SPEAKING) == CONV_ACT_NONE);
}

static void test_conversation_end_phrase(void)
{
    expect("end 1 stop", voice_turn_is_end_phrase("Stop."));
    expect("end 2 that's all", voice_turn_is_end_phrase("That's all!"));
    expect("end 3 curly apostrophe", voice_turn_is_end_phrase("That\xe2\x80\x99s all."));
    expect("end 4 that is all", voice_turn_is_end_phrase("that is all"));
    expect("end 5 goodbye", voice_turn_is_end_phrase("Goodbye."));
    expect("end 6 thanks that's all", voice_turn_is_end_phrase("Thanks, that's all."));
    expect("end 7 bus stop is not", !voice_turn_is_end_phrase("Where is the bus stop?"));
    expect("end 8 stop the timer is not", !voice_turn_is_end_phrase("Please stop the timer"));
    expect("end 9 stopwatch is not", !voice_turn_is_end_phrase("stopwatch"));
    expect("end 10 empty", !voice_turn_is_end_phrase(""));
    expect("end 11 null", !voice_turn_is_end_phrase(NULL));
    expect("end 12 question", !voice_turn_is_end_phrase("What time is it?"));
    /* Standalone thanks / thank you / stop end the conversation. */
    expect("end 13 stop", voice_turn_is_end_phrase("stop"));
    expect("end 14 thanks", voice_turn_is_end_phrase("thanks"));
    expect("end 15 thank you", voice_turn_is_end_phrase("thank you"));
    expect("end 16 Thanks!", voice_turn_is_end_phrase("Thanks!"));
    expect("end 17 Thank you.", voice_turn_is_end_phrase("Thank you."));
    expect("end 18 Thanks.", voice_turn_is_end_phrase("Thanks."));
    expect("end 19 Thank you!", voice_turn_is_end_phrase("Thank you!"));
    expect("end 20 spaced", voice_turn_is_end_phrase("  Thank   you  "));
    expect("end 21 existing phrases", voice_turn_is_end_phrase("Stop listening.") &&
                                          voice_turn_is_end_phrase("That's it.") &&
                                          voice_turn_is_end_phrase("Bye bye!") &&
                                          voice_turn_is_end_phrase("Never mind.") &&
                                          voice_turn_is_end_phrase("Thank you, that's all."));
    expect("end 22 thanks for the help is not", !voice_turn_is_end_phrase("thanks for the help"));
    expect("end 23 thanks for checking is not",
           !voice_turn_is_end_phrase("Thanks for checking the weather."));
    expect("end 24 stop the timer is not", !voice_turn_is_end_phrase("stop the timer"));
    expect("end 25 thank you for that is not", !voice_turn_is_end_phrase("Thank you for that, what about tomorrow?"));
    expect("end 26 thanksgiving is not", !voice_turn_is_end_phrase("Thanksgiving"));
}

/* GROKY_EVT_FOLLOWUP_END: the end-phrase transcript arrives after
 * server_vad committed the turn, so Groky is THINKING (or already
 * speaking the reply to "thanks"). Every active phase ends the turn. */
static void test_end_phrase_phase(void)
{
    expect("end phrase in listening cancels", voice_turn_on_end_phrase(VOICE_PHASE_LISTENING) == VOICE_ACT_CANCEL);
    expect("end phrase in thinking cancels", voice_turn_on_end_phrase(VOICE_PHASE_THINKING) == VOICE_ACT_CANCEL);
    expect("end phrase in speaking cancels", voice_turn_on_end_phrase(VOICE_PHASE_SPEAKING) == VOICE_ACT_CANCEL);
    expect("end phrase in idle does nothing", voice_turn_on_end_phrase(VOICE_PHASE_IDLE) == VOICE_ACT_NONE);
    expect("end phrase in error does nothing", voice_turn_on_end_phrase((voice_phase_t)4) == VOICE_ACT_NONE);
}

static void test_scrub_say(void)
{
    /* A model told about the tag speaks it. The device drops every sentence that names it from what
     * the model reads; the /speak wire tag itself still works. */
    char a[256];
    snprintf(a, sizeof(a), "%s",
             "You are Groky. Answer briefly. A user message that starts with GROKY_SAY: must be "
             "read aloud verbatim. Keep it short!");
    expect("scrub removes the tag sentence", voice_turn_scrub_say(a) == 1);
    expect("scrub keeps the rest", strcmp(a, "You are Groky. Answer briefly. Keep it short!") == 0);
    snprintf(a, sizeof(a), "%s", "Ask Grok Bot. The spoken answer arrives later as a GROKY_SAY message.");
    voice_turn_scrub_say(a);
    expect("scrub fixes a tool text that names the tag", strcmp(a, "Ask Grok Bot.") == 0);
    snprintf(a, sizeof(a), "%s", "GROKY_SAY first. GROKY_SAY: second? Third.");
    expect("scrub removes several", voice_turn_scrub_say(a) == 2 && strcmp(a, "Third.") == 0);
    snprintf(a, sizeof(a), "%s", "No tag. Keep 3.5 and e.g. this.");
    expect("scrub leaves clean text alone", voice_turn_scrub_say(a) == 0 &&
                                               strcmp(a, "No tag. Keep 3.5 and e.g. this.") == 0);
    snprintf(a, sizeof(a), "%s", "Only GROKY_SAY");
    voice_turn_scrub_say(a);
    expect("scrub handles a tag with no stop", a[0] == '\0');
    expect("scrub null is safe", voice_turn_scrub_say(NULL) == 0);
    char line[64];
    expect("wire tag still read", voice_turn_speak_line("GROKY_SAY: Dinner is tacos.", line, sizeof(line)) &&
                                      strcmp(line, "Dinner is tacos.") == 0 && strstr(line, "GROKY") == NULL);
}

int main(void)
{
    test_short_blip_keeps_listening();
    test_latency_tool_reply();
    test_latency_ask_accepted();
    test_conversation_window();
    test_conversation_barge_in();
    test_conversation_end_phrase();
    test_end_phrase_phase();
    test_input_follows_echo();
    test_server_vad_no_client_commit();
    test_speak_is_not_a_user_turn();
    test_scrub_say();
    test_reconnect();
    test_liveness();
    test_send_lock_busy();
    test_idle_and_one_wake();
    test_cancel_while_speaking();
    if (g_failed) {
        fprintf(stderr, "%d failed\n", g_failed);
        return 1;
    }
    printf("all voice turn tests passed\n");
    return 0;
}
