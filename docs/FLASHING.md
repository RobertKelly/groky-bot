# Flashing Groky

This is the path for a Mac that does not have ESP-IDF installed. The 4C
image is `groky-flash.bin` from a GitHub Release, or from the CI artifact
**`groky-esp32p4`**. The 3.4C image is `groky-34c-flash.bin` from the same
Release, or from the CI artifact **`groky-esp32p4-34c`**. Each is a full
merged image, written at `0x0`. A Release also has `groky.bin` and
`groky-34c.bin`, the applications for OTA. The `factory.bin` inside each
CI artifact is only the recovery app. Flash the image that matches the
panel. The two JD9365 init tables differ.

Inside that artifact:

| File | What it is |
| --- | --- |
| `groky-flash.bin` | One image. Write it at flash offset **`0x0`**. |
| `bootloader.bin` | Second-stage bootloader, lives at `0x2000` inside the merged image. |
| `partition-table.bin` | Partition table, at `0x8000`. |
| `ota_data_initial.bin` | OTA boot selection, at `0xf000`. |
| `groky.bin` | The normal application. OTA writes this file into an OTA slot. In the merged USB image the first slot starts at `0x520000`. |
| `factory.bin` | Recovery application, at `0x20000`. The bootloader starts it when both OTA slots fail validation or rollback. |
| `srmodels.bin` | Speech models, at `0x220000`. The image is MultiNet7 English for offline commands. OTA does not rewrite it, so a model change needs one USB flash of `groky-flash.bin`. |
| `flasher_args.json` | Offsets and flash settings (`dio`, 80 MHz, 32 MB). |
| `flash_args` | The same map in the form `esptool` accepts as `@flash_args`. |

`groky-flash.bin` is produced by `tools/pack_usb_image.py`. Byte 0 of the
file is flash address 0. The ESP32-P4 bootloader itself starts at `0x2000`;
the bytes before that are padding. Do not write `bootloader.bin` at `0x0`.

When `assets/storage.bin` exists at pack time, as it does in CI and release
builds, the image includes the LittleFS `storage` partition and is 32 MB.
Without it, the image stops at the end of the application in the first OTA
slot. Writing the merged image at `0x0` also overwrites NVS, so saved Wi-Fi,
keys and the tailnet registration are erased.
`tools/pack_usb_image.py` also writes otadata that selects `ota_0`, so a
USB flash boots the normal app. An empty otadata partition would boot the
recovery app instead.

Quad flash memory-maps with 24-bit addresses. The factory app, both OTA
slots, and the model partition therefore all end at or before `0x1000000`.
The 32-bit cache option in ESP-IDF 5.5.6 is experimental, so this table
does not rely on it. LittleFS reads the storage partition with ordinary
flash reads, so that partition is the 16 MB above `0x1000000`.

The partition table for the 32 MB flash:

| Name | Offset | Size |
| --- | --- | --- |
| nvs | `0x9000` | 24 KB |
| otadata | `0xf000` | 8 KB |
| phy_init | `0x11000` | 4 KB |
| coredump | `0x12000` | 56 KB |
| factory | `0x20000` | 2 MB |
| model | `0x220000` | 3 MB |
| ota_0 | `0x520000` | 5568 KB |
| ota_1 | `0xa90000` | 5568 KB |
| storage (LittleFS) | `0x1000000` | 16 MB |

App partitions and the model partition are 64 KB aligned, and the table ends at `0x2000000`. Each OTA slot is 5,701,632 bytes. The current application image is about 3.75 MB, so the slot has spare room. The model image is about 2.63 MB and must fit in 3 MB with at least 64 KB left over.

## Bot-driven setup

