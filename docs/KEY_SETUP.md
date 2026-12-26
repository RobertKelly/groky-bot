# Tailnet key setup

A machine on your tailnet pushes API keys to Groky. Groky stores them
encrypted in NVS. Local mode ([LOCAL_MODE.md](LOCAL_MODE.md)), Groky's only
path to xAI and Grok Bot, uses them:
`main/local_mode_esp.c` decrypts `xai_api_key`, `grokbot_webhook_url` and
`grokbot_webhook_auth` for its direct HTTPS calls, and the HTTP server
compares `speak_token` and `grokbot_webhook_auth` against request headers
with `key_store_value_eq()`. No HTTP path can read a value back.

The Grok Bot vault holds `GROKY_SETUP_TOKEN` and the API keys. The bot
writes the setup token to Groky once over USB, then a helper on a tailnet
machine pushes the keys with the API below.

## Pieces

| File | What it does |
| --- | --- |
| `main/key_setup.c/.h` | Pure rules with no ESP-IDF code: the allowlist, the tailnet source check, the token compare, the JSON parser, value limits, HMAC/KDF, and AES-256-GCM blob sealing behind a small crypto interface. Tested on the host by `tests/test_key_setup.c`. |
| `main/key_store.c/.h` | NVS storage and the mbedTLS glue: the device secret, the setup token and the status bits. All NVS access goes through `run_on_internal_stack()`. |
| `main/speak_server.c` | `GET`, `PUT` and `POST /v1/keys` on the existing HTTP server (port 80). |
| `main/usb_console.c` | The `keysetup token`, `keysetup set`, `keysetup rotate` and `keysetup status` commands. |

## Key names

Only these names are accepted (exact and case-sensitive). Any other name
refuses the whole request.

| Name | Value |
| --- | --- |
| `xai_api_key` | printable ASCII |
| `grokbot_webhook_url` | must start with `https://`, followed by a host and no spaces |
| `grokbot_webhook_auth` | printable ASCII |
| `speak_token` | printable ASCII |

Values must be 1 to 1024 bytes of printable ASCII (0x20 to 0x7E): no
control characters, no tabs or newlines, no non-ASCII. JSON escapes are
decoded first, and the result must still pass these checks.

## Who may call it

The server checks each request in this order and stops at the first
failure:

1. **Source → 403.** Both ends of the TCP connection must be in
   100.64.0.0/10. The peer address (from `getpeername`) must be in that
   range, and so must the local address the connection arrived on (from
   `getsockname`), which shows it came in on the tailnet interface. LAN
   clients (RFC 1918 addresses) are refused, and so are loopback, public
   addresses, native IPv6, and a tailnet peer that reached Groky's LAN
   address. This is the reverse of `GET /tailscale`, which answers only
   LAN clients.
2. **Setup token → 401.** The `X-Groky-Setup-Token` header must equal the
   device's setup token. The compare is constant-time. Being on the tailnet
   is not enough on its own. The speak token (`X-Groky-Token`) is not
   accepted here.
3. **Body → 400.** `Content-Length` must be 1 to 4096 bytes. The body
   must be one JSON object whose values are strings or `null`. Every name
   must be on the allowlist, appear only once, and have a valid value.

If the key store failed to start at boot, the server answers 503 after the
source check.

## API

Requests go to `http://<groky-tailnet-ip>/v1/keys`. The connection is plain
HTTP, but it runs inside the tailnet's WireGuard tunnel, so the body is
encrypted between the two tailnet nodes.

### `GET /v1/keys`

This returns set/unset status only. It never returns values.

```
200 {"xai_api_key":true,"grokbot_webhook_url":false,
     "grokbot_webhook_auth":false,"speak_token":false}
```

### `PUT /v1/keys` (`POST` works the same)

The body is a JSON object of `name: value`. To clear a key, send `null`
as its value. Several keys can go in one request. Keys not named in the
request are left as they are.

```json
{"xai_api_key": "<value>", "speak_token": null}
```

On success it returns `200` and the same status object as `GET`. There is
no separate `DELETE`; send `null` to clear a key.

### Status codes

