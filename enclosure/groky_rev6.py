                      
import math, json, os
import numpy as np
import groky_rev5 as r5
import groky_enclosure as oe
from groky_enclosure import M, CS, cyl, box, slab, revolve, at_angle, union, to_frame, mf

HERE = oe.HERE
LEDGE_IN_R = r5.LEDGE_IN_R

                                                                                     
SPEAKER_OPTION = os.environ.get("SPEAKER_OPTION", "dayton_nd65").lower()                                                       

                                                                                                                   
ND65_FLANGE      = (64.0, 64.0)                  
ND65_CUTOUT      = 52.0                          
ND65_DEPTH_TOTAL = 48.0                          
ND65_DEPTH_BELOW = 43.0                                   
ND65_HOLE_D      = 4.2                                   
ND65_HOLE_PITCH  = 58.0                                                                                                             

                                                                             
KIT_L            = 100.0                                    
KIT_W            = 45.0                                    
KIT_D            = 21.0                                    
KIT_EAR_PITCH_L  = 91.0                                                                              
KIT_EAR_PITCH_W  = 36.0                                              
KIT_EAR_HOLE_D   = 5.4                               
KIT_EAR_T        = 1.5                                            
KIT_EAR_OUT      = 3.0                                                                                  
KIT_EAR_W        = 8.0                                         
KIT_FRONT_Z      = -23.0                                                                                                         
                                                                                                                                  
KIT_REAR_Z       = KIT_FRONT_Z - KIT_D
KIT_CLR          = 0.5                                      
KIT_STANDOFF_D   = 8.0                                     
KIT_SLOT_W       = 2.9                                                                                   
KIT_SLOT_L       = 5.4                                                                                           
KIT_SLOT_DEPTH   = 8.0                                              
KIT_GUSSET       = True                                                                                                
KIT_SLOT_GRILLE  = True                                                           
KIT_GRILLE_X     = 42.0                                      
KIT_GRILLE_W     = 3.0                                  
KIT_GRILLE_YC    = (20.0, 27.0, 34.0)                                                                                
KIT_GRILLE_LEN   = {20.0: 56.0, 27.0: 70.0, 34.0: 58.0}                                                                                           

                                                                       
USB_PORT_W       = 18.0                          
USB_PORT_H       = 11.0                                                 
USB_PORT_R       = 3.0                                   
USB_CHAMFER      = 1.75                                              
USB_FACET        = (28.0, 17.0, 3.0)                                                                    
USB_FACET_SHIFT  = 2.2                                                                                                            
USB_PLUG_BOOT    = (14.0, 7.5)                                                                           

                   
MIC_ANGLES       = (51.3, 126.2)                                                              
MIC_R            = 43.0                                    
MIC_Z            = 7.4                                             
MIC_BORE_D       = 2.4                                        
MIC_BORE_START_R = 62.3                                                                                                                          
MIC_CSK_D        = 3.8                                                     
MIC_EDGE_R       = {51.3: 47.5, 126.2: 46.0}                                                                                              
COVER_BACK_Z     = 6.4                                                                           
COVER_FRONT_Z    = 8.8                                                                          
PCB_BACK_Z       = 12.3                                                                                    
LID_FRONT_Z      = oe.LID_OUT                         
DUCT_W           = 8.0                                               
DUCT_Z           = (4.0, 8.5)                                                                                                                
DUCT_H           = DUCT_Z[1] - DUCT_Z[0]        
DUCT_WALL        = 1.2                                                
DUCT_BACK_R      = 64.0                                                                                           
DUCT_TIP_R       = {51.3: 49.8, 126.2: 50.2}                                                                                                         
DUCT_TIP_GAP     = 0.8                                                                                                  
DUCT_RIB_T       = 2.0                                                                               
USE_TPU_SLEEVE   = False                                                                                                               

                                                                            
OUTER_SOLID = oe.foot((oe.REAR_OUT_FULL ^ slab(oe.BACK_Z - 1, 0.0)) + (oe.sphere_out ^ slab(0.0, r5.BODY_FACE_Z)))

def radial(m, a):
    return m.rotate((0, 0, a))

def rrect_prism(w, h, r, z0, z1):
    return oe.rrect(w, h, r).extrude(z1 - z0).translate((0, 0, z0))

def hull(ms):
    return M.batch_hull(list(ms))

def slot_prism(length, width, z0, z1):
    return oe.stadium(length, width).extrude(z1 - z0).translate((0, 0, z0))

