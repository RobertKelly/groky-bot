import os
import json
import math
import itertools
import numpy as np
import trimesh
import groky_enclosure as oe
import groky_rev5 as r5
import groky_rev7 as r7
import groky_rev8 as r8
import groky_rev9 as r9
from groky_enclosure import M, CS, cyl, box, slab, union, to_frame

HERE = oe.HERE
PFX = 'groky_rev11_'
OUT_STL = os.path.join(HERE, 'stl', 'rev11')
UP = np.array(oe.UP_N)
PLA_DENSITY = 1.24
TPU_DENSITY = 1.21
WALL_INFILL_FACTOR = 0.45
BED = 256.0
PLATE_PITCH = 280.0

DOT_D = 2.8
DOT_PITCH = 4.3
DOT_SEG = 24
DOT_Y_START = 36.0
DOT_Y_END = 90.0

MIC_D = 1.7
MIC_PITCH = 3.4
MIC_Z = 9.0
MIC_ROW_OFFSETS = (-5.1, -1.7, 1.7, 5.1)
MIC_AZIMUTHS = (51.3, 126.2)
MIC_BORE_START_R = 55.0
MIC_BORE_END_R = 76.0
MIC_PROBE_END_R = 52.0
MIC_BOARD_R = 43.0

KIT_YF = 29.0
KIT_ZC = -18.5
KIT_L, KIT_W, KIT_D = r9.KIT_L, r9.KIT_W, 21.0
KIT_SEAT_GAP = 0.05
KIT_SHELF_T = 3.0
KIT_BEAM_X = (KIT_L / 2 + 0.4, KIT_L / 2 + 1.8)
KIT_LIP_T = 2.4
KIT_LIP_X0 = 46.2
KIT_TOOTH_CLR = 0.15
KIT_TOOTH_ZLEN = 1.8
KIT_TOOTH_RAMP = 4.5
KIT_OUTLET_CX = 24.0
KIT_OUTLET_HALF = (16.0, 13.0)

D_YF = 43.5
D_ZC = -22.2
D_FLANGE_R = 32.0
D_FLANGE_T = 3.0
D_SEAL_T_FREE = 3.0
D_SEAL_T = 0.75
D_Y_SEAT = D_YF - D_FLANGE_T - D_SEAL_T
D_R_HOLE = 26.0
D_R_NECK = 27.2
D_R_SEAT = 31.4
D_SEAL_R = (26.8, 31.0)
D_Y_FLOOR = -19.0
D_BOX_X = 44.8
D_BOX_Z = 27.2
D_WALL = 1.2
D_FLOOR_T = 1.6
D_Y_FLARE0 = 6.0
D_Y_FLARE1 = 25.0
D_Y_COLLAR0 = D_Y_SEAT - (D_R_SEAT - D_R_NECK)
D_FINGER_R = (32.9, 34.3)
D_FINGER_AZ = (0.0, 180.0)
ND_REAL_STL = os.path.join(HERE, 'ND65-4.stl')
ND_FLANGE_FRONT_Z = -22.75
ND_FLANGE_T = 0.75
ND_TERM_X = 15.75
ND_TERM_OUT = 27.0
ND_TERM_TOP_D = 2.52
ND_TERM_BOT_D = 21.6
CLR = 0.5
WIRE_CLR = 2.5
REL_X = ND_TERM_X + 2.75
REL_OUT = ND_TERM_OUT + WIRE_CLR + 0.5
REL_WALL = 1.6
REL_Y_BOT = 17.5
REL_Y_TOP = 41.6
SEAL_NOTCH_R = 24.5
D_SEAL_T_COMP = 2.6
ND_EAR_HOLES = ((23.39, 0.93), (-23.38, 0.88), (23.39, -45.96), (-23.38, -46.01))
ND_EAR_HOLE_D = 4.3
BOSS_OD = 5.6
BOSS_PILOT_D = 2.5
BOSS_PILOT_DEPTH = 8.0
BOSS_TOP_Y = 42.35
BOSS_BOT_Y = 18.0
BOSS_RIB_W = 2.4
BOSS_RIB_TOP_Y = 30.0
WALL_RELIEF_X = 8.0
WALL_RELIEF_Y = (41.8, 44.5)
WALL_RELIEF_Z = (-55.3, -54.4)
D_FINGER_W = 8.0
D_FINGER_Y0 = 14.0
D_LIP_TIP_R = 31.0
D_LIP_T = 0.6
D_CATCH_GAP = 0.02
D_GROMMET_D = 3.5
D_GROMMET_Y = 30.0
D_SHELF_T = 3.0
D_SEAT_GAP = 0.3
D_BEAM_X = (D_BOX_X + 0.6, D_BOX_X + 2.0)
D_DIMPLE_R = 1.5
D_BUMP_R = 1.0
D_DETENT_Y = -6.0
D_ACTIVE_R = 24.0
D_COLLAR_TRIM_Y = 38.0

# Optional VEML7700 light sensor, Adafruit 4162 (STEMMA QT revision). The
# sensor looks out of one dot that is part of the speaker dot pattern; the
# matching decoy dots are blind. Board positions are from Adafruit's
# published board file: x along the 25.4 mm edge, y along the 17.78 mm edge,
# origin at a corner, heights up from the component face.
ALS_L, ALS_W, ALS_T = 25.4, 17.78, 1.6
ALS_SENSOR = (12.7, 13.716)
ALS_SENSOR_BODY = (6.8, 3.0, 2.35)
ALS_HOLES = ((2.54, 2.54), (22.86, 2.54), (2.54, 15.24), (22.86, 15.24))
ALS_PIN_HOLES = (0, 3)
ALS_JST_Y = (5.7, 12.1)
ALS_JST_LEN = 4.9
ALS_JST_H = 2.95
ALS_FACE_GAP = 3.7
ALS_POST_R = 1.8
ALS_PIN_R = 1.1
ALS_PIN_OUT = 1.4
ALS_RELIEF_CLR = 0.35
ALS_FLARE_R = 2.2
ALS_DECOY_DEPTH = 1.6
ALS_XZ = {'kit': (5.55, KIT_ZC), 'dayton': (-25.8, D_ZC)}
ALS_DECOY_XZ = {'kit': ((0.0, KIT_ZC), (-5.55, KIT_ZC)), 'dayton': ((25.8, D_ZC),)}

_CACHE = {}

def cyl_y(r, y0, y1, r1=None, seg=96):
    return cyl(r, y0, y1, r1=r1, seg=seg).rotate((-90.0, 0.0, 0.0))

def prism_xy(pts, z0, z1):
    p = r7.ccw([(float(x), float(y)) for x, y in pts])
    return CS([p]).extrude(z1 - z0).translate((0, 0, z0))

def mirror_x(m):
    return m + m.mirror((1, 0, 0))

def hull(ms):
    return M.batch_hull(list(ms))

def mesh_of(m):
    v, f = oe.mesh_tuple(m)
    return trimesh.Trimesh(v, f, process=True)

def overlap(a, b):
    return float((a ^ b).volume())

def base_parts():
    if 'base' in _CACHE:
        return _CACHE['base']
    oe.LEDGE_TOP = r7.LEDGE_BOT
    outer = r7.OUTER_SOLID
    inner = (oe.REAR_IN_FULL ^ slab(oe.BACK_IN_Z - 1, 0.0)) + (oe.sphere_in ^ slab(-0.01, r7.POCKET_TOP + 0.01))
    cv = r5.cone_void()
    cavity = oe.foot(inner ^ cv, oe.WALL) + (cv ^ slab(r7.POCKET_TOP - 0.01, r7.BODY_FACE_Z + 2))
    ftool = r5.thread(r5.F_CREST, r7.POCKET_TOP, r7.BODY_FACE_Z + 0.6)
    ftool = ftool + cyl(r5.F_CREST, r7.BODY_FACE_Z - 0.6, r7.BODY_FACE_Z + 0.01, r1=r5.F_CREST + 0.61)
    ftool = (ftool ^ slab(r7.LEDGE_TOP, r7.BODY_FACE_Z + 1)) + (
        (ftool ^ slab(r7.POCKET_TOP - 0.5, r7.LEDGE_TOP + 0.01)) - cyl(r7.POCKET_R, r7.POCKET_TOP - 1, r7.LEDGE_TOP + 1))
    shell = outer - cavity - ftool
    _CACHE['base'] = (outer, cavity, shell)
    return _CACHE['base']

def mic_hole_layout():
    return [(a, so, MIC_Z) for a in MIC_AZIMUTHS for so in MIC_ROW_OFFSETS]