| Code | Body | Meaning |
| --- | --- | --- |
| 200 | status booleans | OK |
| 400 | `{"error":"size"}` | `Content-Length` missing, 0, or over 4096 |
| 400 | `{"error":"body"}` | the body ended before `Content-Length` bytes |
| 400 | `{"error":"json"}` | not a JSON object of string/null values |
| 400 | `{"error":"name"}` | a name that is not on the allowlist |
| 400 | `{"error":"duplicate"}` | the same name appears twice |
| 400 | `{"error":"value"}` | empty, too long, non-printable, or a URL that is not https |
| 400 | `{"error":"empty"}` | `{}` |
| 401 | `{"error":"unauthorized"}` | missing or wrong `X-Groky-Setup-Token` |
| 403 | `{"error":"forbidden"}` | not a tailnet client on the tailnet address |
| 405 | | any other method |
| 500 | `{"error":"store"}` / `{"error":"mem"}` | NVS or encryption failure |
| 503 | `{"error":"key_store"}` | the key store did not start |

Responses never contain a value or the token. The log shows the refused
peer's IP, and on success how many keys are set. It never shows names
with values, the values themselves, or the token.

Request items are applied in order and committed together. If NVS fails
partway through (500), the earlier items may already be stored. `GET`
shows what was stored.

## Setup token

The normal flow is:

1. The bot generates `GROKY_SETUP_TOKEN` and holds it in its vault.
2. Over USB it writes that value once with `keysetup set`.
3. From a tailnet peer it pushes keys with `PUT /v1/keys` and uploads OTA
   images, both using that token.

- `keysetup set` accepts 32 to 128 printable ASCII characters with no
  spaces. Anything else is refused with a short error. On success the
  console prints only `setup token set`. The value is never echoed,
  printed, or logged. The old token stops working at once.
- The token is stored in NVS (namespace `groky_kmeta`, key `setup`), the
  same place as a generated token, so it survives reboots and OTA updates.
  Erasing NVS removes it, and so does the settings factory reset.
- When nothing has been set, first boot still makes 16 bytes with
  `esp_fill_random()` and stores them as 32 hex characters. That fallback
  token can be read on the serial console:

  ```
  groky> keysetup set <token from the vault>
  setup token set
  groky> keysetup token
  setup token 0123456789abcdef0123456789abcdef   (example, fallback only)
  groky> keysetup rotate      # new token; the old one stops working at once
  groky> keysetup status      # set/unset per name
  ```

  The console prints with `printf` only, not `ESP_LOG`. `keysetup token`
  still shows the current value, so physical USB access can read a
  fallback token. Don't paste a console capture anywhere.

## Getting a Grok API key

Groky calls `https://api.grok.com/v1/realtime/client_secrets` and
`wss://api.grok.com/v1/realtime`, so `xai_api_key` must be a Grok API key.
Create one at `https://grok.com/dashboard/api-keys`. That page offers both
Grok Build keys (`crsr_`) and Grok API keys (`xai-`). Select **Grok API**,
not Grok Build. Copy the key when it is shown, and store it in your vault
or secret manager. API usage is billed separately from consumer Grok
subscriptions.

Push the key as `xai_api_key`. After it is stored, verify it on the device
with `PUT /v1/local {"action":"voice_test"}`, or `local voice_test` on the
USB console ([LOCAL_MODE.md](LOCAL_MODE.md)).

## Pushing keys from a tailnet machine

Keep `GROKY_SETUP_TOKEN` in the vault and in an environment variable for
this session. After `keysetup set`, that vault value is the token Groky
accepts. Read secrets from environment variables and keep them off the
command line. The `<( ... )` process substitution keeps the value out of
`ps` and out of shell history.

```sh
export SETUP_TOKEN=...            # GROKY_SETUP_TOKEN from the vault
export GROKY=100.x.y.z            # Groky's tailnet IP (placeholder)

# set one key from the environment (the value is never echoed)
curl -sS -X PUT "http://$GROKY/v1/keys" \
  -H "X-Groky-Setup-Token: $SETUP_TOKEN" \
  -H 'Content-Type: application/json' \
  --data @<(python3 -c 'import json,os;print(json.dumps({"xai_api_key":os.environ["XAI_API_KEY"]}))')

# check what is set (booleans only)
curl -sS "http://$GROKY/v1/keys" -H "X-Groky-Setup-Token: $SETUP_TOKEN"

# clear a key
curl -sS -X PUT "http://$GROKY/v1/keys" \
  -H "X-Groky-Setup-Token: $SETUP_TOKEN" \
  -H 'Content-Type: application/json' --data '{"speak_token":null}'
```

A smoke test can set `speak_token`, check that `GET` shows `true`, clear
it, and check that `GET` shows `false`. Then make sure a LAN address
gets 403 and a wrong token gets 401.

