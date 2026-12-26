# Time zone

Groky keeps a time zone setting so that times are local to wherever the
person is: the `get_time` voice tool, quiet hours and alarms
(`groky_alerts.c`) and the optional idle rim clock all read `localtime_r`,
which follows the `TZ` that this setting applies.

## Default

Nothing is set out of the box, and no zone is hard-coded. With no zone set
`TZ` stays unset, so the clock is UTC as before, and `get_time` says so
plainly: "UTC time is 2:36 PM on Sunday, December 20, 2026. No time zone is
set on Groky, so this is UTC, not the person's local time. ..." The model
never presents UTC as local time.

With a zone set, `get_time` answers with the local time already converted:

    Local time is 8:36 AM CST on Sunday, December 20, 2026 (America/Chicago). Say it in a few words.

The abbreviation is the one newlib reports for the moment (CST or CDT). A
zone whose abbreviation is numeric (tzdata writes `<-03>3` for
America/Sao_Paulo) is spoken as an offset, such as `UTC-3`. Before SNTP has
set the clock (the clock reads 1970) the answer is still "The clock is not
set yet".

`get_time` is always answered on Groky; nothing else is asked.

## Accepted values

- IANA zone names, such as `America/Chicago`, `Europe/Berlin`,
  `Asia/Kolkata`, `Australia/Sydney`, `UTC`, `Etc/GMT+5`, and the tzdata
  aliases, such as `US/Central`. Matching ignores case; the stored and
  reported spelling is the tzdata one (`america/chicago` is stored as
  `America/Chicago`). Note that `Etc/GMT+5` means UTC-5, as in tzdata.
- A raw POSIX TZ string for anything else, such as `CST6CDT,M3.2.0,M11.1.0`
  or `UTC0`. It must pass a strict check: a name of 3 to 10 letters (or
  `<...>` with letters, digits, `+` and `-`), an offset `[+-]hh[:mm[:ss]]`
  up to 24 hours, and, with a daylight name, exactly two rules (`Mm.w.d`,
  `Jn` or `n`, each with an optional `/hh[:mm[:ss]]` from 0 to 167 hours,
  no sign). Nothing may follow. At most 63 characters.
- `""`, `unset` or `none` (and JSON `null`) clear the setting back to UTC.

Anything else (unknown names, garbage, over-long input) is refused and the
stored zone does not change.

## How it works

newlib only understands POSIX TZ strings, not zone names. Every TZif file in
tzdata ends with a footer: a newline, the POSIX TZ string for times after
the last transition, and a newline. `tools/gen_tz_table.py` reads that
footer from the host tzdata (`/usr/share/zoneinfo`), adds the link names
from `tzdata.zi` (such as `US/Central`), and writes `main/tz_table.c` and
`main/tz_table.h`: a const table in flash, sorted for a case-insensitive
binary search, with the tzdata version in `TZ_TABLE_TZDATA` and the header
comment. It skips `posixrules`, `localtime`, `Factory`, leap-second files,
`*.tab` and anything that is not TZif. Zones whose footer newlib would
mis-read are left out and listed in a comment in the generated file (with
tzdata 2026f: America/Nuuk and America/Scoresbysund, whose rules use a
negative transition time). To update the table after a tzdata release:

    python3 tools/gen_tz_table.py

The pure rules are in `main/tz_setting.c` (no ESP-IDF code); the device
side is `main/tz_setting_esp.c`:

- The setting is one NVS string, key `tz_name` in the `groky_local`
  namespace: the zone name or the POSIX string, or `""` for unset. NVS is
  read and written on an internal-RAM stack (`run_on_internal_stack`),
  because NVS disables the flash cache. Nothing is erased.
- At boot `tz_setting_init()` runs in `app_main` right after NVS and local
  mode, before the face, alarms and audio start. It applies the zone with
  `setenv("TZ", posix, 1); tzset();`. A saved name that no longer resolves
  (a zone dropped from a newer table) falls back to UTC with a warning.
- A change applies `TZ` at once, after the NVS write succeeds, and tells
  the rim clock to read `localtime_r` again.

## Tailnet endpoint

`GET /v1/timezone` reads the setting. `PUT` (or `POST`) `/v1/timezone` with
`{"timezone":"America/Chicago"}` sets it; `""`, `"unset"` or `null` clear it.
The guard is the one `/v1/keys` and `/v1/local` use, checked before the body
is read: the client must be a tailnet peer that reached Groky's tailnet
address (else 403) and send `X-Groky-Setup-Token` (else 401).

    curl -sS "http://$GROKY/v1/timezone" -H "X-Groky-Setup-Token: $SETUP_TOKEN"
    curl -sS -X PUT "http://$GROKY/v1/timezone" -H "X-Groky-Setup-Token: $SETUP_TOKEN" \
         -H "Content-Type: application/json" -d '{"timezone":"America/Chicago"}'

Reply (200, also after a change):

    {"timezone":"America/Chicago","set":true,"posix":"CST6CDT,M3.2.0,M11.1.0",
     "clock_set":true,"local_time":"2026-12-20 08:36 CST","utc_offset":"-06:00","tzdata":"2026f"}

`timezone` and `posix` are `null` when unset; `local_time` and `utc_offset`
are `null` before SNTP. Errors: 400 `{"error":"size"}` (empty or over 256
bytes), `{"error":"body"}`, `{"error":"json"}` (not one JSON object),
`{"error":"timezone"}` (missing, not a string or null, or too long),
`{"error":"invalid_timezone"}` (unknown zone or bad POSIX string; nothing
changed); 500 `{"error":"store"}` when NVS fails (the old zone stays).

## USB console

    timezone                      show the setting
    timezone America/Chicago      set (alias or POSIX string too)
    timezone unset                clear back to UTC

It prints the name, whether it is set, the POSIX string and the status JSON
above with the current local time. No token or key is printed.

## Tests

`tests/test_tz_setting.c` checks the table (sorted, every string valid,
every entry found), lookups and aliases, case handling, POSIX
acceptance and rejection, invalid input leaving the stored zone unchanged,
the boot load, the answers (America/Chicago in December and July,
Australia/Sydney, Asia/Kolkata, numeric abbreviations, unset, clock not
set), the JSON body and the status JSON, and cross-checks every table
string against glibc for 2026 to 2028.