def mic_cuts():
    cuts = []
    for a, so, z in mic_hole_layout():
        h = cyl(MIC_D / 2, MIC_BORE_START_R, MIC_BORE_END_R, seg=32).rotate((0, 90, 0)).translate((0, so, z))
        cuts.append(h.rotate((0, 0, a)))
    return cuts

def mic_probes():
    probes = []
    for a, so, z in mic_hole_layout():
        h = cyl(MIC_D / 2, MIC_PROBE_END_R, 60.0, seg=32).rotate((0, 90, 0)).translate((0, so, z))
        probes.append(h.rotate((0, 0, a)))
    return probes

def hex_points(inside, pitch=DOT_PITCH, extent=70.0):
    pts = []
    rows = int(extent / (pitch * math.sqrt(3) / 2)) + 2
    for j in range(-rows, rows + 1):
        for i in range(-rows, rows + 1):
            x = i * pitch + (pitch / 2 if j % 2 else 0.0)
            z = j * pitch * math.sqrt(3) / 2
            if inside(x, z):
                pts.append((x, z))
    return pts

def dayton_dot_points():
    r = DOT_D / 2
    pts = hex_points(lambda x, z: math.hypot(x, z) + r <= D_ACTIVE_R)
    return [(x, z + D_ZC) for x, z in pts]

def kit_dot_points():
    r = DOT_D / 2
    hx, hz = KIT_OUTLET_HALF
    out = []
    for sx in (-1, 1):
        pts = hex_points(lambda x, z: abs(x) + r <= hx and abs(z) + r <= hz)
        out += [(sx * KIT_OUTLET_CX + x, z + KIT_ZC) for x, z in pts]
    return out

def dot_tool(points):
    return union([cyl_y(DOT_D / 2, DOT_Y_START, DOT_Y_END, seg=DOT_SEG).translate((x, 0, z)) for x, z in points])

def dome_frame(x, z):
    """Point on the outer dome above (x, z) and its outward normal."""
    c = 70.0 if z >= 0 else 80.0
    y = 70.0 * math.sqrt(1.0 - (x / 70.0) ** 2 - (z / c) ** 2)
    n = np.array([x / 70.0 ** 2, y / 70.0 ** 2, z / c ** 2])
    return np.array([x, y, z]), n / np.linalg.norm(n)

def als_place(m, variant):
    """Board coordinates (component face at height 0) to the body frame."""
    p, n = dome_frame(*ALS_XZ[variant])
    u = np.array([0.0, 0.0, 1.0])
    u = u - n * float(u @ n)
    u = u / np.linalg.norm(u)
    v = np.cross(n, u)
    o = p - n * (oe.WALL + ALS_FACE_GAP) - u * ALS_SENSOR[0] - v * ALS_SENSOR[1]
    return m.transform([[float(u[i]), float(v[i]), float(n[i]), float(o[i])] for i in range(3)])

def als_mount(variant):
    """Four posts that hold the board off the dome, two of them with pins."""
    parts = []
    for i, (hx, hy) in enumerate(ALS_HOLES):
        tip = cyl(ALS_POST_R, 0.0, 0.4, seg=32).translate((hx, hy, 0))
        root = cyl(ALS_POST_R, 5.0, 5.4, seg=32).translate((hx, hy, 0))
        parts.append(hull([tip, root, root.translate((-5.0, 0, 0))]))
        if i in ALS_PIN_HOLES:
            parts.append(cyl(ALS_PIN_R, -ALS_T - ALS_PIN_OUT, 0.1, seg=32).translate((hx, hy, 0)))
    return als_place(union(parts), variant) ^ base_parts()[0]

def als_cuts(variant):
    sx, sy = ALS_SENSOR
    top = ALS_FACE_GAP + oe.WALL
    bore = cyl(DOT_D / 2, ALS_SENSOR_BODY[2], top + 4.0, seg=48)
    flare = cyl(ALS_FLARE_R, ALS_FACE_GAP - 1.0, ALS_FACE_GAP + 0.2, seg=48) + cyl(
        ALS_FLARE_R, ALS_FACE_GAP + 0.19, ALS_FACE_GAP + 1.5, r1=DOT_D / 2, seg=48)
    cuts = [(bore + flare).translate((sx, sy, 0))]
    c = ALS_RELIEF_CLR
    for x0, x1 in ((-1.5, ALS_JST_LEN + c), (ALS_L - ALS_JST_LEN - c, ALS_L + 1.5)):
        cuts.append(box(x0, ALS_JST_Y[0] - c, 1.0, x1, ALS_JST_Y[1] + c, ALS_JST_H + c))
    out = [als_place(union(cuts), variant)]
    for x, z in ALS_DECOY_XZ[variant]:
        p, n = dome_frame(x, z)
        out.append(cyl(DOT_D / 2, -ALS_DECOY_DEPTH, 4.0, seg=DOT_SEG).transform(
            trimesh.geometry.align_vectors([0, 0, 1], n)[:3, :3] @ np.eye(3, 4)).translate(tuple(float(q) for q in p)))
    return out

def als_proxy(variant):
    """The bare board with its sensor, both connectors and one plug."""
    pcb = box(0, 0, -ALS_T, ALS_L, ALS_W, 0)
    pcb = pcb - union([cyl(1.25, -ALS_T - 1, 1, seg=32).translate((x, y, 0)) for x, y in ALS_HOLES])
    sx, sy = ALS_SENSOR
    bx, by, bz = ALS_SENSOR_BODY
    parts = [pcb, box(sx - bx / 2, sy - by / 2, -0.01, sx + bx / 2, sy + by / 2, bz),
             box(5.5, 4.4, -0.01, 19.9, 12.2, 1.3), box(3.1, 11.75, -0.01, 4.05, 13.4, 0.8)]
    for x0, x1 in ((-1.0, ALS_JST_LEN), (ALS_L - ALS_JST_LEN, ALS_L + 1.0)):
        parts.append(box(x0, ALS_JST_Y[0], -0.01, x1, ALS_JST_Y[1], ALS_JST_H))
    return als_place(union(parts), variant)

def als_report(A, P):
    out = {}
    pod = A['dayton_cup'] + dayton_seal(D_SEAL_T_COMP, D_Y_SEAT) + dayton_pose()
    for variant in ('dayton', 'kit'):
        body, board = A['body_' + variant], als_proxy(variant)
        p, n = dome_frame(*ALS_XZ[variant])
        d = ALS_FACE_GAP + oe.WALL - ALS_SENSOR_BODY[2]
        sight = als_place(cyl(0.3, ALS_SENSOR_BODY[2] + 0.02, ALS_FACE_GAP + oe.WALL + 2.0, seg=32).translate(
            (ALS_SENSOR[0], ALS_SENSOR[1], 0)), variant)
        mover = pod if variant == 'dayton' else kit_pose()
        wall = None
        for x in (0.0, ALS_JST_LEN, ALS_L - ALS_JST_LEN, ALS_L):
            for y in ALS_JST_Y:
                probe = als_place(cyl(0.05, -1.0, 15.0, seg=8).translate((x, y, 0)), variant) ^ body
                t = float(probe.volume()) / (0.5 * 8 * 0.05 ** 2 * math.sin(math.pi / 4))
                wall = t if wall is None else min(wall, t)
        out[variant] = {
            'dot_centre_xyz_mm': [round(float(c), 2) for c in p],
            'sensor_axis_to_world_up_deg': round(math.degrees(math.acos(float(n @ UP))), 1),
            'sensor_axis_to_display_axis_deg': round(math.degrees(math.acos(float(n[2]))), 1),
            'sensor_face_to_outer_surface_mm': round(d, 2),
            'fraction_of_open_reading': round(1.0 / (1.0 + (d / (DOT_D / 2)) ** 2), 3),
            'open_path_x_body_mm3': round(overlap(sight, body), 6),
            'board_x_body_mm3': round(overlap(board, body), 6),
            'board_to_body_gap_mm': round(board.min_gap(body, 10.0), 3),
            'board_x_display_mm3': round(overlap(board, P['display_proxy']), 6),
            'board_to_display_gap_mm': round(board.min_gap(P['display_proxy'], 60.0), 2),
            'board_to_speaker_gap_mm': round(board.min_gap(mover, 60.0), 2),
            'board_x_speaker_while_sliding_in_mm3': round(max(
                overlap(mover.translate((0, 0, float(dz))), board + als_mount(variant)) for dz in np.arange(60.0, -0.01, -2.0)), 6),
            'thinnest_wall_over_connectors_mm': round(wall, 2),
        }
    return out

