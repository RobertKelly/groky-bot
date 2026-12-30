# Third-Party Notices

Groky's own source code is released under the MIT License ([LICENSE](LICENSE)).

## Bundled assets

- **Wake-word models** (`assets/wake/hey_groky.tflite`, `assets/wake/hey_groky.json`, `assets/wake/hey_grok_bot.tflite`, and `assets/wake/hey_grok_bot.json`). Self-trained microWakeWord models (v2 manifest format) for "Hey Groky" and "Hey Grok Bot". An optional "Hey Grok" model is not included in this build. The shipped `hey_groky` and `hey_grok_bot` models are self-trained by Groky contributors using Piper synthetic speech and microWakeWord v2 training tooling, and are released under the repository's MIT License. They were trained from the permissive and CC BY 4.0 sources listed here: Piper `en_US-libritts_r-medium` (MIT / CC BY 4.0), LibriSpeech OpenSLR 12 (CC BY 4.0), OpenSLR 28 RIRS_NOISES (Apache-2.0 / CC BY 4.0), filtered with `faster-whisper` (MIT), trained with `microWakeWord`. They run on TFLite Micro (`espressif/esp-tflite-micro`, Apache-2.0) with the micro_frontend features (`esphome/esp-micro-speech-features`, Apache-2.0). See [docs/WAKE_WORD.md](docs/WAKE_WORD.md).
- **Sounds** (`assets/sounds/*.adpcm`). Seven short tone patterns synthesized by `tools/build_storage.py` in this repository and encoded as IMA-ADPCM. They contain no third-party recordings.
- **Enclosure renders** (`docs/images/*.png`). Renders of Groky's own 3D-printed enclosure design.

## Third-party software

This repository includes or links the following third-party software components:

## Vendored in `components/microlink/`

- **MicroLink** — Copyright (c) 2025-2026 Cameron Malone, MIT License (`components/microlink/LICENSE`).
- **wireguard-lwip** — BSD-style License (`components/microlink/components/wireguard_lwip/LICENSE`).
- **STROBE X25519** (`x25519.c`) — Copyright (c) 2015-2016 Cryptography Research, Inc. (Mike Hamburg), MIT License (`components/microlink/components/wireguard_lwip/src/crypto/refc/x25519-license.txt`).
- **BLAKE2s** (`blake2s.c`) — Based on RFC 7693 reference implementation, IETF Trust BSD License.
- **NaCl Box** (`nacl_box.c`) — Based on TweetNaCl (public domain).

## Vendored in `main/`

- **stb_image** (`main/stb_image.h`) — public domain image decoder from nothings.org/stb, used for bot avatars.

## ESP-IDF Managed Components (`main/idf_component.yml`)

- **ESP-IDF** (Espressif Systems) — Apache-2.0.
- **Waveshare ESP32-P4-WIFI6-Touch-LCD-XC BSP** — Apache-2.0.
- **LVGL** — MIT License.
- **joltwallet/littlefs** — Apache-2.0 (LittleFS: BSD-3-Clause).
- **espressif/esp-tflite-micro** — Apache-2.0.
- **esphome/esp-micro-speech-features** — Apache-2.0.
- **espressif/esp-sr**, **esp_codec_dev**, **esp_hosted**, **esp_wifi_remote**, **esp_websocket_client** — Apache-2.0 / Espressif component licenses.

## Trademarks

Grok and xAI are trademarks of xAI. Tailscale is a trademark of Tailscale Inc. WireGuard is a registered trademark of Jason A. Donenfeld. This project is an independent open-source hardware/firmware project and is not affiliated with or endorsed by xAI or Tailscale Inc.
