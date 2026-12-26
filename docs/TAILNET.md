# Tailnet (MicroLink)

Groky joins your tailnet with a built-in Tailscale client. The tailnet
carries the Grok Bot webhook and its callback, `/speak`, key setup,
`/v1/local`, tailnet admin access and OTA ([LOCAL_MODE.md](LOCAL_MODE.md)).
The voice, wake and face code do not use it directly.

The client is MicroLink v2.3.0, an MIT-licensed Tailscale client for ESP32, vendored
in `components/microlink` with task stacks and queues in PSRAM. It bundles wireguard-lwip
(BSD-3-Clause, `components/microlink/components/wireguard_lwip/LICENSE`) and
an X25519 implementation (`.../crypto/refc/x25519-license.txt`). Keep those
licence files with the code.

## What it does

- Once Wi-Fi has an IP (after the speak server starts), Groky starts
  MicroLink as device **`groky`**.
- Registration is an **interactive login**. No auth key is compiled in,
  stored in NVS or asked for.
- While a login is pending, Groky shows the login link:
  - as a **QR code on the screen**, captioned "Scan to add Groky to
    Tailscale", with the link text underneath;
  - on **`http://<groky-lan-ip>/tailscale`**, as a link;
  - in the **serial log** (`tailnet: Tailscale login needed. Open https://...`).

  The link is shown only while the login is pending. It disappears from all
  three once the login completes.
- MicroLink stores the node keys in NVS (`microlink` namespace, plus a small
  peer cache in `ml_peers`), so the login is needed **once**, not on every
  boot. Do not erase NVS if you want to keep the registration.
- Status is shown in the serial log on every state change (with internal
  and DMA heap numbers), on `/tailscale`, and as one line on the settings
  **Status** page: `Tailscale: <state> [tailnet IP]`.

## Register Groky

1. Flash Groky and let it join Wi-Fi as usual.
2. After about half a minute the screen shows a QR code. Either:
   - scan it with your phone's camera, or
   - from a phone or laptop **on the same Wi-Fi**, open
     `http://<groky-lan-ip>/tailscale` and tap the link. (Groky's IP is on
     settings > Status > "Show IP address", or in your router.)
3. Log in to Tailscale in the page that opens and approve the device.
4. The QR goes away by itself. `/tailscale` and settings > Status now show
   `connected` and Groky's `100.x.y.z` tailnet IP.

The QR also goes away after 10 minutes or when you tap it. Taps on the QR
never reach the face (no listening, no settings). If you dismissed it, use
`/tailscale` instead. A new login link (for example after the old one expired)
brings the QR back. While the settings menu is open, the QR waits for it to
close.

## `/tailscale` is LAN-only

The page answers only clients on Groky's private Wi-Fi network. The
server checks both ends of the connection:

- The source must be an RFC 1918 address (10/8, 172.16/12 or 192.168/16).
- The local address must be Groky's Wi-Fi station address.
- Anything from or to the tailnet (100.64.0.0/10) is refused (403), as is a
  public source address.

The page does not need the speak token. The pure rules are in
`main/tailnet_login.c` and `tests/test_tailnet_login.c` checks them.

## Memory and failure behaviour

Upstream MicroLink puts its four task stacks in internal RAM, about 42 KiB
(ml_net_io 8, ml_derp_tx 14, ml_coord 12, ml_wg_mgr 8 KiB). With the vendored
change below, three of them (34 KiB) and the queue storage are in PSRAM;
only ml_wg_mgr's 8 KiB stack stays internal. Its large buffers
(control-plane HTTP/2 and JSON, peer tables, TLS) go to PSRAM.

- At boot, before Wi-Fi, display and HTTP, Groky holds a 24 KiB TLS DMA
  block and a 16 KiB tailnet DMA block (`dma_reserve_boot`). Later stacks
  and sockets cannot split those blocks. The tailnet start releases the
  16 KiB block so `ml_wg_mgr` and the start task can take it. A TLS
  handshake releases the 24 KiB block for the duration of the handshake.
