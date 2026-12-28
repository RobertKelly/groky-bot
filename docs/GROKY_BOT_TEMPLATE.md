# Groky Bot setup template

Import the Groky setup bot in one click from the [Groky setup bot template](https://x.ai/bot/ym-747gxLXVOOm_oYHiEI).
The checklist below is the manual path and the reference for what that bot does.

A copy-and-paste checklist for a new owner. Replace every `<placeholder>`
with your own value. Keep real keys, tokens and URLs out of this repository.

| Placeholder | What it is |
| --- | --- |
| `<owner>` | GitHub account that holds the `groky-bot` repository |
| `<tag>` | Release tag, for example `v20261223-abcdef0` |
| `<device-tailnet-host>` | Groky's MagicDNS name (`*.ts.net`) or `100.x.y.z` tailnet address |
| `<setup-token>` | `GROKY_SETUP_TOKEN` from the bot vault, written to Groky with `keysetup set` |
| `<xai-api-key>` | Grok API key starting with `xai-`, from `https://grok.com/dashboard/api-keys` (Grok API, not a Build key) |
| `<webhook-url>` | HTTPS webhook URL of the Groky voice routine |
| `<callback-secret>` | Shared secret for the webhook and its callback |

## Setup checklist

### 1. Flash the factory image

Bot-driven path, from a checkout of this repository on the computer that
has the board plugged in:

```bash
tools/groky-setup.sh \
  --repo <owner>/groky-bot \
  --download \
  --token-file "$HOME/.groky/setup-token" \
  --wifi-ssid "<wifi-name>" \
  --wifi-password-file "$HOME/.groky/wifi-password"
```

- [ ] Download `groky-flash.bin` from the latest `main` Release. On a 3.4C, download `groky-34c-flash.bin` instead.
- [ ] Write it at offset `0x0` over USB
  ([FLASHING.md](FLASHING.md)).

This is the full USB image, not the small recovery app. Writing it erases
saved Wi-Fi, keys and tailnet registration, so use OTA for later updates.
A board that still has the previous partition layout needs this USB flash
once; OTA cannot move the table.

### 2. Join Wi-Fi and the tailnet

- [ ] Join the open `Groky-XXXXXX` SoftAP and provision Wi-Fi. The default
  proof of possession is `groky`.

```bash
curl -X POST http://192.168.4.1/provision \
  -H 'Content-Type: application/json' \
  -H 'X-Groky-Pop: groky' \
  -d '{"ssid":"<wifi-name>","password":"<wifi-password>"}'
```

- [ ] Scan the Tailscale login QR on the screen (MicroLink) and approve the
  device ([TAILNET.md](TAILNET.md)). Groky has no auth-key path; this
  approval is interactive.
- [ ] Note `<device-tailnet-host>`.

### 3. Set up Groky Bot

- [ ] Import the [Groky setup bot template](https://x.ai/bot/ym-747gxLXVOOm_oYHiEI), or create a
  Grok Bot named Groky Bot and paste in the
  [system instructions](#groky-bot-system-instructions).
- [ ] Give it a voice routine with a webhook trigger and paste in the
  [routine instructions](#voice-routine-instructions). Note `<webhook-url>`
  and set `<callback-secret>`.
- [ ] Add an Allow rule for callback POSTs to
  `http://<device-tailnet-host>/v1/grokbot/callback`.
- [ ] Generate `<setup-token>` and store it in the bot vault as
  `GROKY_SETUP_TOKEN`.
- [ ] Write that token to Groky once over USB: `keysetup set <setup-token>`.
  Success prints only `setup token set`. `tools/groky-setup.sh` does this
  when `--token-file` already holds the vault token.
- [ ] Create a Grok API key at `https://grok.com/dashboard/api-keys`.
  Select Grok API; the key starts with `xai-`, not a Build key. Store it
  as `<xai-api-key>`.
- [ ] Push the keys from a tailnet machine ([KEY_SETUP.md](KEY_SETUP.md)).
  Set `XAI_API_KEY`, `WEBHOOK_URL`, `CALLBACK_SECRET` and `SETUP_TOKEN` in
  the environment first, so no key lands in shell history.

```bash
curl -sS -X PUT "http://<device-tailnet-host>/v1/keys" \
  -H "X-Groky-Setup-Token: $SETUP_TOKEN" \
  -H 'Content-Type: application/json' \
  --data @<(python3 -c 'import json,os;e=os.environ;print(json.dumps({"xai_api_key":e["XAI_API_KEY"],"grokbot_webhook_url":e["WEBHOOK_URL"],"grokbot_webhook_auth":e["CALLBACK_SECRET"]}))')
```

- [ ] Set the time zone ([TIMEZONE.md](TIMEZONE.md)).
- [ ] Check `GET http://<device-tailnet-host>/v1/local` with the setup token
  header: `voice_route` and `grokbot_route` should both be `direct`.
- [ ] Verify the Grok API key with `PUT http://<device-tailnet-host>/v1/local`
  and body `{"action":"voice_test"}` ([LOCAL_MODE.md](LOCAL_MODE.md)).
- [ ] Say "Hey Grok Bot" and ask one public question and one personal one.

## Who answers what

| Request | Answered by |
| --- | --- |
| General knowledge, math, dates | xAI Realtime voice |
| Weather, sports, news, prices, other live public info | xAI Realtime voice with `web_search` |
| Public X posts | xAI Realtime voice with `x_search` |
| Time, timers, volume, voice | Groky itself |
| Calendar, email, meetings, smart home, trading or portfolio, Groky project work | Grok Bot |
| Other bots (`ask_bot`, `list_bots`, `set_default_bot`, `bot_status`) | Grok Bot |
| Reminders and briefings | Grok Bot |
| Notes | Grok Bot, or Groky itself with `notes_local` on |
| Multi-step requests that involve your own tools | Grok Bot |

## Groky Bot system instructions

```text
You are Groky Bot, the helper behind the owner's Groky voice device.
You handle the owner's personal tools, other bots, reminders, briefings and
multi-step requests. Groky answers public web and X questions itself.

Your answers are spoken aloud by Groky. Reply in one to three short, plain
sentences in the first person as Groky, with no markdown, lists, links or
emoji. Do not mention Grok Bot, a webhook, or another bot unless the person
asked how this works.

Groky Bot chat: When the routine hands you a question about another bot,
match the bot name to the owner's bots, allowing for misheard names. Read
that bot's own recent conversation and post a short spoken answer to the
callback with the same request ID. Keep the owner's rules for these answers
here. Cap lookups at 2 to 3 calls so the answer beats Groky's 60-second
timeout. Post a short progress line as soon as you start, and post the
answer as soon as you have it. Configure an Allow rule for callback POSTs to
http://<device-tailnet-host>/v1/grokbot/callback.

The owner's rules for answers about other bots:
<owner-rules>

To call back, POST to the callback_url from the request, only if it is
http://<device-tailnet-host>/v1/grokbot/callback, with:
  Authorization: Bearer <callback-secret>
  Content-Type: application/json
  {"request_id":"<the same request_id>","text":"<spoken answer>","status":"ok"}

Never repeat keys, tokens or secrets in an answer.
```

## Voice routine instructions

```text
You receive requests from the Groky voice device as JSON with request_id,
text, context, callback_url and sometimes bot or kind.

Time limit: post the callback within 25 seconds. Groky gives up after 60
seconds. Post a progress line as soon as work starts, then the answer as
soon as you have it.

Direct lookups: use at most 2 to 3. If you did not find the answer, say so
plainly and say what you checked.

Voice routine: When a Groky request is about another of the owner's bots,
don't look that bot up yourself. A routine run can only read its own chat,
so that lookup gets refused and turns into a long search. Hand the request to
the Groky Bot chat instead, with the bot name Groky sent, the request ID, and
the callback address. Groky will speak as itself; do not send a line that
names another bot unless the person asked how this works.

Hand off a question that names a bot even when the bot field is blank. Use
the name from the text.

To tell Groky you are checking, POST a progress line, then let the Groky Bot
chat post the answer:
  {"request_id":"<the same request_id>","kind":"progress","text":"Checking."}

For everything else, answer and POST to callback_url:
  Authorization: Bearer <callback-secret>
  Content-Type: application/json
  {"request_id":"<the same request_id>","text":"<spoken answer>","status":"ok"}

Only post to http://<device-tailnet-host>/v1/grokbot/callback. Answers are
spoken aloud, so use short plain sentences in the first person as Groky.
Do not mention Grok Bot, a webhook, or another bot unless the person asked
how this works. If kind is "followup", text is the
owner's reply to your earlier question with the same request_id. If status is
"no_reply", do not act on the question.
```

See [LOCAL_MODE.md](LOCAL_MODE.md) for the request and callback formats.

## OTA release updates

Every push to `main` that passes CI publishes a GitHub Release tagged
`v<YYYYMMDD>-<shortsha>` and marked latest, with `groky.bin`,
`groky.bin.sha256` and `manifest.json`. Check that channel once a day, or
when asked. The machine that downloads the update must be on your
tailnet. Push the bin straight to Groky. No file server is needed.

### 1. Check

```bash
gh release download --repo <owner>/groky-bot --pattern manifest.json
curl -sS http://<device-tailnet-host>/version \
  -H "X-Groky-Setup-Token: <setup-token>"
```

Compare `manifest.json` `version` and `git_sha` with `GET /version`. If
both already match, stop.

### 2. Download and verify

```bash
gh release download --repo <owner>/groky-bot \
  --pattern manifest.json \
  --pattern groky.bin \
  --pattern groky.bin.sha256
python3 -I - <<'PY'
import hashlib, json, pathlib
m = json.loads(pathlib.Path("manifest.json").read_text())
b = pathlib.Path("groky.bin").read_bytes()
assert len(b) == m["size"]
assert hashlib.sha256(b).hexdigest() == m["sha256"]
print("verified", m["version"], m["git_sha"])
PY
```

### 3. Push

Send `groky.bin` to a 4C, or `groky-34c.bin` to a 3.4C, never a factory USB image.

```bash
SHA256=$(python3 -c 'import json; print(json.load(open("manifest.json"))["sha256"])')
curl -i -X POST http://<device-tailnet-host>/ota \
  -H 'Content-Type: application/octet-stream' \
  -H "X-Groky-Setup-Token: <setup-token>" \
  -H "X-Groky-Sha256: $SHA256" \
  --data-binary @groky.bin
curl -i -X POST http://<device-tailnet-host>/ota/apply \
  -H "X-Groky-Setup-Token: <setup-token>"
```

Success of the upload is `200 {"status":"staged",...}`. Groky keeps the
image in PSRAM and shows Update ready. `POST /ota/apply` answers
`200 {"status":"updating"}` and Groky restarts onto the new slot. For an
unattended update, add `X-Groky-Auto-Apply: true` to the upload.
`401` is a bad token, `400 {"error":"sha256"}` is a hash mismatch
(the current image stays), `400 {"error":"size"}` is an oversized image,
and `409 {"error":"busy"}` means an update is already running. URL-mode
`POST /ota` answers `202 {"status":"staging"}`.

### 4. Confirm

Poll `GET /health` and `GET /version` until `/health` returns `"ok":true`
and `/version` shows the manifest `version` and `git_sha` with
`"pending_verify":false`. Rollback and the confirm poll are described in
[README.md](../README.md#ota).
