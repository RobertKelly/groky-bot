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
    wake = (ROOT / "main" / "wake_word.c").read_text()
    defaults = (ROOT / "sdkconfig.defaults").read_text()
    kconfig = (ROOT / "main" / "Kconfig.projbuild").read_text()

    expect("AFE input format stays MR", 'CONFIG_GROKY_AFE_INPUT_FORMAT="MR"' in defaults)
    expect("Kconfig default AFE format stays MR", 'default "MR"' in kconfig)
    expect("AFE create keeps speech-recognition AEC on",
           "cfg->aec_init = true;" in init
           and "cfg->aec_mode = AEC_MODE_SR_HIGH_PERF;" in init
           and "cfg->aec_filter_length = 4;" in init
           and "AFE_TYPE_SR" in init
           and "AFE_MODE_HIGH_PERF" in init)
    expect("enable_aec runs after create and before the AFE is marked ready",
           ordered(init,
                   "s_afe_data = s_afe->create_from_config(cfg);",
                   "int aec_on = s_afe->enable_aec(s_afe_data);",
                   'ESP_LOGI(TAG, "AFE enable_aec returned %d", aec_on);',
                   "if (aec_on != 1) {",
                   "atomic_store(&s_afe_failed, true);",
                   "atomic_store(&s_afe_ready, true);",
                   "s_afe->print_pipeline(s_afe_data);"))
    expect("a missing enable_aec entry fails AFE bring-up",
           "if (s_afe->enable_aec == NULL) {" in init
           and init.index("if (s_afe->enable_aec == NULL) {")
           < init.index("int aec_on = s_afe->enable_aec(s_afe_data);"))
    expect("audio pipeline never disables or resets AEC",
           "disable_aec" not in audio and "reset_buffer" not in audio)
    expect("wake path never disables or resets AEC",
           "disable_aec" not in wake and "enable_aec" not in wake and "reset_buffer" not in wake)

    if FAILED:
        print(f"{FAILED} afe aec checks failed")
        raise SystemExit(1)
    print("afe aec checks passed")


if __name__ == "__main__":
    main()