- Before starting, Groky checks for at least 64 KiB of free internal RAM
  and a 16 KiB block (`tailnet_mem_can_start`). If either is short, it logs
  an error and leaves the tailnet off.
- Two seconds after the start, Groky checks TLS headroom: the larger of
  the largest internal DMA block and the held TLS reserve, against
  `GROKY_DMA_TLS_MIN` (16 KiB). Hardware AES failed on this board at
  7–11 KiB and succeeded from 21 KiB; a live TLS connect bottomed at
  22,528 B. A client that has already registered stays up unless that
  headroom is at or below the AES failure size (11,264 B). Voice still
  wins when DMA is too small for TLS.
- After wake, HTTP and MicroLink start, Groky logs internal free, the
  largest DMA block, the held reserves, and every task stack high-water
  mark. The host DMA budget test fails if a reserved boot cannot keep a
  16 KiB TLS block through later 4–8 KiB allocations. The firmware build
  fails if DIRAM or `groky.bin` exceeds the current slot budget.
- A failure of `microlink_init`/`microlink_start` is logged and the rest of
  the firmware carries on. `/tailscale` then shows `off` and the reason.
- A failed or stopped start is retried with backoff (2 s up to 30 s), at
  most 5 start attempts. After the fifth failure Groky stops retrying for
  that boot. A live MicroLink client is left to its own control-plane
  retries. Each start logs memory, init, start and DMA, and a periodic
  line names the current stage and the off reason.
- After give-up the face shows a small warning icon, Settings > Network
  says Tailscale is not connected, and **Retry Tailscale** starts a new
  set of attempts. A Wi-Fi reconnect or network change also resets the
  counter. Wake word and the xAI voice session keep running without the
  tailnet.
- `GET /health` reports `"tailnet":"connected"|"connecting"|"gave_up"`
  and `"tailnet_attempts"`.
- After a URL-mode OTA the new image is marked valid only after Wi-Fi,
  HTTP and the tailnet stay up for 60 s, and it rolls back at 300 s. The
  health watch logs which of those conditions is missing. If the tailnet
  gave up, `last_rollback` is `tailnet gave up after N attempts`.

The vendored MicroLink build keeps most task stacks and queues in PSRAM so
the TLS DMA floor stays available. `ml_wg_mgr` and Groky's tailnet start
task stay in internal RAM because they write NVS.

To leave the tailnet out of a build, turn off `CONFIG_GROKY_TAILNET`
(menuconfig > Groky > "Join the tailnet (MicroLink)").

## Configuration (sdkconfig.defaults)

- `CONFIG_LV_USE_QRCODE=y`: LVGL's QR widget, for the login QR.
- `# CONFIG_ML_OTA_ROLLBACK is not set`: `app_main` owns OTA rollback. A
  Groky that is not registered yet must not roll back a good update because
  the tailnet never connected.
- `CONFIG_ML_NVS_MAX_PEERS=16`: the NVS partition is 24 KB and Groky's own
  settings share it, so the peer cache is capped at about 1.5 KB.
- `CONFIG_ML_TAILSCALE_AUTH_KEY=""`: no auth key. MicroLink's config web UI
  (`CONFIG_ML_ENABLE_CONFIG_HTTPD`) stays off, so it never binds port 80
  and never reads an auth key from NVS.

## Caveats

- Watch the `microlink started` and `microlink state` heap lines in the
  serial log when the face, wake and voice load changes.
- Once connected, Groky's HTTP server can also be reached from the
  tailnet, subject to your tailnet's access policy. `/tailscale` itself
  refuses tailnet clients. `/speak`, `/show`, `/ota` and `/config` also
  take the setup token from a tailnet peer, `/ota` only fetches from a
  tailnet host, and Grok Bot answers come back to `/v1/grokbot/callback`
  on the tailnet address ([LOCAL_MODE.md](LOCAL_MODE.md)).
- MicroLink installs cJSON allocation hooks that put cJSON in PSRAM. This
  affects all cJSON users in the firmware, which mostly allocate in PSRAM
  already.
