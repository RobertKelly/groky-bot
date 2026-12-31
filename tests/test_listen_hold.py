#!/usr/bin/env python3
from __future__ import annotations

import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(Path(__file__).resolve().parent))

from test_followup_end import STUBS

FAILED = 0


def expect(name: str, cond: bool) -> None:
    global FAILED
    if cond:
        print(f"ok {name}")
    else:
        print(f"FAIL {name}")
        FAILED += 1


HARNESS = r"""
#include "state_machine.c"

#include <stdio.h>

static int64_t g_now;
static bool g_speech_started;
static bool g_uplink;
static int g_finishes;
static bool g_finish_keeps;
static int g_speaking_opens;
static int g_continues;

int64_t esp_timer_get_time(void) { return g_now; }
int xTaskCreate(void (*fn)(void *), const char *name, unsigned stack, void *arg, unsigned prio, TaskHandle_t *out)
{
    (void)fn; (void)name; (void)stack; (void)arg; (void)prio; (void)out;
    return pdPASS;
}
int xTaskCreatePinnedToCoreWithCaps(void (*fn)(void *), const char *name, unsigned stack, void *arg,
                                    unsigned prio, TaskHandle_t *out, int core, unsigned caps)
{
    (void)core; (void)caps;
    return xTaskCreate(fn, name, stack, arg, prio, out);
}
void voice_client_set_uplink(bool enable)
{
    if (enable && !g_uplink) {
        g_speech_started = false;
    }
    g_uplink = enable;
}
void voice_client_set_uplink_speaking(void) { g_uplink = true; g_speaking_opens++; }
void voice_client_on_idle(void) { g_uplink = false; }
void voice_client_finish_turn(bool keep_listening) { g_finishes++; g_finish_keeps = keep_listening; }
bool voice_client_speech_started(void) { return g_speech_started; }
void voice_client_cancel(void) {}
bool voice_client_awaiting_answer(void) { return false; }
bool voice_client_tool_reply_owed(void) { return false; }
bool voice_client_reply_owed(void) { return false; }
void voice_client_continue_turn(void) { g_continues++; }
void voice_client_resume_reply(void) {}
void voice_client_note_user_speech(void) {}
bool audio_pipeline_playback_busy(void) { return false; }
void ui_eyes_set_state(groky_state_t state) { (void)state; }
void ux_status_note_turn(ux_turn_t result, int64_t now_ms) { (void)result; (void)now_ms; }
void sounds_play_why(const char *name, const char *why) { (void)name; (void)why; }
bool event_bus_receive(groky_event_t *evt, uint32_t timeout_ms) { (void)evt; (void)timeout_ms; return false; }
bool bot_store_tick(bool talking) { (void)talking; return false; }
void voice_client_refresh_session(void) {}

static int g_failed;
static void expect(const char *name, int cond)
{
    printf("%s %s\n", cond ? "ok" : "FAIL", name);
    if (!cond) {
        g_failed++;
    }
}

static void post(groky_evt_type_t type)
{
    groky_event_t evt = {.type = type, .arg = 0};
    on_event(&evt);
}

static void run_until(int64_t end)
{
    while (g_now < end) {
        g_now += 50000;
        if (s_state != GROKY_STATE_IDLE && g_now > s_deadline_us) {
            on_deadline();
        }
    }
}

static int64_t wake(void)
{
    g_now = 1000000;
    g_speech_started = false;
    g_uplink = false;
    g_finishes = 0;
    g_finish_keeps = false;
    g_speaking_opens = 0;
    g_continues = 0;
    convo_init(&s_convo, conversation_on());
    enter(GROKY_STATE_IDLE);
    post(GROKY_EVT_WAKE);
    return g_now;
}

int main(void)
{
    int64_t t0 = wake();
    run_until(t0 + 7100000);
    g_speech_started = true;
    post(GROKY_EVT_VAD_SPEECH);
    run_until(t0 + 8100000);
    expect("the 8 s listen deadline does not commit while the server hears speech",
           s_state == GROKY_STATE_LISTENING && g_uplink && g_finishes == 0);
    run_until(t0 + 9500000);
    post(GROKY_EVT_THINK);
    expect("server_vad commits the turn and the mic stays open while thinking",
           s_state == GROKY_STATE_THINKING && s_think_listen && g_uplink && g_finishes == 0);
    post(GROKY_EVT_SPEAK_START);
    expect("the reply opens the full-duplex uplink", s_state == GROKY_STATE_SPEAKING && g_speaking_opens == 1 && g_uplink);
    post(GROKY_EVT_SPEAK_END);
    expect("the follow-up window opens for the configured window",
           state_machine_followup() && s_deadline_us == g_now + (int64_t)followup_ms() * 1000);
    expect("the follow-up window is 8 s", followup_ms() == 8000 && CONVO_FOLLOWUP_MS == 8000);
    run_until(g_now + 7000000);
    post(GROKY_EVT_WAKE);
    expect("a wake heard inside the follow-up window keeps listening as a fresh turn",
           s_state == GROKY_STATE_LISTENING && !state_machine_followup() && g_uplink &&
               s_deadline_us == g_now + (int64_t)followup_ms() * 1000);
    expect("a wake inside the follow-up window never listens less than the window",
           s_deadline_us >= g_now + 8000000 && s_deadline_us >= g_now + (int64_t)CONVO_FOLLOWUP_MS * 1000);

    t0 = wake();
    run_until(t0 + 500000);
    g_speech_started = true;
    int64_t committed = -1;
    while (g_now < t0 + 60000000) {
        g_now += 50000;
        if (s_state == GROKY_STATE_LISTENING && g_now > s_deadline_us) {
            on_deadline();
        }
        if (s_state != GROKY_STATE_LISTENING) {
            committed = g_now;
            break;
        }
    }
    expect("speech the server never commits is committed by the device at the cap",
           committed >= t0 + (int64_t)CONVO_LISTEN_MAX_MS * 1000 &&
               committed <= t0 + (int64_t)CONVO_LISTEN_MAX_MS * 1000 + 200000);
    expect("the cap commit closes the turn and keeps the uplink for the conversation",
           s_state == GROKY_STATE_THINKING && g_finishes == 1 && g_finish_keeps && s_think_listen && g_uplink);
    post(GROKY_EVT_CONTINUE);
    expect("speech while thinking after a device commit continues the turn",
           s_state == GROKY_STATE_LISTENING && g_continues == 1 && g_uplink);

    t0 = wake();
    run_until(t0 + 3000000);
    g_speech_started = true;
    post(GROKY_EVT_TALK);
    expect("a tap commit keeps the uplink open in conversation mode",
           s_state == GROKY_STATE_THINKING && g_finishes == 1 && g_finish_keeps && s_think_listen && g_uplink);
    post(GROKY_EVT_SPEAK_START);
    expect("the reply after a tap commit opens the full-duplex uplink", g_speaking_opens == 1 && g_uplink);

    t0 = wake();
    run_until(t0 + 8200000);
    expect("a listen with no server speech still ends at 8 s", s_state == GROKY_STATE_IDLE && g_finishes == 0);

    convo_init(&s_convo, conversation_on());
    enter(GROKY_STATE_IDLE);
    g_speaking_opens = 0;
    post(GROKY_EVT_SPEAK_START);
    expect("a /speak line from idle keeps the uplink shut", s_state == GROKY_STATE_SPEAKING && g_speaking_opens == 0 && !g_uplink);

    printf(g_failed ? "listen hold harness failed\n" : "listen hold harness passed\n");
    return g_failed ? 1 : 0;
}
"""


