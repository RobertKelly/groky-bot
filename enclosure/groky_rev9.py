                      
import math, json, os, itertools
import numpy as np
import groky_enclosure as oe
import groky_rev7 as r7
import groky_rev5 as r5
import groky_rev8 as r8
from groky_enclosure import M, cyl, box, slab, union

HERE = oe.HERE
prism_yz, ccw = r7.prism_yz, r7.ccw

                                                                                                             
KIT_L, KIT_W = r7.KIT_L, r7.KIT_W                        
KIT_EAR_BOT_Z = r7.KIT_REAR_Z                                                     
KIT_EAR_T9    = 2.2                                                
KIT_EAR_TOP_Z = KIT_EAR_BOT_Z + KIT_EAR_T9         
KIT_BOT_Z     = -52.8                                                                
KIT_TOP_Z     = -31.8                                      
KIT_EAR_HOLE  = (45.3, 17.7)                                            
KIT_EAR_HOLE_D = r7.KIT_EAR_HOLE_D              
KIT_EAR_EDGE_Y = 21.85                                                                        
KIT_EAR_R     = 4.2                                                          
KIT_EAR_ROOT_Y = 14.5                                                  

                                                                                    
CLIP_X        = (42.5, 47.0)                                                                                                      
CLIP_Y_IN     = 22.6                                                           
CLIP_T        = 1.35                                                     
CLIP_LIP_Y    = 21.0                                
CLIP_CATCH_Z  = KIT_EAR_TOP_Z + 0.25               
CLIP_TIP_T    = 0.6                                                                            
CLIP_TOP_EXTRA = 0.4                                                                          

def _clip_one():
    x0, x1 = CLIP_X
    yi, yo = CLIP_Y_IN, CLIP_Y_IN + CLIP_T
    ramp_top = CLIP_CATCH_Z + CLIP_TIP_T + (yo - CLIP_LIP_Y)                                                           
    ztop = ramp_top + CLIP_TOP_EXTRA
    beam = box(x0, yi, oe.BACK_Z - 1.0, x1, yo, ztop)
    prof = [(yo, CLIP_CATCH_Z), (CLIP_LIP_Y, CLIP_CATCH_Z), (CLIP_LIP_Y, CLIP_CATCH_Z + CLIP_TIP_T), (yo - 0.001, ramp_top)]
    lip = prism_yz(ccw(prof), x0, x1)
    return beam + lip, ztop

def ear_clips():
    one, _ = _clip_one()
    out = []
    for sx in (-1, 1):
        for sy in (-1, 1):
            c = one
            if sy < 0: c = c.mirror((0, 1, 0))
            if sx < 0: c = c.mirror((1, 0, 0))
            out.append(c)
    return union(out)

def make_body():
    return r8.make_body() + (ear_clips() ^ r7.OUTER_SOLID)

def _rrect_xy(x0, y0, x1, y1, r, z0, z1):
    xa, xb = sorted([x0, x1]); ya, yb = sorted([y0, y1])
    r = min(r, (xb - xa)/2 - 1e-3, (yb - ya)/2 - 1e-3)
    m = box(xa + r, ya, z0, xb - r, yb, z1) + box(xa, ya + r, z0, xb, yb - r, z1)
    for x in (xa + r, xb - r):
        for y in (ya + r, yb - r):
            m = m + cyl(r, z0, z1, seg=32).translate((x, y, 0))
    return m

def kit_speaker_proxy():
    m = box(-KIT_L/2, -KIT_W/2, KIT_BOT_Z, KIT_L/2, KIT_W/2, KIT_TOP_Z)
    hx, hy = KIT_EAR_HOLE
    notches, ears = [], []
    for sx in (-1, 1):
        for sy in (-1, 1):
            x0, x1 = sorted([sx*(hx - KIT_EAR_R), sx*(KIT_L/2 + 0.5)])
            y0, y1 = sorted([sy*KIT_EAR_ROOT_Y, sy*(KIT_W/2 + 0.5)])
            notches.append(box(x0, y0, KIT_BOT_Z - 0.5, x1, y1, KIT_TOP_Z + 0.5))
            e = _rrect_xy(sx*(hx - KIT_EAR_R), sy*KIT_EAR_ROOT_Y, sx*(hx + KIT_EAR_R), sy*KIT_EAR_EDGE_Y, KIT_EAR_R, KIT_EAR_BOT_Z, KIT_EAR_TOP_Z)
            e = e - cyl(KIT_EAR_HOLE_D/2, KIT_EAR_BOT_Z - 1, KIT_EAR_TOP_Z + 1, seg=32).translate((sx*hx, sy*hy, 0))
            ears.append(e)
    return (m - union(notches)) + union(ears)

def build_assembly():
    A = r8.build_assembly()
    A['body'] = make_body()
    A['kit_speaker_proxy'] = kit_speaker_proxy()
    return A

                                                                                    
