                      
import math, json, os, itertools
import numpy as np
import groky_enclosure as oe
import groky_rev7 as r7                                                                             
import groky_rev5 as r5
import groky_rev6 as r6
from groky_enclosure import M, cyl, box, slab, union, to_frame

HERE = oe.HERE
R = oe.R_OUT
BODY_FACE_Z, LEDGE_BOT = r7.BODY_FACE_Z, r7.LEDGE_BOT
rrect_prism = r7.rrect_prism

                                                                                                   
                                                                
JACK_HOLE_SP = oe.JACK_HOLE_SP                                               
JACK_HOLE_D  = oe.JACK_HOLE_D                                         
                                                                            
CABLE_OPEN   = (12.4, 7.0, 0.6)                                                                                           
PLUG_PASS    = (12.0, 6.5)                                                        
                                                                                             
JACK_CY      = -41.8                                                                                                                     
                                                                                                                                     
WALL_T       = oe.WALL                                                             
SEAT_CLR     = 0.3                                                                                                    
                                                                                         
JACK_RCPT    = r7.JACK_RCPT                                
JACK_NOSE    = r7.JACK_NOSE                                                                                         
JACK_FLANGE  = r7.JACK_FLANGE                                                                                  
JACK_BODY    = r7.JACK_BODY                                             
                                                           
SCREW_L      = 8.0                                                                                           
SCREW_HEAD   = (5.5, 1.8)                                                            
KIT_GRILLE_DROP = (-34.0,)                                                                                                   
USER_PLUG    = (12.0, 6.5, 20.0)                                                                                      

def _usb_frame():
    org = np.array([0.0, JACK_CY, oe.BACK_Z])                                            
    xa, ya, za = np.array([1.0, 0, 0]), np.array([0, -1.0, 0]), np.array([0, 0, -1.0])                             
    return oe.frame(org, xa, ya, za), (org, xa, ya, za)
USB_F, USB_AX = _usb_frame()
Z_SEAT    = -WALL_T                                                                                 
Z_FL_BACK = Z_SEAT - JACK_FLANGE[2]                                    
Z_BODY_END = Z_FL_BACK - JACK_BODY[2]                                                 
HOLE_X    = [-JACK_HOLE_SP/2, JACK_HOLE_SP/2]

def usb_cuts():
    w, h, r = CABLE_OPEN
    opening = rrect_prism(w, h, r, Z_SEAT - 1.0, 3.0)
    holes = [cyl(JACK_HOLE_D/2, Z_SEAT - 1.0, 3.0, seg=48).translate((x, 0, 0)) for x in HOLE_X]
    return to_frame(opening, USB_F), [to_frame(hh, USB_F) for hh in holes]

def usb_seat_cut():
    fw, fh, ft = JACK_FLANGE
    return to_frame(rrect_prism(fw + 2*SEAT_CLR, fh + 2*SEAT_CLR, 1.0 + SEAT_CLR, Z_FL_BACK - 0.5, Z_SEAT), USB_F)

def jack_proxy():
    fw, fh, ft = JACK_FLANGE; bw, bh, bd = JACK_BODY
    j = (oe.stadium(*JACK_RCPT).extrude(JACK_NOSE - 0.06).translate((0, 0, Z_SEAT + 0.01))                              
         + rrect_prism(fw, fh, 1.0, Z_FL_BACK, Z_SEAT)
         + box(-bw/2, -bh/2, Z_BODY_END, bw/2, bh/2, Z_FL_BACK + 0.01))
    return to_frame(j, USB_F)

def screws_proxy():
    d, hh = SCREW_HEAD
    s = [cyl(d/2, 0.0, hh, seg=40).translate((x, 0, 0)) + cyl(1.5, -SCREW_L, 0.01, seg=32).translate((x, 0, 0)) for x in HOLE_X]
    return to_frame(union(s), USB_F)

def user_plug_proxy(w=USER_PLUG[0], h=USER_PLUG[1], L=USER_PLUG[2]):
    return to_frame(box(-w/2, -h/2, 0.0, w/2, h/2, L), USB_F)

