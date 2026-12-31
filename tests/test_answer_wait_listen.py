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
static bool g_awaiting_answer;
static int64_t g_await_since;
static bool g_tool_owed;
static bool g_uplink;
static bool g_playback_busy;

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
void voice_client_set_uplink(bool enable) { g_uplink = enable; if (enable) { g_speech_started = false; } }
void voice_client_set_uplink_speaking(void) { g_uplink = true; }
void voice_client_on_idle(void) { g_uplink = false; }
void voice_client_finish_turn(bool keep_listening) { (void)keep_listening; }
bool voice_client_speech_started(void) { return g_speech_started; }
void voice_client_cancel(void) { g_awaiting_answer = false; }
bool voice_client_awaiting_answer(void)
{
    if (g_awaiting_answer && g_now - g_await_since > (int64_t)CONVO_ANSWER_WAIT_MS * 1000) {
        g_awaiting_answer = false;
    }
    return g_awaiting_answer;
}
bool voice_client_tool_reply_owed(void) { return g_tool_owed; }
bool voice_client_reply_owed(void) { return g_tool_owed || voice_client_awaiting_answer(); }
void voice_client_continue_turn(void) {}
void voice_client_resume_reply(void) {}
void voice_client_note_user_speech(void) {}
bool audio_pipeline_playback_busy(void) { return g_playback_busy; }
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

static void poll_at(int64_t t)
{
    g_now = t;
    if (s_state != GROKY_STATE_IDLE && g_now > s_deadline_us) {
        on_deadline();
    }
}

static void ask_ack_spoken_with_tool_open(void)
{
    g_now = 1000000;
    g_speech_started = false;
    g_awaiting_answer = false;
    g_tool_owed = false;
    g_uplink = false;
    g_playback_busy = false;
    convo_init(&s_convo, conversation_on());
    enter(GROKY_STATE_IDLE);
    post(GROKY_EVT_WAKE);
    g_speech_started = true;
    post(GROKY_EVT_THINK);
    g_tool_owed = true;
    post(GROKY_EVT_SPEAK_START);
    g_now += 2000000;
    post(GROKY_EVT_SPEAK_END);
}

static void ask_accepted(void)
{
    g_now += 1500000;
    g_tool_owed = false;
    g_awaiting_answer = true;
    g_await_since = g_now;
}

static int deaf_ms_until(int64_t end)
{
    int deaf = 0;
    for (int64_t t = g_now + 100000; t <= end; t += 100000) {
        poll_at(t);
        if (!g_uplink || s_state != GROKY_STATE_LISTENING) {
            deaf += 100;
        }
    }
    return deaf;
}

