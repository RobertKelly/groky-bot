#!/usr/bin/env python3
"""Build Groky storage assets.

Earcons are short synthesized tones. The script writes IMA-ADPCM files under
assets/sounds/ and a LittleFS image at assets/storage.bin sized for the
storage partition. That image needs the PyPI package littlefs-python (import
name littlefs). Set GROKY_STORAGE_PACK_ONLY=1 to pack the committed .adpcm
files without regenerating them.
"""

from __future__ import annotations

import json
import math
import os
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOUND_DIR = ROOT / "assets" / "sounds"
RATE = 16000
PARTITION_SIZE = 0x1000000

STEP = [
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
    50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230,
    253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
    1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327,
    3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487,
    12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767,
]
INDEX = [-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8]

PHRASES = (
    "wake",
    "done",
    "error",
    "timer",
    "offline",
    "setup",
    "updating",
)


def clamp(value: int, lo: int, hi: int) -> int:
    return lo if value < lo else hi if value > hi else value


def encode_adpcm(samples: list[int]) -> bytes:
    predictor = 0
    index = 0
    nibbles = []
    for sample in samples:
        step = STEP[index]
        diff = sample - predictor
        code = 0
        if diff < 0:
            code = 8
            diff = -diff
        if diff >= step:
            code |= 4
            diff -= step
        if diff >= step >> 1:
            code |= 2
            diff -= step >> 1
        if diff >= step >> 2:
            code |= 1
        delta = step >> 3
        if code & 4:
            delta += step
        if code & 2:
            delta += step >> 1
        if code & 1:
            delta += step >> 2
        predictor += -delta if code & 8 else delta
        predictor = clamp(predictor, -32768, 32767)
        index = clamp(index + INDEX[code], 0, 88)
        nibbles.append(code & 0x0F)
    if len(nibbles) % 2:
        nibbles.append(0)
    packed = bytearray()
    for i in range(0, len(nibbles), 2):
        packed.append((nibbles[i] & 0x0F) | ((nibbles[i + 1] & 0x0F) << 4))
    header = struct.pack("<4sIH", b"ADPC", RATE, len(samples))
    return header + bytes(packed)


def tone(freq: float, seconds: float, volume: float = 0.35) -> list[int]:
    count = int(RATE * seconds)
    return [int(math.sin(2 * math.pi * freq * i / RATE) * volume * 32767) for i in range(count)]


def pattern(kind: str) -> list[int]:
    if kind == "wake":
        return tone(880, 0.08) + tone(1320, 0.12)
    if kind == "done":
        return tone(660, 0.1) + [0] * 800 + tone(990, 0.14)
    if kind == "error":
        return tone(220, 0.18) + tone(180, 0.22)
    if kind == "timer":
        burst = tone(1400, 0.12, 0.45) + [0] * 1600
        return burst * 3
    if kind == "offline":
        return tone(330, 0.16) + tone(247, 0.2)
    if kind == "setup":
        return tone(523, 0.1) + tone(659, 0.1) + tone(784, 0.14)
    if kind == "updating":
        return tone(440, 0.08) + tone(440, 0.08) + tone(440, 0.16)
    return tone(523, 0.12) + tone(784, 0.16)


def write_littlefs() -> None:
    face_tools = ROOT / "tools" / "face"
    if str(face_tools) not in sys.path:
        sys.path.insert(0, str(face_tools))
    from check_bake_deps import require_littlefs

    LittleFS = require_littlefs()
    fs = LittleFS(block_size=4096, block_count=PARTITION_SIZE // 4096)
    fs.mkdir("/sounds")
    for path in SOUND_DIR.glob("*.adpcm"):
        with fs.open(f"/sounds/{path.name}", "wb") as handle:
            handle.write(path.read_bytes())
    image = ROOT / "assets" / "storage.bin"
    image.write_bytes(fs.context.buffer)
    print(f"wrote {image} ({image.stat().st_size} bytes)")


def main() -> None:
    if os.environ.get("GROKY_STORAGE_PACK_ONLY") == "1":
        write_littlefs()
        return
    SOUND_DIR.mkdir(parents=True, exist_ok=True)
    sizes = {}
    for name in PHRASES:
        blob = encode_adpcm(pattern(name))
        dest = SOUND_DIR / f"{name}.adpcm"
        dest.write_bytes(blob)
        sizes[name] = len(blob)
    write_littlefs()
    print("adpcm bytes", json.dumps(sizes))


if __name__ == "__main__":
    main()