def jack_cable_start():
    return USB_F @ np.array([0.0, 0.0, Z_BODY_END, 1.0])

def usb_cable_proxy():
    S = jack_cable_start()[:3]
    P = r5.usb_route()
    lead = np.array([S + (P[0] - S)*t for t in np.linspace(0, 1, max(2, int(np.linalg.norm(P[0] - S)/0.5)))])
    return r5.cable_tube(np.vstack([lead, P]), r5.USB_CABLE_D)

                                                                         
def kit_grille_cuts():
    cuts = []
    for yc in r6.KIT_GRILLE_YC:
        for sy in (-1, 1):
            if any(abs(sy*yc - d) < 1e-6 for d in KIT_GRILLE_DROP): continue
            cuts.append(r6.slot_prism(r6.KIT_GRILLE_LEN[yc], r6.KIT_GRILLE_W, oe.BACK_Z - 1, oe.BACK_IN_Z + 1).translate((0, sy*yc, 0)))
    return cuts

def make_body():
    outer = r7.OUTER_SOLID
    inner = (oe.REAR_IN_FULL ^ slab(oe.BACK_IN_Z - 1, 0.0)) + (oe.sphere_in ^ slab(-0.01, r7.POCKET_TOP + 0.01))
    cv = r5.cone_void()
    cavity = oe.foot(inner ^ cv, oe.WALL) + (cv ^ slab(r7.POCKET_TOP - 0.01, BODY_FACE_Z + 2))
    ftool = r5.thread(r5.F_CREST, r7.POCKET_TOP, BODY_FACE_Z + 0.6)
    ftool = ftool + cyl(r5.F_CREST, BODY_FACE_Z - 0.6, BODY_FACE_Z + 0.01, r1=r5.F_CREST + 0.61)
    ftool = (ftool ^ slab(r7.LEDGE_TOP, BODY_FACE_Z + 1)) + ((ftool ^ slab(r7.POCKET_TOP - 0.5, r7.LEDGE_TOP + 0.01)) - cyl(r7.POCKET_R, r7.POCKET_TOP - 1, r7.LEDGE_TOP + 1))
    shell = outer - cavity - ftool
    adds = [r7.kit_standoffs() ^ outer, r7.kit_hooks() ^ outer, r7.pod_pads()]
    disp = r5.make_display()
    for a in r7.MIC_ANGLES:
        d, _ = r7.mic_duct(a, r7.mic_tip_r(disp, a)); adds.append(d ^ outer)
    body = shell + union(adds)
    cuts = []
    p = oe.GRILLE_PITCH
    for j in range(-10, 11):
        for i in range(-10, 11):
            x = i*p + (p/2 if j % 2 else 0); y = j*p*math.sqrt(3)/2
            if math.hypot(x, y) + oe.GRILLE_HOLE/2 <= oe.GRILLE_R:
                cuts.append(cyl(oe.GRILLE_HOLE/2, oe.BACK_Z - 1, oe.BACK_IN_Z + 1, seg=20).translate((x, y + oe.GRILLE_Y, 0)))
    if r7.KIT_GRILLE: cuts += kit_grille_cuts()
    cuts += r7.mic_port_cuts()
    opening, holes = usb_cuts()
    cuts += [opening] + holes + [usb_seat_cut()]
    body = oe.foot(body - union(cuts))
    bump = M.sphere(0.6, 32).translate((r7.DETENT_R, 0, BODY_FACE_Z + r5.DETENT_H - 0.6)) - slab(BODY_FACE_Z - 5, BODY_FACE_Z)
    body = body + (bump + cyl(0.6, BODY_FACE_Z - 0.3, BODY_FACE_Z + 0.001, seg=24).translate((r7.DETENT_R, 0, 0)))
    return body

                                                                             
