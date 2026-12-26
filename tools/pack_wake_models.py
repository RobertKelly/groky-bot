#!/usr/bin/env python3
from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_WAKE_DIR = ROOT / "assets" / "wake"
REQUIRED_STEMS = ("hey_groky", "hey_grok_bot")
OPTIONAL_STEMS = ("hey_grok",)
MAX_MODELS = 3
MAX_TFLITE_BYTES = 256 * 1024
MIN_TFLITE_BYTES = 1024
ARENA_MIN = 8192
ARENA_MAX = 262144
STEM_RE = re.compile(r"^[a-z][a-z0-9_]*$")
EXIT_OK = 0
EXIT_INVALID = 1
EXIT_MISSING = 2


class WakePackError(Exception):
    def __init__(self, message: str, missing: bool = False):
        super().__init__(message)
        self.missing = missing


def symbol_stem(filename: str) -> str:
    return re.sub(r"[^A-Za-z0-9]", "_", filename)


def tflite_ok(path: Path) -> None:
    size = path.stat().st_size
    if size < MIN_TFLITE_BYTES or size > MAX_TFLITE_BYTES:
        raise WakePackError(f"{path.name} is {size} bytes; wake models must be {MIN_TFLITE_BYTES}..{MAX_TFLITE_BYTES}")
    data = path.read_bytes()
    if len(data) < 8 or data[4:8] != b"TFL3":
        raise WakePackError(f"{path.name} is not a TFLite flatbuffer")


def parse_manifest(path: Path) -> dict:
    try:
        raw = json.loads(path.read_text())
    except (OSError, json.JSONDecodeError) as exc:
        raise WakePackError(f"{path.name} is not valid JSON: {exc}") from exc
    if not isinstance(raw, dict):
        raise WakePackError(f"{path.name} must be a JSON object")
    if raw.get("type") != "micro":
        raise WakePackError(f"{path.name} type must be micro")
    if raw.get("version") != 2:
        raise WakePackError(f"{path.name} version must be 2")
    wake_word = raw.get("wake_word")
    if not isinstance(wake_word, str) or not wake_word.strip():
        raise WakePackError(f"{path.name} is missing wake_word")
    model = raw.get("model")
    if not isinstance(model, str) or not model:
        raise WakePackError(f"{path.name} is missing model")
    micro = raw.get("micro")
    if not isinstance(micro, dict):
        raise WakePackError(f"{path.name} is missing micro settings")
    cutoff = micro.get("probability_cutoff")
    window = micro.get("sliding_window_size")
    arena = micro.get("tensor_arena_size")
    step = micro.get("feature_step_size")
    if not isinstance(cutoff, (int, float)) or isinstance(cutoff, bool) or not (0.0 < float(cutoff) <= 1.0):
        raise WakePackError(f"{path.name} probability_cutoff must be in (0, 1]")
    if not isinstance(window, int) or isinstance(window, bool) or window < 1 or window > 16:
        raise WakePackError(f"{path.name} sliding_window_size must be an integer 1..16")
    if not isinstance(arena, int) or isinstance(arena, bool) or arena < ARENA_MIN or arena > ARENA_MAX:
        raise WakePackError(f"{path.name} tensor_arena_size must be an integer {ARENA_MIN}..{ARENA_MAX}")
    if step != 10:
        raise WakePackError(f"{path.name} feature_step_size must be 10")
    model_name = Path(model).name
    stem = path.stem
    if model_name != f"{stem}.tflite":
        raise WakePackError(f"{path.name} model {model_name} does not match {stem}.tflite")
    milli = int(round(float(cutoff) * 1000.0))
    if milli < 1 or milli > 1000:
        raise WakePackError(f"{path.name} probability_cutoff is out of range")
    return {
        "stem": stem,
        "wake_word": wake_word,
        "model_file": model_name,
        "probability_cutoff": float(cutoff),
        "probability_cutoff_milli": milli,
        "sliding_window_size": window,
        "tensor_arena_size": arena,
        "json_path": path,
    }


def discover(wake_dir: Path) -> list[dict]:
    if not wake_dir.is_dir():
        raise WakePackError(f"{wake_dir} is missing", missing=True)
    json_files = sorted(p for p in wake_dir.glob("*.json") if p.is_file())
    tflite_files = sorted(p for p in wake_dir.glob("*.tflite") if p.is_file())
    json_stems = {p.stem for p in json_files}
    tflite_stems = {p.stem for p in tflite_files}
    missing_required = [stem for stem in REQUIRED_STEMS if stem not in json_stems or stem not in tflite_stems]
    if missing_required:
        names = ", ".join(f"{stem}.json + {stem}.tflite" for stem in missing_required)
        raise WakePackError(
            "firmware build needs trained microWakeWord models in assets/wake: " + names,
            missing=True,
        )
    unmatched_json = sorted(json_stems - tflite_stems)
    unmatched_tflite = sorted(tflite_stems - json_stems)
    if unmatched_json or unmatched_tflite:
        parts = []
        if unmatched_json:
            parts.append("JSON without TFLite: " + ", ".join(unmatched_json))
        if unmatched_tflite:
            parts.append("TFLite without JSON: " + ", ".join(unmatched_tflite))
        raise WakePackError("; ".join(parts))
    if len(json_files) > MAX_MODELS:
        raise WakePackError(f"{len(json_files)} wake models exceed the limit of {MAX_MODELS}")
    allowed = set(REQUIRED_STEMS) | set(OPTIONAL_STEMS)
    extra = sorted(json_stems - allowed)
    if extra:
        raise WakePackError(
            "unsupported wake model stem(s): "
            + ", ".join(extra)
            + "; use hey_groky, hey_grok_bot, and optional hey_grok"
        )
    order = [stem for stem in REQUIRED_STEMS + OPTIONAL_STEMS if stem in json_stems]
    models = []
    for stem in order:
        if not STEM_RE.match(stem):
            raise WakePackError(f"{stem} is not a valid wake model stem")
        manifest = parse_manifest(wake_dir / f"{stem}.json")
        tflite_path = wake_dir / f"{stem}.tflite"
        tflite_ok(tflite_path)
        manifest["tflite_path"] = tflite_path
        manifest["tflite_bytes"] = tflite_path.stat().st_size
        models.append(manifest)
    return models


