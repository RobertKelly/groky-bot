#!/usr/bin/env python3
"""No working dots under the face.

The face animation shows Groky is working, so the face draws no dots
below it and does not shrink or lift while working. This:
  1. compiles a small host harness against main/face_vec_raster.c and, for
     every shape, renders a few face poses with working off and with working
     on (several amounts up to 1, dots fully opaque, largest and highest),
     and requires pixel-identical 720x720 frames and equal bounding boxes;
  2. checks the rasterizer source has no dot drawing left (FVX_WORK_*,
     FVX_DOT_*, k_dot_slot) and that it ignores the pose's dot fields.
"""

from __future__ import annotations

import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

FAILED = 0

HARNESS = r"""
#include <stdio.h>
#include <string.h>

#include "face_vec_raster.h"
#include "face_vec_rig.h"
#include "face_vec_shape.h"

#define W 720
#define H 720
#define STRIP 16

static uint8_t off_buf[W * H];
static uint8_t on_buf[W * H];
static float scratch_mem[(W + 2) * STRIP + 2 * FVX_MAX_POINTS];

static void pose_for(int variant, fvr_pose_t *p)
{
    fvr_pose_neutral(p);
    switch (variant) {
    case 1: p->scale = 1.03f; break;                         /* listening */
    case 2: p->scale = 1.06f; break;                         /* wake pop */
    case 3: p->look_x = -10.0f; p->look_y = 8.0f; break;     /* gaze */
    case 4: p->blink = 0.6f; break;
    case 5: p->lid_top[0] = p->lid_top[1] = 0.5f; break;     /* sleepy */
    case 6: p->sx = 1.06f; p->sy = 0.94f; p->roll = 0.05f; break;
    default: break;
    }
}

int main(void)
{
    static const float amounts[] = {0.001f, 0.1f, 0.25f, 0.5f, 0.8f, 1.0f, 1.2f};
    fvx_scratch_t s;
    fvx_view_t v = {1.25f, W / 2.0f, H / 2.0f};
    int shape;
    int bad = 0;
    int frames = 0;
    fvx_scratch_bind(&s, scratch_mem, W, STRIP);
    for (shape = 0; shape < FVS_SHAPE_COUNT; shape++) {
        fvs_geom_t g;
        int variant;
        fvs_shape_geom(shape, &g);
        for (variant = 0; variant < 7; variant++) {
            fvr_pose_t p;
            fvx_rect_t off_box;
            size_t a;
            pose_for(variant, &p);
            if (fvx_render(&g, &p, &v, off_buf, W, H, W, NULL, &off_box, &s, NULL) != 0) {
                printf("BAD shape %d variant %d: render failed\n", shape, variant);
                bad++;
                continue;
            }
            for (a = 0; a < sizeof(amounts) / sizeof(amounts[0]); a++) {
                fvx_rect_t on_box;
                int k;
                p.dots = amounts[a];
                for (k = 0; k < FVR_DOTS; k++) {
                    p.dot_alpha[k] = 1.0f;
                    p.dot_r[k] = FVR_DOT_R_MAX;
                    p.dot_dy[k] = -FVR_DOT_RISE;
                }
                memset(on_buf, 0x77, sizeof(on_buf));
                fvx_render(&g, &p, &v, on_buf, W, H, W, NULL, &on_box, &s, NULL);
                frames++;
                if (memcmp(off_buf, on_buf, sizeof(on_buf)) != 0 || on_box.x0 != off_box.x0 ||
                    on_box.y0 != off_box.y0 || on_box.x1 != off_box.x1 || on_box.y1 != off_box.y1) {
                    printf("BAD shape %d variant %d amount %.3f\n", shape, variant, (double)amounts[a]);
                    bad++;
                }
            }
        }
    }
    printf("shapes %d frames %d bad %d\n", FVS_SHAPE_COUNT, frames, bad);
    return bad != 0;
}
"""


def expect(name: str, cond: bool) -> None:
    global FAILED
    if cond:
        print(f"ok {name}")
        return
    print(f"FAIL {name}", file=sys.stderr)
    FAILED += 1


def strip_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def check_renders(tmp: Path) -> None:
    gcc = shutil.which("gcc") or shutil.which("cc")
    if gcc is None:
        expect("a C compiler is available for the render harness", False)
        return
    src = tmp / "no_dots.c"
    exe = tmp / "no_dots"
    src.write_text(HARNESS)
    m = ROOT / "main"
    r = subprocess.run([gcc, "-Wall", "-Werror", "-O2", "-I", str(m), str(src), str(m / "face_vec_raster.c"),
                        str(m / "face_vec_shape.c"), str(m / "face_vec_rig.c"), "-o", str(exe), "-lm"],
                       capture_output=True, text=True)
    expect("the render harness compiles with -Wall -Werror", r.returncode == 0)
    if r.returncode != 0:
        print(r.stderr, file=sys.stderr)
        return
    r = subprocess.run([str(exe)], capture_output=True, text=True)
    print(r.stdout.strip().splitlines()[-1] if r.stdout.strip() else "(no output)")
    count = re.search(r"#define FVS_SHAPE_COUNT (\d+)\b", (m / "face_vec_shape.h").read_text())
    expect(f"every shape ({count.group(1) if count else '?'}) renders the same with working on and off",
           r.returncode == 0 and "bad 0" in r.stdout)
    if r.returncode != 0:
        print(r.stdout, file=sys.stderr)


def check_source() -> None:
    m = ROOT / "main"
    code = strip_comments((m / "face_vec_raster.c").read_text() + (m / "face_vec_raster.h").read_text())
    for name in ("FVX_WORK_SCALE", "FVX_WORK_LIFT", "FVX_DOT_Y", "FVX_DOT_SPACING", "FVX_DOT_POINTS",
                 "k_dot_slot"):
        expect(f"the rasterizer has no {name}", name not in code)
    raster = strip_comments((m / "face_vec_raster.c").read_text())
    expect("the rasterizer reads none of the pose's dot fields",
           re.search(r"->\s*(dots|dot_alpha|dot_r|dot_dy)\b", raster) is None)
    expect("the rasterizer does not call the dot reveal or spread",
           "fvr_dot_reveal" not in raster and "fvr_dot_spread" not in raster)


def main() -> None:
    with tempfile.TemporaryDirectory() as tmp:
        check_renders(Path(tmp))
        check_source()
    if FAILED:
        raise SystemExit(f"{FAILED} no-working-dots checks failed")
    print("no-working-dots checks passed")


if __name__ == "__main__":
    main()
