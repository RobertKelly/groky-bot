#!/usr/bin/env python3
from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import stat
import subprocess
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ESPRESSIF_VID = 0x303A
WCH_VID = 0x1A86
TOKEN_RE = re.compile(r"setup token ([!-~]{32,128})")
TOKEN_SET_RE = re.compile(r"^[!-~]{32,128}$")
PROMPT_RE = re.compile(r"groky>\s*$", re.M)
STATUS_IP_RE = re.compile(r"wifi (up|down) rssi -?\d+ ip (\d+\.\d+\.\d+\.\d+)")
FORBIDDEN_ESPTOOL = (
    "burn_efuse",
    "espefuse",
    "burn-efuse",
    "--encrypt",
    "encrypt_flash",
    "secure-boot",
    "secure_boot",
)


class SetupError(Exception):
    def __init__(self, message: str, code: int = 1, extra: dict | None = None):
        super().__init__(message)
        self.code = code
        self.extra = extra or {}


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def read_sha256_text(path: Path) -> str:
    text = path.read_text().strip().split()[0].lower()
    if not re.fullmatch(r"[0-9a-f]{64}", text):
        raise SetupError(f"{path} does not contain a SHA-256 hex digest")
    return text


def verify_checksum(image: Path, expected: str) -> None:
    got = sha256_file(image)
    if got != expected.lower():
        raise SetupError(f"{image.name} SHA-256 mismatch")


def port_record(device: str, vid: int | None, pid: int | None, manufacturer: str, product: str, serial: str) -> dict:
    return {
        "device": device,
        "vid": vid,
        "pid": pid,
        "manufacturer": manufacturer or "",
        "product": product or "",
        "serial": serial or "",
    }


def is_groky_port(port: dict) -> bool:
    vid = port.get("vid")
    product = (port.get("product") or "").lower()
    manufacturer = (port.get("manufacturer") or "").lower()
    device = (port.get("device") or "").lower()
    if vid == ESPRESSIF_VID:
        return True
    if "usb jtag" in product or "serial/jtag" in product or "usb_serial_jtag" in product:
        return True
    if vid == WCH_VID:
        return True
    if "wch" in manufacturer or "ch343" in product or "ch340" in product:
        return True
    if "wchusbserial" in device or "usbmodem" in device or "ttyacm" in device:
        return vid in (None, ESPRESSIF_VID, WCH_VID)
    return False


def choose_port(ports: list[dict], explicit: str | None) -> dict:
    candidates = [port for port in ports if is_groky_port(port)]
    if explicit:
        for port in ports:
            if port["device"] == explicit:
                return port
        raise SetupError(f"serial port {explicit} is not present", extra={"ports": ports})
    if not candidates:
        raise SetupError("no Groky USB serial port found", extra={"ports": ports})
    if len(candidates) > 1:
        raise SetupError(
            "several Groky USB serial ports found; pass --port",
            code=2,
            extra={"ports": candidates},
        )
    return candidates[0]


def list_serial_ports() -> list[dict]:
    try:
        from serial.tools import list_ports
    except ImportError as exc:
        raise SetupError("pyserial is required to list USB serial ports") from exc
    found = []
    for info in list_ports.comports():
        found.append(
            port_record(
                info.device,
                info.vid,
                info.pid,
                info.manufacturer or "",
                info.product or info.description or "",
                info.serial_number or "",
            )
        )
    return found


def venv_python(venv: Path) -> Path:
    if os.name == "nt":
        return venv / "Scripts" / "python.exe"
    return venv / "bin" / "python"


def ensure_venv(venv: Path) -> Path:
    python = venv_python(venv)
    if not python.is_file():
        subprocess.check_call([sys.executable, "-m", "venv", str(venv)])
    probe = subprocess.run(
        [str(python), "-c", "import esptool, serial"],
        capture_output=True,
        text=True,
    )
    if probe.returncode != 0:
        subprocess.check_call([str(python), "-m", "pip", "install", "-q", "esptool", "pyserial"])
    return python


def esptool_cmd(python: Path, port: str, args: list[str]) -> list[str]:
    cmd = [str(python), "-m", "esptool", "--chip", "esp32p4", "-p", port, *args]
    joined = " ".join(cmd).lower()
    for banned in FORBIDDEN_ESPTOOL:
        if banned in joined:
            raise SetupError("refusing an esptool command that would touch eFuses or flash encryption")
    return cmd


