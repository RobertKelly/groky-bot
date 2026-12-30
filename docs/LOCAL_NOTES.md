# Notes, settings and named bots on Groky

Voice notes, reminders, briefings and the named-bot tools are asks to Grok
Bot over the tailnet (sections 4 and 5). With `notes_local` on, notes are
kept on Groky instead (sections 1 and 2). Section 3 lists where settings
are kept. `grokbot_direct` is always on; only
`notes_local` is a real switch (default off). Nothing is retried anywhere
else: a call that cannot run gets "That did not work. Say that briefly."

The tool names, parameters, answer bodies and status codes below are
fixed wire shapes. Groky keeps them so the model and Grok Bot keep seeing
the same things; the `/v1/...` paths in a tool job are internal keys that
classify the call (`main/tool_plan.c`), not requests Groky sends.

## 1. Notes on Groky (`notes_local`)

- **Switch.** `notes_local`, off by default. It is saved in NVS
  (`groky_local` / `notes_local`) only when a request names it. Set it with
  `PUT /v1/local {"notes_local":true|false}` or the console command
  `local notes on|off`. `GET /v1/local` and `local status` show it.
- **Voice.** With `notes_local` on, `note` and `read_notes` run on Groky.
  A store failure speaks "That did not work. Say that briefly." With
  `notes_local` off, notes are asks to Grok Bot (section 5).
- **Answers.** `note`: `201 {"ok":true,"note":{...},"function_call_output":"Noted. Confirm in a few words."}`;
  blank text `400 {"error":"text"}`. `read_notes`:
  `200 {"ok":true,"notes":[...all...],"function_call_output":"Read these notes aloud, briefly: a | b"}`
  with only the newest 10 read aloud, or "There are no notes. Say so in a
  few words.". A failure made on Groky (a 400, a failed store) is spoken as
  "That did not work. Say that briefly." (`local_tool_failure_line` in
  `main/local_settings.c`).
- **Store.** `main/local_notes.c/.h`: text cleaning, ids `note-<12 hex>`,
  at most 200 notes of up to 1000 characters (oldest dropped), delete,
  import keeping ids, the answers, the spoken line, and the `GN01` file
  format (magic, count, per note id, `created_at` in whole Unix seconds,
  text, CRC-32). Host tests: `tests/test_local_notes.c`.
- **Files.** `main/local_notes_esp.c/.h` keeps the store in PSRAM, loaded on
  first use, in LittleFS on the 16 MiB `storage` partition (NVS is 24 KB
  and already holds Wi-Fi, keys, alarms and switches). Saves write
  `/storage/notes.tmp`, flush and close it, rename `notes.bin` to
  `notes.bak`, then rename `notes.tmp` to `notes.bin`. On load, a valid
  `notes.bin` wins; otherwise a valid `notes.tmp` (a save cut after the
  backup rename) is promoted, otherwise a valid `notes.bak`. If files exist
  but none decode, the store reports bad and nothing is overwritten; voice
  then fails the call and the tailnet routes answer 503. A read that fails
  only for lack of memory counts as an I/O error, not a bad file, so a good
  `notes.bin` is never replaced by an older copy. If a change is saved but
  its full answer cannot be built, a short success answer is returned, so
  the note is not added twice. File I/O runs on an internal stack, and one
  mutex serialises the voice worker and the HTTP server. Note writes run on
  the tool worker, never on the audio task.
- **Tailnet routes.** `GET /v1/local/notes`, `POST /v1/local/notes`
  `{"text"}` and `DELETE /v1/local/notes/<id>`, guarded like `/v1/keys`:
  tailnet source only (peer and local address both in 100.64.0.0/10), then
  `X-Groky-Setup-Token`. They work whatever `notes_local` says, because they
  only touch the store on Groky. The delete route needs
  `httpd_uri_match_wildcard`. That matcher compares templates without `*`
  or `?` by exact length and text, and no other route uses a wildcard, so
  the other routes match as before. Note text is never logged.
- Tests: `tests/test_local_notes.c` and the `notes_local` cases in
  `tests/test_local_mode.c`.

## 2. Notes offered to the model

With `notes_local` on, `tune_session_json` (`add_local_tools` in
`voice_client.c`) adds to every `session.update`:

- `note` `{"text"}` and `read_notes` `{}`;
- the sentence "Use note to save a note and read_notes to hear notes back.
  Confirm in one short sentence."

A tool already in the list is not added again, and the sentence is not
added when the instructions already say "read_notes to hear notes back".
The rules are `local_session_extras()` in `main/local_settings.c`.

## 3. Settings on Groky

| Setting | On Groky |
| --- | --- |
| default bot | not kept: Grok Bot keeps the bot list (section 4) |
| voice | `voice_prefs`, applied by `apply_session_voice` |
| volume, quiet hours, brightness | `ux_prefs` |
| time zone | `tz_setting` ([TIMEZONE.md](TIMEZONE.md)) |
| custom instructions | Kconfig; a direct session offers xAI's built-in `web_search` and `x_search` tools |

- **Settings page.** There is no
  default-bot row; the status page shows the local clock
  ([LOCAL_MODE.md](LOCAL_MODE.md)).

Tests: `tests/test_local_settings.c`.

