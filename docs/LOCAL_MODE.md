# Local mode: Groky on its own and over the tailnet

Groky runs on its own and over the tailnet. Every part below is the only
path for what it does, whatever the saved switches say, and a freshly
flashed Groky works the same way.

| Part | What it does | Switch | Needs |
| --- | --- | --- | --- |
| 1 | Answers reach `POST /speak` over the tailnet | none | `speak_token` or the setup token |
| 2 | `ask_grok_bot`, the named-bot tools, reminders, briefings and (with `notes_local` off) notes post straight to the Grok Bot webhook | none | `grokbot_webhook_url`, `grokbot_webhook_auth`, tailnet connected |
| 3 | The voice session goes straight to xAI | none | `xai_api_key` |
| 4 | Voice timers run on Groky | none | the wall clock (SNTP) |
| notes | `note` and `read_notes` are answered on Groky ([LOCAL_NOTES.md](LOCAL_NOTES.md)) instead of by Grok Bot | `notes_local` (default off) | the `storage` LittleFS partition |

Keys are pushed with `PUT /v1/keys` ([KEY_SETUP.md](KEY_SETUP.md)).

**The switches.** Grok Bot asks, the xAI voice session, and timers on Groky
are the only paths. Only `notes_local` chooses something: notes
on Groky (on) or notes kept by Grok Bot (off, the default). When a part cannot run (no key, no tailnet, clock not set), the
call fails with a short spoken line; nothing is retried anywhere else.

## Pieces

| File | What it does |
| --- | --- |
| `main/local_mode.c/.h` | Pure rules with no ESP-IDF code: who may call `/speak` and the callback, the routes, the `/v1/local` parser and status JSON, the webhook body, the ask ack, the callback line, the xAI URL. Tested on the host by `tests/test_local_mode.c`. |
| `main/local_mode_esp.c/.h` | The `notes_local` setting in NVS, the direct webhook post (HTTPS, HMAC), the xAI client secret, the test worker, and the local timers. |
| `main/local_bots.c/.h` | Pure rules for the tools sent to Grok Bot: which tool calls are bot, note, reminder or briefing calls, the question text, the `"bot"` field, the session tools. Tested by `tests/test_local_bots.c`. |
| `main/local_timers.c/.h` | Pure timer rules: `set_timer` argument checks, ids, the answers and face frames, the table of ids handed out. Tested by `tests/test_local_timers.c`. |
| `components/microlink/src/ml_dns_name.c` | Checks and normalises Groky's own MagicDNS name (the self node's `Node.Name`). Tested by `tests/test_ml_dns_name.c`. |
| `main/tailnet.c` | Copies the tailnet IP and MagicDNS name into `tailnet_snapshot_t` (PSRAM) for local mode. |
| `main/speak_server.c` | `/speak` auth, `POST /v1/grokbot/callback`, `GET/PUT/POST /v1/local`, `/v1/bots`. |
| `main/voice_client.c` | Direct ask, direct xAI token and socket, local `get_time`, and the voice self test. |
| `main/key_store.c` | `key_store_value_eq()`: a constant-time compare against a stored secret. |
| `main/usb_console.c` | The `local` command. |

## Part 1: answers over the tailnet
### `POST /speak` auth

The request is accepted
when **any** of these is true. The checks run in this order and stop at the
first match:

1. `X-Groky-Token` equals the compiled `CONFIG_GROKY_SPEAK_TOKEN`. It is
   empty in this build, so it never matches.
2. `X-Groky-Token` equals the stored `speak_token` key. This works from the
   LAN or the tailnet.
3. `X-Groky-Setup-Token` equals the device setup token, **and** the request
   came over the tailnet. The peer and the local address must both be in
   100.64.0.0/10. This is the same source check as `/v1/keys`, so a LAN
   client sending the setup token gets 401.

Otherwise the answer is `401 {"error":"unauthorized"}`. All compares are
constant-time. The stored token is compared by SHA-256 digest. Its digest
is computed once, on an internal stack, and dropped whenever a key is
written. On success through 2 or 3, the log shows which path was used, for
example `POST /speak accepted (stored speak token)`. Tokens and text are
never logged.