def run_esptool(python: Path, port: str, args: list[str]) -> None:
    subprocess.check_call(esptool_cmd(python, port, args))


def flash_image(python: Path, port: str, image: Path) -> None:
    run_esptool(python, port, ["erase_flash"])
    run_esptool(
        python,
        port,
        [
            "-b",
            "460800",
            "write_flash",
            "--flash_mode",
            "dio",
            "--flash_freq",
            "80m",
            "--flash_size",
            "32MB",
            "0x0",
            str(image),
        ],
    )


def download_release(dest: Path, repo: str, tag: str | None) -> tuple[Path, Path]:
    dest.mkdir(parents=True, exist_ok=True)
    image = dest / "groky-flash.bin"
    checksum = dest / "groky-flash.bin.sha256"
    gh = subprocess.run(["which", "gh"], capture_output=True, text=True)
    if gh.returncode == 0:
        cmd = ["gh", "release", "download", "--repo", repo, "--dir", str(dest), "--clobber"]
        if tag:
            cmd.insert(3, tag)
        cmd.extend(["--pattern", "groky-flash.bin", "--pattern", "groky-flash.bin.sha256"])
        subprocess.check_call(cmd)
    else:
        api = f"https://api.github.com/repos/{repo}/releases/latest" if not tag else f"https://api.github.com/repos/{repo}/releases/tags/{tag}"
        headers = {"Accept": "application/vnd.github+json", "User-Agent": "groky-setup"}
        token = os.environ.get("GH_TOKEN") or os.environ.get("GITHUB_TOKEN")
        if token:
            headers["Authorization"] = f"Bearer {token}"
        try:
            with urllib.request.urlopen(urllib.request.Request(api, headers=headers), timeout=60) as resp:
                release = json.loads(resp.read().decode())
        except urllib.error.URLError as exc:
            raise SetupError(f"could not read GitHub release metadata: {exc}") from exc
        assets = {item["name"]: item["url"] for item in release.get("assets", [])}
        for name, path in (("groky-flash.bin", image), ("groky-flash.bin.sha256", checksum)):
            if name not in assets:
                raise SetupError(f"release is missing {name}")
            class StripAuthRedirect(urllib.request.HTTPRedirectHandler):
                def redirect_request(self, req, fp, code, msg, hdrs, newurl):
                    new_req = super().redirect_request(req, fp, code, msg, hdrs, newurl)
                    if new_req is not None:
                        new_req.remove_header("Authorization")
                    return new_req
            opener = urllib.request.build_opener(StripAuthRedirect)
            req = urllib.request.Request(assets[name], headers={**headers, "Accept": "application/octet-stream"})
            with opener.open(req, timeout=300) as resp, path.open("wb") as out:
                out.write(resp.read())
    if not image.is_file() or not checksum.is_file():
        raise SetupError("download did not produce groky-flash.bin and groky-flash.bin.sha256")
    return image, checksum