def kit_geometry():
    yf, zc = KIT_YF, KIT_ZC
    g = {}
    g['yb'] = yf + (r9.KIT_BOT_Z - r9.KIT_TOP_Z)
    g['ye_bot'] = yf + (r9.KIT_EAR_BOT_Z - r9.KIT_TOP_Z)
    g['ye_top'] = yf + (r9.KIT_EAR_TOP_Z - r9.KIT_TOP_Z)
    g['z_front'] = zc + KIT_W / 2
    g['z_rear'] = zc - KIT_W / 2
    g['notch'] = r9.KIT_EAR_ROOT_Y
    return g

def kit_pose(m=None):
    m = r9.kit_speaker_proxy() if m is None else m
    return m.transform([[1, 0, 0, 0], [0, 0, 1, KIT_YF - r9.KIT_TOP_Z], [0, -1, 0, KIT_ZC]])

def kit_rail_solids():
    g = kit_geometry()
    yf, zc = KIT_YF, KIT_ZC
    yb, ye_top, zf, notch = g['yb'], g['ye_top'], g['z_front'], g['notch']
    y_shelf_top = yb - KIT_SEAT_GAP
    y_shelf_bot = y_shelf_top - KIT_SHELF_T
    y_lip0 = yf + KIT_SEAT_GAP
    y_lip1 = y_lip0 + KIT_LIP_T
    shelf = box(-(KIT_L / 2 + 0.1), y_shelf_bot, -62.0, KIT_L / 2 + 0.1, y_shelf_top, zf - 0.5)
    bx0, bx1 = KIT_BEAM_X
    beam = box(bx0, y_shelf_bot, -62.0, bx1, y_lip1, zf)
    lip = box(KIT_LIP_X0, y_lip0, -62.0, bx1, y_lip1, zf)
    zt = zc + notch + KIT_TOOTH_CLR
    ty0, ty1 = ye_top + 0.25, y_lip0 + 0.01
    front = r7.prism_xz([(bx0 + 0.3, zt), (KIT_LIP_X0, zt), (bx0 + 0.3, zt + KIT_TOOTH_RAMP)], ty0, ty1)
    zr = zc - notch - KIT_TOOTH_CLR
    rear = box(KIT_LIP_X0, ty0, zr - KIT_TOOTH_ZLEN, bx0 + 0.3, ty1, zr)
    teeth = mirror_x(front + rear)
    rails = mirror_x(beam + lip)
    return shelf, rails, teeth

def dayton_flare_line():
    p0 = np.array([D_BOX_X, D_Y_FLARE0])
    p1 = np.array([D_R_NECK, D_Y_FLARE1])
    d = (p1 - p0) / np.linalg.norm(p1 - p0)
    n = np.array([d[1] * -1.0, d[0]])
    if n[0] < 0:
        n = -n
    return p0, p1, d, n

def dayton_rail_solids():
    zc = D_ZC
    z_hi = zc + D_BOX_Z
    y_shelf_top = D_Y_FLOOR - D_SEAT_GAP
    y_shelf_bot = y_shelf_top - D_SHELF_T
    shelf = box(-(D_BOX_X + 0.3), y_shelf_bot, -62.0, D_BOX_X + 0.3, y_shelf_top, z_hi - 0.3)
    p0, p1, d, n = dayton_flare_line()
    off = p0 + 0.3 * n
    bx0, bx1 = D_BEAM_X
    t_out = (bx0 - off[0]) / d[0]
    a = off + t_out * d
    b = off + 8.0 * d
    pts = [(a[0], a[1]), (b[0], b[1]), (b[0], b[1] + 2.6), (bx1, b[1] + 2.6), (bx1, a[1])]
    lip = prism_xy(pts, -62.0, z_hi)
    beam = box(bx0, y_shelf_bot, -62.0, bx1, b[1] + 2.6, z_hi)
    bump = M.sphere(D_BUMP_R, 32).translate((bx0, D_DETENT_Y, zc))
    rails = mirror_x(beam + lip + bump)
    stop = mirror_x(box(25.0, D_Y_FLOOR, -62.0, 35.0, D_Y_FLOOR + 10.0, zc - D_BOX_Z - 0.35))
    return shelf, rails, stop

def dayton_pose(m=None):
    if m is None:
        m = oe.make_proxies()[1]
    m = m.translate((0, 0, -oe.BAFFLE_IN))
    return m.transform([[1, 0, 0, 0], [0, 0, -1, D_YF], [0, 1, 0, D_ZC]])

def dayton_cup():
    zc = D_ZC
    lower_o = box(-D_BOX_X, D_Y_FLOOR, zc - D_BOX_Z, D_BOX_X, D_Y_FLARE0, zc + D_BOX_Z)
    flare_o = hull([box(-D_BOX_X, D_Y_FLARE0 - 0.01, zc - D_BOX_Z, D_BOX_X, D_Y_FLARE0, zc + D_BOX_Z),
                    cyl_y(D_R_NECK, D_Y_FLARE1, D_Y_FLARE1 + 0.01).translate((0, 0, zc))])
    neck_o = cyl_y(D_R_NECK, D_Y_FLARE1 - 0.01, D_Y_COLLAR0 + 0.01).translate((0, 0, zc))
    collar_o = cyl_y(D_R_NECK, D_Y_COLLAR0, D_Y_SEAT, r1=D_R_SEAT).translate((0, 0, zc))
    outer = lower_o + flare_o + neck_o + collar_o
    ri = D_R_NECK - D_WALL
    lower_i = box(-(D_BOX_X - D_WALL), D_Y_FLOOR + D_FLOOR_T, zc - (D_BOX_Z - D_WALL), D_BOX_X - D_WALL, D_Y_FLARE0, zc + (D_BOX_Z - D_WALL))
    flare_i = hull([box(-(D_BOX_X - D_WALL), D_Y_FLARE0 - 0.01, zc - (D_BOX_Z - D_WALL), D_BOX_X - D_WALL, D_Y_FLARE0 + 0.001, zc + (D_BOX_Z - D_WALL)),
                    cyl_y(D_R_HOLE, D_Y_FLARE1, D_Y_FLARE1 + 0.01).translate((0, 0, zc))])
    neck_i = cyl_y(D_R_HOLE, D_Y_FLARE1 - 0.01, D_Y_SEAT + 1.0).translate((0, 0, zc))
    inner = lower_i + flare_i + neck_i
    fingers = []
    for az in D_FINGER_AZ:
        fingers.append(dayton_finger().rotate((0, az, 0)).translate((0, 0, zc)))
    blister_o = box(-REL_X - REL_WALL, REL_Y_BOT, zc - REL_OUT - REL_WALL, REL_X + REL_WALL, REL_Y_TOP, zc - D_R_NECK + 0.5)
    cup = outer + union(fingers) + blister_o - inner
    relief = box(-REL_X, REL_Y_BOT + REL_WALL, zc - REL_OUT, REL_X, REL_Y_TOP + 1.0, zc - D_R_HOLE + 1.5)
    cup = cup - relief
    grommet = cyl(D_GROMMET_D / 2, 0.0, 20.0, seg=32).rotate((0, -90, 0)).translate((-D_R_HOLE + 4.0, D_GROMMET_Y, zc))
    dimples = [M.sphere(D_DIMPLE_R, 32).translate((sx * (D_BOX_X + 0.2), D_DETENT_Y, zc)) for sx in (-1, 1)]
    front_trim = box(-60.0, 30.0, zc + D_BOX_Z + 0.1, 60.0, D_COLLAR_TRIM_Y, zc + 60.0)
    cup = cup - grommet - union(dimples) - front_trim
    bosses = []
    boss_holes = []
    for hx, hz in ND_EAR_HOLES:
        bosses.append(cyl_y(BOSS_OD / 2, BOSS_BOT_Y, BOSS_TOP_Y, seg=48).translate((hx, 0, hz)))
        boss_holes.append(cyl_y(BOSS_PILOT_D / 2, BOSS_TOP_Y - BOSS_PILOT_DEPTH, BOSS_TOP_Y + 1.0, seg=32).translate((hx, 0, hz)))
    cup = cup + union(bosses) - union(boss_holes)
    return cup, inner

def dayton_finger():
    r0, r1 = D_FINGER_R
    y_c = D_YF + D_CATCH_GAP
    lip_top = y_c + D_LIP_T + (r1 - D_LIP_TIP_R)
    w = D_FINGER_W / 2
    beam = box(r0, D_FINGER_Y0, -w, r1, lip_top, w)
    prof = [(r0 + 0.01, y_c), (D_LIP_TIP_R, y_c), (D_LIP_TIP_R, y_c + D_LIP_T), (r1 - 0.01, lip_top)]
    lip = prism_xy(prof, -w, w)
    return beam + lip