FACET_F = oe.JACK_F.copy()                                                                                        
FACET_F[:3, 3] = FACET_F[:3, 3] + USB_FACET_SHIFT*FACET_F[:3, 1]

                                                                                       
def usbc_facet_and_port(shell, rear_out):
    fp0 = oe.JACK_FP
                                                                               
    old = [oe.stadium(*oe.JACK_SLOT).extrude(14.0).translate((0, 0, -9.0))]
    for sx in (-1, 1):
        old.append(cyl(oe.JACK_HOLE_D/2, -9.0, 5.0, seg=32).translate((sx*oe.JACK_HOLE_SP/2, 0, 0)))
    plate0 = oe.rrect(fp0[0] + 0.04, fp0[1] + 0.04, fp0[2]).extrude(oe.WALL + 0.02).translate((0, 0, oe.JACK_SEAT - 0.01))
    shell = shell + to_frame(union(old) ^ plate0, FACET_F)
                                                                             
    rm = oe.rrect(fp0[0] + 0.6, fp0[1] + 0.6, fp0[2]).extrude(9.0).translate((0, 0, -6.0))
    shell = shell - to_frame(rm, FACET_F)
    fp = USB_FACET
    remove = oe.rrect(fp[0], fp[1], fp[2]).extrude(16.0).translate((0, 0, -8.0))
    plate = oe.rrect(fp[0] + 0.04, fp[1] + 0.04, fp[2]).extrude(oe.WALL).translate((0, 0, oe.JACK_SEAT))
    shell = (shell - to_frame(remove, FACET_F)) + (oe.foot(to_frame(plate, FACET_F)) ^ OUTER_SOLID)
                                                                                                        
    port = rrect_prism(USB_PORT_W, USB_PORT_H, USB_PORT_R, -12.0, 0.0)
    c = USB_CHAMFER
    ch = hull([rrect_prism(USB_PORT_W, USB_PORT_H, USB_PORT_R, -c - 0.01, -c),
               rrect_prism(USB_PORT_W + 2*c, USB_PORT_H + 2*c, USB_PORT_R + c, 0.0, 6.0)])
    return shell - to_frame(port + ch, FACET_F)

                                                                         
def fill_old_mics(body):
    wall_zone = OUTER_SOLID
    plugs = []
    for a in r5.MIC_ANGLES:
        h = cyl(oe.MIC_D/2 + 0.05, 0, 24, seg=24).rotate((0, 90, 0)).translate((LEDGE_IN_R - 2, 0, r5.MIC_Z))
        plugs.append(radial(h, a) ^ wall_zone)
    return body + (union(plugs) ^ OUTER_SOLID)

def mic_port_cuts():
    cuts = []
    rb = MIC_BORE_D/2
    for a in MIC_ANGLES:
        bore = cyl(rb, 0, 30, seg=32).rotate((0, 90, 0)).translate((MIC_BORE_START_R, 0, MIC_Z))                                                             
                                                                                                                  
        depth = (MIC_CSK_D - MIC_BORE_D)/2
                                                                                           
        r_surf = math.sqrt(oe.R_OUT**2 - MIC_Z**2)
        cs = cyl(rb, 0, depth + 0.01, r1=rb + depth + 0.01, seg=48).rotate((0, 90, 0)).translate((r_surf - depth, 0, MIC_Z))
        cs2 = cyl(MIC_CSK_D/2 + 1.0, 0, 6, seg=48).rotate((0, 90, 0)).translate((r_surf + 0.01, 0, MIC_Z))
        cuts += [radial(bore, a), radial(cs + cs2, a)]
    return cuts

def rr_x(w, h, r, x0, x1):
    return oe.rrect(h, w, r).extrude(x1 - x0).rotate((0, 90, 0)).translate((x0, 0, 0))

def mic_duct(a):
    tip = DUCT_TIP_R[a]
    zc = sum(DUCT_Z)/2
    outer = rr_x(DUCT_W, DUCT_H, 1.2, tip, DUCT_BACK_R).translate((0, 0, zc))
    inner = rr_x(DUCT_W - 2*DUCT_WALL, DUCT_H - 2*DUCT_WALL, 0.5, tip - 1, DUCT_BACK_R + 1).translate((0, 0, zc))
                                                                                                                         
    return radial(outer - inner, a), tip

def mic_bore_cuts():
    return []

def mic_sleeve(a):
    return None

                                                                                      
def kit_positions():
    return [(sx*KIT_EAR_PITCH_L/2, sy*KIT_EAR_PITCH_W/2) for sx in (-1, 1) for sy in (-1, 1)]