`tools/groky-setup.sh` is the path a Grok Bot can run end to end. It
selects the USB serial port, installs esptool in an isolated venv,
downloads or reads `groky-flash.bin`, checks SHA-256, erases flash,
writes the merged image at `0x0`, writes `GROKY_SETUP_TOKEN` with
`keysetup set` when `--token-file` already holds it, otherwise reads the
first-boot fallback token with `keysetup token` into a `0600` file, and
can join Wi-Fi with the USB `wifi` command. See
[Set up from blank hardware](../README.md#set-up-from-blank-hardware).

## Which USB port

The 4C and 3.4C each have three USB connectors. The setup script accepts
the **USB-C UART** port or the ESP32-P4 USB-Serial-JTAG port. Manual
flashing below uses the UART port.

The [Waveshare 4C wiki](https://www.waveshare.com/wiki/ESP32-P4-WIFI6-Touch-LCD-4C)
and the [3.4C wiki](https://www.waveshare.com/wiki/ESP32-P4-WIFI6-Touch-LCD-3.4C)
number them as:

| Wiki item | Connector | Use for flashing |
| --- | --- | --- |
| 7 | USB-C, "USB TO UART" | Yes. This is the one. |
| 5 | USB-C, USB 2.0 Full Speed | Not the first-flash port. |
| 9 | USB-A, USB OTG 2.0 High Speed | No. This is the chip's high-speed USB device/host, not the console. |

The **USB TO UART** connector uses a CH343P USB-serial bridge. A flasher
that toggles DTR/RTS can enter ROM download mode without holding buttons.
Leave the other USB-C and the USB-A port unplugged for the first flash.

On a Mac the CH343 shows up in Chrome's serial picker as a WCH / USB
serial device. In Terminal it is usually `/dev/cu.wchusbserial*` or
`/dev/cu.usbmodem*`. If two serial ports appear, pick the one that
appears and disappears as you plug that USB-C cable.

## Browser flash (no toolchain)

Espressif's web flasher is [https://espressif.github.io/esptool-js/](https://espressif.github.io/esptool-js/).

It is the `esptool-js` demo (current release **v0.7.1**, November 2026).
It uses the Web Serial API in **Chrome or Edge**. The page itself says it
does not run in Safari. v0.7.0 added the ESP32-P4 flash power-on fix, and
the package ships `esp32p4` and `esp32p4-rev1` flasher stubs, so the chip
is supported. After you connect, the page reads the chip and fills the
flash-size list, which includes **32MB**.

There is a "WebUSB (CH340)" checkbox. Leave it off. On macOS the kernel
serial driver already owns WCH bridges, and WebUSB `claimInterface` fails.
Web Serial is the path that works.

1. Download the `groky-esp32p4` artifact from the workflow run and unzip
   it, or download `groky-flash.bin` from the Release.
2. Plug the Mac into the **USB-C UART** port.
3. Open the flasher in Chrome.
4. Connect and choose the CH343 serial port. The log should name an
   ESP32-P4.
5. Add `groky-flash.bin` with flash address **`0`**.
6. Set flash mode **dio**, frequency **80m**, size **32MB** (or leave size
   on `detect` if the chip reports 32MB). Those match `flasher_args.json`.
   The sdkconfig menu offers QIO; the image esptool actually writes is
   **dio**.
7. Program. Do not check "Erase all" unless a previous experiment left
   the flash in a bad state. Erasing all is safe for a first board; it
   just takes longer.

If connect or program fails with a timeout, the chip is not in download
mode. Use the button sequence below, then try again.

## BOOT and RESET

The wiki labels **BOOT** as item 17 and **RESET** as item 19.

The CH343 DTR/RTS circuit usually does this for you. When it does not:

1. Hold **BOOT**.
2. Press **RESET** once and release it.
3. Release **BOOT**.

The ROM is now in download mode. Start the flash within a few seconds.
After a successful write the flasher resets the chip and it boots.

## Command line

With ESP-IDF installed, build the main app and the recovery app, then pack
the USB image. `idf.py flash` writes the main app at the factory offset,
and that binary does not fit in the 2 MB recovery slot, so use the packed
image instead:

```bash
idf.py set-target esp32p4
idf.py build
cd factory && idf.py set-target esp32p4 && idf.py build && cd ..
python3 tools/pack_usb_image.py
python3 -m esptool --chip esp32p4 -p /dev/cu.wchusbserialXXX -b 460800 \
  write_flash --flash_mode dio --flash_freq 80m --flash_size 32MB \
  0x0 build/groky-flash.bin
```

For the 3.4C, build with `sdkconfig.defaults.34c` as in the README, pack
with `python3 tools/pack_usb_image.py --build build-34c --factory factory/build-34c/groky_factory.bin`,
and write `build-34c/groky-flash.bin`.

`monitor` is the serial log at 115200. Quit with Ctrl-].

Without ESP-IDF, a plain esptool is enough. The merged image:

```bash
python3 -m pip install esptool
python3 -m esptool --chip esp32p4 -p /dev/cu.wchusbserialXXX -b 460800 \
  write_flash --flash_mode dio --flash_freq 80m --flash_size 32MB \
  0x0 groky-flash.bin
```

Or the separate files, from the directory that contains `flash_args`:

```bash
python3 -m esptool --chip esp32p4 -p /dev/cu.wchusbserialXXX -b 460800 \
  write_flash @flash_args
```

`write_flash` is the esptool v4 spelling shipped with ESP-IDF 5.5.6.
Newer esptool accepts `write-flash` as well.

## First boot: Wi-Fi

The CI image has no Wi-Fi password baked in. On first boot Groky opens
an open SoftAP named **`Groky-`** plus the last three bytes of the MAC,
for example `Groky-A1B2C3`. Join that network from the Mac. macOS will
warn that it has no internet; stay on it anyway.

The SoftAP address is `192.168.4.1`. Provision with the proof-of-possession
header. The default value in this tree is `groky` (change it in
menuconfig before you ship a device):

```bash
curl -X POST http://192.168.4.1/provision \
  -H 'Content-Type: application/json' \
  -H 'X-Groky-Pop: groky' \
  -d '{"ssid":"your-ssid","password":"your-wifi-password"}'
```

Fields other than `ssid` and `password` are ignored.

A `200` body `{"status":"saved"}` means the credentials are in NVS. The
firmware then restarts, the SoftAP goes away, and Groky joins your
network. The curl client may report a dropped connection at the restart.
That is expected.

The next boot uses the stored SSID. A non-empty `GROKY_WIFI_SSID` in the
build overrides NVS and skips the SoftAP.

## Restore the factory firmware

If a flash leaves the board unable to boot, restore Waveshare's factory
image for that board. It is a merged 32 MB image for board revision
**3.00–3.99**. The 3.4C image is a different file. Do not write one
model's factory image onto the other.

The 4C image and the current file name are in
[Waveshare's 4C factory firmware directory](https://github.com/waveshareteam/ESP32-P4-WIFI6-Touch-LCD-XC/tree/main/firmware/ESP32-P4-WIFI6-Touch-LCD-4C).
The 3.4C image is in
[Waveshare's 3.4C factory firmware directory](https://github.com/waveshareteam/ESP32-P4-WIFI6-Touch-LCD-XC/tree/main/firmware/ESP32-P4-WIFI6-Touch-LCD-3.4C).
Use the board's USB-C UART port. Erasing flash clears NVS, including
Wi-Fi credentials and the keys stored with `PUT /v1/keys`.

Espressif's [Flash Download Tool](https://www.espressif.com/en/support/download/other-tools)
(Windows) can write the BIN at address `0x0`. The same restore with
esptool, from the directory that contains the BIN:

```bash
python -m pip install esptool
esptool.py --chip esp32p4 --port PORT erase_flash
esptool.py --chip esp32p4 --port PORT write_flash 0x0 \
  ESP32-P4-WIFI6-Touch-LCD-4C_FactoryOnly_20261106.bin
```

Replace the port and the file name with the ones you have. After the
factory image boots, flash Groky again with `groky-flash.bin` at `0x0`
as described above.

## Back up flash before a USB write

A full backup lets you put the board back exactly as it was, including NVS.
The backup holds Wi-Fi credentials, keys and tailnet node keys, so keep it
private and do not commit it.

```bash
python3 -m esptool --chip esp32p4 -p PORT -b 460800 \
  read_flash 0 0x2000000 groky-backup-32mb.bin
ls -l groky-backup-32mb.bin
sha256sum groky-backup-32mb.bin
```

The file must be exactly 33554432 bytes (32 MB). To restore it:

```bash
python3 -m esptool --chip esp32p4 -p PORT -b 460800 \
  write_flash 0x0 groky-backup-32mb.bin
```

## USB flash that changes the partition layout and keeps NVS

`tools/groky-setup.sh` erases all of flash. On a board that is already set
up, write the separate files from `flash_args` instead of the merged
`groky-flash.bin`, which overwrites NVS.

1. Back up all of flash as described above.
2. Confirm `nvs` still starts at `0x9000` in both the old and new tables.
   If it moved, use the blank-hardware path and set the board up again.
3. Erase only the ranges the new table needs for the grown `nvs` or moved
   `otadata` / `phy_init`. Do not erase the current `nvs` range.
4. Write `flash_args` at the listed offsets, reset, and check that Groky
   joins the saved Wi-Fi. `GET /v1/keys` from a tailnet machine shows key
   status.

If the board does not come back with its settings, restore the backup.

## Partition changes need USB

`POST /ota` stages an application image. `POST /ota/apply` writes it into
the inactive OTA slot. It does not move
the partition table, the factory recovery app, or the model partition.
Any change to `partitions.csv`, including the table in this tree, has to
be flashed once from USB with `groky-flash.bin` at `0x0`. After that,
app-only updates can use OTA again.

Firmware built for this table refuses `POST /ota` on a board that still
has the previous layout with 400 `{"error":"layout"}`. One USB flash of
the new `groky-flash.bin` is required before OTA can continue.

If both OTA slots fail their checksum, or rollback rejects both of them,
the bootloader starts `factory.bin`. That recovery app draws a repair
face, opens the same SoftAP provisioning page, and accepts `POST /ota`
once it has joined Wi-Fi. It does not speak. BLE provisioning is not
part of this image: the hosted Wi-Fi stack on the ESP32-C6 does not link
`wifi_prov_mgr`.

## Later updates: OTA

After the first USB flash, app updates use OTA. Send `groky.bin`, not
`groky-flash.bin`. `/ota` is accepted only from a tailnet peer, with the
setup token or the compiled speak token. Direct uploads must include
`X-Groky-Sha256`. The full push, apply, and confirm steps are in
[README.md](../README.md#ota) and [GROKY_BOT_TEMPLATE.md](GROKY_BOT_TEMPLATE.md#ota-release-updates).

The screen blanks while the image is staged or written, and the backlight
turns off before the restart. The new slot stays pending after the reboot.
It is marked valid once Wi-Fi, the HTTP server and the tailnet have been up
for 60 s, and it rolls back if that has not happened within 5 minutes.

Groky's LAN address is on your router, or in the serial log line `got ip`
after Groky joins Wi-Fi.