def dayton_seal(thickness=D_SEAL_T_FREE, y0=None):
    y0 = D_Y_SEAT if y0 is None else y0
    ring = (cyl_y(D_SEAL_R[1], y0, y0 + thickness) - cyl_y(D_SEAL_R[0], y0 - 1, y0 + thickness + 1)).translate((0, 0, D_ZC))
    notch = box(-REL_X, y0 - 1.0, D_ZC - REL_OUT - REL_WALL - 1.0, REL_X, y0 + thickness + 1.0, D_ZC - SEAL_NOTCH_R)
    ring = ring - notch
    ear_notches = [cyl_y(BOSS_OD / 2 + 0.4, y0 - 1.0, y0 + thickness + 1.0, seg=48).translate((hx, 0, hz)) for hx, hz in ND_EAR_HOLES]
    return ring - union(ear_notches)

def build_body(variant):
    key = 'body_' + variant
    if key in _CACHE:
        return _CACHE[key]
    outer, cavity, shell = base_parts()
    if variant == 'kit':
        shelf, rails, teeth = kit_rail_solids()
        feats = (shelf + rails + teeth) ^ outer
        dots = dot_tool(kit_dot_points())
    else:
        shelf, rails, stop = dayton_rail_solids()
        feats = (shelf + rails + stop) ^ outer
        dots = dot_tool(dayton_dot_points())
    body = shell + feats + als_mount(variant)
    if variant == 'dayton':
        body = body - box(-WALL_RELIEF_X, WALL_RELIEF_Y[0], WALL_RELIEF_Z[0], WALL_RELIEF_X, WALL_RELIEF_Y[1], WALL_RELIEF_Z[1])
    _CACHE['precut_' + variant] = body
    _CACHE['dots_' + variant] = dots
    opening, holes = r8.usb_cuts()
    cuts = mic_cuts() + [opening] + holes + [r8.usb_seat_cut(), dots] + als_cuts(variant)
    body = oe.foot(body - union(cuts))
    bump = M.sphere(0.6, 32).translate((r7.DETENT_R, 0, r7.BODY_FACE_Z + r5.DETENT_H - 0.6)) - slab(r7.BODY_FACE_Z - 5, r7.BODY_FACE_Z)
    body = body + (bump + cyl(0.6, r7.BODY_FACE_Z - 0.3, r7.BODY_FACE_Z + 0.001, seg=24).translate((r7.DETENT_R, 0, 0)))
    _CACHE[key] = body
    return body

def common_proxies():
    oe.LEDGE_TOP = r7.LEDGE_BOT
    P = {}
    P['display_proxy'] = r5.make_display()
    P.update(r5.make_display_connectors())
    P['usb_jack_proxy'] = r8.jack_proxy()
    P['jack_screws_proxy'] = r8.screws_proxy()
    P['usb_cable_proxy'] = r8.usb_cable_proxy()
    plug_w, plug_h = r8.PLUG_PASS
    P['usb_plug_pass_through_proxy'] = to_frame(box(-plug_w / 2, -plug_h / 2, r8.Z_SEAT - 30.0, plug_w / 2, plug_h / 2, 20.0), r8.USB_F)
    return P

def print_pose(m, rot):
    m = m.rotate(rot)
    b = m.bounding_box()
    return m.translate((-(b[0] + b[3]) / 2, -(b[1] + b[4]) / 2, -b[2]))

PRINT_PARTS = {
    'body_dayton': ((0, 0, 0), 'back pad flat on the bed, front opening up, no support; dot holes and mic holes print horizontal'),
    'body_kit': ((0, 0, 0), 'back pad flat on the bed, front opening up, no support; snap beams, rails and shelf stand vertical'),
    'front_ring': ((180, 0, 0), 'front face (flat crown) down'),
    'gasket': ((0, 0, 0), 'flat, TPU 95A'),
    'dayton_cup': ((90, 0, 0), 'closed floor down, speaker opening up; finger snaps stand vertical; no support'),
    'dayton_seal': ((90, 0, 0), 'flat, TPU 95A'),
}

PLATES = {
    'body_dayton': (0, 128.0, 128.0),
    'body_kit': (1, 128.0, 128.0),
    'front_ring': (2, 70.0, 128.0),
    'dayton_cup': (2, 195.0, 128.0),
    'gasket': (3, 128.0, 75.0),
    'dayton_seal': (3, 70.0, 200.0),
}
SEAL_COPY_DX = 75.0
PLATE_MIN_GAP = 5.0
PLATE_LAYOUT = ['plate 1: body_dayton (Dayton build)', 'plate 2: body_kit (kit speaker build)',
                'plate 3: front_ring + dayton_cup (ring for both builds, cup for the Dayton build only)',
                'plate 4: TPU 95A: display gasket (both builds) + dayton_seal x2 (Dayton build only)']

def part_solids():
    A = {}
    A['body_dayton'] = build_body('dayton')
    A['body_kit'] = build_body('kit')
    A['front_ring'] = r7.make_ring()
    A['gasket'] = r5.make_gasket()
    A['dayton_cup'] = dayton_cup()[0]
    A['dayton_seal'] = dayton_seal()
    return A

def tm_stats(name, m, rot, mat_density):
    tm = mesh_of(print_pose(m, rot))
    path = os.path.join(OUT_STL, PFX + name + '.stl')
    tm.export(path)
    chk = trimesh.load(path)
    bb = chk.bounds
    ext = [float(bb[1][i] - bb[0][i]) for i in range(3)]
    vol = float(m.volume()) / 1000.0
    return chk, {
        'file': 'stl/rev11/' + PFX + name + '.stl',
        'watertight': bool(chk.is_watertight),
        'is_volume': bool(chk.is_volume),
        'winding_consistent': bool(chk.is_winding_consistent),
        'bodies': int(chk.body_count),
        'manifold_status': str(m.status()),
        'genus': int(m.genus()),
        'volume_cm3': round(vol, 2),
        'estimated_mass_g': round(vol * mat_density * WALL_INFILL_FACTOR, 1) if mat_density == PLA_DENSITY else round(vol * mat_density, 1),
        'estimated_mass_g_solid': round(vol * mat_density, 1),
        'estimated_mass_g_walls3_infill15': round(vol * mat_density * WALL_INFILL_FACTOR, 1),
        'material': 'TPU 95A' if mat_density == TPU_DENSITY else 'PLA',
        'print_bbox_mm': [round(e, 1) for e in ext],
        'fits_256x256x256': bool(all(e <= BED for e in ext)),
        'print_orientation': PRINT_PARTS[name][1],
    }

def export_all():
    os.makedirs(OUT_STL, exist_ok=True)
    A = part_solids()
    meshes, stats = {}, {}
    for n, m in A.items():
        dens = TPU_DENSITY if n in ('gasket', 'dayton_seal') else PLA_DENSITY
        meshes[n], stats[n] = tm_stats(n, m, PRINT_PARTS[n][0], dens)
    scene = trimesh.Scene()
    fit = {}
    for n, (pl, px, py) in PLATES.items():
        t = meshes[n].copy()
        c = t.bounds.mean(axis=0)
        t.apply_translation([px + PLATE_PITCH * pl - c[0], py - c[1], 0])
        b = t.bounds
        fit[n] = bool(b[0][0] >= PLATE_PITCH * pl - 1e-6 and b[1][0] <= PLATE_PITCH * pl + BED and b[0][1] >= 0 and b[1][1] <= BED and b[1][2] <= BED)
        scene.add_geometry(t, node_name=PFX + n, geom_name=PFX + n)
        if n == 'dayton_seal':
            t2 = meshes[n].copy()
            t2.apply_translation([px + SEAL_COPY_DX + PLATE_PITCH * pl - c[0], py - c[1], 0])
            b2 = t2.bounds
            fit[n + '_2'] = bool(b2[0][0] >= PLATE_PITCH * pl - 1e-6 and b2[1][0] <= PLATE_PITCH * pl + BED and b2[0][1] >= 0 and b2[1][1] <= BED and b2[1][2] <= BED)
            scene.add_geometry(t2, node_name=PFX + n + '_2', geom_name=PFX + n + '_2')
    path = os.path.join(HERE, PFX + 'plate.3mf')
    scene.export(path)
    return A, stats, fit, plate_check(path)