def kit_standoffs(rear_out_solid):
    parts = []
    for (x, y) in kit_positions():
        p = cyl(KIT_STANDOFF_D/2, oe.BACK_Z - 1.0, KIT_REAR_Z, seg=64).translate((x, y, 0))
        if KIT_GUSSET:
            s = 1.0 if x > 0 else -1.0
            xa = sorted([x + s*(KIT_STANDOFF_D/2 - 1.0), x + s*(KIT_STANDOFF_D/2 + 0.5)])
            g = hull([box(xa[0], y - 1.5, KIT_REAR_Z - 1.0, xa[1], y + 1.5, KIT_REAR_Z),
                      box(min(s*62.0, s*68.0), y - 1.5, KIT_REAR_Z - 16.0, max(s*62.0, s*68.0), y + 1.5, KIT_REAR_Z - 14.0)])
            p = p + g
        parts.append(p)
    st = union(parts)
                                                     
    return st

def kit_slot_cuts():
    cuts = []
    for (x, y) in kit_positions():
        cuts.append(slot_prism(KIT_SLOT_L, KIT_SLOT_W, KIT_REAR_Z - KIT_SLOT_DEPTH, KIT_REAR_Z + 1).translate((x, y, 0)))
    return cuts

def kit_grille_cuts():
    cuts = []
    for yc in KIT_GRILLE_YC:
        for sy in (-1, 1):
            L = KIT_GRILLE_LEN[yc]
            cuts.append(slot_prism(L, KIT_GRILLE_W, oe.BACK_Z - 1, oe.BACK_IN_Z + 1).translate((0, sy*yc, 0)))
    return cuts

def fill_pod_screws(body):
    plugs = []
    zone = slab(oe.BACK_Z - 0.5, oe.BACK_IN_Z + 0.5)
    for a in (45, 135, 225, 315):
        c = at_angle(cyl(oe.SCREW_CLR_D/2 + 0.05, oe.BACK_Z - 1, oe.BACK_IN_Z + 1, seg=32), oe.POD_MOUNT_R, a)
        c2 = at_angle(cyl(3.4, oe.BACK_Z - 0.01, oe.BACK_Z + 1.7, r1=1.7, seg=40), oe.POD_MOUNT_R, a)
        plugs += [c ^ zone, c2 ^ slab(oe.BACK_Z - 0.5, oe.BACK_Z + 1.7)]
    return body + (union(plugs) ^ OUTER_SOLID)

def kit_speaker_proxy():
    b = box(-KIT_L/2, -KIT_W/2, KIT_REAR_Z, KIT_L/2, KIT_W/2, KIT_FRONT_Z)
    ears = []
    for (x, y) in kit_positions():
        s = 1.0 if x > 0 else -1.0
        e = box(min(x - s*KIT_EAR_W/2, x + s*(KIT_EAR_OUT)), y - KIT_EAR_W/2, KIT_REAR_Z, max(x - s*KIT_EAR_W/2, x + s*(KIT_EAR_OUT)), y + KIT_EAR_W/2, KIT_REAR_Z + KIT_EAR_T)
        e = e - cyl(KIT_EAR_HOLE_D/2, KIT_REAR_Z - 1, KIT_REAR_Z + KIT_EAR_T + 1, seg=24).translate((x, y, 0))
        ears.append(e)
    return b + union(ears)

def dayton_proxy():
    _, spk = oe.make_proxies()
    return spk

                                                                           
def make_body6(option=SPEAKER_OPTION):
    body = r5.make_body()
    body = fill_old_mics(body)
    body = usbc_facet_and_port(body, None)
    adds = []
    for a in MIC_ANGLES:
        d, _ = mic_duct(a); adds.append(d)
    body = body + (union(adds) ^ OUTER_SOLID)                                        
    cuts = mic_port_cuts()
    if option == "kit_speaker":
        body = fill_pod_screws(body)
        body = body + (kit_standoffs(None) ^ OUTER_SOLID)                                                    
        cuts += kit_slot_cuts()
        if KIT_SLOT_GRILLE: cuts += kit_grille_cuts()
    body = body - union(cuts)
                                                                                                                
    return oe.foot(body)

                                                                           
def dayton_pod():
    cup, lid, chamber, _ = oe.make_pod()
    cup = cup - r5.plug_relief()
    cup = cup - cyl(r5.SPK_GROMMET_D/2, 0, 6, seg=24).rotate((0, 90, 0)).translate((oe.POD_OUT_R - 3.5, 0, r5.SPK_EXIT_Z)).rotate((0, 0, r5.SPK_EXIT_ANG))
    lid = lid + cyl(oe.WIRE_HOLE_D/2 + 0.01, oe.LID_IN, oe.LID_OUT, seg=24).translate((0, 30, 0))
    return cup, lid

def to_trimesh(m):
    import trimesh
    v, f = oe.mesh_tuple(m)
    return trimesh.Trimesh(v, f, process=True)