int main(void)
{
    ask_ack_spoken_with_tool_open();
    expect("ack ends with the ask still open: thinking, mic closed",
           s_state == GROKY_STATE_THINKING && !g_uplink);
    ask_accepted();
    post(GROKY_EVT_ANSWER_WAIT);
    expect("accepted ask with only the answer owed listens", s_state == GROKY_STATE_LISTENING && g_uplink);
    int64_t accepted_at = g_now;
    int deaf = deaf_ms_until(accepted_at + 22000000);
    expect("no deaf window in the 22 s after the ask is accepted", deaf == 0);
    expect("still listening for the answer after 22 s", s_state == GROKY_STATE_LISTENING && g_uplink);
    g_now = accepted_at + 30000000;
    post(GROKY_EVT_SPEAK_START);
    expect("the Grok Bot answer callback still plays", s_state == GROKY_STATE_SPEAKING);

    ask_ack_spoken_with_tool_open();
    ask_accepted();
    accepted_at = g_now;
    deaf = deaf_ms_until(accepted_at + 22000000);
    expect("without the event the thinking deadline still reopens the mic", s_state == GROKY_STATE_LISTENING && g_uplink);
    expect("without the event the mic is back within the tool reply cap",
           deaf <= CONVO_TOOL_REPLY_MAX_MS);

    ask_ack_spoken_with_tool_open();
    ask_accepted();
    post(GROKY_EVT_ANSWER_WAIT);
    accepted_at = g_now;
    int64_t idle_at = -1;
    for (int64_t t = accepted_at + 100000; t < accepted_at + 120000000; t += 100000) {
        poll_at(t);
        if (s_state == GROKY_STATE_IDLE) {
            idle_at = t;
            break;
        }
    }
    expect("the answer wait still gives up at the 60 s cap",
           idle_at > accepted_at + (int64_t)CONVO_ANSWER_WAIT_MS * 1000 &&
               idle_at <= accepted_at + (int64_t)CONVO_ANSWER_WAIT_MS * 1000 + 6000000);
    expect("giving up closes the mic", !g_uplink);

    ask_ack_spoken_with_tool_open();
    post(GROKY_EVT_ANSWER_WAIT);
    expect("an answer-wait event with the tool still open keeps thinking",
           s_state == GROKY_STATE_THINKING && !g_uplink);

    ask_ack_spoken_with_tool_open();
    g_tool_owed = false;
    post(GROKY_EVT_ANSWER_WAIT);
    expect("an answer-wait event with nothing owed goes idle", s_state == GROKY_STATE_IDLE);

    printf(g_failed ? "answer wait harness failed\n" : "answer wait harness passed\n");
    return g_failed ? 1 : 0;
}
"""


def run_harness(main_dir: Path) -> None:
    gcc = shutil.which("gcc")
    if gcc is None:
        expect("gcc is available for the answer wait harness", False)
        return
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        stubs = tmp_path / "stubs"
        for rel, text in STUBS.items():
            path = stubs / rel
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text)
        src = tmp_path / "answer_wait_harness.c"
        src.write_text(HARNESS)
        exe = tmp_path / "answer_wait_harness"
        cmd = [gcc, "-Wall", "-Werror", "-Wno-unused-function", "-include", "sdkconfig.h", "-pthread",
               "-I", str(stubs), "-I", str(main_dir), str(src), str(main_dir / "convo.c"),
               str(main_dir / "voice_turn.c"), str(main_dir / "wake_hist.c"), "-o", str(exe)]
        build = subprocess.run(cmd, capture_output=True, text=True)
        expect("answer wait harness builds", build.returncode == 0)
        if build.returncode != 0:
            print(build.stderr)
            return
        run = subprocess.run([str(exe)], capture_output=True, text=True)
        for line in run.stdout.splitlines():
            if line.startswith("ok ") or line.startswith("FAIL "):
                verdict, _, what = line.partition(" ")
                expect(what, verdict == "ok")
        expect("answer wait harness exits 0", run.returncode == 0)


def func(text: str, head: str) -> str:
    i = text.index(head)
    return text[i : text.index("\n}\n", i)]


def check_wiring(main_dir: Path) -> None:
    voice = (main_dir / "voice_client.c").read_text()
    qo = func(voice, "static void queue_function_output(const char *call_id, const char *output, bool reply)")
    expect("an accepted ask with no reply tells the state machine only the answer is owed",
           "if (!reply && atomic_load(&s_tools_open) == 0 && voice_client_awaiting_answer()) {" in qo
           and "event_bus_post(GROKY_EVT_ANSWER_WAIT, 0, NULL);" in qo
           and qo.index("atomic_fetch_sub(&s_tools_open, 1)") < qo.index("GROKY_EVT_ANSWER_WAIT"))
    bus = (main_dir / "event_bus.h").read_text()
    expect("GROKY_EVT_ANSWER_WAIT is an event", "GROKY_EVT_ANSWER_WAIT," in bus)
    sm = (main_dir / "state_machine.c").read_text()
    case = sm[sm.index("case GROKY_EVT_ANSWER_WAIT:"):sm.index("case GROKY_EVT_SPEAK_START:")]
    expect("the state machine re-evaluates a closed-mic think on the event",
           "s_state == GROKY_STATE_THINKING && !s_think_listen" in case
           and "apply_convo(convo_on_think_end(voice_client_reply_owed()));" in case)
    dl = func(sm, "static void on_deadline(void)")
    expect("a thinking deadline with the answer owed waits again instead of idling",
           "s_state == GROKY_STATE_THINKING && voice_client_awaiting_answer() && !voice_client_tool_reply_owed()" in dl
           and dl.index("wait_for_reply();") < dl.rindex("enter(GROKY_STATE_IDLE);"))


def main() -> None:
    check_wiring(ROOT / "main")
    run_harness(ROOT / "main")
    if FAILED:
        print(f"{FAILED} answer wait checks failed")
        raise SystemExit(1)
    print("answer wait checks passed")


if __name__ == "__main__":
    main()