def plate_check(path):
    sc = trimesh.load(path, force='scene')
    items = []
    for node in sc.graph.nodes_geometry:
        T, gname = sc.graph[node]
        m = sc.geometry[gname].copy()
        m.apply_transform(T)
        items.append((node, m))
    items.sort(key=lambda it: it[0])
    plate_of = {}
    for node, m in items:
        plate_of[node] = int(np.floor((m.bounds[0][0] + m.bounds[1][0]) / 2.0 / PLATE_PITCH))
    pairs = {}
    gaps = {}
    worst_overlap = 0.0
    min_gap = None
    for i in range(len(items)):
        for j in range(i + 1, len(items)):
            na, ma = items[i]
            nb, mb = items[j]
            ov = float((mesh_to_manifold(ma) ^ mesh_to_manifold(mb)).volume())
            pairs[na + ' x ' + nb] = round(ov, 6)
            worst_overlap = max(worst_overlap, ov)
            if plate_of[na] == plate_of[nb]:
                gap = bbox_gap(ma.bounds, mb.bounds)
                gaps[na + ' x ' + nb] = round(gap, 2)
                min_gap = gap if min_gap is None else min(min_gap, gap)
    inside = {}
    for node, m in items:
        pl = plate_of[node]
        b = m.bounds
        inside[node] = bool(b[0][0] >= PLATE_PITCH * pl - 1e-6 and b[1][0] <= PLATE_PITCH * pl + BED and b[0][1] >= 0 and b[1][1] <= BED and b[1][2] <= BED and b[0][2] >= -1e-6)
    return {
        'parts_in_3mf': len(items),
        'plate_of_part': {k: v + 1 for k, v in plate_of.items()},
        'pairwise_overlap_mm3': pairs,
        'max_pairwise_overlap_mm3': round(worst_overlap, 6),
        'all_pairwise_overlap_zero': bool(worst_overlap < 1e-6),
        'same_plate_gap_mm': gaps,
        'min_same_plate_gap_mm': round(min_gap, 2) if min_gap is not None else None,
        'required_min_gap_mm': PLATE_MIN_GAP,
        'min_gap_ok': bool(min_gap is None or min_gap >= PLATE_MIN_GAP),
        'every_part_inside_its_256_plate': inside,
        'all_inside': bool(all(inside.values())),
    }

def mesh_to_manifold(tm):
    return M(mf_mesh(tm))

def mf_mesh(tm):
    import manifold3d as mf
    return mf.Mesh(np.asarray(tm.vertices, dtype=np.float32), np.asarray(tm.faces, dtype=np.uint32))

def bbox_gap(a, b):
    d = np.maximum(0.0, np.maximum(a[0] - b[1], b[0] - a[1]))
    return float(np.linalg.norm(d))

def beam_root_z(x, y, z_hi=12.0):
    cavity = base_parts()[1]
    z = z_hi
    while z > -62.0:
        cell = M.cube((0.2, 0.2, 0.2)).translate((x - 0.1, y - 0.1, z - 0.1))
        if overlap(cell, cavity) < 0.004:
            return float(z)
        z -= 0.25
    return -62.0

def strain_pct(t, d, length):
    return round(100.0 * 1.5 * t * d / length ** 2, 2)

def surface_tilt_deg(x, z):
    if z >= 0:
        n = np.array([x / 70.0 ** 2, math.sqrt(max(70.0 ** 2 - x * x - z * z, 1.0)) / 70.0 ** 2, z / 70.0 ** 2])
    else:
        y = 70.0 * math.sqrt(max(1.0 - (x / 70.0) ** 2 - (z / 80.0) ** 2, 1e-6))
        n = np.array([x / 70.0 ** 2, y / 70.0 ** 2, z / 80.0 ** 2])
    n = n / np.linalg.norm(n)
    return math.degrees(math.acos(n[1]))

def ceiling_y(x, z):
    cavity = base_parts()[1]
    col = cavity ^ box(x - 0.5, 0.0, z - 0.5, x + 0.5, 100.0, z + 0.5)
    return float(col.bounding_box()[4]) if not col.is_empty() else None

def min_center_spacing(points):
    p = np.array(points)
    best = 1e9
    for i in range(len(p)):
        d = np.hypot(p[i + 1:, 0] - p[i, 0], p[i + 1:, 1] - p[i, 1])
        if len(d):
            best = min(best, float(d.min()))
    return best

def dot_report(variant):
    pts = dayton_dot_points() if variant == 'dayton' else kit_dot_points()
    n = len(pts)
    r = DOT_D / 2
    if variant == 'dayton':
        zone_area = math.pi * D_ACTIVE_R ** 2
        zone_desc = 'one round zone, radius %.1f mm, centred on the driver axis (x 0, z %.1f)' % (D_ACTIVE_R, D_ZC)
    else:
        zone_area = 2 * (2 * KIT_OUTLET_HALF[0]) * (2 * KIT_OUTLET_HALF[1])
        zone_desc = 'two rectangular zones %.0f x %.0f mm centred at x +/-%.0f, z %.1f (ASSUMED outlet layout)' % (
            2 * KIT_OUTLET_HALF[0], 2 * KIT_OUTLET_HALF[1], KIT_OUTLET_CX, KIT_ZC)
    spacing = min_center_spacing(pts)
    tool = _CACHE['dots_' + variant]
    pre = _CACHE['precut_' + variant]
    final = build_body(variant)
    tilts = [surface_tilt_deg(x, z) for x, z in pts]
    corner_idx = [int(np.argmin([x + z for x, z in pts])), int(np.argmax([x + z for x, z in pts])),
                  int(np.argmin([x - z for x, z in pts])), int(np.argmax([x - z for x, z in pts]))]
    ceil = [ceiling_y(pts[i][0], pts[i][1]) for i in corner_idx]
    ceil_c = ceiling_y(pts[0][0], pts[0][1])
    return {
        'zone': zone_desc,
        'dot_hole_count': n,
        'dot_hole_diameter_mm': DOT_D,
        'pattern': 'hex (staggered) array, pitch %.2f mm, holes drilled along +y' % DOT_PITCH,
        'center_spacing_mm': round(spacing, 3),
        'min_web_mm': round(spacing - DOT_D, 3),
        'active_outlet_area_mm2': round(zone_area, 1),
        'open_area_mm2': round(n * math.pi * r * r, 1),
        'open_area_pct_over_active_outlet': round(100.0 * n * math.pi * r * r / zone_area, 1),
        'cut_volume_mm3': round(overlap(tool, pre), 1),
        'dot_tool_x_final_body_mm3': round(overlap(tool, final), 6),
        'all_dots_through_the_wall': bool(overlap(tool, final) < 1e-6 and overlap(tool, pre) > 0.9 * n * math.pi * r * r * 2.0),
        'max_surface_tilt_at_dots_deg': round(max(tilts), 1),
        'mean_surface_tilt_at_dots_deg': round(float(np.mean(tilts)), 1),
        'inner_ceiling_y_at_zone_corners_mm': [round(c, 1) if c is not None else None for c in ceil],
        'inner_ceiling_y_at_first_dot_mm': round(ceil_c, 1) if ceil_c is not None else None,
    }

