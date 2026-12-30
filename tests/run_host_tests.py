#!/usr/bin/env python3
from __future__ import annotations

import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

C_TESTS = [
    (["tests/test_voice_turn.c", "main/voice_turn.c"], []),
    (["tests/test_voice_uplink.c", "main/voice_uplink.c", "main/voice_turn.c"], ["-Wextra"]),
    (["tests/test_voice_timing.c", "main/voice_timing.c"], ["-Wextra"]),
    (["tests/test_play_jitter.c", "main/play_jitter.c", "main/play_ring.c"], ["-Wextra"]),
    (["tests/test_voice_endpoint.c", "main/voice_endpoint.c"], ["-Wextra"]),
    (["tests/test_voice_ws.c", "main/local_mode.c", "main/voice_persona.c", "main/voice_endpoint.c", "main/key_setup.c",
      "main/tailnet_login.c", "main/tool_plan.c", "main/voice_turn.c", "main/push_policy.c",
      "components/microlink/src/ml_dns_name.c"],
     ["-Wextra", "-I", "components/microlink/include"]),
    (["tests/test_health_json.c", "main/health_json.c", "main/wake_hist.c", "main/crash_store.c"], ["-pthread"]),
    (["tests/test_wake_hist.c", "main/wake_hist.c"], ["-Wextra", "-pthread"]),
    (["tests/test_crash_store.c", "main/crash_store.c"], ["-Wextra", "-pthread"]),
    (["tests/test_version_json.c", "main/version_json.c"], []),
    (["tests/test_face_theme.c", "main/face_theme.c"], []),
    (["tests/test_face_ready.c", "main/face_ready.c", "main/face_theme.c"], []),
    (["tests/test_uplink_gain.c", "main/uplink_gain.c"], ["-lm"]),
    (["tests/test_command_gate.c", "main/command_gate.c"], []),
    (["tests/test_play_ring.c", "main/play_ring.c"], []),
    (["tests/test_audio_prof.c"], []),
    (["tests/test_dma_budget.c", "main/dma_budget.c"], []),
    (["tests/test_face_gesture.c", "main/face_gesture.c"], []),
    (["tests/test_face_overlay.c", "main/face_overlay.c"], []),
    (["tests/test_cpu_watch.c", "main/cpu_watch.c"], []),
    (["tests/test_console_input.c", "main/console_input.c"], ["-Wextra"]),
    (["tests/test_preroll.c", "main/preroll.c"], []),
    (["tests/test_convo.c", "main/convo.c"], []),
    (["tests/test_afe_pcm.c", "main/afe_pcm.c"], []),
    (["tests/test_barge.c", "main/barge.c"], []),
    (["tests/test_echo_barge.c", "main/barge.c", "main/aec_ref.c"], []),
    (["tests/test_barge_stop.c", "main/barge.c", "main/play_ring.c", "main/aec_ref.c"], []),
    (["tests/test_barge_reply.c", "main/barge.c", "main/command_gate.c", "main/voice_turn.c",
      "main/touch_gesture.c"], []),
    (["tests/test_voice_prefs.c", "main/voice_prefs.c"], []),
    (["tests/test_ux_pace.c", "main/ux_pace.c"], []),
    (["tests/test_touch_gesture.c", "main/touch_gesture.c"], []),
    (["tests/test_ux_dimmer.c", "main/ux_dimmer.c"], []),
    (["tests/test_rim_clock.c", "main/rim_clock.c", "main/rim_cue.c"], ["-lm"]),
    (["tests/test_convo_rim.c", "main/rim_cue.c", "main/rim_clock.c", "main/face_present.c",
      "main/face_vec_raster.c"], ["-lm"]),
    (["tests/test_rim_ring.c", "main/rim_ring.c"], ["-lm"]),
    (["tests/test_timer_arc.c"], []),
    (["tests/test_earcon_synth.c", "main/earcon_synth.c"], ["-lm"]),
    (["tests/test_url_form.c", "main/url_form.c"], []),
    (["tests/test_settings_model.c", "main/settings_model.c", "main/ux_status.c"], ["-lm"]),
    (["tests/test_panel_layout.c", "main/settings_model.c", "main/rim_clock.c", "main/touch_gesture.c",
      "main/ux_status.c"], ["-lm"]),
    (["tests/test_wifi_scan_list.c", "main/wifi_scan_list.c"], ["-Wextra"]),
    (["tests/test_wifi_join.c", "main/wifi_join.c"], ["-Wextra"]),
    (["tests/test_wifi_link.c", "main/wifi_link.c"], ["-Wextra"]),
    (["tests/test_face_vec_shape.c", "main/face_vec_shape.c", "main/face_gesture.c"], ["-lm"]),
    (["tests/test_face_vec_rig.c", "main/face_vec_rig.c"], ["-lm"]),
    (["tests/test_face_vec_raster.c", "main/face_vec_raster.c", "main/face_vec_shape.c",
      "main/face_vec_rig.c"], ["-O2", "-lm"]),
    (["tests/test_face_anim.c", "main/face_vec_rig.c", "main/face_vec_raster.c", "main/face_vec_shape.c",
      "main/face_gesture.c", "main/face_level.c"], ["-Wextra", "-O2", "-lm"]),
    (["tests/test_face_present.c", "main/face_present.c", "main/face_vec_raster.c"], ["-Wextra", "-lm"]),
    (["tests/test_alarm_store.c", "main/alarm_store.c"], ["-Wextra"]),
    (["tests/test_bot_style.c", "main/bot_style.c", "main/face_gesture.c"], ["-Wextra"]),
    (["tests/test_tool_plan.c", "main/tool_plan.c"], ["-Wextra"]),
    (["tests/test_mww_decide.c", "main/mww_decide.c"], ["-Wextra", "-lm"]),
    (["tests/test_mww_manifest.c", "main/mww_manifest.c"], ["-Wextra", "-lm"]),
    (["tests/test_one_breath.c", "main/preroll.c"], []),
    (["tests/test_voice_link.c", "main/voice_link.c"], ["-Wextra"]),
    (["tests/test_voice_warm.c", "main/voice_warm.c"], ["-Wextra"]),
    (["tests/test_still_working.c", "main/still_working.c"], ["-Wextra"]),
    (["tests/test_handoff_ack.c", "main/handoff_ack.c", "main/voice_persona.c"], ["-Wextra"]),
    (["tests/test_voice_persona.c", "main/voice_persona.c", "main/handoff_pace.c", "main/still_working.c",
      "main/local_mode.c", "main/local_bots.c", "main/local_settings.c", "main/tool_plan.c", "main/voice_turn.c",
      "main/key_setup.c", "main/tailnet_login.c", "main/push_policy.c",
      "components/microlink/src/ml_dns_name.c"],
     ["-Wextra", "-I", "components/microlink/include"]),
    (["tests/test_grokbot_turns.c", "main/grokbot_turns.c", "main/tool_plan.c"], ["-Wextra"]),
    (["tests/test_push_policy.c", "main/push_policy.c"], ["-Wextra"]),
    (["tests/test_ota_policy.c", "main/ota_policy.c"], ["-Wextra"]),
    (["tests/test_ota_view.c", "main/ota_view.c"], ["-Wextra"]),
    (["tests/test_ota_quiet.c", "main/ota_quiet.c"], ["-Wextra"]),
    (["tests/test_ota_pipe.c", "main/ota_pipe.c"], ["-Wextra"]),
    (["tests/test_ota_stage.c", "main/ota_stage.c", "main/ota_policy.c"], ["-Wextra"]),
    (["tests/test_ota_flags.c", "main/ota_flags.c", "main/ota_stage.c", "main/ota_policy.c"],
     ["-Wextra", "-pthread"]),
    (["tests/test_face_cue.c", "main/face_cue.c", "main/bot_style.c", "main/face_gesture.c"], ["-Wextra"]),
    (["tests/test_face_dots.c", "main/face_dots.c"], []),
    (["tests/test_play_pcm.c", "main/play_pcm.c"], ["-lm"]),
    (["tests/test_stored_desk_pref.c", "main/ux_prefs.c", "main/ux_dimmer.c"],
     ["-Wextra", "-I", "tests/nvs_stub"]),
    (["tests/test_nvs_copy.c", "main/groky_nvs_copy.c"], ["-Wextra", "-I", "tests/nvs_stub"]),
    (["tests/test_tailnet_login.c", "main/tailnet_login.c"], ["-Wextra"]),
    (["tests/test_tailnet_retry.c", "main/tailnet_retry.c"], ["-Wextra"]),
    (["tests/test_key_setup.c", "tests/soft_crypto.c", "main/key_setup.c", "main/tailnet_login.c"],
     ["-Wextra", "-I", "tests"]),
    (["tests/test_local_mode.c", "main/local_mode.c", "main/voice_persona.c", "main/key_setup.c", "main/tailnet_login.c",
      "main/tool_plan.c", "main/voice_turn.c", "main/push_policy.c",
      "components/microlink/src/ml_dns_name.c"], ["-Wextra", "-I", "components/microlink/include"]),
    (["tests/test_ml_dns_name.c", "components/microlink/src/ml_dns_name.c"],
     ["-Wextra", "-I", "components/microlink/include"]),
    (["tests/test_local_timers.c", "main/local_timers.c", "main/tool_plan.c"], ["-Wextra"]),
    (["tests/test_local_notes.c", "main/local_notes.c"], ["-Wextra"]),
    (["tests/test_local_settings.c", "main/local_settings.c", "main/tool_plan.c"], ["-Wextra"]),
    (["tests/test_local_bots.c", "main/local_bots.c", "main/tool_plan.c", "main/local_settings.c"],
     ["-Wextra"]),
    (["tests/test_bot_registry.c", "main/bot_registry.c", "main/bot_avatar.c", "main/tool_plan.c"],
     ["-Wextra", "-lm", "-I", "tests/avatar_host"]),
    (["tests/test_bot_face_anim.c", "main/bot_face_anim.c", "main/face_render.c"], ["-Wextra", "-lm"]),
    (["tests/test_session_rx.c", "main/bot_registry.c", "main/tool_plan.c", "main/voice_persona.c",
      "main/local_timers.c", "main/local_bots.c", "main/local_settings.c"],
     ["-Wextra", "-lm"]),
    (["tests/test_tz_setting.c", "main/tz_setting.c", "main/tz_table.c"], ["-Wextra"]),
]