def run_harness(main_dir: Path) -> None:
    gcc = shutil.which("gcc")
    if gcc is None:
        expect("gcc is available for the listen hold harness", False)
        return
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        stubs = tmp_path / "stubs"
        for rel, text in STUBS.items():
            path = stubs / rel
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text)
        src = tmp_path / "listen_hold_harness.c"
        src.write_text(HARNESS)
        exe = tmp_path / "listen_hold_harness"
        cmd = [gcc, "-Wall", "-Werror", "-Wno-unused-function", "-include", "sdkconfig.h", "-pthread",
               "-I", str(stubs), "-I", str(main_dir), str(src), str(main_dir / "convo.c"),
               str(main_dir / "voice_turn.c"), str(main_dir / "wake_hist.c"), "-o", str(exe)]
        build = subprocess.run(cmd, capture_output=True, text=True)
        expect("listen hold harness builds", build.returncode == 0)
        if build.returncode != 0:
            print(build.stderr)
            return
        run = subprocess.run([str(exe)], capture_output=True, text=True)
        for line in run.stdout.splitlines():
            if line.startswith("ok ") or line.startswith("FAIL "):
                verdict, _, what = line.partition(" ")
                expect(what, verdict == "ok")
        expect("listen hold harness exits 0", run.returncode == 0)


def func(text: str, head: str) -> str:
    i = text.index(head)
    return text[i : text.index("\n}\n", i)]


def ordered(text: str, *needles: str) -> bool:
    at = -1
    for n in needles:
        j = text.find(n, at + 1)
        if j < 0:
            return False
        at = j
    return True


def check_wiring(main_dir: Path) -> None:
    sm = (main_dir / "state_machine.c").read_text()
    dl = func(sm, "static void on_deadline(void)")
    expect("the listen deadline holds through convo_listen_hold_ms before committing",
           ordered(dl, "} else if (act == VOICE_ACT_COMMIT) {",
                   "convo_listen_hold_ms(&s_convo, esp_timer_get_time(), voice_client_speech_started(), 8000);",
                   "if (ms > 0) {", "arm_ms(ms);", "} else {", "commit_turn();"))
    voice = (main_dir / "voice_client.c").read_text()
    up = func(voice, "void voice_client_set_uplink(bool enable)")
    expect("opening the uplink while a committed turn pads its silence waits for the padding",
           ordered(up, "if (enable && s_finish_turn && s_reopen != REOPEN_NONE) {", "s_reopen = REOPEN_LISTEN;",
                   "s_uplink_on = false;", "return;", "s_reopen = REOPEN_NONE;"))
    finish = func(voice, "void voice_client_finish_turn(bool keep_listening)")
    expect("finish_turn still pads and remembers whether to reopen",
           ordered(finish, "s_finish_turn = true;", "s_keep_audio = true;", "s_pad_left = -1;",
                   "s_reopen = keep_listening ? REOPEN_LISTEN : REOPEN_NONE;"))
    cancel = func(voice, "void voice_client_cancel(void)")
    expect("a cancel drops a pending reopen", "s_reopen = REOPEN_NONE;" in cancel)


def main() -> None:
    check_wiring(ROOT / "main")
    run_harness(ROOT / "main")
    if FAILED:
        print(f"{FAILED} listen hold checks failed")
        raise SystemExit(1)
    print("listen hold checks passed")


if __name__ == "__main__":
    main()
