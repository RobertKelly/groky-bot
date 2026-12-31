# Groky

Groky is a round desktop voice device for Grok Bot: a Waveshare ESP32-P4 board with a round touch face, dual mics, and an onboard NS4150B amplifier, running firmware that talks straight to xAI Realtime and to your Grok Bot webhook over the tailnet. The default build is the 4-inch 720×720 4C. The 3.4-inch 800×800 3.4C uses the same firmware tree with a panel overlay.

The application processor is an ESP32-P4 with 32 MB in-package PSRAM and 32 MB NOR flash. Wi-Fi 6 comes from the onboard ESP32-C6 over SDIO (`esp_hosted`). The tree builds with ESP-IDF v5.5.6. The core speaker is a Shutao 8 ohm 5 W kit driver on the board PH2.0 header. A Dayton Audio ND65-4 in a sealed cup is an optional upgrade.

Groky works on its own on the LAN and over your tailnet. It joins the tailnet itself with MicroLink (a Tailscale client in `components/microlink`, `main/tailnet.c`), opens its own xAI realtime voice session with a stored xAI API key, and sends questions it cannot answer straight to the Grok Bot webhook. Grok Bot answers back over the tailnet.

Groky is released under the [MIT License](LICENSE). See [CONTRIBUTING.md](CONTRIBUTING.md), [SECURITY.md](SECURITY.md), and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for third-party licenses.

## Contents