## 4. Named bots straight to Grok Bot

Grok Bot still answers named-bot asks. Groky also keeps a synced bot
list for the picker and the live voice session ([BOTS.md](BOTS.md)).

### Voice tools

`handle_tool` plans `ask_bot`, `list_bots`, `set_default_bot` and
`bot_status` itself (`queue_bot_job` in `voice_client.c`). It uses
`groky_alerts_tool_plan`, so bad arguments get the planner's errors. It also
keeps the bot name exactly as the model passed it, trimmed (Grok Bot
matches names), in a small `bot` field of the tool job.

On the tool worker the job goes to Grok Bot (`bots_direct`), with the same
post as `ask_grok_bot` (`local_mode_grokbot_ask_bot`, shared
`post_webhook`, Bearer and HMAC):

```
{"request_id":"<tool call id>","text":"<question>","context":{"source":"groky"},
 "callback_url":"http://groky.example-tailnet.ts.net/v1/grokbot/callback","bot":"<name>"}
```

| Tool | `text` | `"bot"` |
| --- | --- | --- |
| `ask_bot {bot, request}` | the request, as given | the name |
| `list_bots {}` | `Which bots can I ask?` | not sent |
| `bot_status {}` | `What did my bots say recently, and is anything waiting to be heard?` | not sent |
| `bot_status {bot}` | `What did <bot> say recently, and is anything from it waiting to be heard?` | the name |
| `set_default_bot {bot}` | `Make <bot> my default bot from now on.` | the name |

All four are asks: a 2xx gets the same "pending" ack as `ask_grok_bot`
(`local_mode_ask_ack`), `s_awaiting_answer` is set, no extra reply is asked
for, and the answer is spoken when Grok Bot posts to
`POST /v1/grokbot/callback`. The named-bot tools do not save a default
bot on Groky: `set_default_bot` is only a request to Grok Bot. The picker
list is a separate store ([BOTS.md](BOTS.md)).

**When it fails:** if the direct route is not ready (no keys, no tailnet)
or the post fails (transport error or non-2xx), the model hears "That did
not work. Say that briefly."

### Offered to the model

`tune_session_json` (`add_bot_tools`) adds `ask_bot`, `list_bots`,
`set_default_bot` and `bot_status` with their rule sentences, unless
already there. `bot_status` ends like `ask_bot`'s description ("The result
means the check has started. The spoken answer arrives later."), because
the answer comes through the callback. The rules are
`local_bots_session_extras()` in `main/local_bots.c`.

Tests: `tests/test_local_bots.c`.

## 5. Notes, reminders and briefings in Grok Bot

Voice notes are kept in Grok Bot by default. With `notes_local` off (the
default), Groky stores no note or reminder.

### Voice tools

`queue_bot_job` (`voice_client.c`) takes these besides the named-bot tools
(`local_bots_grokbot_tool`), plans them with the same
`groky_alerts_tool_plan`, and `bots_direct` posts them to the Grok Bot
webhook as plain questions, without `"bot"`, through the same
`local_mode_grokbot_ask_bot` post as `ask_grok_bot` (`local_bots_ask_text`,
host tested):

| Tool | `text` sent to Grok Bot |
| --- | --- |
| `note {text}` | `Save this note: <text>` |
| `read_notes {}` | `Read my saved notes back to me.` |
| `remind_me {text, when}` | `Remind me <when>: <text>`; a `when` that starts with a digit gets "at": `Remind me at 17:30: <text>` |
| `get_briefing {}` | `Give me my latest briefing.` (the tool takes no arguments) |

All are asks: a 2xx gets the same "pending" ack as `ask_grok_bot`,
`s_awaiting_answer` is set, no extra reply is asked for, and the answer is
spoken when Grok Bot posts to `POST /v1/grokbot/callback`. The note text is
never written to `/storage`; `local_notes_voice` is not reached.

With `notes_local` on, `note` and `read_notes` stay on Groky (sections 1
and 2; a store failure fails the call). `remind_me` and `get_briefing`
still go to Grok Bot.

**When it fails:** a post that fails or a route that is not ready ends in
"That did not work. Say that briefly." Nothing is retried elsewhere. The
same holds for `ask_grok_bot` ("I could not get that just now") and the
named-bot tools.

### Offered to the model

`add_bot_tools` (`local_bots_grokbot_extras`) also adds, unless already
offered:

- `remind_me`, described as "Set a reminder. Call this at once. The spoken confirmation arrives later.", because
  Groky has no reminder scheduler or card;
- `get_briefing`;
- with `notes_local` off, `note` and `read_notes`;
- the notes rule plus "The answer arrives later." (with `notes_local` on, only the reminder and briefing
  sentence, because the notes sentence comes from section 2).

Nothing is offered twice.

Tests: `tests/test_local_bots.c` (routing, classification, ask text,
shapes, extras).

## Limits

- A `note` body is built by `tool_plan_make` into 1400 bytes, so a very
  long dictated note (about 1390 bytes of escaped JSON) is refused with
  "note too long" before either store sees it.
- There is no spoken delete (`delete_note`).
  `DELETE /v1/local/notes/<id>` over the tailnet is the only delete.
- Reminders are kept by Grok Bot. A due reminder is spoken through
  `POST /speak`.
