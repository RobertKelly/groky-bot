#!/usr/bin/env python3
from __future__ import annotations

from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

FAILED = 0


def expect(name: str, cond: bool) -> None:
    global FAILED
    if cond:
        print(f"ok {name}")
    else:
        print(f"FAIL {name}")
        FAILED += 1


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


def main() -> None:
    audio = (ROOT / "main" / "audio_pipeline.c").read_text()
    init = func(audio, "static void init_afe(void)")
    task = audio[audio.index("static void audio_task(void *arg)") : audio.index("void audio_pipeline_log_prof(void)")]
    wake = (ROOT / "main" / "wake_word.c").read_text()
    defaults = (ROOT / "sdkconfig.defaults").read_text()
    kconfig = (ROOT / "main" / "Kconfig.projbuild").read_text()

    expect("AFE input format stays MR", 'CONFIG_GROKY_AFE_INPUT_FORMAT="MR"' in defaults)
    expect("Kconfig default AFE format stays MR", 'default "MR"' in kconfig)
    expect("AFE create uses one-mic voice-communication high-perf AEC",
           "afe_config_init(CONFIG_GROKY_AFE_INPUT_FORMAT, models, AFE_TYPE_VC, AFE_MODE_HIGH_PERF)" in init
           and "cfg->aec_init = true;" in init
           and "cfg->aec_mode = AEC_MODE_VOIP_HIGH_PERF;" in init
           and "cfg->aec_filter_length = 4;" in init
           and "cfg->se_init = false;" in init
           and "cfg->ns_init = false;" in init
           and "cfg->vad_init = true;" in init
           and "cfg->vad_mode = VAD_MODE_0;" in init
           and "AEC_MODE_SR_HIGH_PERF" not in init
           and "AFE_TYPE_SR" not in init)
    expect("AFE bring-up does not call the no-op enable_aec path",
           "enable_aec" not in init
           and ordered(init,
                       "s_afe_data = s_afe->create_from_config(cfg);",
                       "atomic_store(&s_afe_ready, true);",
                       "s_afe->print_pipeline(s_afe_data);"))
    expect("muted mic skips AFE feed and leaves the codec loop running",
           "bool mic_muted = atomic_load(&s_mic_muted);" in task
           and "esp_codec_dev_write(s_spk, pcm_out, out_bytes)" in task
           and "esp_codec_dev_read(s_mic, pcm_in, in_bytes)" in task
           and ordered(task,
                       "esp_codec_dev_read(s_mic, pcm_in, in_bytes)",
                       "bool mic_muted = atomic_load(&s_mic_muted);",
                       "if (!mic_muted) {",
                       "s_afe->feed(s_afe_data, feed);",
                       "}"))
    expect("audio pipeline never disables or resets AEC",
           "disable_aec" not in audio and "reset_buffer" not in audio and "enable_aec" not in audio)
    expect("wake path never disables or resets AEC",
           "disable_aec" not in wake and "enable_aec" not in wake and "reset_buffer" not in wake)

    if FAILED:
        print(f"{FAILED} afe aec checks failed")
        raise SystemExit(1)
    print("afe aec checks passed")


if __name__ == "__main__":
    main()