def cmake_escape(path: Path) -> str:
    return str(path.resolve()).replace("\\", "/")


def write_generated(models: list[dict], out_dir: Path) -> None:
    out_dir.mkdir(parents=True, exist_ok=True)
    cmake_lines = ["set(GROKY_WAKE_TFLITE_FILES"]
    txt_lines = ["set(GROKY_WAKE_JSON_FILES"]
    header = [
        "#pragma once",
        "",
        "#include <stddef.h>",
        "#include <stdint.h>",
        "",
        "#ifdef __cplusplus",
        'extern "C" {',
        "#endif",
        "",
        "typedef struct {",
        "    const char *stem;",
        "    const uint8_t *tflite;",
        "    const uint8_t *tflite_end;",
        "    const char *json;",
        "    const char *json_end;",
        "} wake_model_blob_t;",
        "",
        "extern const wake_model_blob_t wake_model_blobs[];",
        "extern const int wake_model_blob_count;",
        "",
        "#ifdef __cplusplus",
        "}",
        "#endif",
        "",
    ]
    source = [
        '#include "wake_models_gen.h"',
        "",
    ]
    blob_rows = []
    for model in models:
        tflite_name = model["tflite_path"].name
        json_name = model["json_path"].name
        tflite_sym = symbol_stem(tflite_name)
        json_sym = symbol_stem(json_name)
        cmake_lines.append(f'    "{cmake_escape(model["tflite_path"])}"')
        txt_lines.append(f'    "{cmake_escape(model["json_path"])}"')
        source.append(f'extern const uint8_t {tflite_sym}_start[] asm("_binary_{tflite_sym}_start");')
        source.append(f'extern const uint8_t {tflite_sym}_end[] asm("_binary_{tflite_sym}_end");')
        source.append(f'extern const uint8_t {json_sym}_start[] asm("_binary_{json_sym}_start");')
        source.append(f'extern const uint8_t {json_sym}_end[] asm("_binary_{json_sym}_end");')
        blob_rows.append(
            "    {"
            + f'"{model["stem"]}", {tflite_sym}_start, {tflite_sym}_end, '
            + f"(const char *){json_sym}_start, (const char *){json_sym}_end"
            + "},"
        )
    cmake_lines.append(")")
    txt_lines.append(")")
    source.append("")
    source.append("const wake_model_blob_t wake_model_blobs[] = {")
    source.extend(blob_rows)
    source.append("};")
    source.append(f"const int wake_model_blob_count = {len(models)};")
    source.append("")
    (out_dir / "wake_embed.cmake").write_text("\n".join(cmake_lines + [""] + txt_lines) + "\n")
    (out_dir / "wake_models_gen.h").write_text("\n".join(header))
    (out_dir / "wake_models_gen.c").write_text("\n".join(source))


def status_payload(wake_dir: Path) -> dict:
    try:
        models = discover(wake_dir)
    except WakePackError as exc:
        return {"ok": False, "missing": exc.missing, "error": str(exc), "models": []}
    return {
        "ok": True,
        "missing": False,
        "error": "",
        "models": [
            {
                "stem": m["stem"],
                "wake_word": m["wake_word"],
                "probability_cutoff": m["probability_cutoff"],
                "sliding_window_size": m["sliding_window_size"],
                "tensor_arena_size": m["tensor_arena_size"],
                "tflite_bytes": m["tflite_bytes"],
            }
            for m in models
        ],
    }


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--wake-dir", type=Path, default=DEFAULT_WAKE_DIR)
    parser.add_argument("--out-dir", type=Path)
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--status", action="store_true")
    args = parser.parse_args()
    if args.status:
        payload = status_payload(args.wake_dir)
        json.dump(payload, sys.stdout)
        sys.stdout.write("\n")
        if payload["ok"]:
            raise SystemExit(EXIT_OK)
        raise SystemExit(EXIT_MISSING if payload["missing"] else EXIT_INVALID)
    try:
        models = discover(args.wake_dir)
    except WakePackError as exc:
        print(str(exc), file=sys.stderr)
        raise SystemExit(EXIT_MISSING if exc.missing else EXIT_INVALID) from exc
    if args.out_dir is not None:
        write_generated(models, args.out_dir)
    if args.check or args.out_dir is None:
        for model in models:
            print(
                f"{model['stem']}: {model['wake_word']} cutoff {model['probability_cutoff']} "
                f"window {model['sliding_window_size']} arena {model['tensor_arena_size']} "
                f"tflite {model['tflite_bytes']} bytes"
            )
        print(f"{len(models)} wake model(s) ready")


if __name__ == "__main__":
    main()