def write_secret_file(path: Path, value: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    flags = os.O_WRONLY | os.O_CREAT | os.O_TRUNC
    fd = os.open(path, flags, 0o600)
    try:
        os.write(fd, (value + "\n").encode())
    finally:
        os.close(fd)
    os.chmod(path, 0o600)
    if os.name != "nt":
        mode = stat.S_IMODE(path.stat().st_mode)
        if mode != 0o600:
            raise SetupError(f"{path} permissions are {oct(mode)}, expected 0600")


def open_console(port: str, timeout: float):
    import serial

    return serial.Serial(port=port, baudrate=115200, timeout=timeout)


def read_until(ser, pattern: re.Pattern[str], timeout: float) -> str:
    deadline = time.time() + timeout
    buf = ""
    while time.time() < deadline:
        chunk = ser.read(256)
        if chunk:
            buf += chunk.decode("utf-8", "replace")
            if pattern.search(buf):
                return buf
        else:
            time.sleep(0.05)
    raise SetupError("timed out waiting for the USB console")


def console_command(ser, command: str, timeout: float = 8.0) -> str:
    ser.reset_input_buffer()
    ser.write((command + "\n").encode())
    ser.flush()
    return read_until(ser, PROMPT_RE, timeout)


def wait_for_port(preferred: str, timeout: float) -> str:
    deadline = time.time() + timeout
    last_error = "serial port did not return"
    while time.time() < deadline:
        try:
            ports = list_serial_ports()
            devices = {port["device"] for port in ports}
            if preferred in devices:
                return preferred
            chosen = choose_port(ports, None)
            return chosen["device"]
        except SetupError as exc:
            last_error = str(exc)
        time.sleep(0.5)
    raise SetupError(f"serial port did not return after flash: {last_error}")


def wait_for_console(port: str, timeout: float) -> object:
    deadline = time.time() + timeout
    last_error = "console did not appear"
    while time.time() < deadline:
        try:
            ser = open_console(port, 0.2)
            try:
                ser.write(b"\n")
                ser.flush()
                read_until(ser, PROMPT_RE, 4.0)
                return ser
            except Exception as exc:
                last_error = str(exc)
                ser.close()
        except Exception as exc:
            last_error = str(exc)
        time.sleep(0.5)
    raise SetupError(f"board did not boot to the USB console: {last_error}")


def token_valid(token: str) -> bool:
    return bool(TOKEN_SET_RE.fullmatch(token))


def extract_token(text: str) -> str:
    match = TOKEN_RE.search(text)
    if not match:
        raise SetupError("USB console did not return a setup token")
    token = match.group(1)
    if not token_valid(token):
        raise SetupError("USB console did not return a setup token")
    return token


def read_token_file(path: Path) -> str | None:
    if not path.is_file():
        return None
    token = path.read_text().strip()
    if not token:
        return None
    if not token_valid(token):
        raise SetupError("setup token is invalid")
    return token


def apply_setup_token(ser: object, token_file: Path) -> str:
    existing = read_token_file(token_file)
    if existing is not None:
        reply = console_command(ser, f"keysetup set {existing}", timeout=8.0)
        if "setup token set" not in reply:
            raise SetupError("USB console did not accept the setup token")
        write_secret_file(token_file, existing)
        return existing
    token_text = console_command(ser, "keysetup token", timeout=8.0)
    token = extract_token(token_text)
    write_secret_file(token_file, token)
    return token


def parse_status_line(text: str) -> dict:
    match = STATUS_IP_RE.search(text)
    if not match:
        return {"wifi": "unknown", "ip": ""}
    return {"wifi": match.group(1), "ip": match.group(2) if match.group(2) != "0.0.0.0" else ""}


def fetch_json(url: str, timeout: float = 3.0) -> dict | None:
    try:
        with urllib.request.urlopen(url, timeout=timeout) as resp:
            return json.loads(resp.read().decode())
    except Exception:
        return None


def fetch_json_auth(url: str, token: str, timeout: float = 3.0) -> dict | None:
    req = urllib.request.Request(url, headers={"X-Groky-Setup-Token": token})
    try:
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            return json.loads(resp.read().decode())
    except Exception:
        return None


def wait_for_wifi(ser, timeout: float) -> dict:
    deadline = time.time() + timeout
    last = {"wifi": "down", "ip": ""}
    while time.time() < deadline:
        text = console_command(ser, "status", timeout=6.0)
        last = parse_status_line(text)
        if last["wifi"] == "up" and last["ip"]:
            return last
        time.sleep(1.0)
    return last


def set_wifi(ser, ssid: str, password: str) -> None:
    quoted = ssid.replace('"', "")
    if password:
        command = f'wifi "{quoted}" "{password.replace(chr(34), "")}"'
    else:
        command = f'wifi "{quoted}"'
    reply = console_command(ser, command, timeout=8.0)
    if "wifi join started" not in reply:
        raise SetupError("USB console did not accept the wifi command")


def emit_status(payload: dict) -> None:
    print(json.dumps(payload, separators=(",", ":"), sort_keys=True))


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(prog="groky-setup")
    parser.add_argument("--port")
    parser.add_argument("--image", type=Path)
    parser.add_argument("--sha256")
    parser.add_argument("--sha256-file", type=Path)
    parser.add_argument("--download", action="store_true")
    parser.add_argument("--repo", default=os.environ.get("GROKY_REPO", ""))
    parser.add_argument("--tag")
    parser.add_argument("--token-file", type=Path)
    parser.add_argument("--wifi-ssid")
    parser.add_argument("--wifi-password-file", type=Path)
    parser.add_argument("--venv", type=Path, default=Path.home() / ".groky" / "venv")
    parser.add_argument("--download-dir", type=Path, default=Path.home() / ".groky" / "release")
    parser.add_argument("--boot-timeout", type=float, default=45.0)
    parser.add_argument("--wifi-timeout", type=float, default=40.0)
    parser.add_argument("--skip-flash", action="store_true")
    parser.add_argument("--list-ports", action="store_true")
    return parser.parse_args(argv)


def reexec_in_venv(venv: Path, argv: list[str] | None) -> Path:
    python = ensure_venv(venv)
    if Path(sys.executable).resolve() != python.resolve():
        forwarded = sys.argv[1:] if argv is None else argv
        os.execv(str(python), [str(python), str(Path(__file__).resolve()), *forwarded])
    return python


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    try:
        python = reexec_in_venv(args.venv, argv)
        ports = list_serial_ports()
        if args.list_ports:
            emit_status({"ok": True, "ports": ports})
            return 0
        if args.token_file is None:
            raise SetupError("pass --token-file")
        chosen = choose_port(ports, args.port)
        port = chosen["device"]
        image = args.image
        expected = args.sha256.lower() if args.sha256 else None
        if args.sha256_file:
            expected = read_sha256_text(args.sha256_file)
        if args.download or image is None:
            if not args.repo:
                raise SetupError("pass --repo owner/groky-bot or set GROKY_REPO to download a release")
            image, checksum_path = download_release(args.download_dir, args.repo, args.tag)
            release_sha = read_sha256_text(checksum_path)
            if expected and expected != release_sha:
                raise SetupError(f"user sha256 {expected} does not match release checksum {release_sha}")
            expected = expected or release_sha
        if image is None or not image.is_file():
            raise SetupError("pass --image groky-flash.bin or --download")
        if not expected:
            sibling = image.with_suffix(image.suffix + ".sha256")
            if sibling.is_file():
                expected = read_sha256_text(sibling)
            else:
                raise SetupError("pass --sha256 or --sha256-file, or place groky-flash.bin.sha256 beside the image")
        verify_checksum(image, expected)
        if not args.skip_flash:
            flash_image(python, port, image)
            time.sleep(2.0)
            port = wait_for_port(port, args.boot_timeout)
        ser = wait_for_console(port, args.boot_timeout)
        try:
            token = apply_setup_token(ser, args.token_file)
            wifi = {"wifi": "unknown", "ip": ""}
            if args.wifi_ssid:
                password = ""
                if args.wifi_password_file:
                    password = args.wifi_password_file.read_text().rstrip("\n")
                set_wifi(ser, args.wifi_ssid, password)
                wifi = wait_for_wifi(ser, args.wifi_timeout)
            else:
                wifi = parse_status_line(console_command(ser, "status", timeout=6.0))
            version = ""
            tailnet = ""
            health = None
            if wifi.get("ip"):
                health = fetch_json(f"http://{wifi['ip']}/health")
                if health:
                    tailnet = str(health.get("tailnet") or "")
                reported = fetch_json_auth(f"http://{wifi['ip']}/version", token)
                if reported:
                    version = str(reported.get("version") or "")
            status_text = console_command(ser, "status", timeout=6.0)
            parsed = parse_status_line(status_text)
            if parsed["ip"]:
                wifi = parsed
        finally:
            ser.close()
        emit_status(
            {
                "ok": True,
                "port": port,
                "version": version,
                "wifi": wifi.get("wifi", ""),
                "ip": wifi.get("ip", ""),
                "tailnet": tailnet,
                "health": health or {},
                "token_file": str(args.token_file),
            }
        )
        return 0
    except SetupError as exc:
        payload = {"ok": False, "error": str(exc)}
        payload.update(exc.extra)
        emit_status(payload)
        return exc.code
    except subprocess.CalledProcessError as exc:
        emit_status({"ok": False, "error": f"command failed: {exc.cmd}"})
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