PARTS = {k.replace('rev8', 'rev9'): v for k, v in r8.PARTS.items()}
PLATES = {k.replace('rev8', 'rev9'): v for k, v in r8.PLATES.items()}
PLATE_NAMES = r8.PLATE_NAMES

def print_pose(n, m):
    rx, ry = PARTS[n][0]
    m = m.rotate((rx, ry, 0))
    b = m.bounding_box()
    return m.translate((-(b[0]+b[3])/2, -(b[1]+b[4])/2, -b[2]))

def to_trimesh(m):
    import trimesh
    v, f = oe.mesh_tuple(m)
    return trimesh.Trimesh(v, f, process=True)

def main():
    import trimesh
    A = build_assembly()
    out = os.path.join(HERE, 'stl', 'rev9'); os.makedirs(out, exist_ok=True)
    export = {'groky_rev9_body': A['body'], 'groky_rev9_front_ring': A['ring'], 'groky_rev9_gasket': r5.make_gasket(),
              'groky_rev9_pod_front_dayton': A['pod_front'], 'groky_rev9_pod_cup_dayton': A['pod_cup'], 'groky_rev9_pod_seal_dayton': r7.make_pod_seal()}
    rep = {'revision': 9, 'parts': {}}
    meshes = {}
    for n, m in export.items():
        tm = to_trimesh(print_pose(n, m))
        tm.export(os.path.join(out, n + '.stl'))
        chk = trimesh.load(os.path.join(out, n + '.stl'))
        bb = chk.bounds
        meshes[n] = chk
        rep['parts'][n] = {'volume_cm3': round(m.volume()/1000, 2), 'watertight': bool(chk.is_watertight),
                           'winding_consistent': bool(chk.is_winding_consistent), 'is_volume': bool(chk.is_volume),
                           'bodies': int(chk.body_count), 'manifold_status': str(m.status()), 'genus': int(m.genus()),
                           'print_bbox_mm': [round(float(bb[1][i]-bb[0][i]), 1) for i in range(3)],
                           'fits_256x256x256': bool(all(bb[1][i]-bb[0][i] <= 256 for i in range(3))),
                           'print_orientation': PARTS[n][1]}
    scene = trimesh.Scene()
    plate_fit = {}
    for n, (pl, px, py) in PLATES.items():
        t = meshes[n].copy(); t.apply_translation([px + 280*pl, py, 0])
        b = t.bounds
        plate_fit[n] = bool(b[0][0] >= 280*pl - 1e-6 and b[1][0] <= 280*pl + 256 and b[0][1] >= 0 and b[1][1] <= 256)
        scene.add_geometry(t, node_name=n, geom_name=n)
    scene.export(os.path.join(HERE, 'groky_groky_rev9_plate.3mf'))
    rep['plates'] = {'layout': PLATE_NAMES, 'part_inside_its_256_plate': plate_fit}
    rep.update(checks(A))
    with open(os.path.join(HERE, 'report_rev9.json'), 'w') as fh: json.dump(rep, fh, indent=2)
    print(json.dumps(rep, indent=2))

def _root_z(body8, x, y):
    zs = np.arange(-20.0, oe.BACK_Z, -0.05)
    last_solid = None
    for z in zs:
        p = M.cube((0.02, 0.02, 0.02)).translate((x - 0.01, y - 0.01, z - 0.01))
        solid = (p ^ body8).volume() > 0.5*0.02**3
        if solid: last_solid = z
        elif last_solid is not None: return float(last_solid)
    return None