PY_TESTS = [
    "tools/check_mmap_layout.py",
    "tests/test_partitions.py",
    "tests/test_image_sizes.py",
    "tests/test_groky_setup.py",
    "tests/test_followup_end.py",
    "tests/test_answer_wait_listen.py",
    "tests/test_listen_hold.py",
    "tests/test_afe_aec.py",
    "tests/test_sdio_patch.py",
    "tests/test_ws_lock_patch.py",
    "tests/test_bot_face_budget.py",
    "tests/test_bake_deps.py",
    "tests/test_storage_sounds.py",
    "tests/test_pack_wake_models.py",
    "tests/test_face_shapes.py",
    "tests/test_face_brightness.py",
    "tests/test_no_working_dots.py",
]


def run(cmd: list[str]) -> None:
    print("+", " ".join(cmd), flush=True)
    subprocess.check_call(cmd, cwd=ROOT)


def main() -> None:
    for sources, extra in C_TESTS:
        stem = Path(sources[0]).stem
        out = f"/tmp/{stem}"
        libs = [flag for flag in extra if flag == "-lm"]
        flags = [flag for flag in extra if flag != "-lm"]
        cmd = ["gcc", "-Wall", "-Werror", "-I", "main", *flags, *sources, "-o", out, *libs]
        run(cmd)
        run([out])
        if sources[0] == "tests/test_panel_layout.c":
            out800 = "/tmp/test_panel_layout_800"
            cmd800 = ["gcc", "-Wall", "-Werror", "-I", "main", "-DGROKY_PANEL_PX=800", *flags, *sources,
                      "-o", out800, *libs]
            run(cmd800)
            run([out800])
    for script in PY_TESTS:
        run([sys.executable, script])
    print("host tests passed")


if __name__ == "__main__":
    main()
