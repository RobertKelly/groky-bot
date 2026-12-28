# Contributing

Groky is firmware for a Grok Bot device. Build it for the reference
hardware, or retarget the configurable parts. Keep Grok Bot as the
built-in backend. Keep new changes that way.

## Reference hardware

- Board: Waveshare ESP32-P4-WIFI6-Touch-LCD-4C (SKU 31522). The 3.4C (SKU 31523) is the supported sibling.
- Speaker: Shutao 8 ohm 5 W kit driver on the board PH2.0 header. A Dayton
  Audio ND65-4 in a sealed cup is an optional upgrade.

The Waveshare wiki rates the PH2.0 speaker header at 8 Ω / 2 W, so the
8 ohm kit speaker is the closer match. The 3.4-inch XC board is the other
panel this BSP supports. Select it with `sdkconfig.defaults.34c` instead of
changing source to hard-code a panel. Layout scales from 720 design pixels.

## xAI and Grok Bot

Groky talks to xAI and to Grok Bot itself (docs/LOCAL_MODE.md). The
Grok Bot webhook URL and secret and the xAI API key are pushed over the
tailnet (docs/KEY_SETUP.md); nothing is hard-coded to a machine. Document
examples with `groky.local`, `groky.example-tailnet.ts.net` or `example.com`. Do not put a personal
hostname, tailnet name, username, or account name in code, Kconfig
defaults, docs, CI, or examples.

The voice WebSocket is `wss://api.grok.com/v1/realtime`.

Grok Bot is the built-in backend. The tool is `ask_grok_bot`: Groky
posts it to the stored webhook and the answer comes back through
`POST /v1/grokbot/callback`. Do not add a generic assistant adapter.

## Secrets

Do not commit Wi-Fi credentials, `GROKY_SPEAK_TOKEN`,
an xAI API key, or `sdkconfig`. See [SECURITY.md](SECURITY.md).

## Build

ESP-IDF v5.5.6, target `esp32p4`. CI uses `espressif/idf:v5.5.6`.

```bash
idf.py set-target esp32p4
idf.py build
```

3.4C:

```bash
idf.py -B build-34c -D SDKCONFIG=sdkconfig.34c \
  -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.34c" set-target esp32p4
idf.py -B build-34c -D SDKCONFIG=sdkconfig.34c \
  -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.34c" build
```

`idf.py build` needs the trained microWakeWord pairs in `assets/wake/` (`hey_groky` and `hey_grok_bot`, optional `hey_grok`). Host tests do not. See [docs/WAKE_WORD.md](docs/WAKE_WORD.md).

With no `xai_api_key` stored, the voice client stays idle, which is how
a freshly flashed CI image behaves.

## License

This repository is under the [MIT License](LICENSE). Third-party components
keep their own licenses, listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
