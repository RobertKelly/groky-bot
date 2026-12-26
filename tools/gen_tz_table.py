#!/usr/bin/env python3
"""Generate main/tz_table.c and main/tz_table.h: IANA zone name -> POSIX TZ.

newlib (Groky's libc) only understands POSIX TZ strings such as
CST6CDT,M3.2.0,M11.1.0, not zone names. Every TZif v2+ file ends with a
footer: a newline, the POSIX TZ string for times after the last
transition, and a newline. This script reads that footer from the host
tzdata (default /usr/share/zoneinfo) for every zone file, adds the link
names listed in tzdata.zi ("L target link", the backward aliases such as
US/Central that some distributions no longer install as files), and writes
a table sorted by lowercased name so main/tz_setting.c can binary search
it case-insensitively.

Skipped: posixrules, localtime, Factory, leap files, *.tab, tzdata.zi and
anything that is not TZif. A zone whose footer is empty or that newlib
would mis-read (see posix_ok, the same rules as tz_posix_valid() in
main/tz_setting.c) is left out and listed in a comment.

Usage: python3 tools/gen_tz_table.py [--zoneinfo DIR] [--out-dir main] [--check]
"""

from __future__ import annotations

import argparse
import os
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

SKIP_NAMES = {"posixrules", "localtime", "Factory", "leapseconds", "leap-seconds.list", "tzdata.zi",
              "+VERSION", "SECURITY"}
SKIP_DIRS = {"posix", "right"}
NAME_RE = re.compile(r"^[A-Za-z0-9_+\-]+(/[A-Za-z0-9_+\-]+)*$")
NAME_MAX = 63  # TZ_NAME_MAX - 1 in tz_setting.h
POSIX_MAX = 63  # TZ_POSIX_MAX - 1


def footer(data: bytes) -> str | None:
    """The POSIX TZ footer of a TZif v2+ file, or None."""
    if len(data) < 44 or data[:4] != b"TZif" or data[4:5] not in (b"2", b"3", b"4"):
        return None
    if not data.endswith(b"\n"):
        return None
    start = data.rfind(b"\n", 0, len(data) - 1)
    if start < 0:
        return None
    try:
        return data[start + 1:-1].decode("ascii")
    except UnicodeDecodeError:
        return None


# ---- POSIX TZ check (mirror of tz_posix_valid in main/tz_setting.c) ------

class _P:
    def __init__(self, s: str) -> None:
        self.s = s
        self.i = 0

    def peek(self) -> str:
        return self.s[self.i] if self.i < len(self.s) else ""

    def num(self, max_digits: int, lo: int, hi: int) -> bool:
        j = self.i
        while j < len(self.s) and self.s[j].isdigit() and j - self.i < max_digits + 1:
            j += 1
        if j == self.i or j - self.i > max_digits:
            return False
        v = int(self.s[self.i:j])
        self.i = j
        return lo <= v <= hi


def _name(p: _P) -> bool:
    if p.peek() == "<":
        p.i += 1
        j = p.i
        while j < len(p.s) and (p.s[j].isascii() and (p.s[j].isalnum() or p.s[j] in "+-")):
            j += 1
        n = j - p.i
        if n < 3 or n > 10 or j >= len(p.s) or p.s[j] != ">":
            return False
        p.i = j + 1
        return True
    j = p.i
    while j < len(p.s) and p.s[j].isascii() and p.s[j].isalpha():
        j += 1
    n = j - p.i
    if n < 3 or n > 10:
        return False
    p.i = j
    return True


def _hms(p: _P, max_hours: int, signed: bool) -> bool:
    if signed and p.peek() in "+-":
        p.i += 1
    if not p.num(3 if max_hours > 99 else 2, 0, max_hours):
        return False
    for _ in range(2):
        if p.peek() != ":":
            break
        p.i += 1
        if not p.num(2, 0, 59):
            return False
    return True


def _rule(p: _P) -> bool:
    c = p.peek()
    if c == "M":
        p.i += 1
        if not p.num(2, 1, 12) or p.peek() != ".":
            return False
        p.i += 1
        if not p.num(1, 1, 5) or p.peek() != ".":
            return False
        p.i += 1
        if not p.num(1, 0, 6):
            return False
    elif c == "J":
        p.i += 1
        if not p.num(3, 1, 365):
            return False
    elif c.isdigit():
        if not p.num(3, 0, 365):
            return False
    else:
        return False
    if p.peek() == "/":
        p.i += 1
        # newlib reads the time with %hu: no sign, so no negative times.
        if not _hms(p, 167, False):
            return False
    return True


def posix_ok(s: str) -> bool:
    if not s or len(s) > POSIX_MAX:
        return False
    p = _P(s)
    if not _name(p) or not _hms(p, 24, True):
        return False
    if p.i == len(s):
        return True
    if not _name(p):
        return False
    if p.peek() not in (",", ""):
        if not _hms(p, 24, True):
            return False
    for _ in range(2):
        if p.peek() != ",":
            return False
        p.i += 1
        if not _rule(p):
            return False
    return p.i == len(s)


# ---- collection -----------------------------------------------------------

def tz_version(zi: Path) -> str:
    for f in (zi / "+VERSION",):
        if f.is_file():
            return f.read_text().strip()
    data = zi / "tzdata.zi"
    if data.is_file():
        first = data.read_text(errors="replace").splitlines()[:1]
        if first and first[0].startswith("# version "):
            return first[0][len("# version "):].strip()
    return "unknown"