`/ota`, `/config`, `/show` and `/version` take the compiled token, or the
setup token from a tailnet peer on the tailnet address (a LAN client
sending the setup token gets 401). URL-mode `/ota` only fetches from a
tailnet address or tailnet name. Direct `/ota` upload takes the image
body and `X-Groky-Sha256`, stages it, and waits for `POST /ota/apply`
unless `X-Groky-Auto-Apply` is true. `GET /ota` reports the staged state.

```sh
# from a tailnet machine, with the setup token
curl -sS -X POST "http://$GROKY/speak" -H "X-Groky-Setup-Token: $SETUP_TOKEN" \
  -H 'Content-Type: application/json' --data '{"text":"GROKY_SAY: Hello from the tailnet."}'
# from anywhere that can reach Groky, with the stored speak_token
curl -sS -X POST "http://$GROKY/speak" -H "X-Groky-Token: $SPEAK_TOKEN" \
  -H 'Content-Type: application/json' --data '{"text":"GROKY_SAY: Hello."}'
```

### `GET /v1/local` and `PUT /v1/local`

This endpoint is tailnet-only and needs the setup token. It uses the
`/v1/keys` checks in the same order: 403 when the request is not from a
tailnet client on the tailnet address, 503 when the key store is off, and
401 for a wrong or missing `X-Groky-Setup-Token`. `POST` works the same as
`PUT`.

`GET` returns status only and never a secret value:

```json
{"notes_local":false,
 "grokbot_route":"direct","grokbot_why":"ok",
 "voice_route":"direct","voice_why":"ok",
 "tailnet_ip":"100.x.y.z","tailnet_name":"groky.example-tailnet.ts.net",
 "compiled_speak_token":false,
 "keys":{"xai_api_key":true,"grokbot_webhook_url":true,
         "grokbot_webhook_auth":true,"speak_token":true},
 "grokbot_test_status":0,
 "voice_test":{"state":"idle","deltas":0,"bytes":0}}
```

- `*_route` is `direct` when that path can run right now, or `none` when it
  cannot (the call then fails with a short line).
- `*_why` says why a route is `none`: `no_webhook_url`, `no_webhook_auth`,
  `no_tailnet`, `no_xai_key`; otherwise `ok`.
- `tailnet_name` is Groky's own MagicDNS name, learned from the
  coordination server (see "Callback URL" below). It is `""` while the
  tailnet is not connected or no valid name has arrived. It is a hostname,
  not a secret.
- `grokbot_test_status` is the HTTP status of the last test post: `0` means
  none yet, `-1` means a transport error.
- `voice_test.state` is `idle`, `running`, `pass` or `fail`.

`PUT` body: every field is optional, but at least one is needed. Unknown
names, wrong types and duplicates refuse the whole request.

```json
{"notes_local": true, "action": "grokbot_test"}
```

| Field | Type | Effect |
| --- | --- | --- |
| `notes_local` | bool | Notes on Groky on or off ([LOCAL_NOTES.md](LOCAL_NOTES.md)). Stored in NVS. |
| `action` | `"grokbot_test"` or `"voice_test"` | Run one test (below). |

| Code | Body | Meaning |
| --- | --- | --- |
| 200 | the status object | saved, or the test was started |
| 400 | `{"error":"size"\|"body"\|"json"\|"name"\|"value"\|"duplicate"\|"empty"}` | bad request (max 512 bytes) |
| 401 / 403 / 503 | as for `/v1/keys` | auth or key store |
| 409 | `{"error":"not_ready"}` | a test was asked for but its keys or the tailnet are missing, or a voice test is already running |
| 500 | `{"error":"store"}` | NVS write failed |

The setting lives in NVS namespace `groky_local` (`notes_local`, one byte,
plain and not secret). It is written only when a request names it. It
survives reboots and OTA. Erasing NVS or a factory reset sets it back to
off. Other keys in that namespace (`gb_direct`, `voice_direct`,
`timers_local`, `settings_local`) are not read and are left in place.

USB console (physical access), with the same effect:

```
groky> local status
groky> local notes on|off
groky> local grokbot_test
groky> local voice_test
```

## Part 2: Groky asks Grok Bot directly