def build_assembly():
    oe.LEDGE_TOP = LEDGE_BOT
    A = {}
    A['body'] = make_body()
    A['ring'] = r7.make_ring()
    A['gasket_compressed'] = r5.make_gasket(r5.GASKET_GAP - 0.002)
    A['display_proxy'] = r5.make_display()
    A.update(r5.make_display_connectors())
    A['usb_jack_proxy'] = jack_proxy()
    A['jack_screws_proxy'] = screws_proxy()
    A['usb_cable_proxy'] = usb_cable_proxy()
    A['speaker_leads_proxy'] = r5.cable_tube(r5.speaker_route(), r5.SPK_WIRE_D)
    A['kit_speaker_proxy'] = r7.kit_speaker_proxy()
    A['pod_front'] = r7.make_pod_front()
    A['pod_cup'] = r7.make_pod_cup()
    A['pod_seal'] = r7.make_pod_seal() ^ slab(r7.BAFFLE_IN, r7.BAFFLE_IN + r7.POD_SEAL_GAP - 0.002)
    A['dayton_proxy'] = r7.dayton_proxy()
    return A

                                                                                    
PARTS = {
    'groky_rev8_body':        ((0, 0), 'flat back pad down (as Rev 5-7); the three USB-C holes are vertical, no support'),
    'groky_rev8_front_ring':  ((180, 0), 'front face (flat crown) down'),
    'groky_rev8_gasket':      ((0, 0), 'flat, TPU 95A'),
    'groky_rev8_pod_front_dayton': ((0, 0), 'outer (speaker) face down, hooks up'),
    'groky_rev8_pod_cup_dayton':   ((180, 0), 'closed end down'),
    'groky_rev8_pod_seal_dayton':  ((0, 0), 'flat, TPU 95A'),
}
PLATES = {
    'groky_rev8_body': (0, 128, 128), 'groky_rev8_front_ring': (1, 128, 128),
    'groky_rev8_pod_front_dayton': (2, 66, 128), 'groky_rev8_pod_cup_dayton': (2, 190, 128),
    'groky_rev8_gasket': (3, 128, 128), 'groky_rev8_pod_seal_dayton': (3, 128, 128),
}
PLATE_NAMES = ['1: body', '2: front ring', '3: Dayton pod (only for the Dayton option)', '4: TPU: display gasket + pod seal ring']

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
    out = os.path.join(HERE, 'stl', 'rev8'); os.makedirs(out, exist_ok=True)
    export = {'groky_rev8_body': A['body'], 'groky_rev8_front_ring': A['ring'], 'groky_rev8_gasket': r5.make_gasket(),
              'groky_rev8_pod_front_dayton': A['pod_front'], 'groky_rev8_pod_cup_dayton': A['pod_cup'], 'groky_rev8_pod_seal_dayton': r7.make_pod_seal()}
    rep = {'revision': 8, 'parts': {}}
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
    scene.export(os.path.join(HERE, 'groky_groky_rev8_plate.3mf'))
    rep['plates'] = {'layout': PLATE_NAMES, 'part_inside_its_256_plate': plate_fit}
    rep.update(checks(A))
    with open(os.path.join(HERE, 'report_rev8.json'), 'w') as fh: json.dump(rep, fh, indent=2)
    print(json.dumps(rep, indent=2))

def _surf_local(x, y):
    org, xa, ya, za = USB_AX
    lo, hi = -10.0, 10.0
    for _ in range(40):
        m = (lo + hi)/2
        if r7.inside_outer(org + x*xa + y*ya + m*za)[0]: lo = m
        else: hi = m
    return lo