def collect(zi: Path) -> tuple[dict[str, str], list[str]]:
    table: dict[str, str] = {}
    skipped: list[str] = []
    for dirpath, dirnames, filenames in os.walk(zi, followlinks=False):
        rel_dir = Path(dirpath).relative_to(zi)
        if rel_dir.parts and rel_dir.parts[0] in SKIP_DIRS:
            dirnames[:] = []
            continue
        dirnames[:] = [d for d in dirnames if not (not rel_dir.parts and d in SKIP_DIRS)]
        for fn in filenames:
            rel = (rel_dir / fn).as_posix()
            if fn in SKIP_NAMES or fn.endswith(".tab") or fn.startswith("leap") or rel in SKIP_NAMES:
                continue
            path = Path(dirpath) / fn
            try:
                real = path.resolve(strict=True)
                if zi.resolve() not in real.parents:
                    continue  # a link out of the tree (localtime)
                data = real.read_bytes()
            except OSError:
                continue
            if data[:4] != b"TZif":
                continue
            if not NAME_RE.match(rel) or len(rel) > NAME_MAX:
                skipped.append(f"{rel}: name")
                continue
            tz = footer(data)
            if tz is None or not posix_ok(tz):
                skipped.append(f"{rel}: {tz!r}")
                continue
            table[rel] = tz
    # Links named in tzdata.zi (backward aliases may not be installed as files).
    zi_file = zi / "tzdata.zi"
    if zi_file.is_file():
        for line in zi_file.read_text(errors="replace").splitlines():
            parts = line.split()
            if len(parts) != 3 or parts[0] != "L":
                continue
            target, link = parts[1], parts[2]
            if link in table or link in SKIP_NAMES:
                continue
            if target in table and NAME_RE.match(link) and len(link) <= NAME_MAX:
                table[link] = table[target]
    return table, sorted(skipped)


def c_str(s: str) -> str:
    assert all(32 <= ord(c) < 127 and c not in '"\\' for c in s), s
    return '"' + s + '"'


def render(table: dict[str, str], skipped: list[str], version: str) -> tuple[str, str]:
    names = sorted(table, key=lambda n: n.lower())
    lowered = [n.lower() for n in names]
    if len(set(lowered)) != len(lowered):
        raise SystemExit("zone names differ only in case; the table must be case-insensitive unique")
    posix = sorted(set(table.values()))
    index = {p: i for i, p in enumerate(posix)}
    if len(posix) > 65535:
        raise SystemExit("too many POSIX strings")
    head = (
        "/* Generated by tools/gen_tz_table.py from tzdata " + version + ". Do not edit. */\n"
        "#pragma once\n\n"
        "#include <stddef.h>\n"
        "#include <stdint.h>\n\n"
        "#define TZ_TABLE_TZDATA \"" + version + "\"\n"
        f"#define TZ_TABLE_COUNT {len(names)}\n"
        f"#define TZ_TABLE_POSIX_COUNT {len(posix)}\n\n"
        "typedef struct {\n"
        "    const char *name; /* IANA spelling */\n"
        "    uint16_t posix;   /* index into tz_table_posix */\n"
        "} tz_table_entry_t;\n\n"
        "/* Sorted by name, ASCII case-insensitive. Both arrays are const (flash). */\n"
        "extern const tz_table_entry_t tz_table[TZ_TABLE_COUNT];\n"
        "extern const char *const tz_table_posix[TZ_TABLE_POSIX_COUNT];\n"
    )
    lines = [
        "/* Generated by tools/gen_tz_table.py from tzdata " + version + " (the POSIX TZ",
        " * footer of each TZif file in /usr/share/zoneinfo, plus the tzdata.zi links).",
        " * Do not edit; rerun the script. */",
        '#include "tz_table.h"',
        "",
    ]
    if skipped:
        lines.append("/* Left out (no footer, or a POSIX string newlib would mis-read):")
        for s in skipped:
            lines.append(" *   " + s.replace("*/", "* /"))
        lines.append(" */")
        lines.append("")
    lines.append("const char *const tz_table_posix[TZ_TABLE_POSIX_COUNT] = {")
    for p in posix:
        lines.append(f"    {c_str(p)},")
    lines.append("};")
    lines.append("")
    lines.append("const tz_table_entry_t tz_table[TZ_TABLE_COUNT] = {")
    for n in names:
        lines.append(f"    {{{c_str(n)}, {index[table[n]]}}},")
    lines.append("};")
    return head, "\n".join(lines) + "\n"


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--zoneinfo", default="/usr/share/zoneinfo")
    ap.add_argument("--out-dir", default=str(ROOT / "main"))
    ap.add_argument("--check", action="store_true", help="fail if the files would change")
    args = ap.parse_args()
    zi = Path(args.zoneinfo)
    table, skipped = collect(zi)
    if "America/Chicago" not in table or "UTC" not in table:
        raise SystemExit(f"{zi}: no usable tzdata")
    head, body = render(table, skipped, tz_version(zi))
    out = Path(args.out_dir)
    files = {out / "tz_table.h": head, out / "tz_table.c": body}
    if args.check:
        stale = [str(p) for p, text in files.items() if not p.is_file() or p.read_text() != text]
        if stale:
            print("stale: " + ", ".join(stale), file=sys.stderr)
            return 1
        return 0
    for p, text in files.items():
        p.write_text(text)
    print(f"{len(table)} zones, {len(set(table.values()))} POSIX strings, {len(skipped)} left out")
    return 0


if __name__ == "__main__":
    sys.exit(main())
