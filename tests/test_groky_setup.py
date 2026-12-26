#!/usr/bin/env python3
from __future__ import annotations

import json
import stat
import sys
import tempfile
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import groky_setup  # noqa: E402

FAILED = 0


def expect(name: str, cond: bool) -> None:
    global FAILED
    if cond:
        print(f"ok {name}")
        return
    print(f"FAIL {name}", file=sys.stderr)
    FAILED += 1


def port(device: str, vid: int | None, product: str = "") -> dict:
    return groky_setup.port_record(device, vid, 1, "", product, "")


def main() -> None:
    jtag = port("/dev/cu.usbmodem101", 0x303A, "USB JTAG/serial debug unit")
    uart = port("/dev/cu.wchusbserial110", 0x1A86, "USB Single Serial")
    other = port("/dev/cu.Bluetooth", None, "Bluetooth")
    chosen = groky_setup.choose_port([other, jtag], None)
    expect("single JTAG port is selected", chosen["device"] == jtag["device"])
    chosen_uart = groky_setup.choose_port([uart], None)
    expect("single UART bridge is selected", chosen_uart["device"] == uart["device"])
    try:
        groky_setup.choose_port([jtag, uart], None)
        expect("ambiguous ports require a choice", False)
    except groky_setup.SetupError as exc:
        expect("ambiguous ports require a choice", exc.code == 2 and len(exc.extra.get("ports", [])) == 2)
    explicit = groky_setup.choose_port([jtag, uart], uart["device"])
    expect("explicit port wins", explicit["device"] == uart["device"])
    try:
        groky_setup.choose_port([other], None)
        expect("missing Groky port fails", False)
    except groky_setup.SetupError:
        expect("missing Groky port fails", True)

    token = groky_setup.extract_token("setup token 0123456789abcdef0123456789abcdef\ngroky> ")
    expect("token parser reads the console line", token == "0123456789abcdef0123456789abcdef")
    vault = "VaultToken_0123456789abcdef01234567"
    expect("vault token is accepted", groky_setup.token_valid(vault))
    expect("short token is rejected", not groky_setup.token_valid("short"))
    expect("token with space is rejected", not groky_setup.token_valid("Vault Token 0123456789abcdef012345"))
    longer = groky_setup.extract_token(f"setup token {vault}\ngroky> ")
    expect("token parser reads a vault token", longer == vault)
    status = groky_setup.parse_status_line("wifi up rssi -40 ip 192.168.1.20\n")
    expect("status parser reads wifi and ip", status == {"wifi": "up", "ip": "192.168.1.20"})

    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        image = folder / "groky-flash.bin"
        image.write_bytes(b"groky-image")
        digest = groky_setup.sha256_file(image)
        groky_setup.verify_checksum(image, digest)
        expect("matching checksum is accepted", True)
        try:
            groky_setup.verify_checksum(image, "0" * 64)
            expect("wrong checksum is rejected", False)
        except groky_setup.SetupError:
            expect("wrong checksum is rejected", True)
        secret = folder / "token.txt"
        groky_setup.write_secret_file(secret, token)
        mode = stat.S_IMODE(secret.stat().st_mode)
        expect("token file is 0600", mode == 0o600)
        expect("token file holds the token", secret.read_text().strip() == token)
        expect("missing token file is empty", groky_setup.read_token_file(folder / "missing.txt") is None)
        groky_setup.write_secret_file(secret, vault)
        expect("token file supplies the vault token", groky_setup.read_token_file(secret) == vault)
        bad = folder / "bad-token.txt"
        bad.write_text("too short\n")
        try:
            groky_setup.read_token_file(bad)
            expect("invalid token file is rejected", False)
        except groky_setup.SetupError:
            expect("invalid token file is rejected", True)

        python = Path(sys.executable)
        cmd = groky_setup.esptool_cmd(python, jtag["device"], ["erase_flash"])
        expect("erase command stays on esptool", cmd[1:3] == ["-m", "esptool"] and "erase_flash" in cmd)
        try:
            groky_setup.esptool_cmd(python, jtag["device"], ["burn_efuse", "BLOCK0"])
            expect("efuse command is refused", False)
        except groky_setup.SetupError:
            expect("efuse command is refused", True)
        try:
            groky_setup.esptool_cmd(python, jtag["device"], ["write_flash", "--encrypt", "0x0", "x.bin"])
            expect("encrypted flash is refused", False)
        except groky_setup.SetupError:
            expect("encrypted flash is refused", True)

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, format: str, *args: object) -> None:
            return

        def do_GET(self) -> None:
            if self.path == "/health":
                body = json.dumps({"ok": True, "tailnet": "connecting"}).encode()
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)
                return
            if self.path == "/version":
                if self.headers.get("X-Groky-Setup-Token") != "VaultToken_0123456789abcdef01234567":
                    self.send_response(401)
                    self.end_headers()
                    return
                body = json.dumps({"version": "v20261225-ac015de", "git_sha": "ac015de"}).encode()
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)
                return
            self.send_response(404)
            self.end_headers()

    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    try:
        host, http_port = server.server_address[:2]
        health = groky_setup.fetch_json(f"http://{host}:{http_port}/health")
        expect("health has no version field", health is not None and "version" not in health)
        expect("health reports tailnet", health is not None and health.get("tailnet") == "connecting")
        denied = groky_setup.fetch_json(f"http://{host}:{http_port}/version")
        expect("version without the setup token is refused", denied is None)
        reported = groky_setup.fetch_json_auth(
            f"http://{host}:{http_port}/version", "VaultToken_0123456789abcdef01234567"
        )
        expect("version with the setup token is read", reported is not None and reported.get("version") == "v20261225-ac015de")
    finally:
        server.shutdown()
        server.server_close()

    if FAILED:
        raise SystemExit(f"{FAILED} setup checks failed")
    print("setup checks passed")


if __name__ == "__main__":
    main()
