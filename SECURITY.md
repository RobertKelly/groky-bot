# Security

This document describes the security model that the firmware actually implements.

## Off-device secrets

Grok Bot holds `GROKY_SETUP_TOKEN`, the xAI API key, and the Grok Bot webhook URL and secret. Those values are supplied to setup tools as environment variables or files. They are not printed, logged, or shown in chat.

## Provisioning onto Groky

1. The setup token is written once over USB with `keysetup set`. Success prints only `setup token set`.
2. Keys are pushed with `PUT /v1/keys` over the Tailscale WireGuard tunnel. The request must come from a tailnet peer on Groky's tailnet address (`100.64.0.0/10` on both ends) and carry `X-Groky-Setup-Token`. The token compare is constant-time.
3. `GET` and `PUT /v1/keys` report only which keys are set. No HTTP route returns a key value.

## On-device storage

Allowlisted keys (`xai_api_key`, `grokbot_webhook_url`, `grokbot_webhook_auth`, `speak_token`) are sealed in NVS namespace `groky_keys` with AES-256-GCM. Each write uses a fresh random nonce. The additional authenticated data is the key name plus a version byte. The AES key is `HMAC-SHA256(device_secret, "groky-keystore-v1" || base_MAC)`.

These values are stored in NVS without that wrapping:

- `device_secret` (`groky_kmeta` / `secret`)
- `setup_token` (`groky_kmeta` / `setup`)
- Wi-Fi SSID and password (`groky_wifi`)
- Tailscale node keys (`microlink`, plus the peer cache in `ml_peers`)

Flash encryption, NVS encryption, and Secure Boot are off. A full flash dump, or USB `keysetup token`, recovers those secrets.

## Communications and endpoint auth

Tailnet traffic uses WireGuard through MicroLink. Outbound calls to `api.grok.com` and to the HTTPS Grok Bot webhook use verified TLS (ESP-IDF certificate bundle and hostname check). The webhook request also sends `Authorization: Bearer <grokbot_webhook_auth>` and `X-Hub-Signature-256` (HMAC-SHA256 of the body).

Groky's HTTP server listens on port 80 in plain HTTP.

| Route | Network | Auth |
| --- | --- | --- |
| `GET`, `PUT`/`POST /v1/keys` | Tailnet only | `X-Groky-Setup-Token` |
| `POST /v1/grokbot/callback` | Tailnet only | Bearer webhook secret, stored `speak_token`, or setup token |
| `/ota`, `/ota/apply` | Tailnet only | Compiled `GROKY_SPEAK_TOKEN` or setup token |
| `/show`, `/config`, `/version` | Tailnet only | Compiled `GROKY_SPEAK_TOKEN` or setup token |
| `/v1/local`, `/v1/local/notes`, `/v1/timezone` | Tailnet only | `X-Groky-Setup-Token` |
| `POST /speak` | LAN or tailnet | Compiled token, stored `speak_token`, or setup token from a tailnet peer |
| `GET /health` | LAN or tailnet | None |
| `GET /tailscale` | LAN only | None |
| `POST /provision` | Setup SoftAP only | `X-Groky-Pop` or form field `pop` |

Admin routes reject callers that are not on the tailnet before any token is accepted.

## Updates

`/ota` is tailnet-only and authenticated. A direct upload must send `X-Groky-Sha256`, and the staged image must match that hash. Firmware images are unsigned. Rollback is enabled: a new slot stays pending until Wi-Fi, HTTP, and the tailnet stay up, and the bootloader rolls back if that does not happen.

## Known boundaries and optional hardening

- The recovery app in `factory/` opens an open SoftAP and ships with the default proof of possession `groky`. `POST /ota` on that app accepts any `https` URL after the PoP check.
- First-boot provisioning uses an open SoftAP and plain HTTP. `POST /provision` accepts `X-Groky-Pop` or form `pop`. Release images keep the default PoP `groky`.
- `POST /speak` is reachable on the LAN over plain HTTP, so a stored or compiled speak token can be observed on that network.
- `GET /health` needs no authentication and reports tailnet and OTA status, the last 20 wake and session-start events, whether that history spans a reboot, and the last crash summary (reset reason, panic string, task, PC, and backtrace addresses).
- Optional one-way chip hardening, not enabled in this tree: flash encryption, NVS encryption with an HMAC eFuse key, and Secure Boot v2.

## Reporting a problem

Open a private security advisory on this repository.