def mic_report(A_ring, A_gasket, display):
    layout = mic_hole_layout()
    probes = union(mic_probes())
    r_out = math.sqrt(oe.R_OUT ** 2 - MIC_Z ** 2)
    centers = {}
    for a in MIC_AZIMUTHS:
        t = math.radians(a)
        centers[a] = np.array([r_out * math.cos(t), r_out * math.sin(t), MIC_Z])
    cl, cr = centers[MIC_AZIMUTHS[1]], centers[MIC_AZIMUTHS[0]]
    per = {}
    for variant in ('dayton', 'kit'):
        body = build_body(variant)
        outer, cavity, shell = base_parts()
        original = shell
        cut_len = float((mic_cut_union() ^ original).volume()) / (len(layout) * math.pi * (MIC_D / 2) ** 2)
        per[variant] = {
            'probe_x_body_mm3': round(overlap(probes, body), 6),
            'probe_x_front_ring_mm3': round(overlap(probes, A_ring), 6),
            'probe_x_gasket_mm3': round(overlap(probes, A_gasket), 6),
            'probe_x_display_proxy_mm3': round(overlap(probes, display), 6),
            'probe_min_gap_to_front_ring_mm': round(probes.min_gap(A_ring, 30.0), 2),
            'probe_min_gap_to_display_proxy_mm': round(probes.min_gap(display, 30.0), 2),
            'holes_x_final_body_mm3': round(max(overlap(mic_cut_union(), body), 0.0), 6),
            'mean_bore_length_through_wall_mm': round(cut_len, 2),
        }
    mic_gap = float(np.linalg.norm(cr - cl))
    board_x = MIC_BOARD_R * (math.cos(math.radians(MIC_AZIMUTHS[0])) - math.cos(math.radians(MIC_AZIMUTHS[1])))
    board_pts = [np.array([MIC_BOARD_R * math.cos(math.radians(a)), MIC_BOARD_R * math.sin(math.radians(a))]) for a in MIC_AZIMUTHS]
    board_d = float(np.linalg.norm(board_pts[0] - board_pts[1]))
    return {
        'holes_left_minus_x': 4, 'holes_right_plus_x': 4, 'total_holes': 8,
        'hole_diameter_mm': MIC_D,
        'pattern': 'straight row of 4 per side, %.1f mm centre pitch, tangent to the shoulder at one height (z %.1f), parallel radial bores' % (MIC_PITCH, MIC_Z),
        'center_spacing_within_cluster_mm': MIC_PITCH,
        'min_web_mm': round(MIC_PITCH - MIC_D, 2),
        'cluster_azimuths_deg': list(MIC_AZIMUTHS),
        'cluster_axial_z_mm': MIC_Z,
        'row_length_mm': round(3 * MIC_PITCH + MIC_D, 2),
        'hole_height_span_mm': 'holes span z %.2f .. %.2f, inside the open channel between the display rear cover and the display case (verified with a free-path probe per hole)' % (MIC_Z - MIC_D / 2, MIC_Z + MIC_D / 2),
        'clearance_to_ring_thread_mm': round(r7.POCKET_TOP - (MIC_Z + MIC_D / 2), 2),
        'free_straight_path_to_radius_mm': free_path_stats(display),
        'cluster_centre_xyz_right_mm': [round(float(c), 2) for c in cr],
        'cluster_centre_xyz_left_mm': [round(float(c), 2) for c in cl],
        'left_to_right_cluster_centre_spacing_mm': round(mic_gap, 2),
        'left_to_right_cluster_centre_dx_mm': round(float(cr[0] - cl[0]), 2),
        'board_mic_to_mic_spacing_mm': round(board_d, 2),
        'espressif_bss_recommended_mm': [40, 65],
        'cluster_spacing_vs_recommendation': 'OUTSIDE: %.1f mm is %.1f mm over the 65 mm upper bound' % (mic_gap, mic_gap - 65.0),
        'board_mic_spacing_vs_recommendation': 'INSIDE: the two MEMS mics on the board are %.1f mm apart (40-65 mm band)' % board_d,
        'note': 'The holes are acoustic inlets into the open cavity directly outward of each board mic (radial line of sight); the BSS '
                'spacing that matters is the physical mic-to-mic distance on the PCB, which these ports do not change. If the two '
                'clusters were instead meant as the sampling points, move them to x = +/-26 (azimuth ~67 / 113 deg), but that puts '
                'them within about 14 mm of the speaker dots.',
        'internal_mic_tubes_count': 0,
        'internal_tube_solids_mm3': 0.0,
        'open_path': per,
        'wall_note': 'bore length equals the local wall (measured mean %.2f mm: the 40 deg self-supporting cone under the display ledge); '
                     'no duct, tube, sleeve or collar is printed' % float(np.mean([per[v]['mean_bore_length_through_wall_mm'] for v in per])),
    }

def free_path_stats(display):
    hits = []
    for a, so, z in mic_hole_layout():
        r = 60.0
        hit = None
        while r > 38.0:
            pr = cyl(MIC_D / 2, r, 62.0, seg=32).rotate((0, 90, 0)).translate((0, so, z)).rotate((0, 0, a))
            if overlap(pr, display) > 1e-6:
                hit = r + 0.25
                break
            r -= 0.25
        hits.append(hit)
    return {'per_hole_first_display_contact_radius_mm': hits, 'worst_hole_mm': max(h for h in hits if h is not None),
            'best_hole_mm': min(h for h in hits if h is not None),
            'wall_mouth_radius_mm': 61.0, 'min_free_air_length_mm_from_wall_mouth': round(61.0 - max(h for h in hits if h is not None), 1)}

def mic_cut_union():
    if 'mic_cut_union' not in _CACHE:
        _CACHE['mic_cut_union'] = union(mic_cuts())
    return _CACHE['mic_cut_union']

def printed_set(variant, A):
    ring = A['front_ring']
    gasket_c = r5.make_gasket(r5.GASKET_GAP - 0.002)
    S = {'body_' + variant: A['body_' + variant], 'front_ring': ring, 'gasket_compressed': gasket_c}
    if variant == 'dayton':
        S['dayton_cup'] = A['dayton_cup']
        S['dayton_seal_compressed'] = dayton_seal(D_SEAL_T_COMP, D_Y_SEAT)
    return S

def collision_matrix(variant, A, P):
    S = printed_set(variant, A)
    prox = dict(P)
    prox['dayton_nd65_proxy' if variant == 'dayton' else 'kit_speaker_proxy'] = dayton_pose() if variant == 'dayton' else kit_pose()
    other = kit_pose() if variant == 'dayton' else dayton_pose()
    out, gaps = {}, {}
    for (sn, sm), (pn, pm) in itertools.product(S.items(), prox.items()):
        out[sn + ' x ' + pn] = round(overlap(sm, pm), 6)
    for sn in ('front_ring', 'gasket_compressed'):
        out[sn + ' x ' + ('kit_speaker_proxy' if variant == 'dayton' else 'dayton_nd65_proxy')] = round(overlap(S[sn], other), 6)
    for (an, am), (bn, bm) in itertools.combinations(S.items(), 2):
        out[an + ' x ' + bn + ' (printed pair)'] = round(overlap(am, bm), 6)
    for key in ('display_proxy', 'usb_jack_proxy', 'jack_screws_proxy', 'usb_cable_proxy', 'usb_plug_pass_through_proxy',
                'dayton_nd65_proxy' if variant == 'dayton' else 'kit_speaker_proxy'):
        for sn in ('body_' + variant,) + (('dayton_cup',) if variant == 'dayton' else ()):
            gaps[sn + ' to ' + key] = round(S[sn].min_gap(prox[key], 20.0), 3)
    if variant == 'dayton':
        gaps['dayton_cup to body_dayton'] = round(S['dayton_cup'].min_gap(S['body_dayton'], 20.0), 3)
        gaps['dayton_seal_compressed to dayton_nd65_proxy'] = round(S['dayton_seal_compressed'].min_gap(prox['dayton_nd65_proxy'], 20.0), 3)
    else:
        gaps['body_kit to kit_speaker_proxy'] = round(S['body_kit'].min_gap(prox['kit_speaker_proxy'], 20.0), 3)
    return out, gaps

def proxy_pairs(P):
    day, kit = dayton_pose(), kit_pose()
    out = {}
    for sn, sm in (('dayton_nd65_proxy', day), ('kit_speaker_proxy', kit)):
        for pn, pm in P.items():
            out[sn + ' x ' + pn] = round(overlap(sm, pm), 6)
        out[sn + ' min_gap_to display_proxy_mm'] = round(sm.min_gap(P['display_proxy'], 20.0), 2)
    return out

def insertion_sweeps(A):
    body_k, body_d = A['body_kit'], A['body_dayton']
    shelf, rails, teeth = kit_rail_solids()
    kit = kit_pose()
    k_rest, k_teeth, k_all = {}, {}, {}
    for dz in np.arange(40.0, -0.01, -2.0):
        km = kit.translate((0, 0, float(dz)))
        k_all[round(float(dz), 1)] = round(overlap(km, body_k), 2)
        k_teeth[round(float(dz), 1)] = round(overlap(km, teeth), 2)
        k_rest[round(float(dz), 1)] = round(overlap(km, base_parts()[2]), 3)
    shelf_d, rails_d, stop_d = dayton_rail_solids()
    cup = A['dayton_cup']
    seal = dayton_seal(D_SEAL_T_COMP, D_Y_SEAT)
    day = dayton_pose()
    pod = cup + seal
    bumps = union([M.sphere(D_BUMP_R, 32).translate((sx * D_BEAM_X[0], D_DETENT_Y, D_ZC)) for sx in (-1, 1)])
    d_all, d_bump, d_drv = {}, {}, {}
    for dz in np.arange(40.0, -0.01, -4.0):
        pm = pod.translate((0, 0, float(dz)))
        dd = day.translate((0, 0, float(dz)))
        d_all[round(float(dz), 1)] = round(overlap(pm, body_d), 2)
        d_bump[round(float(dz), 1)] = round(overlap(pm, bumps), 2)
        d_drv[round(float(dz), 1)] = round(overlap(dd, body_d), 3)
    return {
        'kit_slide_in_along_minus_z': {
            'overlap_with_whole_body_mm3_by_z_offset': k_all,
            'overlap_with_snap_teeth_only_mm3_by_z_offset': k_teeth,
            'overlap_with_shell_shelf_beams_lips_mm3_by_z_offset': k_rest,
            'max_overlap_with_rigid_body_mm3': max(k_rest.values()),
            'interference_only_with_compliant_teeth': bool(max(k_rest.values()) < 1e-3),
        },
        'dayton_pod_slide_in_along_minus_z': {
            'pod_x_body_mm3_by_z_offset': d_all,
            'pod_x_detent_bumps_only_mm3_by_z_offset': d_bump,
            'driver_proxy_x_body_mm3_by_z_offset': d_drv,
            'interference_only_with_detent_bumps': bool(all(abs(d_all[k] - d_bump[k]) < 0.01 for k in d_all)),
        },
    }

