# Bot picker

The owner can pick one of the synced Grok Bots on Groky and talk to it
with the live xAI Realtime session. Groky is always entry 0.

## Sync from a tailnet machine

Same guard as `/v1/keys`: tailnet source and `X-Groky-Setup-Token`.
No bot secrets are stored on Groky.

`POST /v1/bots` replaces the list. Groky is kept as entry 0 even when the
body leaves it out.

```json
[{"id":"home-bot","name":"Home","aliases":["house"],
  "persona":"You keep the house.",
  "snapshot":{"text":"Kitchen light is on.","updated_epoch":1700000000},
  "avatar_sha256":""}]
```

Limits: 8 bots including Groky, id 1 to 32 of `[A-Za-z0-9_.-]`, name up to
32 characters, 4 aliases of up to 24 characters, persona up to 512
characters, snapshot text up to 1024 characters, list JSON under 16 KiB.

`POST /v1/bots/<id>/status` updates one snapshot:

```json
{"text":"Door locked.","updated_epoch":1700007200}
```

`updated_epoch` may be omitted; Groky then uses its clock.

`PUT /v1/bots/<id>/avatar` uploads a PNG or JPEG body, at most 256 KB.
Groky stores the file on LittleFS, decodes a circular image with alpha, and
returns `{"ok":true,"id":"home-bot","avatar_sha256":"...","bytes":1234}`.

`GET /v1/bots` returns `{"selected":"groky","bots":[...]}` with the same
fields plus `has_avatar`. `GET /health` also reports `selected_bot` and
`last_session_error` (empty when the last session became ready).

The list and avatars live in LittleFS (`/storage/bots.json` and
`/storage/bots/<id>.img`) and survive reboot. The partition table is
unchanged.

## On the glass

A swipe down from the top 60 px opens a ring of circular avatars with the
highlighted name in the centre. The ring fades in and dims the face.
A bot with no picture shows its initial on a coloured circle. A swipe that starts in that band does
not change colour or shape. Tap an avatar to select. Swipe up or 5
seconds idle closes the picker. If a rotary encoder is present, rotate
moves the highlight and press selects. Stock 4C and 3.4C boards have no
encoder.

When a bot with an avatar is selected, that circular avatar is decoded
once at its final size, copied for the face, and drawn still. The rim pulses with the speaker
while talking, glows with the mic while listening, and shows a thinking
arc. Idle keeps a slow rim breathe. Switching bots crossfades the new
face once. Groky keeps the usual eyes. A bot with no avatar keeps the
Groky eyes and shows the bot name. `GET /health` reports playback
underruns, the last face `render_ms`, and idle invalidations as `face.inv`.
The backlight stays off until the first frame is flushed.

Voice: `talk to <name or alias>` and `back to Groky` switch bots on the
device. The realtime session stays up; Groky sends `session.update` with
that bot's persona and snapshot. A snapshot older than 30 minutes is
flagged so the model says when it was last updated. Work the snapshot
cannot answer goes to Grok Bot with `"bot"` set to the selected id.
After 3 minutes with no conversation Groky is selected again.

## Box-side sync

The computer that owns the bots should `POST /v1/bots` when the roster
changes, `PUT` each avatar, and `POST` status when a snapshot changes.
After a reboot the list and avatars reload from flash. A missing avatar
keeps the Groky eyes and the bot name until the next upload.
