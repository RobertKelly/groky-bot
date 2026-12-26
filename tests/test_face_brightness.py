#!/usr/bin/env python3
"""Regression: every vector face shape draws at the same full brightness.

The vector face renders one A8 coverage mask per shape and applies the
colour at draw time, so every shape must:
  - reach full 255 on its body (modal body level 255, peak 255);
  - keep the same share of its body at full brightness as every other shape;
  - keep an anti-aliased edge (partial alpha between 0 and 255), about half
    way on average, not a hard or a dim edge;
  - get its colour from one draw-time recolour that does not depend on the
    shape (face_player.c color_rgb, face_vec_view.c image recolour).
All 25 shapes (the 8 originals and the 17 site shapes) are rendered by the
real host-compiled rasterizer
(tests/test_face_vec_raster.c with main/face_vec_raster.c, face_vec_shape.c
and face_vec_rig.c).
"""

from __future__ import annotations

import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
M = ROOT / "main"
W = H = 720
SHAPES = ("round", "squircle", "teardrop", "dome", "tablet", "clover", "cylinder", "pebble",
          "bean", "egg", "capsule", "hex", "gem", "crystal", "wedge", "shield", "arch",
          "cloud", "leaf", "square", "sparkle", "flower", "heart", "house", "star")
FAILED = 0


def expect(name: str, cond: bool) -> None:
    global FAILED
    print(("ok " if cond else "FAIL ") + name, file=sys.stdout if cond else sys.stderr)
    if not cond:
        FAILED += 1


def func(text: str, head: str) -> str:
    i = text.find(head)
    if i < 0:
        return ""
    return text[i: text.index("\n}\n", i)]


def body_level(np, a) -> int:
    """Modal value among pixels at or above half the peak."""
    hist = np.bincount(a.ravel(), minlength=256)
    top = int(np.nonzero(hist)[0][-1])
    lo = max(1, (top + 1) // 2)
    return lo + int(np.argmax(hist[lo:top + 1]))


def render(tmp: Path):
    import numpy as np

    exe = tmp / "test_face_vec_raster"
    subprocess.check_call(["gcc", "-Wall", "-Werror", "-O2", "-I", str(M), str(ROOT / "tests" / "test_face_vec_raster.c"),
                           str(M / "face_vec_raster.c"), str(M / "face_vec_shape.c"), str(M / "face_vec_rig.c"),
                           "-o", str(exe), "-lm"])
    dump = tmp / "idle.a8"
    subprocess.check_call([str(exe), str(dump)], stdout=subprocess.DEVNULL)
    return np.fromfile(dump, dtype=np.uint8).reshape(-1, H, W)[: len(SHAPES)]


def check_render() -> None:
    try:
        import numpy as np
    except ImportError as exc:  # CI installs numpy before the host tests
        expect(f"numpy is available ({exc})", False)
        return
    with tempfile.TemporaryDirectory() as tmp:
        faces = render(Path(tmp))
    count = re.search(r"#define FVS_SHAPE_COUNT (\d+)\b", (M / "face_vec_shape.h").read_text())
    expect(f"the rasterizer drew all {len(SHAPES)} shapes",
           faces.shape[0] == len(SHAPES) == 25 and count is not None and int(count.group(1)) == len(SHAPES))
    shares = []
    for name, a in zip(SHAPES, faces):
        lvl = body_level(np, a)
        peak = int(a.max())
        expect(f"{name}: body reaches full brightness (body level {lvl}, peak {peak})", lvl == 255 and peak == 255)
        lit = int((a > 0).sum())
        full = int((a == 255).sum())
        share = full / lit if lit else 0.0
        shares.append(share)
        edge = a[(a > 0) & (a < 255)]
        mean_edge = float(edge.mean()) if edge.size else 0.0
        expect(f"{name}: anti-aliased edge ({edge.size} partial px, mean {mean_edge:.0f})",
               edge.size > 0 and 64 <= mean_edge <= 192)
        expect(f"{name}: {share:.3f} of the lit body is at 255", share > 0.97)
    spread = max(shares) - min(shares)
    expect(f"every shape has the same full-brightness share (spread {spread:.4f} <= 0.01)", spread <= 0.01)


def check_colour_is_draw_time() -> None:
    player = (M / "face_player.c").read_text()
    rgb = func(player, "static uint32_t color_rgb(void)")
    expect("the face colour does not depend on the shape", rgb != "" and "s_shape" not in rgb)
    colours = re.search(r"k_colors\[FACE_COLOR_COUNT\] = \{(.*?)\};", (M / "face_gesture.c").read_text(), re.S)
    expect("all 10 colours are offered for every shape",
           colours is not None and len(re.findall(r'\{"\w+", 0x[0-9A-Fa-f]{6}\}', colours.group(1))) == 10
           and "#define FACE_COLOR_COUNT 10" in (M / "face_gesture.h").read_text())
    expect("the same colour goes to the vector view for every shape",
           "face_vec_view_set_color(color_rgb());" in func(player, "static void apply_theme_color(void)"))
    view = (M / "face_vec_view.c").read_text()
    expect("the vector view draws an A8 mask recoloured at draw time",
           "LV_COLOR_FORMAT_A8" in view and "lv_obj_set_style_image_recolor(s_img" in view
           and re.search(r"lv_obj_set_style_image_recolor_opa\(s_img, LV_OPA_COVER", view) is not None)
    shape_code = (M / "face_vec_shape.c").read_text() + (M / "face_vec_raster.c").read_text()
    expect("shapes carry geometry only (no per-shape colour or alpha level)",
           re.search(r"\brgb\b|\bcolou?r\b\s*=", re.sub(r"/\*.*?\*/", "", shape_code, flags=re.S)) is None)


def main() -> None:
    check_render()
    check_colour_is_draw_time()
    if FAILED:
        raise SystemExit(f"{FAILED} face brightness checks failed")
    print("face brightness checks passed")


if __name__ == "__main__":
    main()