You can also use Tailscale ACLs to limit which tailnet nodes may reach
Groky on port 80.

## Storage and encryption

- Each key is one NVS blob in namespace `groky_keys`, under short NVS keys
  (`xai`, `wh_url`, `wh_auth`, `speak_tok`). NVS
  survives reboots and OTA app updates. An NVS erase or the settings
  factory reset wipes it.
- **Blob format:** `version (1 byte, =1) | nonce (12) | ciphertext | tag (16)`.
  The cipher is AES-256-GCM with a fresh random nonce on every write. The
  AAD is `version || key name`, so a blob copied to another name fails to
  decrypt. A changed byte or a wrong key also fails, and the tests flip
  every bit to check this.
- **AES key** = `HMAC-SHA256(device_secret, "groky-keystore-v1" || base_MAC)`.
  - `device_secret` is 32 bytes from `esp_fill_random()`, made on the first
    write and stored in NVS (`groky_kmeta/secret`). An existing secret is
    never replaced. If the secret is missing at boot while blobs exist,
    the blobs can never be opened, so they are cleared and a warning is
    logged.
  - `base_MAC` is the chip's factory MAC from eFuse
    (`esp_efuse_mac_get_default`).
  - HKDF is not enabled in this mbedTLS build, so the HMAC is computed
    directly over mbedTLS SHA-256.
  - The derived key stays in RAM after the first use.
- **Randomness:** the ESP32-P4 has no on-chip radio. ESP-IDF keeps its SAR
  ADC entropy source on after boot (see the IDF *Random Number Generation*
  page), so `esp_fill_random()` returns hardware random numbers.
- Nothing here burns eFuses or turns on flash encryption, secure boot or
  NVS encryption. `sdkconfig.defaults` does not enable any of them.

### What the encryption protects, and what it does not

Be clear about the limits. Without a key that lives only in eFuse,
**nothing fully protects keys against a full flash dump.**

It **does** protect against:

- casual inspection: running `strings` or a hex viewer on a flash or NVS
  partition dump, or an NVS tool listing its entries, shows no API key in
  plain text;
- a single blob copied out alone, for example from a backup of
  `groky_keys`: without the device secret it is AES-256-GCM ciphertext;
- a blob moved to another key name, or onto another device: the AAD and
  the per-device key make decryption fail;
- tampering: any changed byte fails the GCM tag.

It **does not** protect against:

- **a full flash dump of this device.** The device secret is in the same
  NVS partition as the blobs. The only other input is the base MAC, which
  is not secret. Anyone with the chip can read it (for example
  `esptool read_mac`), and even without the chip only about 24 bits of it
  are unknown once you guess which of Espressif's few vendor prefixes it
  uses, which is cheap to search.
  So a flash dump gives the keys back.
- **anyone who can run code on the board.** Secure boot is off and USB
  download mode is open, so someone with USB access can flash firmware
  that calls `key_store_get()`, or just dump the flash.
- someone with the serial console. They can set or read the setup token
  and overwrite or clear keys over the tailnet. Keys still cannot be read
  back over HTTP.
- someone on the tailnet who also has the setup token, who can overwrite
  or clear keys (but not read them).

### Stronger options (need eFuses; not enabled)

These are **one-way** changes to the chip. They are listed for the owner to
decide on. None of them is enabled here.

- **Flash encryption** (`CONFIG_SECURE_FLASH_ENC_ENABLED`): the whole flash
  is encrypted with an XTS-AES key held in eFuse, so a dump taken off the
  chip is useless. Use it with **NVS encryption**, since NVS itself is not
  covered by flash encryption.
- **NVS encryption with the HMAC eFuse scheme**
  (`CONFIG_NVS_ENCRYPTION` + `CONFIG_NVS_SEC_KEY_PROTECT_USING_HMAC`): the
  NVS keys are derived at runtime by the HMAC peripheral from an eFuse key
  that software cannot read, so no NVS key sits in flash.
- **HMAC-peripheral key derivation for this store:** replace the NVS
  device secret with `esp_hmac_calculate()` over a fixed label, using an
  eFuse key block marked for HMAC use. A flash dump would then no longer
  be enough.
- **Secure boot v2:** only signed firmware runs. This closes the "flash
  firmware that reads the keys" route. Also disable or secure USB
  download mode.

Until then, treat the stored keys as protected against casual exposure
only. Use API keys you can rotate, with limited scope.