def checks(A):
    body = A['body']
    body8 = r8.make_body()
    r = r8.checks(A)                                                                                                                
    clips = ear_clips() ^ r7.OUTER_SOLID
    r['body_added_by_rev9_clips_mm3'] = round(body.volume() - body8.volume(), 2)
    r['rev8_body_material_removed_mm3'] = round((body8 - body).volume(), 3)

                        
    _, ztop = _clip_one()
    xc = sum(CLIP_X)/2; yc = CLIP_Y_IN + CLIP_T/2
    root = _root_z(body8, xc, yc)
    root_in = _root_z(body8, xc, CLIP_Y_IN + 0.1)
    arm = CLIP_CATCH_Z - root
    bite = KIT_EAR_EDGE_Y - CLIP_LIP_Y
    defl_insert = KIT_W/2 - CLIP_LIP_Y                                                                
    strain = lambda d, L: round(100*1.5*CLIP_T*d/L**2, 2)
    kit = A['kit_speaker_proxy']
    ear_zone = box(CLIP_X[0] - 3, CLIP_LIP_Y - 3, KIT_EAR_BOT_Z - 0.01, CLIP_X[1] + 3, CLIP_Y_IN, KIT_EAR_TOP_Z + 0.01)
    ear_here = kit ^ ear_zone
    eb = ear_here.bounding_box()
                                           
    day = {k: {'overlap_mm3': round((clips ^ A[k]).volume(), 3), 'min_gap_mm': round(clips.min_gap(A[k], 20.0), 2)}
           for k in ('pod_front', 'pod_cup', 'dayton_proxy')}
    tabs = A['pod_front'] ^ box(30, 0, -54.0, 60, 40, -49.0)
    tb = tabs.bounding_box() if not tabs.is_empty() else None
                                                                                    
    sweep_hits = {}
    for dz in np.arange(0.0, 12.01, 0.5):
        v = (kit.translate((0, 0, float(dz))) ^ clips).volume()
        if v > 1e-3: sweep_hits[round(float(dz), 1)] = round(v, 2)
    r['kit_speaker_clips_rev9'] = {
        'count': 4,
        'problem_fixed': 'Rev 7/8 long hooks catch at z = -22.8, above the kit speaker front (z ~ -31.8); the ears are at the mid-seam z -44.0 .. -41.8',
        'clip_x_mm': list(CLIP_X), 'clip_width_mm': round(CLIP_X[1] - CLIP_X[0], 2),
        'beam_inner_face_y_mm': CLIP_Y_IN, 'beam_outer_face_y_mm': round(CLIP_Y_IN + CLIP_T, 2), 'arm_thickness_mm': CLIP_T,
        'beam_to_box_side_clearance_mm': round(CLIP_Y_IN - KIT_W/2, 2),
        'catch_underside_z': CLIP_CATCH_Z, 'ear_top_z': KIT_EAR_TOP_Z, 'ear_underside_z': KIT_EAR_BOT_Z,
        'clearance_catch_to_ear_top_mm': round(CLIP_CATCH_Z - KIT_EAR_TOP_Z, 2),
        'lip_tip_y_mm': CLIP_LIP_Y, 'ear_outer_edge_y_mm': KIT_EAR_EDGE_Y,
        'hook_bite_over_ear_edge_mm': round(bite, 2),
        'ear_under_clip_bbox_xy_mm': [round(float(eb[i]), 2) for i in (0, 1, 3, 4)],
        'lip_tip_thickness_mm': CLIP_TIP_T, 'lead_in': '45 deg ramp on top of the lip (snap-in, prints without support)',
        'clip_top_z': round(ztop, 2),
        'arm_root_z_inner_wall': round(root, 2), 'arm_root_z_at_beam_inner_face': round(root_in, 2),
        'free_arm_length_mm': round(arm, 2),
        'insertion_deflection_mm': round(defl_insert, 2),
        'strain_pct_on_insertion': strain(defl_insert, arm),
        'strain_pct_at_hook_bite': strain(bite, arm),
        'strain_formula': 'eps = 1.5 * t * d / L^2 (straight cantilever, as Rev 7)',
        'clip_to_kit_speaker_overlap_seated_mm3': round((clips ^ kit).volume(), 3),
        'clip_to_kit_speaker_gap_seated_mm': round(clips.min_gap(kit, 10.0), 2),
        'dayton_pod_clearance': day,
        'dayton_pod_front_tab_max_x_mm': round(float(tb[3]), 2) if tb else None,
        'clip_inner_x_to_dayton_tab_mm': round(CLIP_X[0] - float(tb[3]), 2) if tb else None,
        'insertion_sweep_overlap_mm3_by_lift': sweep_hits,
        'long_dayton_hooks_kept': {'count': 4, 'x': r7.HOOK_X, 'beam_inner_y': r7.HOOK_Y0, 'catch_z': r7.CATCH_Z},
    }
    r['rev9_check_result'] = {
        'unintended_collisions_kit_speaker': r['overlaps_mm3']['kit_speaker'],
        'unintended_collisions_dayton': r['overlaps_mm3']['dayton_nd65'],
        'passed': not r['overlaps_mm3']['kit_speaker'] and not r['overlaps_mm3']['dayton_nd65'],
        'finding': 'With the confirmed geometry the kit speaker box side stays at |y| = 22.5 above the mid-seam ears, so the lip to |y| = 21.0 '
                   'is buried in the box wall above each ear (lip volume inside the box). The 100 x 45 box below the ears (z -52.8 .. -44.0) also '
                   'runs through the 4 standoffs (dia 8 at x +/-45.5, y +/-18) and into the inner dome at the rear corners. Not printable as a fix '
                   'until the ear/box profile is clarified.'}
    ic = r.get('intended_contacts', [])
    r['intended_contacts'] = [s if not s.startswith('kit speaker ears') else
                              'kit speaker ears on the standoff tops; Rev 9 ear clips snap over the mid-seam ears (0.25 mm play)' for s in ic]
    return r

if __name__ == '__main__':
    main()