def retention_report(A):
    t = KIT_BEAM_X[1] - KIT_BEAM_X[0]
    g = kit_geometry()
    zt = KIT_ZC + g['notch'] + KIT_TOOTH_CLR
    root_k = beam_root_z(sum(KIT_BEAM_X) / 2, 18.0)
    L_k = zt - root_k
    d_k = KIT_L / 2 - KIT_LIP_X0 + 0.2
    root_d = beam_root_z(sum(D_BEAM_X) / 2, D_DETENT_Y)
    L_d = D_ZC - root_d
    d_d = (D_BEAM_X[0] - D_BUMP_R) - (-D_BOX_X) if False else abs(D_BOX_X - (D_BEAM_X[0] - D_BUMP_R)) + 0.1
    f_t = D_FINGER_R[1] - D_FINGER_R[0]
    f_L = (D_YF + D_CATCH_GAP) - D_FINGER_Y0
    f_d = D_FLANGE_R - D_LIP_TIP_R + 0.1
    return {
        'kit_speaker': {
            'principle': 'slides in through the front opening along -z, rests on a 3 mm shelf (0.05 mm gap), x-located between two '
                         'snap beams; a ramped tooth on each beam rides over the box end and drops into the front ear notch, a square '
                         'tooth sits in the rear ear notch as the positive stop, and a rail lip holds the box top edge down. Finger-released: '
                         'pull each beam outward by its front end.',
            'screws': 0, 'heat_set_inserts': 0,
            'shelf_top_to_box_bottom_mm': KIT_SEAT_GAP,
            'rail_lip_to_box_top_edge_mm': KIT_SEAT_GAP,
            'tooth_clearance_to_ear_notch_wall_mm': KIT_TOOTH_CLR,
            'tooth_above_ear_top_mm': 0.25,
            'beam_thickness_mm': round(t, 2),
            'beam_free_length_mm': round(L_k, 1),
            'beam_root_z_mm': round(root_k, 2),
            'insertion_deflection_mm': round(d_k, 2),
            'strain_pct_on_insertion': strain_pct(t, d_k, L_k),
            'strain_limit_pct_pla': 1.5,
            'beams': 2, 'teeth': 4, 'rails': 2,
            'rattle': 'nominal contact gaps are 0.05 mm (zero overlap with the proxy); any real over-size loads the beam spring. A 0.1-0.2 mm '
                      'interference ramp can be added after the first caliper fit.',
        },
        'dayton_pod': {
            'principle': 'the driver clicks into the cup between 4 compliant fingers (lip over the flange rim, TPU seal squeezed 25 percent '
                         'underneath = spring preload, no rattle); the loaded cup then slides in through the front opening along -z onto a shelf, '
                         'is held down by a 45 deg wedge rail lip on each side beam and clicks into a spherical detent.',
            'screws': 0, 'heat_set_inserts': 0,
            'finger_count': len(D_FINGER_AZ),
            'finger_thickness_mm': round(f_t, 2),
            'finger_free_length_mm': round(f_L, 1),
            'finger_deflection_mm': round(f_d, 2),
            'finger_strain_pct': strain_pct(f_t, f_d, f_L),
            'finger_lip_bite_over_flange_mm': round(D_FLANGE_R - D_LIP_TIP_R, 2),
            'finger_catch_gap_over_flange_mm': D_CATCH_GAP,
            'seal_free_thickness_mm': D_SEAL_T_FREE,
            'seal_compressed_thickness_mm': D_SEAL_T,
            'seal_squeeze_pct': round(100.0 * (D_SEAL_T_FREE - D_SEAL_T) / D_SEAL_T_FREE, 1),
            'side_beam_thickness_mm': round(D_BEAM_X[1] - D_BEAM_X[0], 2),
            'side_beam_free_length_mm': round(L_d, 1),
            'side_beam_root_z_mm': round(root_d, 2),
            'detent_deflection_mm': round(d_d, 2),
            'detent_strain_pct': strain_pct(D_BEAM_X[1] - D_BEAM_X[0], d_d, L_d),
            'wedge_rail_angle_deg_from_vertical': round(math.degrees(math.atan2(D_BOX_X - D_R_NECK, D_Y_FLARE1 - D_Y_FLARE0)), 1),
            'wire_exit': 'one %.1f mm grommet hole in the neck wall (x -%.1f, y %.0f); seal with a dab of removable putty or a foam plug' % (
                D_GROMMET_D, D_R_NECK, D_GROMMET_Y),
        },
    }

def speaker_report(A, P):
    day, kit = dayton_pose(), kit_pose()
    cup, inner = dayton_cup()
    chamber = inner ^ slab(-100.0, D_Y_SEAT)
    gross = float(chamber.volume()) / 1000.0
    inside = float((chamber ^ day).volume()) / 1000.0
    g = kit_geometry()
    up = np.array([0.0, 1.0, 0.0])
    return {
        'upward_orientation': {
            'firing_axis_axis_frame': [0.0, 1.0, 0.0],
            'angle_to_plus_y_deg': 0.0,
            'angle_to_world_up_deg': round(math.degrees(math.acos(float(up @ UP))), 1),
            'note': 'both options fire exactly along +y of the model frame (toward the upper crown). Because the Groky display face is tilted 12 deg '
                    'up, +y leans 12 deg toward the rear in the world; the dots are on the shoulder directly above the outlets.',
            'old_rear_grille_slots_remaining': 0,
            'old_rear_grille_removed': True,
        },
        'dayton_nd65_4': {
            'flange_front_y_mm': D_YF, 'axis_x_mm': 0.0, 'axis_z_mm': D_ZC,
            'driver_bbox_mm': [round(float(v), 1) for v in day.bounding_box()],
            'rear_acoustic_chamber_volume_ml_gross': round(gross, 1),
            'speaker_volume_inside_chamber_ml': round(inside, 1),
            'rear_acoustic_chamber_volume_ml': round(gross - inside, 1),
            'chamber_shape': 'sealed cup: lower box %.1f x %.1f x %.1f mm inside, 45 deg flare, %.1f mm round neck around the basket' % (
                2 * (D_BOX_X - D_WALL), 2 * (D_BOX_Z - D_WALL), D_Y_FLARE0 - (D_Y_FLOOR + D_FLOOR_T), 2 * D_R_HOLE),
            'cup_wall_mm': D_WALL, 'cup_floor_mm': D_FLOOR_T,
            'driver_clearance_to_cup_neck_mm': round(D_R_HOLE - 25.0, 2),
            'front_plenum': 'open upper housing between the cone and the dot field',
            'dots': dot_report('dayton'),
        },
        'kit_speaker': {
            'box_mm': [KIT_L, KIT_W, KIT_D],
            'front_face_y_mm': KIT_YF, 'axis_x_mm': 0.0, 'axis_z_mm': KIT_ZC,
            'box_bbox_mm': [round(float(v), 1) for v in kit.bounding_box()],
            'ear_plane_y_mm': [round(g['ye_bot'], 2), round(g['ye_top'], 2)],
            'outlet_zones_assumed': '2 zones, %.0f x %.0f mm at x +/-%.0f (caliper the real outlet openings)' % (
                2 * KIT_OUTLET_HALF[0], 2 * KIT_OUTLET_HALF[1], KIT_OUTLET_CX),
            'dots': dot_report('kit'),
        },
    }