When both `grokbot_webhook_url` and `grokbot_webhook_auth` are stored
**and** the tailnet is connected, the `ask_grok_bot` tool posts straight to
the stored webhook URL. Groky speaks a short first-person acknowledgement
that names the topic when it can, such as "Checking on your latest pull
request.", or "Checking on that." when it cannot, and posts the webhook at
the same time without waiting for that line to finish. If the post fails
(transport error or a non-2xx status) or the route is not ready (keys or
tailnet missing), the model hears
"I could not get that just now. Say that briefly.", and the log says why.
The named-bot tools (`ask_bot`, `list_bots`, `set_default_bot`,
`bot_status`), `remind_me`, `get_briefing` and, while `notes_local` is off,
`note` and `read_notes` become questions to the same webhook (named bots
with the bot name in `"bot"`), and a failed post ends in "That did not
work" (`main/local_bots.c`, see
[LOCAL_NOTES.md](LOCAL_NOTES.md#4-named-bots-straight-to-grok-bot) and
[section 5](LOCAL_NOTES.md#5-notes-reminders-and-briefings-in-grok-bot)).

### What Groky sends

```
POST <grokbot_webhook_url>            (https only, certificate bundle, no redirects)
Content-Type: application/json
Authorization: Bearer <grokbot_webhook_auth>
X-Hub-Signature-256: sha256=<hex HMAC-SHA256(grokbot_webhook_auth, body)>

{"request_id":"<tool call id>","text":"<the question>",
 "context":{"source":"groky","device":"Groky","transcript":"<last thing said>",
            "history":[{"role":"user","text":"..."},{"role":"assistant","text":"..."}]},
 "callback_url":"http://groky.example-tailnet.ts.net/v1/grokbot/callback"}
```

`"source":"groky"` is a fixed protocol value that Grok Bot routines expect.
`device` is `CONFIG_GROKY_DEVICE_NAME`; `transcript` and `history` (up to
8 turns) are left out when empty. A reply to a Grok Bot follow-up question
adds `"kind":"followup"` (and `"status":"no_reply"` when nobody answered)
with the original `request_id`.

### Callback URL

The Grok Bot answering routine only calls back to tailnet DNS names
(`*.ts.net`) or `localhost`. A raw `100.x.y.z` callback
is accepted as a request, but no answer is ever posted back. So Groky
names itself by its **MagicDNS name**:

- MicroLink reads the self node's `Node.Name` (for example
  `groky.example-tailnet.ts.net.`) from the registration answer, from each
  MapResponse, and from long-poll updates that carry `Node`. It drops the
  trailing dot, lowercases it, and keeps it only if it is a plain DNS name:
  LDH labels of 1 to 63 characters, at least one dot, 253 characters at
  most, the last label not all digits, and so no scheme, port, path or IP
  literal. A message without `Name` keeps the name already known. An
  invalid one is ignored, with a warning. The name is written by the coord
  task under a lock and read with `microlink_get_self_dns_name()`.
  `DNSConfig` is not used. `Node.Name` is always sent by the Tailscale
  control plane, so nothing is guessed from search domains.
- `main/tailnet.c` copies it into `tailnet_snapshot_t.dns_name` while the
  tailnet is connected. It logs `tailnet: tailnet name <name>` once when it
  is learned or changes.
- The callback URL is `http://<name>/v1/grokbot/callback`, with `:<port>`
  only when `CONFIG_GROKY_HTTP_PORT` is not 80. If no valid name is known,
  Groky falls back to `http://<tailnet ip>/v1/grokbot/callback`. The log
  says which one was used
  (`grokbot direct: callback by tailnet name`). The rule is
  `local_mode_callback_url_for()` in `main/local_mode.c`, host-tested.
- The name is shown as `tailnet_name` in `GET /v1/local` and `local status`.

The direct route still needs the tailnet to be connected, as the callback
comes in over the tailnet.

The webhook may check the secret as a Bearer token or as an HMAC
signature, depending on its mode. Groky sends **both**, so the webhook can
check whichever one it uses. `ask_grok_bot` sends no `"bot"` field; the
named-bot tools add `"bot":"<name as passed>"` as the last member.

The voice model gets this result:
`{"request_id":..,"status":"pending","function_call_output":"The question is in. ..."}`.
`voice_turn_ask_accepted()` sees `pending`, so no extra spoken reply is
asked for. The answer is spoken later, when the callback arrives, with the
usual "awaiting answer" handling.

### `POST /v1/grokbot/callback`

The Grok Bot routine posts its answer here:

```
POST http://groky.example-tailnet.ts.net/v1/grokbot/callback
Content-Type: application/json
Authorization: Bearer <the same secret as grokbot_webhook_auth>

{"request_id":"<the request_id it was given>","text":"<the answer>","status":"ok"}
```

- **Source:** tailnet only. The peer and the local address must both be in
  100.64.0.0/10, otherwise 403. That is where `callback_url` points.
- **Auth:** any one of these, otherwise 401:
  - `Authorization: Bearer <grokbot_webhook_auth>`. **This is what the
    Grok Bot routine should send**: the same shared secret it already uses
    to check Groky's request.
  - `X-Groky-Token: <speak_token>`
  - `X-Groky-Setup-Token: <setup token>`
- **Body** (max 4096 bytes): `text` is spoken verbatim as a `GROKY_SAY:`
  line. The prefix is added if it is
  missing. An empty `text` with a `status` other than `ok` or `done` speaks
  a short "could not answer" line. An empty `text` with `ok` gets
  `400 {"error":"text"}`. An optional `bot` colour or shape is applied to
  the face.
- **Answer:** `202 {"status":"queued"}`, or `503 {"error":"voice_offline"}`.
- The log shows the auth path used and the answer length. It never shows
  the text or a secret.

### Test without speaking

`PUT /v1/local {"action":"grokbot_test"}` or `local grokbot_test` sends one
direct post with the text "Groky direct webhook test. No answer is needed."
and a `request_id` of `groky-test-<ms>`. It needs both keys and the
tailnet.
Only the status code is logged (`grokbot test post: status 202`), and it is
shown as `grokbot_test_status`. If the routine does call back, Groky
speaks its reply, which also tests the callback.

## Part 3: direct xAI voice

With `xai_api_key` stored, each voice connect:

1. **Token:** `POST https://api.grok.com/v1/realtime/client_secrets` with
   `Authorization: Bearer <xai_api_key>` and
   `{"expires_after":{"seconds":300}}`. The secret is read from `value`, or
   from `client_secret.value`. `api.grok.com` is the xAI API host this
   firmware uses for the realtime socket.
2. **Socket:** `wss://api.grok.com/v1/realtime?model=<CONFIG_GROKY_VOICE_MODEL>`
   (default `grok-voice-latest`), with `Authorization: Bearer <client secret>`.
3. **Session:** the firmware's built-in `session.update`
   (`build_session_update`: Kconfig instructions plus the Grok Bot
   contract, voice, server VAD, PCM, and the tools `ask_grok_bot`,
   `get_time`, `set_volume`, `set_voice`, `list_voices`, `set_timer`,
   `cancel_timer`, `list_timers`), then `tune_session_json`.
   `note`, `read_notes`, `ask_bot`, `list_bots`,
   `set_default_bot`, `bot_status`, `remind_me` and `get_briefing` are
   always added, with their rule sentences ([LOCAL_NOTES.md](LOCAL_NOTES.md)).
4. **Tools during the turn:** `get_time` is answered locally from the SNTP
   clock. `ask_grok_bot`, the named-bot tools, notes, reminders and
   briefings follow part 2. Timers follow part 4. Home control is not
   offered (see [Home control](#home-control)).

**When it fails:** a token that fails, no `xai_api_key`, or a socket that
does not start or connect within the connect budget fails the attempt like
any failed connect on wake: held mic audio and queued lines are dropped,
and a turn waiting on it hears the built-in offline line ("I can't reach
the internet right now"). The next wake, tap or `/speak` tries again. With
no key stored, the log says `voice: no xAI key stored (key setup); voice
client idle` once, and the client waits quietly (30 s between checks) until
a key arrives. A socket that connects but never sends `session.updated`
follows the normal ready timeout and reconnects.

### Logs (no secrets)

```
local: xai token: status 200 in 412 ms (dma largest 30720 -> 29696)
voice: xAI token ok, dma largest 29696
voice: xAI websocket endpoint (wss)
voice: connect ok in 640 ms, dma largest min 22528 (floor 16384)
```

### Self test

`PUT /v1/local {"action":"voice_test"}` or `local voice_test` opens a fresh
direct session. If a socket is up, it is reconnected so that every step is
seen. It needs `xai_api_key`. The test sends one text turn and logs each
step:

```
voice: voice test: start (direct xAI session, one text turn)
local: xai token: status 200 ...
voice: voice test: websocket connected (TLS ok) after N ms
voice: connect ok in N ms, dma largest min N (floor 16384)
voice: voice test: session.updated after N ms
voice: voice test: sending a text turn
voice: voice test: response.done completed, N audio deltas, N bytes
voice: voice test: playback complete
voice: voice test: PASS (audio played) after N ms, N audio deltas, N bytes
```

It fails on a token error, a connect failure, its session closing before it finishes
(failed at once, with the close reason), no audio, or 45 s with no result.
While it runs, the connect-on-wake idle close holds the session open. After
a pass or a fail, the normal idle grace applies again.
`GET /v1/local` shows `voice_test.state`, `deltas` and `bytes`.

## Part 4: voice timers on Groky

The voice tools `set_timer`, `cancel_timer` and `list_timers` are answered
on Groky.

**`set_timer {"label","seconds"}`**, on the tool worker
(`local_mode_timer_set`):

1. The checks: `seconds` from 1 to 86400, and a label that is not blank. A
   bad call gets `400 {"error":"seconds"|"label"}`, and the model hears the
   usual "That did not work" line. The label is trimmed and clipped to the
   47 bytes the face shows, on a UTF-8 boundary.
2. The wall clock must be set (SNTP). The face counts a `started_at` timer
   on it.
3. An id: 8 lowercase hex digits from `esp_random()`.
4. The face gets a timer frame through `face_submit_show()` (the LVGL task
   applies it, and no LVGL object is touched from the voice side):
   `{"v":1,"type":"timer","id":"0badf00d","label":"Tea","seconds":300,"started_at":<now>,"priority":"normal"}`.
   So the ring, the chime and flash when it ends, the tap to stop, and
   saving across a reboot (`groky_alerts_timer_saved`) all work.
5. The model gets:

```json
{"id":"0badf00d",
 "timer":{"v":1,"type":"timer","id":"0badf00d","label":"Tea","seconds":300,"started_at":1766000000,
          "priority":"normal","remaining_s":300,"device":"groky"},
 "message":{"v":1,"type":"timer","id":"0badf00d","label":"Tea","seconds":300,"started_at":1766000000,
            "priority":"normal"},
 "function_call_output":"Timer 'Tea' is set for 5 minutes. Tell the person that, in one short sentence."}
```

A timer that cannot start (clock not set, memory short, face queue full)
gets "That did not work. Say that briefly."

**`cancel_timer {"id"|"label"}`** (`local_mode_timer_cancel`): by id, by
the timer's name, or with no argument at all when exactly one timer is
still counting down:

- `id` may hold the 8-hex id or the name; `label` may hold the name.
- Names match without regard to case, and "the", "my" and a trailing
  "timer" are ignored, so "the Tea timer" matches "Tea".
- Only timers that have not rung yet are matched by name or as the only
  one. A ringing timer is stopped by a tap. An exact id still matches a
  timer that has rung.

When one timer matches, Groky sends the face
`{"v":1,"type":"clear","id":..}` and answers
`{"ok":true,"id":..,"function_call_output":"Cancelled the Tea timer. Say that briefly."}`.
A name that matches nothing, or several timers, gets a local
`404 {"ok":false,...}` answer that tells the person (or asks which one). An
unknown 8-hex id gets "I could not cancel that timer. Say that briefly."

**`list_timers {}`** (`local_mode_timer_list`): the voice timers still
counting down, each with its id, name and remaining seconds (only memory
can make it fail, then "That did not work").

**Timer requests sent to Grok Bot:** if the model calls `ask_grok_bot`
with a request that only asks to cancel or list timers ("cancel the pasta
timer", "cancel my timer", "what timers are running"), Groky answers it
itself (`local_mode_timer_request`, log `ask_grok_bot is a timer cancel:
answering locally`). The voice session instructions also tell the model to
use the timer tools and never `ask_grok_bot` for timers.

**Ringing:** while a timer rings, the amber ring is repainted at most
about 8 times a second (every 132 ms) instead of on nearly every frame,
so the display task does not starve the idle and audio tasks.

**Local timers** are the ones the offline command "set a timer for N
minutes" (1 to 10) starts, with ids `local-1`, `local-2` and so on. They
run on Groky: they start, show, ring and survive a reboot there, and
nothing is posted anywhere. They are not in the voice timers' id table, so
`list_timers` and a spoken cancel by name do not see them; a tap stops
one.

**Limits:**

- When a timer ends, Groky chimes and flashes. There is no spoken "Time's
  up" and no notification card.
- Timers are not shown on other devices.
- After a reboot, a voice timer still comes back on the face, but the id
  table is empty, so a spoken cancel cannot find it ("I could not cancel
  that timer"). A tap stops it once it rings.

## Network paths

Groky talks to xAI and to the Grok Bot webhook itself, and Grok Bot answers
over the tailnet.

### Every connection Groky opens

| Where | What |
| --- | --- |
| `local_mode_esp.c` | HTTPS `POST` to the stored Grok Bot webhook URL; HTTPS `POST https://api.grok.com/v1/realtime/client_secrets` with the stored xAI key |
| `voice_client.c` | the xAI realtime WebSocket (`wss://api.grok.com/v1/realtime`) |
| `ota_update.c` | the OTA image URL from `POST /ota` (a tailnet host), only when a URL update is started |
| `speak_server.c`, `wifi_mgr.c` | Groky's own HTTP server, the Wi-Fi setup page and its captive DNS (servers, not clients) |
| MicroLink, SNTP | the tailnet and the clock |

### When a part cannot run

Nothing is retried through anything else; the model hears a short line.

| Feature | When it fails | Spoken by the model |
| --- | --- | --- |
| `ask_grok_bot` | post failed, or keys or tailnet missing | "I could not get that just now." |
| named bots, `note` / `read_notes` (notes_local off), `remind_me`, `get_briefing` | post failed, or keys or tailnet missing | "That did not work." |
| voice token and socket | no key, token or connect failed | the built-in offline line, "I can't reach the internet right now" (only if a turn was waiting) |
| `set_timer`, `list_timers` | clock not set, memory, face queue | "That did not work." |
| `cancel_timer` | an id that is not a voice timer | "I could not cancel that timer." |
| `note` / `read_notes` with `notes_local` on | the notes store failed | "That did not work." |
| `control_home`, `show_dial` | not offered; a stray call (below) | "That did not work." |

### Home control

Groky has no home-control backend, so `control_home` and
`show_dial` are not offered to the model: the session tools leave them
out. If a call with either name still arrives, the voice task answers it
at once with "That did not work. Say that briefly." and logs `<tool>: home
control is not available`. Nothing is sent, no job is queued and no dial
is shown. A home-control path would be a new feature.

### What runs on Groky

- **Face:** the built-in vector face, idle, the optional rim clock,
  gestures, themes and the rim all run on Groky. Groky counts as linked
  from boot (`face_set_link(true)`), so the face colour fades to gray
  without Wi-Fi. The backlight still dims for Auto-Dim, quiet hours, a
  `/show` idle `night` flag when Auto-Dim is on, and Do Not Disturb.
  Idle frames come only from `POST /show`.
- **Timers:** voice timers and local timers start, show, ring and survive a
  reboot on Groky. No timer, touch or mute events are posted.
- **Answers:** Grok Bot answers arrive by `POST /v1/grokbot/callback`, and
  anything else Grok Bot wants to say by `POST /speak` or a callback push.
  There are no notification cards or pushed face frames. Weekday alarms saved on Groky (`alarm_store`, NVS) still ring;
  nothing sets new ones. Reminders are
  kept by Grok Bot (no reminder scheduler on Groky); when one is due, Grok
  Bot has to speak it through `/speak`.
- **Settings page:** no default-bot row (the bot list belongs to Grok Bot;
  "set my default bot" by voice goes to Grok Bot). The status page shows
  "Clock: HH:MM <zone>" from SNTP in the saved time zone
  ([TIMEZONE.md](TIMEZONE.md)).
- **`get_time`:** answered on Groky.
- **`POST /config`:** reads only `voice`; a body without a valid one
  gets 400 `{"error":"voice"}`. `GET /config` reports only the voice.
  `POST /provision` ignores every field but `ssid` and `password`.