- [Exploded view](#exploded-view)
- [Physical architecture](#physical-architecture)
- [Software architecture](#software-architecture)
- [Docs](#docs)
- [Features](#features)
- [How Groky talks to xAI and Grok Bot](#how-groky-talks-to-xai-and-grok-bot)
- [Voice](#voice)
- [Grok Bot](#grok-bot)
- [Face and touch](#face-and-touch)
- [HTTP](#http)
- [Set up from blank hardware](#set-up-from-blank-hardware)
- [Build and flash](#build-and-flash)
- [OTA](#ota)
- [Firmware tasks](#firmware-tasks)
- [Pinned components](#pinned-components)
- [Pin map](#pin-map)
- [Not confirmed yet](#not-confirmed-yet)

## Exploded view

Front to rear, the stack is the threaded front bezel ring, the TPU gasket, the round Waveshare display, the rear PCB, the Rev 11 dome, the speaker, and the panel-mount USB-C cable. USB-C mounts on the rear wall. The front rim is smooth. Photos of each bought part are on the product pages in [Parts and verified links](#parts-and-verified-links).

## Physical architecture

### Parts and verified links

| Stack | Component | Role | Tier and links |
| --- | --- | --- | --- |
| 1 | Front bezel ring and TPU gasket | Threaded smooth front ring (134.8 mm OD) over a 1.0 mm TPU 95A glass-edge gasket | Core, 3D printed, Rev 11 · [STL files](enclosure/stl/) |
| 2 | Waveshare ESP32-P4-WIFI6-Touch-LCD-4C (SKU 31522) | 4-inch 720×720 round IPS touch display, ESP32-P4 (32 MB PSRAM / 32 MB NOR flash), ESP32-C6 Wi-Fi 6 via SDIO, ES8311 codec, onboard NS4150B amplifier enabled high on GPIO53, ES7210 dual mics | Core · [Waveshare family page](https://www.waveshare.com/esp32-p4-wifi6-touch-lcd-3.4c.htm) · [Amazon](https://www.amazon.com/Waveshare-Development-Toughened-Microphones-Bluetooth/dp/B0F9YLX8J2) |
| 2b | Waveshare ESP32-P4-WIFI6-Touch-LCD-3.4C (SKU 31523) | Sibling XC board: same ESP32-P4 / C6 / audio / 32 MB flash and PSRAM, 3.4-inch 800×800 round IPS touch display | Supported variant · [Waveshare family page](https://www.waveshare.com/esp32-p4-wifi6-touch-lcd-3.4c.htm) |
| 3 | 3D-printed dome enclosure (Rev 11) | 140 mm smooth rounded dome, 12° upward tilt, flat base foot, upward-firing top dot crown, 4 mic holes per shoulder, smooth rear wall with a 3-hole USB-C mount | Core, PETG or PLA · [STL files](enclosure/README.md) |
| 4 | Shutao 8 ohm 5 W double-cavity mini speaker | Compact enclosed speaker firing upward through the top dots; 2-pin lead to the board PH2.0 header, driven by the onboard NS4150B | Core kit build · [Amazon](https://www.amazon.com/dp/B0DL9SFH49) |
| 5 | Poyiccot right-angle panel-mount USB-C jack | Mounts behind the 2.5 mm back wall with 2 × M3 × 8 pan-head screws at 17.0 mm spacing (2 × 3.2 mm screw holes + 12.4 × 7.0 mm center opening) | Core · [Amazon](https://www.amazon.com/dp/B086W5TSZB) |
| Opt. | Dayton Audio ND65-4 (2.5-inch, 4 ohm) | Optional full-range aluminum-cone driver in the Rev 11 sealed ~175 ml net cup, with terminal relief bulge, 3.0 mm TPU seal (2.6 mm compressed), 2 snap fingers, and 4 × M3 self-tappers | Optional upgrade · [Dayton](https://www.daytonaudio.com/product/63/nd65-4-2-1-2-aluminum-cone-full-range-driver-4-ohm) · [Parts Express](https://www.parts-express.com/Dayton-Audio-ND65-4-2-1-2-Aluminum-Cone-Full-Range-Driver-290-204) · [Amazon](https://www.amazon.com/Dayton-Audio-ND65-4-Aluminum-Full-Range/dp/B0042GWFJW) |

The Waveshare shop lists the XC family on the live `3.4c` page. The older `4c` product URL returns 404. The wiki rates the PH2.0 speaker header at 8 Ω / 2 W, so the 8 ohm kit speaker is the closer match. Check NS4150B current and heat on either driver.

### Enclosure

| Front 3/4 | Rear USB-C | Rev 11 Dayton cup |
| --- | --- | --- |
| ![Enclosure front three-quarter view showing the upward top dot crown and four mic holes per shoulder](docs/images/enclosure-front-34.png) | ![Smooth rear dome with only the three-hole USB-C mount](docs/images/enclosure-rear-usbc.png) | ![Rev 11 sealed Dayton cup with terminal relief bulge and four M3 screw bosses](docs/images/enclosure-dayton-cup.png) |
| 12° tilt, upward top dot crown, 4 mic holes per shoulder. Left: optional Dayton build. Right: kit speaker build | Smooth rear wall. The only rear opening is the 3-hole USB-C mount | Optional upgrade: Rev 11 sealed cup, ~175 ml net, terminal relief bulge, snap fingers, 4 × M3 bosses |

Rev 11 keeps the upward top dot crown, 4 mic holes per shoulder, and a smooth rear wall with the 3-hole USB-C mount. The sealed cup is for the optional Dayton ND65-4 upgrade.

Print files are in [enclosure/](enclosure/README.md): the six Rev 11 STLs in [enclosure/stl/](enclosure/stl/), the ready-to-slice [enclosure/groky_rev11_plate.3mf](enclosure/groky_rev11_plate.3mf), and the parametric source [enclosure/groky_rev11.py](enclosure/groky_rev11.py). See [enclosure/README.md](enclosure/README.md) for which parts each speaker build needs.

### Assembly and wiring

1. **Mount the rear USB-C jack first.** Hold the jack flange against the inside of the 2.5 mm back wall with its nose in the 12.4 × 7.0 mm center opening, then drive 2 × M3 × 8 pan-head screws from outside (17.0 mm spacing). Route the right-angle pigtail along the bottom cavity to the board USB-C port.
2. **Install the speaker.** Kit build: seat the 8 ohm 5 W double-cavity box so it fires upward through the top dots. Optional Dayton build: seat the 3.0 mm notched TPU seal in the Rev 11 cup, orient the ND65-4 terminals into the relief bulge, snap in, drive 4 × M3 self-tappers (compressing the seal to 2.6 mm), and slide the sealed cup into the body.
3. **Connect the speaker leads** to the board PH2.0 header. The onboard NS4150B amplifier drives that header and is enabled high on GPIO53.
4. **Seat the display, TPU gasket, and threaded front ring.** Align the display USB-C edge down on the front ledge so the dual ES7210 mics face the shoulder holes, place the 1.0 mm TPU gasket on the glass edge, and hand-tighten the front bezel ring to its stop face.

The display and the codecs share I2C (GPIO7/GPIO8). Audio waits until display bring-up has finished with that bus.

## Software architecture

All voice, wake-word, UI, tailnet, and OTA logic runs on the ESP32-P4 under ESP-IDF v5.5.6 and FreeRTOS. The onboard ESP32-C6 provides Wi-Fi 6 over SDIO. MicroLink joins the tailnet so Grok Bot webhooks, callbacks, key setup, and OTA travel peer-to-peer.

```mermaid
flowchart LR
  ui["LVGL UI: round display, touch"]
  wake["Wake and offline commands: microWakeWord and MultiNet7"]
  audio["Audio pipeline: ES7210 mics, ES8311, NS4150B GPIO53"]
  http["HTTP admin: port 80"]
  tailnet["MicroLink Tailscale: QR login, MagicDNS"]
  ota["OTA and NVS key store: AES-256-GCM, dual slots"]
  c6["ESP32-C6 Wi-Fi 6: SDIO esp_hosted"]
  xai["xAI Realtime: api.grok.com"]
  grokbot["Grok Bot webhook and tailnet callback"]
  gh["GitHub Releases: OTA binaries"]

  audio -->|"16 kHz PCM"| wake
  wake -->|"wake and state"| ui
  audio -->|"voice uplink"| c6
  ui -->|"status and QR"| http
  http -->|"/v1/keys and /ota"| ota
  http -->|"tailnet guard"| tailnet
  tailnet -->|"WireGuard"| c6
  c6 -->|"HTTPS and WSS"| xai
  tailnet -->|"webhook and callback"| grokbot
  gh -.->|"OTA binary"| grokbot
```

- **Audio.** ES7210 mic 1 and the MIC3 speaker loopback feed a one-mic AFE (`MR`) with voice-communication high-performance AEC, and `VAD_MODE_0` (WebRTC NS off). Fetch returns that AEC channel. The ES8311 playback loopback on ES7210 MIC3 runs at 0 dB PGA so it does not clip. Playback leaves through the ES8311 and the onboard NS4150B on GPIO53.
- **Wake.** microWakeWord (v2 manifest format, TFLite Micro) listens offline for "Hey Groky" and "Hey Grok Bot", and optionally "Hey Grok". MultiNet7 runs alongside for offline commands. A screen tap also wakes or cancels.
- **Cloud and tailnet.** Groky opens its own xAI Realtime WebSocket with the stored `xai-` key and posts questions it cannot answer to the Grok Bot webhook. The callback returns on the tailnet.

### Voice turn and Grok Bot handoff

Public questions finish inside the live xAI Realtime session (`web_search` and `x_search`). Other asks go to the Grok Bot webhook with Groky's MagicDNS callback URL. Groky waits up to 60 seconds (`CONVO_ANSWER_WAIT_MS`) for the spoken answer.

```mermaid
sequenceDiagram
  actor Person
  participant Groky
  participant xAI as xAI Realtime
  participant Bot as Grok Bot

  Person->>Groky: Hey Groky or Hey Grok Bot, or a tap
  Groky->>Groky: microWakeWord match
  Groky->>xAI: POST /v1/realtime/client_secrets with xai- key
  xAI-->>Groky: Short-lived client secret
  Groky->>xAI: Open wss://api.grok.com/v1/realtime and stream PCM
  Note over Groky,xAI: Public questions can finish here via web_search and x_search
  xAI-->>Groky: Tool call ask_grok_bot
  Groky->>Bot: POST webhook with question, request_id, callback URL
  Groky-->>Person: Optional Still checking cues at about 8 s and 22 s
  Bot->>Bot: Lookups capped at 2 to 3, inside the 60 s window
  Bot->>Groky: POST http://device.ts.net/v1/grokbot/callback
  Groky-->>Person: Speak the answer through ES8311 and NS4150B
```

The callback URL Groky sends is `http://<device>.ts.net/v1/grokbot/callback`, built from the MagicDNS name learned on the tailnet.

### OTA update and rollback

A tailnet peer pushes `groky.bin` as a raw octet-stream. `POST /ota` stages the image in PSRAM (or on the storage partition if that buffer cannot be allocated) and checks SHA-256. The inactive slot is written on `POST /ota/apply`, then Groky reboots. The new image is marked valid after 60 s of continuous Wi-Fi, HTTP, and tailnet health, and rolls back if it is not healthy within 5 minutes.

```mermaid
flowchart TD
  host["Tailnet peer on owner-computer"]
  upload["POST /ota: application/octet-stream, X-Groky-Sha256 and setup token"]
  stage["Stage in PSRAM or storage, verify SHA-256"]
  apply["POST /ota/apply: write inactive ota_0 or ota_1"]
  reboot["Reboot into the new slot"]
  check{"60 s health gate within 5 min"}
  valid["Mark valid: esp_ota_mark_app_valid_cancel_rollback"]
  rollback["Automatic rollback: prior OTA slot, or factory at 0x20000"]

  host -->|"tailnet HTTP"| upload
  upload --> stage
  stage --> apply
  apply --> reboot
  reboot --> check
  check -->|"healthy 60 s"| valid
  check -->|"crash or 5 min timeout"| rollback
```

### 32 MB flash map

`partitions.csv` on `main`. Quad SPI memory-maps with 24-bit addresses, so everything the CPU maps ends at or before `0x1000000`. The dual OTA slots are 5,568 KiB (`0x570000`) each. LittleFS uses ordinary flash reads and sits above that line.

```
0x000000                                                                      0x1000000                         0x2000000
| sys | factory 2 MiB | model 3 MiB | ota_0 5568 KiB | ota_1 5568 KiB | storage 16 MiB LittleFS          |
^ bootloader 0x2000, table 0x8000, nvs/otadata/phy/coredump                     ^ 16 MB mmap boundary
```

```mermaid
flowchart LR
  sys["boot, nvs, otadata, phy, coredump"]
  factory["factory 2 MiB"]
  model["model 3 MiB"]
  ota0["ota_0 5568 KiB"]
  ota1["ota_1 5568 KiB"]
  mmap["mmap end 0x1000000"]
  storage["storage 16 MiB"]

  sys --> factory --> model --> ota0 --> ota1 --> mmap --> storage
```

| Name | Type / subtype | Offset | Size | Role on `main` |
| --- | --- | --- | --- | --- |
| nvs | data / nvs | `0x9000` | 24 KiB (`0x6000`) | Wi-Fi credentials, AES-256-GCM key blobs, MicroLink node keys |
| otadata | data / ota | `0xf000` | 8 KiB (`0x2000`) | Active OTA slot selector and pending-verify flags |
| phy_init | data / phy | `0x11000` | 4 KiB (`0x1000`) | RF calibration |
| coredump | data / coredump | `0x12000` | 56 KiB (`0xe000`) | ELF core dumps |
| factory | app / factory | `0x20000` | 2 MiB (`0x200000`) | Recovery app if both OTA slots fail |
| model | data / spiffs | `0x220000` | 3 MiB (`0x300000`) | ESP-SR speech models (MultiNet7 English; USB flash to change) |
| ota_0 | app / ota_0 | `0x520000` | 5,568 KiB (`0x570000`) | Application slot A |
| ota_1 | app / ota_1 | `0xa90000` | 5,568 KiB (`0x570000`) | Application slot B |
| storage | data / littlefs | `0x1000000` | 16 MiB (`0x1000000`) | LittleFS above the 16 MB mmap ceiling (notes, sounds) |

This layout is live on `main`. A partition change, including a board that still has the previous 0x3F0000 OTA slots, needs one USB flash of `groky-flash.bin`. Firmware built for this table refuses `POST /ota` and `POST /ota/apply` on an old-layout board with 400 `{"error":"layout"}`.

### Key storage, USB console, and API keys

Allowlisted keys (`xai_api_key`, `grokbot_webhook_url`, `grokbot_webhook_auth`, `speak_token`) are sealed with AES-256-GCM in NVS (`main/key_setup.c`, `main/key_store.c`). `GET /v1/keys` returns set/unset status only. No HTTP route returns a plaintext value.

NVS AES-256-GCM stops casual plaintext reads from backups or logs. Without ESP32-P4 flash encryption and eFuses, a person with USB flash-read access could still extract the NVS device secret and the ciphertext.

Create a Grok API key at [https://grok.com/dashboard/api-keys](https://grok.com/dashboard/api-keys). Select Grok API. The key starts with `xai-`. A Grok Build key starts with `crsr_` and is the wrong key for realtime voice. Push keys from a tailnet machine with `PUT /v1/keys` ([docs/KEY_SETUP.md](docs/KEY_SETUP.md)).

USB console at 115200 on the UART port (`main/usb_console.c`):

| Command | What it does |
| --- | --- |
| `help` | List commands |
| `face <state\|sequence\|fullscreen [on\|off]>` | Face sequence or fullscreen eyes |
| `color <name>` | Face colour |
| `shape [name]` | Face shape, including fullscreen |
| `theme dark\|light\|black\|cream` | Face theme |
| `wake` | Simulate a wake word |
| `say <text>` | Queue a spoken line, or beep with no text |
| `beep` | Play a short sound |
| `mute` / `unmute` | Speaker mute |
| `volume [0-100]` | Speaker volume |
| `voice [name\|next]` | xAI voice |
| `wifi "<ssid>" ["<password>"]` | Join Wi-Fi |
| `keysetup token\|set <token>\|rotate\|status` | Print, set, rotate, or show set/unset keys |
| `local status \| notes on\|off \| grokbot_test \| voice_test` | Local mode |
| `timezone [<zone>\|unset]` | Saved time zone |
| `status` | State, Wi-Fi, heap, fps, latest startup timing, playback stats |
| `jitter [stall_ms] [burst_ms] [prime_ms]` | Offline playback stall/burst test against the play ring |
| `reboot` | Restart |

The bot writes `GROKY_SETUP_TOKEN` from its vault with `keysetup set <token>`. Success prints only `setup token set`. If nothing was set, first boot generates a 32-hex fallback token that `keysetup token` can print on that console only.

## Docs

| Doc | What it covers |
| --- | --- |
| [Groky setup bot template](https://x.ai/bot/ym-747gxLXVOOm_oYHiEI) | One-click import of the Groky setup bot in Grok Bot |
| [docs/GROKY_BOT_TEMPLATE.md](docs/GROKY_BOT_TEMPLATE.md) | New-owner setup: Grok Bot instructions, voice routine, OTA release updates |
| [docs/FLASHING.md](docs/FLASHING.md) | First flash from a Mac without ESP-IDF, Wi-Fi setup, OTA, recovery |
| [Set up from blank hardware](#set-up-from-blank-hardware) | Bot-driven first flash, then the manual USB fallback |
| [docs/TAILNET.md](docs/TAILNET.md) | Joining the tailnet with MicroLink (QR login), memory notes |
| [docs/KEY_SETUP.md](docs/KEY_SETUP.md) | Pushing the xAI key and Grok Bot webhook keys over the tailnet (`/v1/keys`) |
| [docs/LOCAL_MODE.md](docs/LOCAL_MODE.md) | xAI voice, the Grok Bot webhook and callback, timers, `/v1/local` |
| [docs/LOCAL_NOTES.md](docs/LOCAL_NOTES.md) | Notes, reminders, briefings, named bots |
| [docs/BOTS.md](docs/BOTS.md) | Bot picker, avatars, snapshots and `/v1/bots` |
| [docs/TIMEZONE.md](docs/TIMEZONE.md) | The saved time zone (`/v1/timezone`) |
| [docs/WAKE_WORD.md](docs/WAKE_WORD.md) | microWakeWord manifests, swapping models, partition budget, licenses |

## Hardware

- Waveshare ESP32-P4-WIFI6-Touch-LCD-4C, with Wi-Fi 6 from the onboard ESP32-C6. The 3.4C sibling uses the same radios, codecs and pins, with an 800×800 panel.
- ES8311 codec and the onboard NS4150B amplifier, enabled on GPIO53.
- Mic 1 and the ES7210 MIC3 speaker loopback through a one-mic AFE, with voice-communication high-performance echo cancellation, `VAD_MODE_0`, and WebRTC NS off. The loopback runs at 0 dB PGA so it does not clip.
- Self-trained microWakeWord models for "Hey Groky" and "Hey Grok Bot", with optional "Hey Grok". Both shipped manifests use `probability_cutoff` 0.99. See [docs/WAKE_WORD.md](docs/WAKE_WORD.md).
- Core speaker: Shutao 8 ohm 5 W kit driver on the PH2.0 header. Optional upgrade: Dayton Audio ND65-4 in the Rev 11 sealed cup.

## Features

- **Wake word "Hey Groky" or "Hey Grok Bot"** on microWakeWord (TFLite Micro), or a tap on the screen. Optional "Hey Grok" can run as a third model. MultiNet7 runs alongside for offline commands.
- **Voice straight to xAI.** The connection is direct, and the xAI session has `web_search` and `x_search` for live public questions. Groky mints a short-lived client secret from the stored `xai_api_key` and opens the realtime WebSocket itself. The session opens on a wake, a tap, a `/speak` line or a Grok Bot callback, and closes once the conversation is over.
- **Conversation.** After a reply Groky keeps listening for a short follow-up window without the wake word. "Stop" ends it.
- **Barge-in.** Speaking over a reply interrupts it. "Stop" during a reply ends it. Speech while Groky is thinking cancels the pending reply. A screen tap stops listening, thinking or speaking and returns to idle. Groky's own voice coming back through the mics does not interrupt: the reply keeps playing until an interruption is confirmed. The AFE VAD runs in `VAD_MODE_0`, so quiet desk speech still counts as speech. The voice-communication AEC cancels Groky's playback, and barge-in still needs the AEC output to stand above the speaker reference.
- **Grok Bot asks.** Questions the voice model cannot answer go to the Grok Bot webhook routine with a callback URL built from Groky's MagicDNS name. The answer comes back on `POST /v1/grokbot/callback` (tailnet only) and is spoken.
- **"Still checking."** While an answer is pending, Groky says up to two short updates (about 8 s and 22 s after the ask).
- **Progress, follow-up questions and pushes** from Grok Bot (see [Grok Bot](#grok-bot)), with quiet hours for pushes.
- **Named bots.** Voice tools for asking another bot, listing bots, the default bot and bot status go to Grok Bot with the bot name in a `bot` field.
- **Bot picker.** A swipe down from the top edge opens a ring of bot avatars. Tap one to talk to that bot with the live realtime session. That bot's avatar fills the face; Groky keeps the usual eyes. After 3 minutes with no conversation Groky comes back.
- **Timers on the device.** Voice timers and offline "set a timer for N minutes" timers draw a ring on the rim, chime when done and survive a reboot.
- **Notes, reminders and briefings** through Grok Bot, or notes kept on Groky with `notes_local`.
- **Face.** A vector face drawn on the device with 25 body shapes, a full-screen eyes-only look, and a set of colours. Face cues from Grok Bot change the look for a reply. Settings can turn on a word-free rim clock when idle (off by default). The face screen has no text outside Settings.
- **Settings on the screen.** Controls, display, audio and voice, network, status and system pages.
- **Tailnet admin.** `/show`, `/ota`, `/config` and `/version` accept the device setup token from a tailnet peer. OTA stages a tailnet URL or a direct image upload in PSRAM, then installs on `POST /ota/apply` or a tap on the screen. A new image rolls back if it does not come up healthy.

## How Groky talks to xAI and Grok Bot

1. **Keys.** Create a Grok API key at `https://grok.com/dashboard/api-keys` (the key starts with `xai-`, not a Build key). The bot holds `GROKY_SETUP_TOKEN` in its vault and writes it once over USB with `keysetup set`. From a tailnet machine, push `xai_api_key`, `grokbot_webhook_url`, `grokbot_webhook_auth` and optionally `speak_token` with `PUT /v1/keys` and that setup token ([docs/KEY_SETUP.md](docs/KEY_SETUP.md)). They are stored encrypted in NVS and never read back over HTTP.
2. **Voice.** Each connect posts `https://api.grok.com/v1/realtime/client_secrets` with the xAI key and `{"expires_after":{"seconds":300}}`, then opens `wss://api.grok.com/v1/realtime?model=<CONFIG_GROKY_VOICE_MODEL>` (default `grok-voice-latest`) with the secret. The firmware sends its own `session.update`: Kconfig instructions, voice (default `eve`), server VAD, `reasoning.effort`, PCM16 mono at 16000 Hz both ways in binary frames, the `GROKY_SAY:` rule and the tools. With no xAI key the voice client stays idle.
3. **Grok Bot.** `ask_grok_bot` posts the stored webhook URL (HTTPS, no redirects) with `Authorization: Bearer <grokbot_webhook_auth>` and an `X-Hub-Signature-256` HMAC of the body. It needs both webhook keys and a connected tailnet. The model is told the answer is pending, and the answer arrives later on the callback.

The ask body:

```json
{"request_id":"<tool call id>","text":"<question>",
 "context":{"source":"groky","device":"Groky","transcript":"<what the person last said>",
            "history":[{"role":"user","text":"..."},{"role":"assistant","text":"..."}]},
 "callback_url":"http://<device>.ts.net/v1/grokbot/callback"}
```

- `context.device` is `CONFIG_GROKY_DEVICE_NAME` (default `Groky`). `transcript` and `history` (up to the last 8 turns) are left out when empty. `"source":"groky"` is a fixed protocol value.
- The callback URL uses Groky's MagicDNS name, learned from the tailnet coordination server. If no valid name is known yet, it falls back to the tailnet IP.
- The named-bot tools (`ask_bot`, `set_default_bot`, `bot_status`) add `"bot":"<name>"` to the same body. Groky does not route between bots; Grok Bot decides which bot answers.
- A follow-up reply adds `"kind":"followup"` (and `"status":"no_reply"` when nobody answered) with the original `request_id`.

## Voice

**Tools the model gets:**

| Tool | Where it runs |
| --- | --- |
| `web_search`, `x_search` | xAI, inside the realtime session |
| `get_time` | On Groky, in the saved time zone |
| `set_volume`, `set_voice`, `list_voices` | On Groky |
| `set_timer`, `cancel_timer`, `list_timers` | On Groky |
| `ask_grok_bot` | Grok Bot webhook |
| `ask_bot`, `list_bots`, `set_default_bot`, `bot_status` | Grok Bot webhook |
| `remind_me`, `get_briefing` | Grok Bot webhook |
| `note`, `read_notes` | Grok Bot webhook, or on Groky with `notes_local` on |

A tool that cannot run (no keys, no tailnet, clock not set) gets a short spoken failure line. Nothing is retried another way. Home control is not offered. An `ask_grok_bot` that only cancels or lists timers is answered on Groky.

**Wake word.** "Hey Groky" and "Hey Grok Bot" wake Groky. microWakeWord runs `assets/wake/hey_groky.tflite` and `assets/wake/hey_grok_bot.tflite` side by side, plus optional `hey_grok`. Each model reads `probability_cutoff`, `sliding_window_size`, `tensor_arena_size`, and `wake_word` from its JSON manifest. The shipped `hey_groky` and `hey_grok_bot` cutoffs are both 0.99. They run on the AFE output (after echo cancellation) every 30 ms. A wake needs the sliding-window average of one model's scores above that model's manifest cutoff, with a shared 2 s cooldown. MultiNet7 stays loaded for the offline commands. Details, the swap procedure, and the MIT License for those models are in [docs/WAKE_WORD.md](docs/WAKE_WORD.md).

**Offline commands** (MultiNet7, handled on Groky): "stop", "stop talking", "volume up", "volume down", "mute", "unmute", "cancel the timer", "go to sleep", and "set a timer for one minute" up to "ten minutes". "Stop" only counts while Groky is speaking or in a follow-up window.

**Conversation and interruptions.** With `GROKY_CONVERSATION_MODE` on (default), Groky keeps listening for `GROKY_FOLLOWUP_WINDOW_MS` (default 8000) after a reply. Speech over a reply stops it once 192 ms of speech confirms a person, or the server hears speech while the local run is at least 128 ms. Groky's own voice in the mics does not cut the reply.

**Lines from outside.** `POST /speak {"text":"GROKY_SAY: ..."}` becomes a user text turn. The session instructions tell the model to speak only the text after `GROKY_SAY:`. PCM16 mono 16 kHz posted as `application/octet-stream` or `audio/*` plays directly.

## Grok Bot

Grok Bot's routine posts back to `POST /v1/grokbot/callback`. The callback only accepts requests that arrive over the tailnet (peer and local address both in 100.64.0.0/10, otherwise 403). It authenticates with `Authorization: Bearer <grokbot_webhook_auth>`, the stored `speak_token` in `X-Groky-Token`, or the setup token in `X-Groky-Setup-Token`.

The `kind` field, on the callback or on `/speak`, says what a line is:

| `kind` | What Groky does |
| --- | --- |
| absent (answer) | Speaks `text` as the answer. An empty `text` with a non-ok `status` speaks a short "could not answer" line. |
| `progress` | Speaks it while the answer is still pending. It never counts as the answer and does not stop the wait. At most 3 per ask; ignored when nothing is awaited. |
| `question` | Speaks the question and listens. The reply is posted to the webhook with the same `request_id` and `"kind":"followup"`, or `"status":"no_reply"` after 20 s. At most 3 per request. |
| `push` (or `"push":true`) | Queued until the conversation is over, then a chime and the line. Quiet hours (default on, 22:00 to 07:00) refuse non-urgent pushes with 409. `urgent:true` or `priority:"urgent"` passes. `ttl_s` from 30 to 3600 (default 600). |

While an answer is pending, Groky says "Still checking." about 8 s after the ask and "Almost there." about 22 s after it. An update waits for a quiet moment and is skipped if none comes within 6 s. An answer that arrives first cancels the rest.

An answer, progress line or question can carry `"cue"` (see [Face cues](#face-cues)). An answer can carry a `color` / `shape` instead.

Quiet hours are set with `PUT /v1/local` (`{"quiet_hours":true,"quiet_start":"22:00","quiet_end":"07:00"}`) and shown in `GET /v1/local` with the number of pushes waiting.

## Face and touch

The round screen shows the vector face: 25 body shapes (round, squircle, teardrop, dome, tablet, clover, cylinder, pebble, bean, egg, capsule, hex, gem, crystal, wedge, shield, arch, cloud, leaf, square, sparkle, flower, heart, house, star), a full-screen eyes-only look, and a set of colours. Swipe up or down, Settings, or the USB `shape` command cycles those looks. The thinking mood (half-lidded eyes and a glance) shows that Groky is busy. Working dots and a thinking ring are not drawn. A running timer draws a countdown arc on the rim. A ringing timer hides that arc and pulses an amber ring. The idle rim clock is twelve hour dots, an hour arc and a minute dot, with no digits. It stays hidden unless Settings has **Rim clock when idle** on (the default is off), the wall clock is synced, and Groky is idle and either untouched for 15 seconds or in night dim. The PPA path draws the face straight into the panel framebuffers only while the face is the only thing on screen. A visible rim clock, timer arc, volume arc or other rim cue switches back to LVGL, so those marks still paint, including over the full-screen eyes-only look. The face screen has no words except the selected bot name. Settings is the other place with text. Without Wi-Fi the face colour fades to gray. The backlight stays off until the first frame is flushed, blanks while an OTA image is staged or written, and turns off before a restart. A MIPI DSI underflow paints black. The backlight also dims for Auto-Dim at night, quiet hours, a `/show` idle `night` flag when Auto-Dim is on, and Do Not Disturb.

| Input | What Groky does |
| --- | --- |
| Tap | Start listening from idle. While listening, speaking, thinking or waiting on Grok Bot, a tap stops the turn and returns to idle. A tap stops a ringing timer. A tap snoozes a ringing alarm. |
| Double tap | Mic mute / Do Not Disturb: sleepy pose, dimmer backlight, kept across reboots. Works while idle, listening, speaking, thinking or waiting. If a turn is active, Groky stops it and enters Do Not Disturb. A double tap dismisses a ringing or snoozed alarm. |
| Swipe left / right | Change colour |
| Swipe down from the top edge | Open the bot picker |
| Swipe up / down | Change shape, including the full-screen eyes-only look, unless the touch started in the top 60 px. With the picker open, swipe up closes it |
| Hold the right rim about 1 s, then slide | Volume, shown as an arc on the right rim |
| One finger held still 2 s, or two fingers held 0.9 s | Open Settings. A one-finger hold dismisses a ringing or snoozed alarm instead. |

Mic mute zeros the mic samples before the AFE. The codec stays open because it shares I2S with the speaker.

### Face cues

`POST /show {"type":"cue","cue":"<name>"}`, or `"cue"` on a Grok Bot line, applies a temporary face look: the nearest face colour, and for some cues a shape, while that look is on. Names: `working`, `progress`, `done`, `success`, `happy`, `attention`, `reminder`, `question`, `warning`, `error`, `calm`. An unknown cue is 400 `{"error":"cue"}`. A cue body may omit `"v"`. If the body also has `color` or `shape`, those fields win and the named cue is ignored.

### `POST /show`

Display protocol version 1 (`"v":1`) for `timer`, `clear` and `idle`. `idle` syncs the face clock from `time` and can set `night`. Night lowers the backlight only when Auto-Dim is on. `cue` is accepted as above. Frames that would put words on the face (`card`, `dial`, `notify`, `caption`) are refused with 400 `{"error":"no_words"}`.

## HTTP

Groky's HTTP server listens on port 80 (`CONFIG_GROKY_HTTP_PORT`).

**Auth.** Admin routes (`/show`, `/ota`, `/config`, `/version`) accept `X-Groky-Token` equal to `CONFIG_GROKY_SPEAK_TOKEN` (empty in CI builds, so it never matches) or `X-Groky-Setup-Token` with the setup token, and only from a tailnet peer on Groky's tailnet address. A LAN caller is refused even with a valid token. `/speak` also takes the stored `speak_token` from the LAN or the tailnet. Tailnet routes need a tailnet peer on the tailnet address and the setup token (403, then 401). All compares are constant-time.

| Request | Auth | Result |
| --- | --- | --- |
| `GET /health` | none | `{"ok":true,"last_reset_reason":1,"uptime_s":12,"last_rollback":"","tailnet":"connecting","tailnet_attempts":1,"last_ota_error":"","ota":"idle","timing":{"trigger":"none","token_ms":0,"dns_ms":0,"tcp_ms":0,"tls_ms":0,"tls_resumed":0,"ws_ms":0,"update_ms":0,"ready_ms":0,"first_mic_ms":0,"first_play_ms":0},"playback":{"underruns":0,"ring_low_ms":0,"high_ms":0,"i2s_timeouts":0,"i2s_fails":0},"face":{"render_ms":0,"fps":0,"inv":0},"input_transport":"binary","selected_bot":"groky","last_session_error":"","wakes":[],"wakes_span_reboot":false,"last_crash":null}` |
| `GET /version` | admin | `{"version","git_sha","build_time","partition","pending_verify","last_rollback"}` |
| `POST /speak` (JSON) | admin or `speak_token` | `{"text":"GROKY_SAY: ..."}`, optional `kind`, `cue`. 202 queued |
| `POST /speak` (PCM) | admin or `speak_token` | PCM16 mono 16 kHz, played locally. 200 |
| `POST /show` | admin | Show object or cue. 202, or 400 (`no_words`, `cue`, `show`) |
| `GET /config` | admin | `{"voice":"..."}` |
| `POST /config` | admin | `{"voice":"eve"}`. A body without a valid voice is 400 `{"error":"voice"}` |
| `POST /ota` | admin | JSON `{"url":"..."}` on a tailnet host (202 `staging`), or `application/octet-stream` with `X-Groky-Sha256` (200 `staged`). Optional `auto_apply` / `X-Groky-Auto-Apply`. 400 `not_tailnet` / `sha256` / `size` / `layout` / `recv_timeout`, 409 `busy` |
| `GET /ota` | admin | Staged state: `idle`, `receiving`, `staged` (`size`, `sha256`, `store`, `version`), or `applying` |
| `POST /ota/apply` | admin | Install a staged image (200 `updating`), then restart. 400 `layout`, 409 `not_staged` / `busy` |
| `DELETE /ota` | admin | Drop a staged image. 200 `idle`, 409 `busy` |
| `POST /v1/grokbot/callback` | tailnet source; webhook Bearer, `speak_token` or setup token | Grok Bot answer, progress, question or push |
| `GET`, `PUT`/`POST /v1/keys` | tailnet | Key status booleans; set or clear keys |
| `GET`, `PUT`/`POST /v1/local` | tailnet | Status, `notes_local`, quiet hours, self tests |
| `GET`, `POST /v1/local/notes`, `DELETE /v1/local/notes/<id>` | tailnet | Notes kept on Groky |
| `GET`, `PUT`/`POST /v1/timezone` | tailnet | The saved time zone |
| `GET`, `POST /v1/bots` | tailnet | Bot list and selected id; POST replaces the list |
| `POST /v1/bots/<id>/status` | tailnet | Update one bot snapshot |
| `PUT /v1/bots/<id>/avatar` | tailnet | Upload a PNG or JPEG avatar, at most 256 KB |
| `GET /tailscale` | LAN client only | Tailnet state and, while pending, the login link |
| `POST /provision` | `X-Groky-Pop` or form `pop` | Setup SoftAP only: `{"ssid","password"}`, saved, restart |

`GET /health` keeps the existing fields and adds `"wakes_span_reboot"`, `"last_crash"`, `"selected_bot"`, `"last_session_error"`, and `"face"` (`render_ms`, `fps`, and idle `inv`). `"last_session_error"` is the last realtime server error, or a local session fault such as a dropped oversized event, and clears when the session becomes ready. `"wakes"` is still the last 20 wake and session-start events, newest first. Those events stay in retained RAM across a panic or software reset; a cold power-on may clear them. `"wakes_span_reboot"` is true when that list still includes events from before the reboot. `"last_crash"` is `null` until a panic or watchdog reset, then an object with `reset_reason`, `reset_reason_name` (`panic` for reason 4), `panic_reason`, `task`, `pc`, `backtrace` (hex addresses for `addr2line` against the matching release `groky-elf.zip` or `groky-34c-elf.zip`), `version`, `git_sha`, `uptime_s`, `boot_count`, and `epoch` (0 until SNTP). The last crash stays until a newer crash replaces it. Decode a PC with `riscv32-esp-elf-addr2line -e groky.elf -f -C 0x...` after unzipping the release asset. The partition table is unchanged: the existing 56 KiB `coredump` slot still holds the ELF core dump.

## Set up from blank hardware

A new board has empty flash. The first install is a USB write of every partition. After that, Grok Bot owns app updates over the tailnet. A partition-layout change also needs one USB flash. On a board that is already set up, [docs/FLASHING.md](docs/FLASHING.md#usb-flash-that-changes-the-partition-layout-and-keeps-nvs) shows how to back up flash and write the new layout while keeping NVS.

### Prerequisites

- Waveshare ESP32-P4-WIFI6-Touch-LCD-4C, 32 MB flash, ESP32-P4 rev 3.x. For the 3.4C, flash `groky-34c-flash.bin` instead of `groky-flash.bin`.
- USB-C cable on the **USB-C UART** port, or the ESP32-P4 USB-Serial-JTAG
  port ([docs/FLASHING.md](docs/FLASHING.md))
- A computer with Python 3
- The latest GitHub Release from this repository
- A Wi-Fi network
- A tailnet the board can join

### Bot-driven setup

Give a Grok Bot this repository and say "set up my Groky". The bot runs
commands on the computer that has the board plugged in.

```bash
tools/groky-setup.sh \
  --repo <owner>/groky-bot \
  --download \
  --token-file "$HOME/.groky/setup-token" \
  --wifi-ssid "<wifi-name>" \
  --wifi-password-file "$HOME/.groky/wifi-password"
```

The script finds the board's USB serial port. If more than one candidate
is present it lists them and stops until `--port` is given. It installs
esptool and pyserial in `~/.groky/venv` when they are missing, downloads
`groky-flash.bin` and `groky-flash.bin.sha256` from the latest release,
checks the checksum, erases flash, writes the merged image at `0x0`,
waits for the USB console, and handles the setup token through
`--token-file` with `0600` permissions. If that file already holds
`GROKY_SETUP_TOKEN` from the vault, the script writes it with
`keysetup set`. Otherwise it reads the first-boot fallback token with
`keysetup token` and stores it in the file. It does not print the token.
Wi-Fi SSID and password go over the USB `wifi` console command. The last
line is JSON with `port`, `version`, `wifi`, `ip` and `tailnet`.

A local image works with `--image groky-flash.bin --sha256-file groky-flash.bin.sha256`.

The script never burns eFuses and never turns on flash encryption or
secure boot.

Tailnet join is still interactive. Groky does not take a Tailscale auth
key. After Wi-Fi is up, approve the login QR on the screen or the link at
`http://<groky-lan-ip>/tailscale` ([docs/TAILNET.md](docs/TAILNET.md)).
The bot cannot finish that approval by itself.

### Install ESP-IDF or esptool

A published release only needs esptool:

```bash
python3 -m pip install esptool
```

To build the images yourself, install ESP-IDF v5.5.6 and follow [Build and flash](#build-and-flash).

### First USB flash

Download the latest release files:

```bash
gh release download --repo <owner>/groky-bot \
  --pattern groky-flash.bin \
  --pattern groky-flash.bin.sha256 \
  --pattern flash_args \
  --pattern flash-manifest.json \
  --pattern bootloader.bin \
  --pattern partition-table.bin \
  --pattern ota_data_initial.bin \
  --pattern factory.bin \
  --pattern groky.bin \
  --pattern srmodels.bin \
  --pattern storage.bin
```

The merged image is one file written at `0x0`. Byte 0 of `groky-flash.bin` is flash address 0. The bootloader itself lives at `0x2000`.

| File | Offset | Partition |
| --- | --- | --- |
| `bootloader.bin` | `0x2000` | second-stage bootloader |
| `partition-table.bin` | `0x8000` | partition table |
| `ota_data_initial.bin` | `0xf000` | otadata, selects `ota_0` |
| `factory.bin` | `0x20000` | factory recovery app |
| `srmodels.bin` | `0x220000` | model |
| `groky.bin` | `0x520000` | app in `ota_0` |
| `storage.bin` | `0x1000000` | storage (LittleFS) |

`nvs` at `0x9000`, `phy_init` at `0x11000` and `coredump` at `0x12000` stay empty on a blank board. `ota_1` at `0xa90000` stays empty until the first OTA.

One command writes the merged image:

```bash
python3 -m esptool --chip esp32p4 -p PORT -b 460800 \
  write_flash --flash_mode dio --flash_freq 80m --flash_size 32MB \
  0x0 groky-flash.bin
```

The same layout from the separate files, from the directory that holds `flash_args`:

```bash
python3 -m esptool --chip esp32p4 -p PORT -b 460800 \
  write_flash @flash_args
```

Replace `PORT` with the UART serial device. `flash-manifest.json` lists the same offsets, chip and flash settings.

### First boot

After the write, reset the board. The face appears. With no Wi-Fi credentials, Groky opens an open SoftAP named `Groky-` plus the last three MAC bytes.

### Wi-Fi setup

Join that SoftAP and provision:

```bash
curl -X POST http://192.168.4.1/provision \
  -H 'Content-Type: application/json' \
  -H 'X-Groky-Pop: groky' \
  -d '{"ssid":"<wifi-name>","password":"<wifi-password>"}'
```

Groky saves the credentials, restarts and joins the network.

The same join is available on the glass. Hold the screen to open Settings, then Network. The top of that page shows the current connection: the network name, signal bars, and IP address, or Not connected. The list shows up to 15 networks, strongest first, and marks the network already in use. Hidden names are omitted. Tap a network, type the password on the on-screen keyboard, then Join. An open network skips the password. The screen reports connecting, connected, wrong password, or a failed join. Scan again refreshes the list.

Limits of the on-screen path:

- Scan runs only in station or station-plus-setup-AP mode. A scan started while the station is still connecting waits, drops that connect attempt, then scans. A device that is already on a network stays associated and scans in the background.
- The ESP32-C6 hosted radio scan is asynchronous and can take several seconds. A scan that never finishes is treated as a failure after 20 s.
- After a successful on-screen join the setup SoftAP goes away. Saved credentials stay in NVS across reboot. Forget saved network removes only those Wi-Fi keys. A full NVS erase is the factory reset, not a join.
- The phone setup page at the SoftAP address remains available while setup is open.

### Setup token over USB

The bot generates `GROKY_SETUP_TOKEN`, holds it in its vault, and writes
it once on the serial console at 115200:

```
keysetup set <token>
```

The token is 32 to 128 printable ASCII characters with no spaces. Success prints only `setup token set`. The same vault token is then used for `PUT /v1/keys` and OTA from a tailnet peer ([docs/KEY_SETUP.md](docs/KEY_SETUP.md)). If nothing was set, first boot still generates a 32-character fallback token.

### Join the tailnet

Once Groky has Wi-Fi it shows a Tailscale login QR on the screen. The same link is at `http://<groky-lan-ip>/tailscale`. Approve the device once ([docs/TAILNET.md](docs/TAILNET.md)). Note Groky's MagicDNS name or `100.x.y.z` address.

Push the xAI and webhook keys from a tailnet machine, then set the time zone ([docs/TIMEZONE.md](docs/TIMEZONE.md)).

### Hand updates to the bot

Leave USB after this first flash. Ongoing app updates use the bot OTA flow in [OTA](#ota): check the latest release `manifest.json`, compare `GET /version`, download `groky.bin`, `POST /ota` with the setup token and `X-Groky-Sha256`, then `POST /ota/apply`. A partition, bootloader or model change still needs another USB flash of `groky-flash.bin`.

New owners can import the [Groky setup bot template](https://x.ai/bot/ym-747gxLXVOOm_oYHiEI) in one click and let it run the setup, or follow the checklist in [docs/GROKY_BOT_TEMPLATE.md](docs/GROKY_BOT_TEMPLATE.md). Flash and first-boot steps are in [Set up from blank hardware](#set-up-from-blank-hardware) and [docs/FLASHING.md](docs/FLASHING.md).

## Build and flash

The GitHub Actions workflow [`.github/workflows/build.yml`](.github/workflows/build.yml) uses the `espressif/idf:v5.5.6` image on `ubuntu-latest`. It runs on pushes to `main`, pull requests and manual dispatch. It runs the host tests, builds the 4C firmware and the 3.4C firmware, and uploads the artifacts `groky-esp32p4` and `groky-esp32p4-34c`, each including a merged flash image written at offset `0x0`. Pull request builds stop at those artifacts. After a push to `main` passes, the same workflow publishes a GitHub Release tagged `v<YYYYMMDD>-<shortsha>` from the commit date (UTC) and the 7-character git sha, marked latest, with `groky.bin`, `groky.bin.sha256` and `manifest.json` (`version`, `git_sha`, `sha256`, `size`, `url`) for 4C OTA, plus `groky-flash.bin`, the separate bootloader, partition table, otadata, factory, model and storage bins, `flash_args` and `flash-manifest.json` for a blank 4C USB flash. The 3.4C files use the `-34c` suffix: `groky-34c.bin`, `groky-34c-flash.bin`, `flash_args-34c` and `flash-manifest-34c.json`. `manifest.json` also carries `board_34c` with the 3.4C OTA hash, size and URL. The firmware embeds that same version and git sha. One binary cannot drive both panels: the JD9365 init tables differ.

```bash
# from an exported ESP-IDF v5.5.6 tree, 4C (default)
idf.py set-target esp32p4
idf.py build
cd factory && idf.py set-target esp32p4 && idf.py build && cd ..
python3 tools/pack_usb_image.py
```

3.4C:

```bash
idf.py -B build-34c -D SDKCONFIG=sdkconfig.34c \
  -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.34c" set-target esp32p4
idf.py -B build-34c -D SDKCONFIG=sdkconfig.34c \
  -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.34c" build
cd factory && idf.py -B build-34c -D SDKCONFIG=sdkconfig.34c \
  -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.34c" set-target esp32p4 && \
  idf.py -B build-34c -D SDKCONFIG=sdkconfig.34c \
  -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.34c" build && cd ..
python3 tools/pack_usb_image.py --build build-34c --factory factory/build-34c/groky_factory.bin
```

Docker, same image as CI:

```bash
docker run --rm -v "$PWD":/project -w /project --entrypoint "" \
  espressif/idf:v5.5.6 \
  bash -c '. /opt/esp/idf/export.sh && idf.py set-target esp32p4 && idf.py build'
```

Local secrets are Kconfig strings and are not in `sdkconfig.defaults`. Set them in `idf.py menuconfig` (Groky menu) or in `sdkconfig.defaults.local` (gitignored), and do not commit `sdkconfig`:

- Wi-Fi SSID / password (optional; otherwise the setup SoftAP)
- Compiled secret for POST /speak, /ota, /config and /show: the admin token
- SoftAP proof of possession (default `groky`)

```bash
export SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.local"
idf.py set-target esp32p4
```

Sounds live in LittleFS and fall back to copies built into the app. Regenerate them with `python3 tools/build_storage.py`.

The trained `hey_groky` and `hey_grok_bot` pairs are in `assets/wake/`. Both shipped manifests use `probability_cutoff` 0.99. An optional `hey_grok` pair can be added later. Host tests still run if those files are absent. `idf.py build` stops if a required pair is missing or a manifest does not match its `.tflite`. See [docs/WAKE_WORD.md](docs/WAKE_WORD.md).

### OTA

A Grok Bot whose computer is a tailnet peer can own updates. Once a day, or when asked, it checks the latest GitHub Release, compares `manifest.json` to `GET /version`, and if the version or git sha differs it downloads `groky.bin` for a 4C, or `groky-34c.bin` for a 3.4C, and pushes that file straight to Groky. No separate file server is needed. The two panels need different JD9365 init tables, so a 4C image must not be sent to a 3.4C.

1. Read the latest release (`gh release view --json tagName` or the GitHub API) and download `manifest.json`.
2. `GET /version` with the setup token. The JSON has `version`, `git_sha`, `build_time`, `partition`, `pending_verify` and `last_rollback`.
3. If `version` and `git_sha` already match the manifest, stop.
4. Download `groky.bin` from the manifest `url`. Check that the byte count equals `size` and that SHA-256 equals `sha256`.
5. `POST /ota` with `Content-Type: application/octet-stream`, `X-Groky-Setup-Token`, `X-Groky-Sha256` set to the manifest hash, and the bin as the body. Groky stages the image and answers `{"status":"staged",...}`.
6. `POST /ota/apply` to install, or tap Install on the screen. Unattended updates can send `X-Groky-Auto-Apply: true` on the upload.
7. Poll `GET /version` and `GET /health` until `/health` has `"ok":true`, `/version` shows the new `version` and `git_sha`, and `pending_verify` is false.

```bash
curl -sS http://<device>.ts.net/version \
  -H "X-Groky-Setup-Token: $SETUP_TOKEN"
curl -sS -X POST http://<device>.ts.net/ota \
  -H "X-Groky-Setup-Token: $SETUP_TOKEN" \
  -H "X-Groky-Sha256: $SHA256" \
  -H "Content-Type: application/octet-stream" \
  --data-binary @groky.bin
curl -sS -X POST http://<device>.ts.net/ota/apply \
  -H "X-Groky-Setup-Token: $SETUP_TOKEN"
```

Direct upload reads the body into a PSRAM buffer and does not write the OTA slot during the transfer. If that buffer cannot be allocated, the image is staged on the storage partition. The `X-Groky-Sha256` header is required and must match the staged image; a mismatch is 400 `{"error":"sha256"}` and Groky stays on the current image. An image larger than the 0x570000 slot is 400 `{"error":"size"}`. A device whose OTA slot is still the previous 0x3F0000 layout returns 400 `{"error":"layout"}` and needs one USB flash of `groky-flash.bin`. A second receive or install while one runs is 409 `{"error":"busy"}`. Success is 200 `{"status":"staged","size":...,"sha256":"...","store":"psram"}`. The screen then shows Update ready with Install and Later. `GET /ota` reports the staged size, hash, store and version. `POST /ota/apply` writes the inactive slot, answers 200 `{"status":"updating"}`, closes the connection and restarts. The screen blanks while the image is staged or written, and the backlight turns off before the restart. `GET /health` reports `ota` and `last_ota_error`.

`POST /ota {"url":"..."}` stages the app by fetching a URL. The host must be a tailnet address or a tailnet name that resolves through the tailnet peer list; anything else is 400 `{"error":"not_tailnet"}`. Plain `http` is allowed because the tailnet carries it encrypted, and redirects are off. Send `groky.bin`, not the merged USB image. `"auto_apply": true` in that JSON, or `X-Groky-Auto-Apply: true` on an upload, installs after staging without a tap. The new image is marked valid after 60 s of Wi-Fi, HTTP and the tailnet up, and rolls back if it is not healthy within 5 minutes. A face rim arc shows receive and install progress. `/health` and `/version` come up as soon as Wi-Fi and the HTTP server are up, before the clock sync wait.

If both OTA slots fail, the bootloader starts the factory recovery app. It draws a repair face, opens the setup SoftAP and, once it is on Wi-Fi, accepts `POST /ota` with an `https` URL and the proof of possession in `X-Groky-Pop`. Partition layout, USB flash, and recovery details are in [docs/FLASHING.md](docs/FLASHING.md).

Silicon defaults match the Waveshare examples: ESP32-P4 **rev 3.x** and PSRAM at 250 MHz. A pre-v3 chip needs `CONFIG_ESP32P4_SELECTS_REV_LESS_V3`, 200 MHz PSRAM and a rebuild.

## Firmware tasks

`app_main` starts one FreeRTOS task per subsystem. They talk through a small queue (`event_bus`) that a state machine turns into the face state.

| Task | Role |
| --- | --- |
| `ui` | Waveshare BSP display, LVGL 9 face, rim, Settings |
| `audio` | ES8311 playback, ES7210 capture, ESP-SR AFE feed |
| `wake` | microWakeWord, MultiNet commands, VAD, uplink audio |
| `state` | Face state and when the voice uplink is open |
| `voice` | xAI client secret, realtime WebSocket, tools, Grok Bot turns |
| `wifi` | STA from NVS or Kconfig, otherwise the setup SoftAP |
| `tailnet` | MicroLink: tailnet IP, MagicDNS name, peer lookups |
| `httpd` | The routes in [HTTP](#http) |

```
mics -> ES7210 -> I2S -> AFE (AEC, VAD) -> microWakeWord / MultiNet -> xAI realtime WebSocket
                                                                         -> face
speaker <- NS4150B <- ES8311 <- playback ring <- realtime audio, /speak PCM, earcons
```

TLS uses the ESP-IDF certificate bundle and the default hostname check. SNTP sets the clock before the voice task starts, since the xAI handshake checks certificate dates.

## Pinned components

| Component | Version | Why |
| --- | --- | --- |
| `waveshare/esp32_p4_wifi6_touch_lcd_xc` | 3.0.1 | BSP used by the official XC examples |
| `espressif/esp_codec_dev` | 1.5.11 | Newest release inside the BSP's `~1.5` range |
| `espressif/esp-sr` | 2.6.2 | AFE and MultiNet7 English on ESP32-P4 |
| `espressif/esp-tflite-micro` | 1.4.4 | TFLite Micro with esp-nn kernels for microWakeWord |
| `esphome/esp-micro-speech-features` | 1.2.3 | The micro_frontend microWakeWord models are trained on |
| `espressif/esp_wifi_remote` | 0.14.* | IDF 5.5 hosted Wi-Fi, same range as Waveshare example 04 |
| `espressif/esp_hosted` | 1.4.* | ESP32-C6 coprocessor for IDF 5.5 |
| `espressif/esp_websocket_client` | 1.8.0 | Not part of the IDF tree in v5.5 |
| `lvgl/lvgl` | ^9.2.0 | The BSP display API uses the LVGL 9 `lv_display_t` name |
| `joltwallet/littlefs` | 1.16.1 | The `storage` partition |
| MicroLink | v2.3.0 (vendored) | Tailscale client in `components/microlink`, stacks and queues in PSRAM |

Display type is `CONFIG_BSP_LCD_TYPE_720_720_4_INCH` in `sdkconfig.defaults`. The 3.4C overlay `sdkconfig.defaults.34c` sets `CONFIG_BSP_LCD_TYPE_800_800_3_4_INCH`. The BSP's own default is the 3.4-inch 800×800 panel. Layout is authored in 720 design pixels and scaled to the selected panel. `GROKY_DISPLAY_ROTATE_180` (default off) flips the panel and touch for an enclosure that mounts the board upside down.

## Pin map

From BSP 3.0.1 and Waveshare's [ESP32-P4-WIFI6-Touch-LCD-XC schematic](https://files.waveshare.com/wiki/ESP32-P4-WIFI6-Touch-LCD-XC/ESP32-P4-WIFI6-Touch-LCD-XC-Schematic.pdf) (SHA-256 `7a12998f1e641c49ab5e38f4765bdaf76aad2269e908e87ccffd572316647d68`).

| Function | GPIO | Notes |
| --- | --- | --- |
| I2C SDA / SCL | 7 / 8 | Touch, ES8311, ES7210 |
| I2S DOUT (ES8311 DSDIN) | 9 | Playback |
| I2S WS / LRCK | 10 | Shared |
| I2S DIN (ES7210 data) | 11 | Capture |
| I2S BCLK | 12 | Shared |
| I2S MCLK | 13 | Shared |
| Amp enable (NS4150B CTRL) | 53 | Active high. About 2 W into the PH2.0 speaker header |
| LCD reset | 27 | |
| LCD backlight PWM | 26 | BSP LEDC, inverted |
| Touch reset | 23 | The BSP leaves it unconnected so the GT9271 address strap is untouched |
| Touch interrupt | none | `TP_INT` only reaches test point TP2; the BSP polls |
| microSD D0–D3, CLK, CMD | 39–42, 43, 44 | Not mounted by this firmware |
| ESP32-C6 | 6, 14–19 | Do not reuse |

ES7210 is at 7-bit address `0x40` (`ES7210_CODEC_DEFAULT_ADDR`, `0x80` in 8-bit form) with MIC1 and MIC2 enabled. I2S runs at 16 kHz, 16-bit, stereo Philips on `CONFIG_BSP_I2S_NUM`.

The self-trained microWakeWord models for "Hey Groky" and "Hey Grok Bot" are in `assets/wake/`. They are released under the repository's MIT License. Details and hashes are in [docs/WAKE_WORD.md](docs/WAKE_WORD.md).

## Not confirmed yet

- The AEC reference is ES7210 MIC3, the schematic's analog echo path, on TDM slot 1 (`CONFIG_GROKY_AFE_REF_SLOT=1`). It is silent with the speaker quiet and tracks playback unclipped at 0 dB PGA. MIC4 is not used. Setting the slot to -1 goes back to a digital copy of the samples written to the ES8311, delayed 96 ms to match the 120 ms I2S TX DMA queue.
- Kit speaker plug pitch: many 8 ohm 5 W double-cavity speakers ship with a 2.5 mm plug while the Waveshare header is PH2.0. Check fit or re-terminate before assembly.
- Poyiccot jack body: 17.0 mm screw spacing and 3.2 mm hole diameter are the enclosure targets. Flange size, nose protrusion, and captive M3 ear threads still need a caliper check on the first print.
- Mic pad positions and USB-C plug overmold clearance should be test-checked on the first print.
