# Wake word

Groky wakes with microWakeWord (v2 manifest format) on TFLite Micro. The phrases are "Hey Groky" and "Hey Grok Bot". An optional third model can add "Hey Grok". MultiNet7 stays loaded for offline commands.

`GET /health` includes `"wakes"`: the last 20 session starts and wake-word near misses, newest first. Each entry has `kind` (`wake`, `followup`, `tap`, `barge`, `command`, or `other`), the model `label` when a wake word fired, `peak` / `avg` / `cutoff` in thousandths, `epoch` (0 until SNTP), `uptime_ms`, and `near_miss`. A near miss is a window average at least 85% of that model's cutoff that did not fire. The history is kept in retained RAM with a magic value and checksum, so it survives a panic or software reset. A cold power-on may clear it. `"wakes_span_reboot"` is true when the list still includes events from before that reboot.

The models live in `assets/wake/` as a `.tflite` file plus a matching `.json` manifest. The firmware links those files into the application image. Cutoff, sliding window, tensor arena, and the spoken label all come from the manifest. Menuconfig does not override them.

## Manifest contract

Each JSON file is a microWakeWord (v2 manifest format) file. The shipped `hey_groky` manifest looks like this:

```json
{
  "type": "micro",
  "wake_word": "Hey Groky",
  "author": "Groky contributors",
  "model": "hey_groky.tflite",
  "trained_languages": ["en"],
  "version": 2,
  "micro": {
    "probability_cutoff": 0.99,
    "sliding_window_size": 5,
    "feature_step_size": 10,
    "tensor_arena_size": 32000,
    "minimum_esphome_version": "2024.7.0"
  }
}
```

`hey_grok_bot.json` uses the same shape with `"wake_word": "Hey Grok Bot"`, `"model": "hey_grok_bot.tflite"`, and `"probability_cutoff": 0.99`.

Required fields:

| Field | Rule |
| --- | --- |
| `type` | `micro` |
| `version` | `2` (manifest format, not a model generation) |
| `wake_word` | Label logged and reported on a detection |
| `model` | Basename must match the `.tflite` next to the JSON |
| `micro.probability_cutoff` | Float in `(0, 1]`. Stored as thousandths, then as `int(cutoff * 255)` |
| `micro.sliding_window_size` | Integer `1..16` |
| `micro.feature_step_size` | `10` |
| `micro.tensor_arena_size` | Integer bytes, `8192..262144`. The exporter writes `32000` |

A missing field, a mismatched filename, or a JSON file without its `.tflite` fails the firmware configure step. The runtime does not substitute a hardcoded cutoff.

`tools/pack_wake_models.py --check` validates `assets/wake/` the same way the firmware build does.

## Models in this tree

| Stem | Phrase | Files |
| --- | --- | --- |
| `hey_groky` | Hey Groky | `assets/wake/hey_groky.tflite`, `assets/wake/hey_groky.json` |
| `hey_grok_bot` | Hey Grok Bot | `assets/wake/hey_grok_bot.tflite`, `assets/wake/hey_grok_bot.json` |
| `hey_grok` (optional) | Hey Grok | `assets/wake/hey_grok.tflite`, `assets/wake/hey_grok.json` |

At most three models run together. Host tests still run if the binaries are absent. A flashable firmware image does not: `idf.py build` stops if `hey_groky` or `hey_grok_bot` is missing.

This tree includes the trained `hey_groky` and `hey_grok_bot` pairs. The optional `hey_grok` model is not included in this build.

The shipped `hey_groky` pair is the v5 model. The shipped cutoff is 0.99. At cutoff 0.915, v5 detects 5/5 clips of the held-out real test set and 5/5 real validation clips, catches 94.2% of synthetic "Hey Groky" clips, and has 0.329 false accepts/hour across 6.1 negative hours.

| Stem | Phrase | Cutoff | Window | Arena | `.tflite` SHA-256 | `.json` SHA-256 |
| --- | --- | --- | --- | --- | --- | --- |
| `hey_groky` | Hey Groky | 0.99 | 5 | 32000 | `5ae149cff7b10638c6333c3d8db6202a375b7c79f80967b7838d3829246faedd` | `4e2980dec0a13497dbae5f28277f5f769d93a9cc35f2c64f544cdb7304538435` |
| `hey_grok_bot` | Hey Grok Bot | 0.99 | 5 | 32000 | `0cecc83ba255e1063a5894a5ffaf933bfc51a767f1ecfd33bef22ad263f58a8c` | `d423802eb1d2572a5bb68fb72d47013024abe94461a5069ab86d658f4246d44d` |

## Swap or add a model

1. Train a microWakeWord streaming model and export the `.tflite` plus JSON manifest in the v2 format above.
2. Keep `feature_step_size` at 10 and `tensor_arena_size` at 32000 unless the exporter reports a different arena that still fits the range above.
3. Copy the pair into `assets/wake/` using one of the stems in the table. To change a phrase, replace that stem's two files. To add "Hey Grok", add the `hey_grok` pair.
4. Rebuild. `idf.py build` packs whatever valid pairs are present, up to three.

Do not commit stand-in `.tflite` binaries. The packer checks for a TFLite flatbuffer (`TFL3`) and rejects files that are too small or too large (1 KiB to 256 KiB).

## Partition and memory budget

Hardware: Waveshare ESP32-P4-WIFI6-Touch-LCD-4C or 3.4C, 32 MB PSRAM, 32 MB flash.

| Resource | Budget | Wake-word use |
| --- | --- | --- |
| Application OTA slot | 5568 KiB (`0x570000`) | Each self-trained `.tflite` is about 60 KB and is linked into the app |
| `model` partition | 3 MB at `0x220000` / `0x300000` | MultiNet7 English for offline commands. Wake models are not stored here |
| PSRAM | 32 MB | One tensor arena per model from the manifest (32000 bytes), plus a 2048-byte variable arena and an aligned model copy when needed |
| Models at once | 3 | Two required phrases, optional "Hey Grok" |

Three 60 KB models add about 180 KB to the app image, well inside the OTA slot. Three 32000-byte arenas are about 96 KB of PSRAM. The 3 MB `model` partition stays reserved for ESP-SR; MultiNet7 is about 2.63 MB and must keep 64 KB free.

## Training data and licenses

The shipped `hey_groky` and `hey_grok_bot` models are self-trained by Groky contributors using Piper synthetic speech and microWakeWord v2 training tooling. They are released under the repository's MIT License in [LICENSE](../LICENSE). Training used the permissive and CC BY 4.0 sources listed below.

| Source | Role | License |
| --- | --- | --- |
| Piper `en_US-libritts_r-medium` | Synthetic speech | MIT / CC BY 4.0 |
| LibriSpeech, OpenSLR 12 | Real speech | CC BY 4.0 |
| OpenSLR 28 RIRS_NOISES | Room impulse responses and noise | Apache-2.0 / CC BY 4.0 |
| `faster-whisper` | Filtering of training clips | MIT |
| `microWakeWord` | Trainer and exporter | Used to train and export the models |

Runtime components: TFLite Micro (`espressif/esp-tflite-micro`, Apache-2.0) and the micro_frontend features (`esphome/esp-micro-speech-features`, Apache-2.0). See [THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md).