def collision_report(bodies, A):
    rep = {}
    for opt, b in bodies.items():
        items = {'ring': A['ring'], 'display_proxy': A['display_proxy'], 'encoder_proxy': A['encoder_proxy'],
                 'usb_cable_proxy': A['usb_cable_proxy'], 'speaker_leads_proxy': A['speaker_leads_proxy'],
                 'usbc2_plug_proxy': A['usbc2_plug_proxy'], 'knob': A['knob'], 'ph2_header_proxy': A['ph2_header_proxy']}
        if opt == 'dayton_nd65':
            items.update({'pod_cup': A['pod_cup'], 'pod_lid': A['pod_lid'], 'dayton_speaker_proxy': A['speaker_proxy']})
        else:
            items['kit_speaker_proxy'] = kit_speaker_proxy()
        rep[opt] = {n: {'overlap_mm3': round(max((b ^ m).volume(), 0.0), 3), 'gap_mm': round(b.min_gap(m, 20.0), 2)} for n, m in items.items()}
    return rep

def main():
    import trimesh
    out = os.path.join(HERE, 'stl', 'rev6'); os.makedirs(out, exist_ok=True)
    parts5, A, chamber, spk = r5.build_all()
    cup, lid = dayton_pod()
    bodies = {o: make_body6(o) for o in ('dayton_nd65', 'kit_speaker')}
    export = {
        'groky_rev6_dayton_nd65': bodies['dayton_nd65'],
        'groky_rev6_kit_speaker': bodies['kit_speaker'],
        'groky_rev6_front_ring': parts5['ring'],
        'groky_rev6_gasket': parts5['gasket'],
        'groky_rev6_pod_cup_dayton': cup,
        'groky_rev6_pod_lid_dayton': lid,
        'groky_rev6_knob': parts5['knob'],
    }
    rep = {'parts': {}}
    meshes = {}
    for n, m in export.items():
        pm = m
        if n == 'groky_rev6_front_ring': pm = m.rotate((180, 0, 0))
        b = pm.bounding_box()
        pm = pm.translate((-(b[0]+b[3])/2, -(b[1]+b[4])/2, -b[2]))
        tm = to_trimesh(pm)
        tm.export(os.path.join(out, n + '.stl'))
        chk = trimesh.load(os.path.join(out, n + '.stl'))
        bb = chk.bounds
        meshes[n] = tm
        rep['parts'][n] = {'volume_cm3': round(m.volume()/1000, 1), 'watertight': bool(chk.is_watertight),
                           'winding_consistent': bool(chk.is_winding_consistent), 'is_volume': bool(chk.is_volume),
                           'euler_number': int(chk.euler_number), 'bodies': int(chk.body_count), 'manifold_status': str(m.status()),
                           'print_bbox_mm': [round(float(bb[1][i]-bb[0][i]), 1) for i in range(3)]}
                                                                                                      
                                                                                                            
    place = {'groky_rev6_dayton_nd65': (0, 128, 128), 'groky_rev6_kit_speaker': (1, 128, 128),
             'groky_rev6_front_ring': (2, 128, 128), 'groky_rev6_gasket': (3, 128, 80), 'groky_rev6_knob': (3, 128, 200),
             'groky_rev6_pod_cup_dayton': (4, 70, 128), 'groky_rev6_pod_lid_dayton': (4, 186, 128)}
    scene = trimesh.Scene()
    for n, (pl, px, py) in place.items():
        t = meshes[n].copy(); t.apply_translation([px + 280*pl, py, 0]); scene.add_geometry(t, node_name=n, geom_name=n)
    scene.export(os.path.join(HERE, 'groky_groky_rev6_plate.3mf'))
    rep['collisions'] = collision_report(bodies, A)
    rep['mic_ducts'] = {}
    for a in MIC_ANGLES:
        d, tip = mic_duct(a)
        rep['mic_ducts'][str(a)] = {'tip_r': tip, 'z_range': list(DUCT_Z), 'gap_to_display_mm': round(d.min_gap(A['display_proxy'], 10), 2),
                                    'gap_to_ring_mm': round(d.min_gap(A['ring'], 10), 2), 'gap_to_pod_lid_mm': round(d.min_gap(A['pod_lid'], 10), 2)}
    rep['intended_contacts'] = ['ring on body stop face', 'display glass on body ledge', 'kit speaker ears on the standoff tops', 'dayton pod on the back wall']
    with open(os.path.join(HERE, 'report_rev6.json'), 'w') as fh: json.dump(rep, fh, indent=2)
    print(json.dumps(rep, indent=2))

if __name__ == '__main__':
    main()
