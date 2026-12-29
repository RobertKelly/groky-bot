#!/usr/bin/env python3
from __future__ import annotations

import json
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PACK = ROOT / "tools" / "pack_wake_models.py"
FAILED = 0


def expect(name: str, cond: bool) -> None:
    global FAILED
    if cond:
        print(f"ok {name}")
        return
    print(f"FAIL {name}", file=sys.stderr)
    FAILED += 1


def run_pack(args: list[str]) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [sys.executable, str(PACK), *args],
        capture_output=True,
        text=True,
    )


def write_tflite(path: Path, size: int = 2048) -> None:
    blob = bytearray(size)
    blob[4:8] = b"TFL3"
    path.write_bytes(blob)


def write_manifest(path: Path, wake_word: str, model: str, cutoff: float = 0.88) -> None:
    path.write_text(
        json.dumps(
            {
                "type": "micro",
                "wake_word": wake_word,
                "author": "test",
                "model": model,
                "trained_languages": ["en"],
                "version": 2,
                "micro": {
                    "probability_cutoff": cutoff,
                    "sliding_window_size": 5,
                    "feature_step_size": 10,
                    "tensor_arena_size": 32000,
                    "minimum_esphome_version": "2024.7.0",
                },
            }
        )
        + "\n"
    )


def seed_required(wake_dir: Path) -> None:
    write_manifest(wake_dir / "hey_groky.json", "Hey Groky", "./hey_groky.tflite", 0.81)
    write_tflite(wake_dir / "hey_groky.tflite")
    write_manifest(wake_dir / "hey_grok_bot.json", "Hey Grok Bot", "hey_grok_bot.tflite", 0.93)
    write_tflite(wake_dir / "hey_grok_bot.tflite", 4096)


def main() -> None:
    repo = run_pack(["--status", "--wake-dir", str(ROOT / "assets" / "wake")])
    payload = json.loads(repo.stdout)
    if payload["ok"]:
        expect("repo wake dir packs when the trained models are present", repo.returncode == 0)
        by_stem = {m["stem"]: m for m in payload["models"]}
        expect("repo pack includes Hey Groky", "hey_groky" in by_stem)
        expect("repo pack includes Hey Grok Bot", "hey_grok_bot" in by_stem)
        groky = by_stem.get("hey_groky") or {}
        grok_bot = by_stem.get("hey_grok_bot") or {}
        expect("repo Hey Groky label is Hey Groky", groky.get("wake_word") == "Hey Groky")
        expect("repo Hey Groky cutoff is 0.99", groky.get("probability_cutoff") == 0.99)
        expect("repo Hey Groky tflite is 62400 bytes", groky.get("tflite_bytes") == 62400)
        expect("repo Hey Grok Bot cutoff is 0.99", grok_bot.get("probability_cutoff") == 0.99)
        check = run_pack(["--check", "--wake-dir", str(ROOT / "assets" / "wake")])
        expect("repo --check succeeds with trained models", check.returncode == 0)
        expect("repo --check reports Hey Groky cutoff 0.99", "hey_groky: Hey Groky cutoff 0.99" in check.stdout)
        expect("repo --check reports Hey Grok Bot cutoff 0.99", "hey_grok_bot: Hey Grok Bot cutoff 0.99" in check.stdout)
    else:
        expect("repo wake dir reports missing models until they are added", repo.returncode == 2)
        expect("missing-model status names the required files", "hey_groky" in payload["error"] and "hey_grok_bot" in payload["error"])
        check = run_pack(["--check", "--wake-dir", str(ROOT / "assets" / "wake")])
        expect("repo --check fails until the trained models are added", check.returncode == 2)
        expect("missing-model error is printed", "hey_groky" in check.stderr and "hey_grok_bot" in check.stderr)

    with tempfile.TemporaryDirectory() as tmp:
        wake_dir = Path(tmp) / "wake"
        out_dir = Path(tmp) / "out"
        wake_dir.mkdir()
        empty = run_pack(["--check", "--wake-dir", str(wake_dir)])
        expect("an empty wake dir fails", empty.returncode == 2)

        seed_required(wake_dir)
        packed = run_pack(["--wake-dir", str(wake_dir), "--out-dir", str(out_dir), "--check"])
        expect("the two required models pack", packed.returncode == 0)
        cmake = (out_dir / "wake_embed.cmake").read_text()
        gen_c = (out_dir / "wake_models_gen.c").read_text()
        expect("generated cmake lists both tflite files", "hey_groky.tflite" in cmake and "hey_grok_bot.tflite" in cmake)
        expect("generated cmake lists both json files", "hey_groky.json" in cmake and "hey_grok_bot.json" in cmake)
        expect("generated source embeds both stems", "hey_groky" in gen_c and "hey_grok_bot" in gen_c)
        expect("generated count is 2", "wake_model_blob_count = 2" in gen_c)

        write_manifest(wake_dir / "hey_grok.json", "Hey Grok", "./hey_grok.tflite", 0.9)
        write_tflite(wake_dir / "hey_grok.tflite")
        three = run_pack(["--wake-dir", str(wake_dir), "--out-dir", str(out_dir), "--check"])
        expect("optional Hey Grok packs as a third model", three.returncode == 0)
        expect("generated count is 3", "wake_model_blob_count = 3" in (out_dir / "wake_models_gen.c").read_text())

        (wake_dir / "hey_grok.tflite").unlink()
        missing_pair = run_pack(["--check", "--wake-dir", str(wake_dir)])
        expect("a JSON without its TFLite fails", missing_pair.returncode == 1)
        expect("the unmatched JSON is named", "hey_grok" in missing_pair.stderr)

        (wake_dir / "hey_grok.json").unlink()
        write_manifest(wake_dir / "hey_groky.json", "Hey Groky", "./other.tflite")
        mismatch = run_pack(["--check", "--wake-dir", str(wake_dir)])
        expect("a manifest whose model name does not match the stem fails", mismatch.returncode == 1)

        write_manifest(wake_dir / "hey_groky.json", "Hey Groky", "./hey_groky.tflite")
        bad = wake_dir / "hey_groky.json"
        data = json.loads(bad.read_text())
        del data["micro"]["probability_cutoff"]
        bad.write_text(json.dumps(data))
        no_cutoff = run_pack(["--check", "--wake-dir", str(wake_dir)])
        expect("a manifest without probability_cutoff fails", no_cutoff.returncode == 1)

        write_manifest(wake_dir / "hey_groky.json", "Hey Groky", "./hey_groky.tflite")
        (wake_dir / "hey_groky.tflite").write_bytes(b"not-a-model")
        bad_tflite = run_pack(["--check", "--wake-dir", str(wake_dir)])
        expect("a non-TFLite blob fails", bad_tflite.returncode == 1)

        write_tflite(wake_dir / "hey_groky.tflite")
        write_manifest(wake_dir / "custom.json", "Custom", "./custom.tflite")
        write_tflite(wake_dir / "custom.tflite")
        extra = run_pack(["--check", "--wake-dir", str(wake_dir)])
        expect("an unsupported extra stem fails", extra.returncode == 1)

    if FAILED:
        raise SystemExit(f"{FAILED} failed")
    print("all passed")


if __name__ == "__main__":
    main()