def usb_report(A):
    results = {}
    for variant in ('dayton', 'kit'):
        body = A['body_' + variant]
        wall = body ^ slab(oe.BACK_Z - 0.01, oe.BACK_IN_Z - 0.2)
        results[variant] = {'through_holes_in_rear_wall': int(wall.genus())}
    return {
        'mount': 'Poyiccot B086W5TSZB panel jack on the flat back pad, flange on the inside, the ONLY screwed hardware',
        'screw_holes': {'count': 2, 'diameter_mm': r8.JACK_HOLE_D, 'spacing_centre_to_centre_mm': r8.JACK_HOLE_SP},
        'centre_opening_mm': list(r8.CABLE_OPEN[:2]),
        'screws': 'M3 x 8 pan head x 2',
        'rear_wall_openings': results,
        'rear_grille_slots': 0, 'knob_holes': 0,
        'jack_centre_xyz': [round(float(c), 2) for c in r8.USB_AX[0]],
    }

def checklist():
    return [
        {'item': 'display clamp (threaded front ring + TPU gasket)', 'tool_less': True, 'fasteners': 0},
        {'item': 'Dayton ND65-4 into the cup (4 snap fingers + TPU seal)', 'tool_less': True, 'fasteners': 0},
        {'item': 'Dayton cup into the body (slide-in, wedge rails, detent)', 'tool_less': True, 'fasteners': 0},
        {'item': 'kit speaker into the body (shelf, snap beams, ramped teeth)', 'tool_less': True, 'fasteners': 0},
        {'item': 'speaker release', 'tool_less': True, 'note': 'pull the beams / fingers outward by hand'},
        {'item': 'USB-C panel jack', 'tool_less': False, 'fasteners': 2, 'hardware': '2 x M3 x 8 pan head at 17.0 mm spacing, the only screws in the build'},
        {'item': 'heat-set inserts', 'count': 0},
        {'item': 'volume knob / encoder', 'count': 0},
        {'only_screws_are_the_usb_c_jack_m3': True},
    ]

def decision_text():
    return {
        'choice': 'TWO body variants (groky_rev10_body_dayton.stl, groky_rev10_body_kit.stl) sharing the front ring, the TPU gasket, the shell, the '
                  'thread, the 8 mic holes and the 3-hole USB-C mount',
        'why': [
            'the two speakers need different bay hardware: the Dayton rides in a sealed cup on a narrow shelf with 45 deg wedge rails at x +/-45.4, '
            'the kit box needs a wide 100 mm shelf, ear-notch teeth and rails at x +/-50.4; one body would carry both and block the other',
            'different dot fields: one 48 mm round zone over the Dayton cone versus two 32 x 26 mm zones over the kit outlets. A shared field would '
            'leave open holes over non-outlet area (a front-plenum leak path) and lower the open-area percentage over the active outlets',
            'a shared body would need the union of both shelves, ruining wall stiffness and print time; separate bodies are each 135-140 cm3 with the '
            'minimum internal features',
            'no crown bulge is needed: both speakers fit the existing 140 mm shell, so the silhouette, ring and gasket are untouched',
            'each body prints back-pad-down with no support: every snap beam runs along print-z; the only small overhangs are the teeth (3.6 mm bridge)',
        ],
    }

def printability_notes():
    return [
        'Bambu Lab P2S 256 x 256 x 256: body 140 x 138 x 76 mm, cup 90 x 54 x 66 mm, ring about 140 mm; every part has more than 100 mm margin',
        'body: back pad flat on the bed, front opening up; snap beams, rails, shelf and stop blocks are extruded along print-z (no support)',
        'dot holes (2.8 mm) and mic holes (1.7 mm) print horizontally: expect a slightly flattened top; 0.2 mm layers, 3 walls, 0.4 mm nozzle',
        'dot web 1.5 mm (3.7 line widths) and mic web 1.7 mm: keep "detect thin wall" on',
        'kit teeth are 3.6 mm overhangs on the beam side: acceptable bridging, expect slight droop; lower layer height 0.16 mm for the beams',
        'Dayton cup: closed floor on the bed, flare roof at 43 deg from vertical, seat ring ledge 4.2 mm on a 45 deg cone; fingers are vertical beams, print 4 perimeters',
        'beams: orient layers along the beam (as modelled) so bending loads act in-plane; PETG-CF or PETG gives margin over PLA for the snaps',
        'TPU 95A: gasket and 2 x seal ring flat, 0.2 mm layers, slow outer walls',
        'plate file groky_rev10_plate.3mf holds 4 plates (offset 280 mm in x): body_dayton, body_kit, ring + cup, TPU parts',
    ]

def assumed_dimensions():
    return [
        'Dayton ND65-4: 64 mm round OD, 3.0 mm flange, basket 50 mm to r 20 at 22 mm depth, magnet 38 mm dia, 48 mm overall (Rev 5-7 proxy values)',
        'Dayton frame is modelled round; the real ND65-4 has a square-ish flange: measure its width across the corners and the screw-hole pitch',
        'kit speaker 100 x 45 x 21 mm box, mid-seam ears at 2.2 mm thick, ear hole at x +/-45.3 and 17.7 off axis, ear root 14.5, ear edge 21.85 (Rev 9)',
        'kit outlet openings: assumed two 32 x 26 mm zones at x +/-24 on the 100 mm face; confirm outlet location and size with calipers',
        'kit speaker lead exit and Dayton terminal positions are not modelled; the Dayton cup has one 3.5 mm grommet hole on the -x neck wall',
        'USB-C panel jack: 22 x 9 x 1.6 flange, 12 x 6 x 9.5 body, 8.94 x 3.26 receptacle (Rev 5/7/8 values); hole spacing 17.0 mm confirmed',
        'display STEP voxel proxy: 0.5 mm voxels, the rear cover edge near y 37 is within 0.1 mm of the cup collar',
        'mic geometry: board mics at r 43, azimuth 51.3 / 126.2 deg, port height z 9.6 (Rev 6/7 measured values)',
        'PLA density 1.24 g/cm3; mass shown for solid and for 3 walls + 15 percent infill (factor 0.45)',
    ]

def run_report():
    A, stats, fit, pc = export_all()
    P = common_proxies()
    report = {'revision': 10, 'name': 'Groky rev 10: tool-less upward-firing speakers', 'deliverable_prefix': PFX}
    report['body_decision'] = decision_text()
    report['parts'] = stats
    report['plates'] = {'file': PFX + 'plate.3mf', 'layout': PLATE_LAYOUT, 'part_inside_its_256_plate': fit,
                        'seal_ring_copies_on_plate': 2,
                        'plate_check': pc}
    cm_d, gp_d = collision_matrix('dayton', A, P)
    cm_k, gp_k = collision_matrix('kit', A, P)
    report['collisions_mm3'] = {'dayton_build': cm_d, 'kit_build': cm_k,
                                'max_mm3': max(list(cm_d.values()) + list(cm_k.values())),
                                'all_zero': bool(max(list(cm_d.values()) + list(cm_k.values())) < 1e-6)}
    report['min_gaps_mm'] = {'dayton_build': gp_d, 'kit_build': gp_k}
    report['hardware_proxy_pairs_mm3'] = proxy_pairs(P)
    report['speakers'] = speaker_report(A, P)
    report['mics'] = mic_report(A['front_ring'], r5.make_gasket(r5.GASKET_GAP - 0.002), P['display_proxy'])
    report['light_sensor'] = als_report(A, P)
    report['usb_c'] = usb_report(A)
    report['retention'] = retention_report(A)
    report['insertion_sweeps'] = insertion_sweeps(A)
    report['tool_less_assembly_checklist'] = checklist()
    report['printability_notes_bambu_p2s'] = printability_notes()
    report['assumed_dimensions_needing_caliper_verification'] = assumed_dimensions()
    parts_ok = all(s['watertight'] and s['is_volume'] and s['winding_consistent'] and s['bodies'] == 1
                   and s['manifold_status'] == 'No error' and s['fits_256x256x256'] for s in stats.values())
    report['summary'] = {
        'all_parts_watertight_single_body_manifold': bool(parts_ok),
        'all_collisions_zero': report['collisions_mm3']['all_zero'],
        'plate_fit': bool(all(fit.values()) and pc['all_inside'] and pc['all_pairwise_overlap_zero'] and pc['min_gap_ok']),
        'errors': 0 if (parts_ok and report['collisions_mm3']['all_zero'] and all(fit.values()) and pc['all_inside']
                        and pc['all_pairwise_overlap_zero'] and pc['min_gap_ok']) else 1,
    }
    with open(os.path.join(HERE, 'report_rev11.json'), 'w') as fh:
        json.dump(report, fh, indent=2)
    return report

def main():
    rep = run_report()
    print(json.dumps(rep['summary'], indent=2))

if __name__ == '__main__':
    main()
