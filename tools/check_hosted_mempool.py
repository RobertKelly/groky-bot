#!/usr/bin/env python3
"""Fail unless the streaming SDIO patch is in the tree that was just built.

The patched driver reserves both receive slots with MEM_ALLOC(8192) at
init, once. The GROKY_SLOT_RESERVE comment is only the idempotence marker.
A failed stream read is dropped. pkt_rxbuff stays an assert.
"""

from __future__ import annotations

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
GOLDEN = ROOT / "tests" / "golden" / "sdio_slot_reserve.txt"


def sdio_files() -> list[Path]:
    found = []
    for root in (ROOT, Path("/project")):
        found.extend(root.glob("managed_components/**/host/drivers/transport/sdio/sdio_drv.c"))
        found.extend(root.glob("factory/managed_components/**/host/drivers/transport/sdio/sdio_drv.c"))
    unique = []
    seen = set()
    for path in found:
        key = str(path.resolve()) if path.exists() else str(path)
        if key not in seen and path.is_file():
            seen.add(key)
            unique.append(path)
    return unique


def function_body(text: str, name: str) -> str:
    start = text.find(name)
    if start < 0:
        return ""
    brace = text.find("{", start)
    if brace < 0:
        return ""
    depth = 0
    for index in range(brace, len(text)):
        char = text[index]
        if char == "{":
            depth += 1
        elif char == "}":
            depth -= 1
            if depth == 0:
                return text[brace : index + 1]
    return ""


def audit_text(text: str) -> tuple[list[str], int]:
    body = function_body(text, "sdio_rx_get_buffer")
    golden = GOLDEN.read_text(encoding="utf-8") if GOLDEN.is_file() else ""
    reserves = text.count("GROKY_SLOT_RESERVE")
    problems = []
    if not golden:
        problems.append("missing golden reservation file")
    elif text.count(golden) != 1:
        problems.append(f"golden reservation count {text.count(golden)}, want 1")
    if reserves != 1:
        problems.append(f"slot reservation count {reserves}, want 1")
    if "slot_bytes" in text:
        problems.append("slot_bytes table replaces the two 8 KB slots")
    if "8192, 4096" in text:
        problems.append("4 KB slot is still reserved")
    if "slot stays reserved" not in text and "larger than slot" not in text:
        problems.append("slot is still freed to grow")
    if "buf_size = 0" in body:
        problems.append("failure still clears buf_size")
    if "drop rx len" not in text:
        problems.append('missing "drop rx len" dma log')
    if "drop rx, no buffer" not in text:
        problems.append('missing "drop rx, no buffer"')
    if "drop rx, pkt alloc failed" in text:
        problems.append("pkt alloc drop replaces the pkt_rxbuff assert")
    if "assert(pkt_rxbuff)" not in text:
        problems.append("pkt_rxbuff assert missing")
    if "assert(*buf)" in body or "assert(rxbuff)" in text:
        problems.append("rx buffer assert still present")
    return problems, reserves


def main() -> int:
    files = sdio_files()
    if not files:
        print("hosted sdio_drv.c was not in the build tree", file=sys.stderr)
        return 1
    failed = False
    for path in files:
        text = path.read_text(encoding="utf-8", errors="replace")
        problems, reserves = audit_text(text)
        if problems:
            failed = True
            print(f"{path}: " + "; ".join(problems), file=sys.stderr)
        else:
            print(f"hosted sdio ok: {path} reservations {reserves}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
