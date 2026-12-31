#!/usr/bin/env python3
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FAILED = 0


def expect(name: str, cond: bool) -> None:
    global FAILED
    if cond:
        print(f"ok {name}")
        return
    print(f"FAIL {name}", file=__import__("sys").stderr)
    FAILED += 1


def main() -> None:
    ui = (ROOT / "main" / "bot_picker_ui.c").read_text()
    eyes = (ROOT / "main" / "ui_eyes.c").read_text()
    voice = (ROOT / "main" / "voice_client.c").read_text()
    audio = (ROOT / "main" / "audio_pipeline.c").read_text()
    expect("the bot face is never scaled", "lv_image_set_scale" not in ui)
    expect("the bot face is never floated", "anim_y" not in ui and "start_breathe" not in ui)
    expect("switch crossfade stays short", "BOT_FACE_CROSSFADE_MS" in ui)
    expect("rim updates invalidate the rim bands", "invalidate_rim" in ui and "lv_obj_invalidate_area" in ui)
    expect("LVGL runs below playback", "task_priority = 3" in eyes and "NULL, 7, NULL, 0" in audio)
    expect("LVGL runs below the voice task", "NULL, 5, &s_voice_task" in voice)
    expect("LVGL runs below the websocket task", "WS_TASK_PRIO 4" in voice)
    expect("AFE stays on the other core above LVGL", "afe_perferred_priority = 5" in audio and "afe_perferred_core = 1" in audio)
    task = eyes.split("static void ui_task", 1)[1]
    lock_at = task.find("bsp_display_lock")
    expect("display refresh callbacks are registered under the LVGL lock",
           lock_at >= 0 and task.find("lv_display_add_event_cb") > lock_at and
           task.find("apply_orientation") > lock_at and task.find("hook_touch_count") > lock_at)
    expect("the face draws a private avatar copy",
           "bot_store_copy_face" in ui and "bot_store_copy_ring" in ui and
           "bot_store_face_pixels" not in ui and "bot_store_ring_pixels" not in ui)
    defaults = (ROOT / "sdkconfig.defaults").read_text()
    scanout = (ROOT / "main" / "dpi_scanout.c").read_text()
    frag = (ROOT / "main" / "ppa_isr.lf").read_text()
    expect("scanout DMA keeps read priority over the face path",
           "dpi_scanout_prefer" in eyes and "axi_icm_ll_set_dw_gdma_qos_arbiter_prio" in scanout)
    expect("PPA interrupt helpers stay out of flash",
           "ppa_blend (noflash)" in frag and "ppa_core (noflash)" in frag)
    expect("2D-DMA operation functions stay in IRAM",
           "CONFIG_DMA2D_OPERATION_FUNC_IN_IRAM=y" in defaults)
    expect("idle health reports the invalidation count",
           "face_render_note_inv" in eyes and "inv_p" in eyes)
    if FAILED:
        raise SystemExit(1)
    print("bot face budget checks passed")


if __name__ == "__main__":
    main()