def checks(A):
    r = {}
    body = A['body']
    common = ['body', 'ring', 'gasket_compressed', 'display_proxy', 'usbc1_socket_proxy', 'usbc2_socket_proxy', 'usbc2_plug_proxy',
              'ph2_header_proxy', 'usb_jack_proxy', 'jack_screws_proxy', 'usb_cable_proxy', 'speaker_leads_proxy']
    opts = {'kit_speaker': common + ['kit_speaker_proxy'], 'dayton_nd65': common + ['pod_front', 'pod_cup', 'pod_seal', 'dayton_proxy']}
    intended = [{'usbc1_socket_proxy', 'display_proxy'}, {'usbc2_socket_proxy', 'display_proxy'}, {'ph2_header_proxy', 'display_proxy'},
                {'usbc2_socket_proxy', 'usbc2_plug_proxy'}, {'usbc2_plug_proxy', 'usb_cable_proxy'}, {'ph2_header_proxy', 'speaker_leads_proxy'},
                {'usb_jack_proxy', 'usb_cable_proxy'}, {'usbc1_socket_proxy', 'usbc2_plug_proxy'},
                {'usb_jack_proxy', 'jack_screws_proxy'}]
    ov = {}
    for o, names in opts.items():
        bad = {}
        for a, b in itertools.combinations(names, 2):
            if {a, b} in intended: continue
            v = (A[a] ^ A[b]).volume()
            if v > 1e-3: bad[f'{a} x {b}'] = round(v, 3)
        ov[o] = bad
    r['overlaps_mm3'] = ov
    r['intentional_overlaps_skipped'] = [' x '.join(sorted(s)) for s in intended]
    gaps = {}
    pairs = [('ring', 'body'), ('ring', 'display_proxy'), ('usb_jack_proxy', 'body'), ('jack_screws_proxy', 'body'),
             ('usb_jack_proxy', 'pod_front'), ('usb_jack_proxy', 'pod_cup'), ('usb_jack_proxy', 'kit_speaker_proxy'),
             ('jack_screws_proxy', 'pod_front'), ('jack_screws_proxy', 'pod_cup'), ('jack_screws_proxy', 'kit_speaker_proxy'),
             ('jack_screws_proxy', 'usb_cable_proxy'), ('jack_screws_proxy', 'speaker_leads_proxy'), ('jack_screws_proxy', 'display_proxy'),
             ('usb_cable_proxy', 'body'), ('usb_cable_proxy', 'pod_cup'), ('usb_cable_proxy', 'pod_front'), ('usb_cable_proxy', 'kit_speaker_proxy'),
             ('usb_cable_proxy', 'speaker_leads_proxy'), ('speaker_leads_proxy', 'body'), ('speaker_leads_proxy', 'pod_cup'),
             ('speaker_leads_proxy', 'kit_speaker_proxy'), ('kit_speaker_proxy', 'body'), ('pod_cup', 'body'), ('pod_front', 'body'),
             ('pod_cup', 'pod_front'), ('dayton_proxy', 'pod_cup'), ('dayton_proxy', 'pod_front'), ('pod_cup', 'display_proxy'),
             ('pod_cup', 'usbc2_plug_proxy'), ('pod_cup', 'ph2_header_proxy'), ('display_proxy', 'body'), ('kit_speaker_proxy', 'display_proxy'),
             ('pod_cup', 'ring')]
    for a, b in pairs:
        gaps[f'{a} to {b}'] = round(A[a].min_gap(A[b], 20.0), 2)
    r['min_gap_mm'] = gaps
    r['intended_contacts'] = ['ring stop face on the body face', 'display glass on the body ledge', 'compressed gasket between lip and glass',
                              'kit speaker ears on the standoff tops; hook lips on the box front edge (0.2 mm play)',
                              'Dayton: baffle on 4 pads, driver flange on baffle, cup clamp ring on flange, cup lugs under the body hooks',
                              'USB-C jack flange on the flat inner seat; screw heads on the outer pad; screw threads in the jack ears']

                                                                                          
    rt = A['ring'] ^ slab(0, BODY_FACE_Z - 0.05); bt = body ^ slab(0, BODY_FACE_Z - 0.05)
    v, _ = oe.mesh_tuple(A['ring'])
    lowest = float((-(np.hypot(v[:, 0], v[:, 1]))*math.cos(oe.TH) + v[:, 2]*math.sin(oe.TH)).min() + r5.FOOT_DROP5)
    r['ring'] = {'flutes': r7.FLUTES, 'lip_inner_r': r7.LIP_IN_R, 'glass_overlap_mm': round(oe.GLASS_D/2 - r7.LIP_IN_R, 2),
                 'flat_crown_r': r7.crown_flat(), 'thread_male_zone_z': [round(r7.M_Z[0], 2), round(r7.M_Z[1], 2)],
                 'thread_gap_below_stop_face_mm': round(rt.min_gap(bt, 5.0), 3), 'ring_lowest_above_desk_mm_any_rotation': round(lowest, 2)}
    disp = A['display_proxy']
    UP = np.array(oe.UP_N)
    mics = {}
    for a in r7.MIC_ANGLES:
        tip = r7.mic_tip_r(disp, a)
        duct, chan = r7.mic_duct(a, tip)
        r_surf = math.sqrt(R**2 - r7.MIC_Z**2)
        probe = r7.radial(cyl(3.0, 0, 25, seg=32).rotate((0, 90, 0)).translate((r_surf + 0.6, 0, r7.MIC_Z)), a)
        mics[str(a)] = {'port_z': r7.MIC_Z, 'duct_gap_to_display_mm': round(duct.min_gap(disp, 10.0), 2),
                        'duct_gap_to_ring_mm': round(duct.min_gap(A['ring'], 10.0), 2),
                        'duct_gap_to_pod_cup_mm': round(duct.min_gap(A['pod_cup'], 15.0), 2),
                        'free_air_probe_overlap_mm3': {k: round((probe ^ A[k]).volume(), 3) for k in ('body', 'ring', 'display_proxy')}}
    r['mics'] = mics
    hook_len = (r7.CATCH_Z + r7.HOOK_LIP_T + r7.HOOK_LIP) - oe.BACK_IN_Z
    r['speakers'] = {'one_body_for_both': True, 'screwless': True, 'kit_hooks': 4, 'kit_hook_len_mm': round(hook_len, 1),
                     'kit_gap_box_to_body_mm': round(A['kit_speaker_proxy'].min_gap(body, 10.0), 2),
                     'dayton_pod_hooks': len(r7.POD_HOOK_ANG)}

                                   
    w, h, cr = CABLE_OPEN
    org = USB_AX[0]
                                                                                                    
    def patch_holes(hx, hy):
        p = body ^ to_frame(box(-hx, -hy, Z_SEAT + 0.05, hx, hy, 1.0), USB_F)
        return int(p.genus()), round(p.volume(), 1)
    fw, fh, _ = JACK_FLANGE
    g_fl, _ = patch_holes(fw/2 + SEAT_CLR, fh/2 + SEAT_CLR)
    g_m4, _ = patch_holes(fw/2 + 4.0, fh/2 + 4.0)
                                                                                                
    lower_edges = [-(yc + r6.KIT_GRILLE_W/2) for yc in r6.KIT_GRILLE_YC if -yc not in KIT_GRILLE_DROP] + [oe.GRILLE_Y - oe.GRILLE_R]
    nearest_slot_edge_y = min(lower_edges)                                                                                            
                                                                                                              
    pts = [(x, y) for x in np.linspace(-fw/2, fw/2, 23) for y in np.linspace(-fh/2, fh/2, 10)]
    sag = [_surf_local(x, y) for x, y in pts]
    wall = r7.OUTER_SOLID - (oe.REAR_IN_FULL ^ slab(oe.BACK_IN_Z - 1, 0.0))
    trimmed = usb_seat_cut() ^ wall                                                                                                   
    if trimmed.is_empty(): seat_depth = 0.0
    else:
        vt, _ = oe.mesh_tuple(trimmed.transform(np.linalg.inv(np.vstack([USB_F, [0, 0, 0, 1]]))[:3].tolist()))
        seat_depth = float(vt[:, 2].max() - vt[:, 2].min())
                                                                                                                              
    plug_tube = to_frame(box(-PLUG_PASS[0]/2, -PLUG_PASS[1]/2, Z_SEAT - 30.0, PLUG_PASS[0]/2, PLUG_PASS[1]/2, 10.0), USB_F)
    plug_tube_wall = plug_tube ^ to_frame(box(-20, -20, Z_SEAT - 0.5, 20, 20, 2.0), USB_F)
    max_plug = (w - 0.2, h - 0.2)
    plug = user_plug_proxy()
    vp, _ = oe.mesh_tuple(plug)
    heads_gap = JACK_HOLE_SP - SCREW_HEAD[0]
    S = jack_cable_start()[:3]
    r['usbc'] = {
        'mount': 'Poyiccot B086W5TSZB panel jack screwed directly to the body wall: flange on the inside of the flat back pad, '
                 '2 x M3 screws from outside through the wall into the jack ears. No carrier, no facet, no recess.',
        'openings_in_body': 3,
        'screw_holes': {'count': 2, 'diameter_mm': JACK_HOLE_D, 'spacing_centre_to_centre_mm': JACK_HOLE_SP,
                        'source': 'original model (groky_enclosure.py JACK_HOLE_SP / JACK_HOLE_D), confirmed on the part'},
        'centre_opening': {'w_mm': w, 'h_mm': h, 'corner_r_mm': cr,
                           'passes_plug_overmold_up_to_mm': [round(max_plug[0], 1), round(max_plug[1], 1)],
                           'plug_12x6.5_pushed_through_overlap_with_body_mm3': round((plug_tube_wall ^ body).volume(), 4),
                           'plug_12x6.5_clearance_per_side_mm': [round((w - PLUG_PASS[0])/2, 2), round((h - PLUG_PASS[1])/2, 2)]},
        'web_hole_to_opening_mm': round(JACK_HOLE_SP/2 - JACK_HOLE_D/2 - w/2, 2),
        'wall_from_hole_to_flange_end_mm': round(fw/2 - JACK_HOLE_SP/2 - JACK_HOLE_D/2, 2),
        'flange_overlap_beyond_opening_mm': {'each_side_x': round((fw - w)/2, 2), 'top_bottom_y': round((fh - h)/2, 2)},
        'through_holes_in_wall_under_flange': g_fl,
        'through_holes_in_wall_flange_plus_4mm': g_m4,
        'nearest_other_opening': f'grille / kit-grille slot edge at y = {nearest_slot_edge_y:.1f}, '
                                 f'{(nearest_slot_edge_y) - (JACK_CY + fh/2):.1f} mm above the flange top edge (y = {JACK_CY + fh/2:.1f})',
        'kit_grille_slot_removed_y': list(KIT_GRILLE_DROP),
        'outer_pad_sag_under_flange_footprint_mm': round(max(sag) - min(sag), 3),
        'inner_seat_trim': {'volume_mm3': round(trimmed.volume(), 2), 'max_depth_mm': round(seat_depth, 2),
                            'note': 'flat seat for the flange on the inside; the flange covers it completely'},
        'wall_under_flange_min_mm': round(min(sag) - Z_SEAT, 2),
        'jack_centre_xyz': [round(float(c), 2) for c in org],
        'axis': 'straight back (normal of the flat pad); in the world 12 deg below horizontal',
        'receptacle_face_below_pad_mm': 0.05,
        'receptacle_centre_above_desk_mm': round(float(UP @ org + r5.FOOT_DROP5), 1),
        'user_plug_12x6.5x20_lowest_above_desk_mm': round(float(((vp @ UP) + r5.FOOT_DROP5).min()), 1),
        'clear_width_between_screw_heads_mm': round(heads_gap, 2),
        'screws': {'size': f'M3 x {SCREW_L:.0f} pan head (head {SCREW_HEAD[0]} x {SCREW_HEAD[1]})', 'qty': 2,
                   'tip_z': round(oe.BACK_Z + SCREW_L, 2), 'protrusion_past_flange_mm': round(SCREW_L - WALL_T - JACK_FLANGE[2], 2)},
        'jack_body_rear_xyz': [round(float(c), 2) for c in S],
        'rev7_carrier': 'removed (no groky_rev8_usbc_carrier part)'}
    return r

if __name__ == '__main__':
    main()
