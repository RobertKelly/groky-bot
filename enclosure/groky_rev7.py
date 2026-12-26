                      
import math, json, os
import numpy as np
from matplotlib.path import Path
import groky_enclosure as oe
oe.KNOB_ENABLE = False                                                                           
import groky_rev5 as r5
import groky_rev6 as r6
from groky_enclosure import M, CS, cyl, box, slab, revolve, at_angle, union, to_frame, mf

HERE = oe.HERE
R = oe.R_OUT
FACE_Z, BODY_FACE_Z, POCKET_R, LIP_T = r5.FACE_Z, r5.BODY_FACE_Z, r5.POCKET_R, r5.LIP_T
LEDGE_TOP, LEDGE_BOT, GLASS_FRONT = r5.LEDGE_TOP, r5.LEDGE_BOT, r5.GLASS_FRONT

                                                                                                                         
SKIRT_BOT   = 12.8                                                                                                          
POCKET_TOP  = SKIRT_BOT - 0.4                                
M_Z         = (SKIRT_BOT + 0.25, BODY_FACE_Z - 1.0)                                                         
r5.SKIRT_BOT, r5.POCKET_TOP, r5.M_Z = SKIRT_BOT, POCKET_TOP, M_Z                                                  

                                                                                         
LIP_IN_R    = 58.5                                                                                              
CROWN_OUT_R = 63.0                                                                                                  
NOSE_R      = LIP_T/2                                                      
EDGE_R      = (R**2 - CROWN_OUT_R**2 - FACE_Z**2)/(2*(R - FACE_Z))                                                    
FLUTES      = 0                                             
DETENT_N, DETENT_R, DETENT_L = 36, 66.5, 1.4                                                                           
ARC_SEG     = 48

                                                                            
MIC_ANGLES  = r6.MIC_ANGLES                                                            
MIC_Z       = 10.0                                                                                                                 
MIC_BORE_D  = 2.2
MIC_CSK_D   = 3.8                                     
DUCT_CH     = (5.6, 2.4)                                                       
DUCT_WALL   = (1.2, 1.0)                                                                
DUCT_TIP_GAP = 0.8                                                                                            
DUCT_BACK_R = 64.0                                                         
DUCT_WEDGE  = True                                                                        

                                                                                                                       
KIT_L, KIT_W, KIT_D = r6.KIT_L, r6.KIT_W, r6.KIT_D                         
KIT_FRONT_Z, KIT_REAR_Z = r6.KIT_FRONT_Z, r6.KIT_REAR_Z                            
KIT_EAR_PITCH_L, KIT_EAR_PITCH_W = r6.KIT_EAR_PITCH_L, r6.KIT_EAR_PITCH_W
KIT_EAR_HOLE_D, KIT_EAR_T = r6.KIT_EAR_HOLE_D, r6.KIT_EAR_T
KIT_STANDOFF_D = 8.0
PIN_D       = 4.9                                                                 
PIN_SLOT_W  = 3.2                                                                                
PIN_H       = KIT_EAR_T + 1.0                                         
HOOK_X      = 38.0                                                             
HOOK_W      = 8.0                                        
HOOK_T      = 1.6                                                     
HOOK_CLR    = 0.5                                         
HOOK_LIP    = 1.7                                                                                                         
HOOK_LIP_T  = 0.5                                                                       
HOOK_PLAY   = 0.2                                                                                                    
HOOK_Y0     = KIT_W/2 + HOOK_CLR                         
CATCH_Z     = KIT_FRONT_Z + HOOK_PLAY                                                                                    
POD_PAD_POS = [(32.0, 0.0, 2.5), (-32.0, 0.0, 2.5), (0.0, 30.5, 1.8), (0.0, -30.5, 1.8)]                                             
KIT_GRILLE  = True                                                                                    

                                                                                                                             
DAY_FLANGE_T = 3.0                                                                        
BAFFLE_OUT, BAFFLE_IN = oe.BAFFLE_OUT, oe.BAFFLE_IN                                    
POD_OUT_R, POD_IN_R = oe.POD_OUT_R, oe.POD_IN_R                         
POD_SEAL_GAP = 0.75                                                                       
POD_SEAL_R  = (32.6, 37.3)
FLANGE_BORE_R = oe.SPK_OD/2 + 0.4                                                 
CLAMP_IN_R  = 28.0                                                                                    
POD_USB_FLAT_Y = -36.3                                                                                
POD_HOOK_ANG = (0.0, 90.0, 180.0)                                                  
POD_HOOK_R  = (38.8, 40.2)                                
POD_HOOK_W  = 7.0
POD_BUMP    = 1.0                                                  
POD_HOOK_LIP = 1.2                                           
POD_BUMP_Z  = -30.0                                                   
POD_TAB_R   = 44.6                                                                                 
LUG_T       = 4.0                                                          

                                                                                          
                                                                                                           
JACK_RCPT   = (8.94, 3.26)                                              
JACK_NOSE   = 2.5                                                                 
JACK_FLANGE = (22.0, 9.0, 1.6)                                                                 
JACK_BODY   = (12.0, 6.0, 9.5)                             
USB_TILT    = 10.0                                                                                                                        
USB_SHIFT   = -0.5                                                                                                         
USB_ORIGIN_MARGIN = 0.05                                                                               
CAR_CLR     = 0.15                                            
PORT_W, PORT_H, PORT_R = 25.5, 12.5, 0.3                                                                                  
CAR_W, CAR_H = PORT_W - 2*CAR_CLR, PORT_H - 2*CAR_CLR                
FL_POCKET   = (JACK_FLANGE[0] + 0.4, JACK_FLANGE[1] + 0.4, 1.5)                                 
RCPT_HOLE   = (9.4, 3.8)                                                                     
SEAT_LIP    = 1.5                                                                        
SEAT_LIP_HY = 3.0                                   
SEAT_T      = 1.2                                                               
ARM_L       = 12.0                                  
ARM_T       = 1.2
ARM_LIP     = 0.8                                                 
ARM_LIP_HY  = 3.6                                                                                     
ARM_NUB     = 1.0                                                        
ARM_GAP     = 0.6                                                   
PLATE_T     = 1.2                                           
PLATE_HALF_W = 10.6                                                                                               
BOSS_W      = 4.0                                                                              

                                                                            
def rrect_prism(w, h, r, z0, z1):
    return oe.rrect(w, h, r).extrude(z1 - z0).translate((0, 0, z0))

def hull(ms):
    return M.batch_hull(list(ms))

def radial(m, a):
    return m.rotate((0, 0, a))

def prism_yz(pts_yz, x0, x1):
    s = CS([ccw([(float(y), float(z)) for (y, z) in pts_yz])]).extrude(x1 - x0)                             
    return s.transform([[0, 0, 1, x0], [1, 0, 0, 0], [0, 1, 0, 0]])

def prism_xz(pts_xz, y0, y1):
    s = CS([ccw([(float(z), float(x)) for (x, z) in pts_xz])]).extrude(y1 - y0)                             
    return s.transform([[0, 1, 0, 0], [0, 0, 1, y0], [1, 0, 0, 0]])

def poly_area(p):
    p = np.asarray(p, float)
    return 0.5*float(np.sum(p[:, 0]*np.roll(p[:, 1], -1) - np.roll(p[:, 0], -1)*p[:, 1]))

def ccw(p):
    return p if poly_area(p) > 0 else p[::-1]

OUTER_SOLID = oe.foot((oe.REAR_OUT_FULL ^ slab(oe.BACK_Z - 1, 0.0)) + (oe.sphere_out ^ slab(0.0, BODY_FACE_Z)))

def _rear_inset(d):
    full = oe._REAR_POLY + [(-r, z) for (r, z) in reversed(oe._REAR_POLY[1:])]
    cs = CS([full]).offset(-d, mf.JoinType.Round, 2.0, 96)
    return oe._half(cs).revolve(oe.SEG)
SEAT_INSET = _rear_inset(SEAT_T)

_REAR_PATH = Path(np.array(oe._REAR_POLY + [(0.0, 5.0)]))
def inside_outer(p):
    p = np.atleast_2d(p)
    return _REAR_PATH.contains_points(np.c_[np.hypot(p[:, 0], p[:, 1]), p[:, 2]])

                                                                                     
def ring_profile():
    rs = math.sqrt(R**2 - BODY_FACE_Z**2)
    cz = FACE_Z - EDGE_R; cr = CROWN_OUT_R
    a_t = math.atan2(cz, cr)                                                                          
    a0 = math.asin(BODY_FACE_Z/R)
    pts = [(POCKET_R, BODY_FACE_Z), (rs, BODY_FACE_Z)]
    for a in np.linspace(a0, a_t, 12)[1:]:
        pts.append((R*math.cos(a), R*math.sin(a)))
    q = math.radians(45.0)
    for a in np.linspace(a_t, q, ARC_SEG)[1:]:                                                      
        pts.append((cr + EDGE_R*math.cos(a), cz + EDGE_R*math.sin(a)))
    pe = pts[-1]
    pts.append((pe[0] - (FACE_Z - pe[1]), FACE_Z))                                   
    nc = (LIP_IN_R + NOSE_R, FACE_Z - NOSE_R)
    pn = (nc[0] + NOSE_R*math.cos(math.radians(135)), nc[1] + NOSE_R*math.sin(math.radians(135)))
    pts.append((pn[0] + (FACE_Z - pn[1]), FACE_Z))                                                  
    for a in np.linspace(math.radians(135), 3*math.pi/2, ARC_SEG):
        pts.append((nc[0] + NOSE_R*math.cos(a), nc[1] + NOSE_R*math.sin(a)))
    pts.append((POCKET_R, FACE_Z - LIP_T))
    return ccw(pts)

def crown_flat():
    p = ring_profile()
    zs = [pt for pt in p if abs(pt[1] - FACE_Z) < 1e-9]
    return [round(min(x for x, _ in zs), 2), round(max(x for x, _ in zs), 2)]

def make_ring():
    band = CS([ring_profile()]).revolve(oe.SEG)
    skirt = cyl(r5.M_ROOT, SKIRT_BOT, BODY_FACE_Z + 0.01) - cyl(POCKET_R, SKIRT_BOT - 1, BODY_FACE_Z + 1)
    teeth = r5.thread(r5.M_ROOT - 0.2, M_Z[0], M_Z[1]) - cyl(POCKET_R, M_Z[0] - 1, M_Z[1] + 1)
    leadin = revolve([(0, M_Z[0]), (r5.M_ROOT, M_Z[0]), (r5.M_ROOT + 3, M_Z[0] + 3), (r5.M_ROOT + 3, 40), (0, 40)])
    ring = band + skirt + (teeth ^ leadin)
    cuts = []
    for k in range(DETENT_N):                                                                                        
        v = M.cube((DETENT_L, 0.9, 0.9), True).rotate((45, 0, 0)).translate((DETENT_R, 0, BODY_FACE_Z))
        cuts.append(v.rotate((0, 0, 360.0*k/DETENT_N)))
    return ring - union(cuts)

                                                                                                    
def _usb_axes():
    t = math.radians(USB_TILT)
    xa = np.array([1.0, 0, 0]); ya = np.array([0, -math.cos(t), -math.sin(t)]); za = np.array([0, math.sin(t), -math.cos(t)])
    p0 = np.array([0.0, oe.JACK_Y, oe.BACK_Z + oe.JACK_RECESS]) + USB_SHIFT*ya
    return p0, xa, ya, za

def _surf(p0, xa, ya, za, x, y):
    lo, hi = -20.0, 20.0
    for _ in range(40):
        m = (lo + hi)/2
        if inside_outer(p0 + x*xa + y*ya + m*za)[0]: lo = m
        else: hi = m
    return lo

def _usb_frame():
    p0, xa, ya, za = _usb_axes()
    nose = min(_surf(p0, xa, ya, za, x, y) for x in (-JACK_RCPT[0]/2, 0, JACK_RCPT[0]/2) for y in (-JACK_RCPT[1]/2, 0, JACK_RCPT[1]/2))
    org = p0 + (nose - USB_ORIGIN_MARGIN)*za
    return oe.frame(org, xa, ya, za), (org, xa, ya, za)
USB_F, USB_AX = _usb_frame()
Z_FL_FRONT = -JACK_NOSE                                                                                 
Z_CATCH    = Z_FL_FRONT - JACK_FLANGE[2] - 0.05                                                                
Z_REAR     = Z_CATCH - ARM_L - 1.5                                 

def usb_port_cut():
    port = rrect_prism(PORT_W, PORT_H, PORT_R, -25.0, 12.0)
    seats = []
    for s in (-1, 1):
        x0, x1 = sorted([s*(PORT_W/2 - 0.5), s*(PORT_W/2 + SEAT_LIP + CAR_CLR)])
        seats.append(box(x0, -SEAT_LIP_HY - CAR_CLR, -12.0, x1, SEAT_LIP_HY + CAR_CLR, 12.0))
    seat = to_frame(union(seats), USB_F) ^ (oe.REAR_OUT_FULL - SEAT_INSET)
    return to_frame(port, USB_F) + seat

def usb_boss():
    blocks = []
    for s in (-1, 1):
        x0, x1 = sorted([s*(PORT_W/2 - 1.0), s*(PORT_W/2 + BOSS_W)])
        blocks.append(box(x0, -PORT_H/2 - 0.5, Z_CATCH, x1, PORT_H/2 + 0.5, 10.0))
    return to_frame(union(blocks), USB_F) ^ OUTER_SOLID

def make_carrier_local():
    hw, hh = CAR_W/2, CAR_H/2
    zp = Z_CATCH + ARM_GAP                                                             
    plug = rrect_prism(CAR_W, CAR_H, max(PORT_R - CAR_CLR, 0.3), zp, 12.0)
    lips = []
    for s in (-1, 1):
        x0, x1 = sorted([s*(hw - 0.3), s*(hw + SEAT_LIP)])
        lips.append(box(x0, -SEAT_LIP_HY, -6.0, x1, SEAT_LIP_HY, 12.0))
    plates = []
    for s in (-1, 1):
        y0, y1 = sorted([s*(hh - PLATE_T), s*hh])
        plates.append(box(-PLATE_HALF_W, y0, Z_REAR, PLATE_HALF_W, y1, zp + 0.5))
        plates.append(box(-hw, y0, Z_REAR, hw, y1, Z_REAR + 1.5))                                              
    posts, arms = [], []
    for s in (-1, 1):
        x0, x1 = sorted([s*(hw - ARM_T), s*hw])
        posts.append(box(x0, -hh, Z_REAR, x1, hh, Z_REAR + 1.5))
        arms.append(box(x0, -hh, Z_REAR + 1.4, x1, hh, Z_CATCH))
        xo = s*hw; xi = s*(hw - ARM_T)
                                                                     
        lip = [(xo - s*0.01, Z_CATCH), (xo + s*ARM_LIP, Z_CATCH), (xo + s*ARM_LIP, Z_CATCH - 0.4), (xo - s*0.01, Z_CATCH - 0.4 - ARM_LIP)]
        arms.append(prism_xz(ccw(lip), -ARM_LIP_HY, ARM_LIP_HY))
                                                                                                      
        nub = [(xi + s*0.01, Z_CATCH), (xi - s*ARM_NUB, Z_CATCH), (xi - s*ARM_NUB, Z_CATCH - 0.3), (xi + s*0.01, Z_CATCH - 0.3 - ARM_NUB)]
        nh = JACK_FLANGE[1]/2 + 0.1
        arms.append(prism_xz(ccw(nub), -nh, nh))
    body = plug + union(lips) + union(plates) + union(posts) + union(arms)
    cuts = [rrect_prism(FL_POCKET[0], FL_POCKET[1], FL_POCKET[2], Z_REAR - 1, Z_FL_FRONT + 0.05),
            oe.stadium(*RCPT_HOLE).extrude(20.0).translate((0, 0, Z_FL_FRONT - 1.0))]
    return body - union(cuts)

def make_carrier():
    loc = make_carrier_local()
    asm = to_frame(loc, USB_F)
    hw = CAR_W/2
    zones = []
    for sd in (-1, 1):
        x0, x1 = sorted([sd*(hw - 0.3), sd*(hw + SEAT_LIP + 1)])
        zones.append(box(x0, -SEAT_LIP_HY - 1, -12.0, x1, SEAT_LIP_HY + 1, 12.0))
    lipzone = to_frame(union(zones), USB_F)
    keep = (oe.REAR_OUT_FULL - lipzone) + (lipzone ^ (oe.REAR_OUT_FULL - SEAT_INSET))
    return asm ^ keep

def jack_proxy():
    fw, fh, ft = JACK_FLANGE; bw, bh, bd = JACK_BODY
    j = (oe.stadium(*JACK_RCPT).extrude(JACK_NOSE - 0.02).translate((0, 0, Z_FL_FRONT + 0.01))
         + rrect_prism(fw, fh, 1.0, Z_FL_FRONT - ft, Z_FL_FRONT)
         + box(-bw/2, -bh/2, Z_FL_FRONT - ft - bd, bw/2, bh/2, Z_FL_FRONT - ft))
    return to_frame(j, USB_F)

def user_plug_proxy(L=20.0, w=12.0, h=6.5):
    return to_frame(box(-w/2, -h/2, 0.0, w/2, h/2, L), USB_F)

def jack_cable_start():
    return (USB_F @ np.array([0.0, 0.0, Z_FL_FRONT - JACK_FLANGE[2] - JACK_BODY[2], 1.0]))

                                                                                     
def mic_tip_r(display, a):
    w = DUCT_CH[0] + 2*DUCT_WALL[0]
    ztop = MIC_Z + DUCT_CH[1]/2 + DUCT_WALL[1]
    band = radial(box(30.0, -w/2 - 0.5, -50, 75.0, w/2 + 0.5, ztop + 0.01), a)
    part = display ^ band
    if part.is_empty(): return 48.0
    v, _ = oe.mesh_tuple(part)
    return float(np.hypot(v[:, 0], v[:, 1]).max()) + DUCT_TIP_GAP

def mic_duct(a, tip):
    cw, ch = DUCT_CH; ww, wt = DUCT_WALL
    W, H = cw + 2*ww, ch + 2*wt
    def rr(w, h, r, x0, x1):
        return oe.rrect(h, w, r).extrude(x1 - x0).rotate((0, 90, 0)).translate((x0, 0, MIC_Z))
    outer = rr(W, H, 1.0, tip, DUCT_BACK_R)
    parts = [outer]
    if DUCT_WEDGE:                                                                        
        zb = MIC_Z - H/2
        L = 75.0 - tip
        wedge = prism_xz(ccw([(tip + 0.6, zb + 0.01), (75.0, zb + 0.01), (75.0, zb - L + 0.6)]), -W/2, W/2)
        parts.append(wedge)
    inner = rr(cw, ch, 0.5, tip - 1, DUCT_BACK_R + 1)
    return radial(union(parts) - inner, a), radial(inner, a)

def mic_port_cuts():
    cuts = []
    rb = MIC_BORE_D/2
    r_surf = math.sqrt(R**2 - MIC_Z**2)
    for a in MIC_ANGLES:
        bore = cyl(rb, 0, 30, seg=32).rotate((0, 90, 0)).translate((DUCT_BACK_R - 2.0, 0, MIC_Z))
        depth = (MIC_CSK_D - MIC_BORE_D)/2
        cs = cyl(rb, 0, depth + 0.01, r1=rb + depth + 0.01, seg=48).rotate((0, 90, 0)).translate((r_surf - depth, 0, MIC_Z))
        cs2 = cyl(MIC_CSK_D/2 + 1.0, 0, 6, seg=48).rotate((0, 90, 0)).translate((r_surf + 0.01, 0, MIC_Z))
        cuts += [radial(bore, a), radial(cs + cs2, a)]
    return cuts

                                                                                                             
def kit_positions():
    return [(sx*KIT_EAR_PITCH_L/2, sy*KIT_EAR_PITCH_W/2) for sx in (-1, 1) for sy in (-1, 1)]

def kit_standoffs():
    parts = []
    for (x, y) in kit_positions():
        p = cyl(KIT_STANDOFF_D/2, oe.BACK_Z - 1.0, KIT_REAR_Z, seg=64).translate((x, y, 0))
        s = 1.0 if x > 0 else -1.0
        xa = sorted([x + s*(KIT_STANDOFF_D/2 - 1.0), x + s*(KIT_STANDOFF_D/2 + 0.5)])
        g = hull([box(xa[0], y - 1.5, KIT_REAR_Z - 1.0, xa[1], y + 1.5, KIT_REAR_Z),
                  box(min(s*62.0, s*68.0), y - 1.5, KIT_REAR_Z - 16.0, max(s*62.0, s*68.0), y + 1.5, KIT_REAR_Z - 14.0)])
        if x < 0:
            pin = cyl(PIN_D/2, KIT_REAR_Z - 0.01, KIT_REAR_Z + PIN_H - 0.6, seg=40) + \
                  cyl(PIN_D/2, KIT_REAR_Z + PIN_H - 0.6, KIT_REAR_Z + PIN_H, r1=PIN_D/2 - 0.6, seg=40)
        else:
            pin = hull([box(-PIN_SLOT_W/2, -PIN_D/2 + PIN_SLOT_W/2, KIT_REAR_Z - 0.01, PIN_SLOT_W/2, PIN_D/2 - PIN_SLOT_W/2, KIT_REAR_Z + 0.01)] +
                       [cyl(PIN_SLOT_W/2, KIT_REAR_Z - 0.01, KIT_REAR_Z + PIN_H - 0.6, seg=32).translate((0, sy*(PIN_D/2 - PIN_SLOT_W/2), 0)) for sy in (-1, 1)] +
                       [cyl(PIN_SLOT_W/2 - 0.6, KIT_REAR_Z + PIN_H - 0.6, KIT_REAR_Z + PIN_H, seg=32).translate((0, sy*(PIN_D/2 - PIN_SLOT_W/2), 0)) for sy in (-1, 1)])
        parts.append(p + g + pin.translate((x, y, 0)))
    return union(parts)

def kit_hooks():
    hooks = []
    y0, y1 = HOOK_Y0, HOOK_Y0 + HOOK_T
    ztop = CATCH_Z + HOOK_LIP_T + HOOK_LIP + 0.3
    for sx in (-1, 1):
        for sy in (-1, 1):
            beam = box(-HOOK_W/2, y0, oe.BACK_Z - 1.0, HOOK_W/2, y1, ztop)
            prof = [(y1, CATCH_Z), (y0 - HOOK_LIP, CATCH_Z), (y0 - HOOK_LIP, CATCH_Z + HOOK_LIP_T), (y1 - 0.01, ztop)]
            lip = prism_yz(ccw(prof), -HOOK_W/2, HOOK_W/2)
            h = beam + lip
            if sy < 0: h = h.mirror((0, 1, 0))
            hooks.append(h.translate((sx*HOOK_X, 0, 0)))
    return union(hooks)

def pod_pads():
    return union([cyl(r, oe.BACK_IN_Z - 1.0, BAFFLE_OUT, seg=32).translate((x, y, 0)) for (x, y, r) in POD_PAD_POS])

def fill_pod_screws(body):
    return r6.fill_pod_screws(body)

                                                                         
def make_body():
    outer = OUTER_SOLID
    inner = (oe.REAR_IN_FULL ^ slab(oe.BACK_IN_Z - 1, 0.0)) + (oe.sphere_in ^ slab(-0.01, POCKET_TOP + 0.01))
    cv = r5.cone_void()
    cavity = oe.foot(inner ^ cv, oe.WALL) + (cv ^ slab(POCKET_TOP - 0.01, BODY_FACE_Z + 2))
    ftool = r5.thread(r5.F_CREST, POCKET_TOP, BODY_FACE_Z + 0.6)
    ftool = ftool + cyl(r5.F_CREST, BODY_FACE_Z - 0.6, BODY_FACE_Z + 0.01, r1=r5.F_CREST + 0.61)
    ftool = (ftool ^ slab(LEDGE_TOP, BODY_FACE_Z + 1)) + ((ftool ^ slab(POCKET_TOP - 0.5, LEDGE_TOP + 0.01)) - cyl(POCKET_R, POCKET_TOP - 1, LEDGE_TOP + 1))
    shell = outer - cavity - ftool
    adds = [usb_boss(), kit_standoffs() ^ OUTER_SOLID, kit_hooks() ^ OUTER_SOLID, pod_pads()]
    disp = r5.make_display()
    for a in MIC_ANGLES:
        d, _ = mic_duct(a, mic_tip_r(disp, a)); adds.append(d ^ OUTER_SOLID)
    body = shell + union(adds)
    cuts = []
    p = oe.GRILLE_PITCH
    for j in range(-10, 11):
        for i in range(-10, 11):
            x = i*p + (p/2 if j % 2 else 0); y = j*p*math.sqrt(3)/2
            if math.hypot(x, y) + oe.GRILLE_HOLE/2 <= oe.GRILLE_R:
                cuts.append(cyl(oe.GRILLE_HOLE/2, oe.BACK_Z - 1, oe.BACK_IN_Z + 1, seg=20).translate((x, y + oe.GRILLE_Y, 0)))
    if KIT_GRILLE: cuts += r6.kit_grille_cuts()
    cuts += mic_port_cuts()
    cuts.append(usb_port_cut())
    body = oe.foot(body - union(cuts))
    bump = M.sphere(0.6, 32).translate((DETENT_R, 0, BODY_FACE_Z + r5.DETENT_H - 0.6)) - slab(BODY_FACE_Z - 5, BODY_FACE_Z)
    body = body + (bump + cyl(0.6, BODY_FACE_Z - 0.3, BODY_FACE_Z + 0.001, seg=24).translate((DETENT_R, 0, 0)))
    return body

                                                                                               
def make_pod_front():
    disc = cyl(POD_OUT_R, BAFFLE_OUT, BAFFLE_IN)
    tabs = []
    for (x, y) in kit_positions():
        a = math.degrees(math.atan2(y, x))
        tabs.append(radial(box(POD_OUT_R - 2.0, -3.0, BAFFLE_OUT, POD_TAB_R, 3.0, BAFFLE_IN), a))
    hooks = []
    zl = POD_BUMP_Z
    for a in POD_HOOK_ANG:
        r0, r1 = POD_HOOK_R
        root = box(POD_OUT_R - 2.0, -POD_HOOK_W/2, BAFFLE_OUT, r1, POD_HOOK_W/2, BAFFLE_IN)
        beam = box(r0, -POD_HOOK_W/2, BAFFLE_IN - 0.01, r1, POD_HOOK_W/2, zl + 0.6 + POD_HOOK_LIP + 0.3)
        rin = POD_OUT_R + 0.1
        lip = prism_xz(ccw([(r0 + 0.01, zl), (rin, zl), (rin, zl + 0.6), (r0 + 0.01, zl + 0.6 + (r0 - rin))]), -POD_HOOK_W/2, POD_HOOK_W/2)
        hooks.append(radial(root + beam + lip, a))
    f = disc + union(tabs) + union(hooks)
    cuts = [cyl(oe.SPK_CUT/2, BAFFLE_OUT - 1, BAFFLE_IN + 1),
            cyl(oe.SPK_CUT/2 + 2.0, BAFFLE_OUT - 0.01, BAFFLE_OUT + 2.0, r1=oe.SPK_CUT/2),
            box(-60, -80, BAFFLE_OUT - 1, 60, POD_USB_FLAT_Y, BAFFLE_IN + 1)]
    return f - union(cuts)

def make_pod_cup():
    zb = BAFFLE_IN + POD_SEAL_GAP
    zc = BAFFLE_IN + DAY_FLANGE_T                                      
    cup = cyl(POD_OUT_R, zb, oe.LID_OUT)
    cup = cup + cyl(oe.POD_FLANGE_R, oe.LID_IN - oe.POD_FLANGE_H, oe.LID_OUT)
    cup = cup + cyl(POD_OUT_R, oe.LID_IN - oe.POD_FLANGE_H - (oe.POD_FLANGE_R - POD_OUT_R), oe.LID_IN - oe.POD_FLANGE_H, r1=oe.POD_FLANGE_R)
                                                                           
    bumps = []
    for a in POD_HOOK_ANG:
        prof = [(POD_OUT_R - 0.5, POD_BUMP_Z), (POD_OUT_R + POD_BUMP, POD_BUMP_Z), (POD_OUT_R + POD_BUMP, POD_BUMP_Z - 0.3),
                (POD_OUT_R - 0.5, POD_BUMP_Z - 0.3 - POD_BUMP - 0.5)]
        bumps.append(radial(prism_xz(ccw(prof), -POD_HOOK_W/2 + 0.5, POD_HOOK_W/2 - 0.5), a))
                                                                                                                         
    lugs = []
    for sx in (-1, 1):
        for sy in (-1, 1):
            blk = box(HOOK_X - HOOK_W/2 - 1.0, HOOK_Y0 - 4.5, CATCH_Z - LUG_T, HOOK_X + HOOK_W/2 + 1.0, HOOK_Y0 - 0.3, CATCH_Z)
            a = math.atan2(HOOK_Y0 - 2.0, HOOK_X)
            wall = box(POD_OUT_R - 3.0, -4.0, CATCH_Z - LUG_T, POD_OUT_R - 0.5, 4.0, CATCH_Z + 9.0).rotate((0, 0, math.degrees(a)))
            lug = hull([blk, wall])
            keep_out = box(HOOK_X - HOOK_W/2 - 0.5, HOOK_Y0 - HOOK_LIP - 0.4, CATCH_Z, HOOK_X + HOOK_W/2 + 0.5, HOOK_Y0 + HOOK_T + 1, CATCH_Z + 12.0)
            lug = lug - keep_out
            lug = lug.mirror((1, 0, 0)) if sx < 0 else lug
            lug = lug.mirror((0, 1, 0)) if sy < 0 else lug
            lugs.append(lug)
    cup = cup + union(bumps) + union(lugs)
    cavity = pod_cavity()
    cup = cup - cavity
    cuts = [cyl(r5.SPK_GROMMET_D/2, 0, 6, seg=24).rotate((0, 90, 0)).translate((POD_OUT_R - 3.5, 0, r5.SPK_EXIT_Z)).rotate((0, 0, r5.SPK_EXIT_ANG)),
            r5.plug_relief(),
            box(oe.PLUG_X - oe.PLUG_NOTCH, -70, oe.LID_IN - 1, oe.PLUG_X + oe.PLUG_NOTCH, oe.PLUG_EDGE_Y + 0.5, oe.LID_OUT + 1) - cyl(43.5, oe.LID_IN - 2, oe.LID_OUT + 2)]
    return cup - union(cuts)

def pod_cavity():
    zb = BAFFLE_IN + POD_SEAL_GAP
    zc = BAFFLE_IN + DAY_FLANGE_T
    z1 = zc + 2.0; z2 = z1 + (POD_IN_R - CLAMP_IN_R)
    return (cyl(POD_IN_R, z2 - 0.01, oe.LID_IN) + cyl(CLAMP_IN_R, z1, z2, r1=POD_IN_R) + cyl(CLAMP_IN_R, zc - 0.01, z1 + 0.01)
            + cyl(FLANGE_BORE_R, zb - 1, zc))

def make_pod_seal():
    z0 = BAFFLE_IN
    return cyl(POD_SEAL_R[1], z0, z0 + 1.0) - cyl(POD_SEAL_R[0], z0 - 1, z0 + 2)

def make_gasket():
    return r5.make_gasket()

                                                                                       
def kit_speaker_proxy():
    m = r6.kit_speaker_proxy()
    for (x, y) in kit_positions():
        m = m - cyl(KIT_EAR_HOLE_D/2, KIT_REAR_Z - 1, KIT_FRONT_Z + 1, seg=32).translate((x, y, 0))
    return m

def dayton_proxy():
    _, spk = oe.make_proxies()
    return spk

def usb_cable_proxy():
    S = jack_cable_start()[:3]
    P = r5.usb_route()
    lead = np.array([S + (P[0] - S)*t for t in np.linspace(0, 1, max(2, int(np.linalg.norm(P[0] - S)/0.5)))])
    return r5.cable_tube(np.vstack([lead, P]), r5.USB_CABLE_D)

def build_assembly():
    oe.LEDGE_TOP = LEDGE_BOT
    A = {}
    A['body'] = make_body()
    A['ring'] = make_ring()
    A['gasket_compressed'] = r5.make_gasket(r5.GASKET_GAP - 0.002)
    A['display_proxy'] = r5.make_display()
    A.update(r5.make_display_connectors())
    A['usb_carrier'] = make_carrier()
    A['usb_jack_proxy'] = jack_proxy()
    A['usb_cable_proxy'] = usb_cable_proxy()
    A['speaker_leads_proxy'] = r5.cable_tube(r5.speaker_route(), r5.SPK_WIRE_D)
    A['kit_speaker_proxy'] = kit_speaker_proxy()
    A['pod_front'] = make_pod_front()
    A['pod_cup'] = make_pod_cup()
    A['pod_seal'] = make_pod_seal() ^ slab(BAFFLE_IN, BAFFLE_IN + POD_SEAL_GAP - 0.002)             
    A['dayton_proxy'] = dayton_proxy()
    return A

                                                                                    
PARTS = {                                                         
    'groky_rev7_body':        ((0, 0), 'flat back pad down (as Rev 5/6)'),
    'groky_rev7_front_ring':  ((180, 0), 'front face (flat crown) down'),
    'groky_rev7_usbc_carrier': ((90, 0), 'on its flat top side (local -y down); snap arms stand on the bed'),
    'groky_rev7_gasket':      ((0, 0), 'flat, TPU 95A'),
    'groky_rev7_pod_front_dayton': ((0, 0), 'outer (speaker) face down, hooks up'),
    'groky_rev7_pod_cup_dayton':   ((180, 0), 'closed end down'),
    'groky_rev7_pod_seal_dayton':  ((0, 0), 'flat, TPU 95A'),
}

def print_pose(n, m):
    rx, ry = PARTS[n][0]
    if n == 'groky_rev7_usbc_carrier':
        m = m.transform(np.linalg.inv(np.vstack([USB_F, [0, 0, 0, 1]]))[:3].tolist())                            
        m = m.rotate((90, 0, 0))                                                          
    else:
        m = m.rotate((rx, ry, 0))
    b = m.bounding_box()
    return m.translate((-(b[0]+b[3])/2, -(b[1]+b[4])/2, -b[2]))

PLATES = {                                                                                     
    'groky_rev7_body': (0, 128, 128),
    'groky_rev7_front_ring': (1, 128, 128), 'groky_rev7_usbc_carrier': (1, 28, 28),
    'groky_rev7_pod_front_dayton': (2, 66, 128), 'groky_rev7_pod_cup_dayton': (2, 190, 128),
    'groky_rev7_gasket': (3, 128, 128), 'groky_rev7_pod_seal_dayton': (3, 128, 128),
}
PLATE_NAMES = ['1: body', '2: front ring + USB-C carrier', '3: Dayton pod (only for the Dayton option)', '4: TPU: display gasket + pod seal ring']

def to_trimesh(m):
    import trimesh
    v, f = oe.mesh_tuple(m)
    return trimesh.Trimesh(v, f, process=True)

def main():
    import trimesh
    A = build_assembly()
    out = os.path.join(HERE, 'stl', 'rev7'); os.makedirs(out, exist_ok=True)
    export = {'groky_rev7_body': A['body'], 'groky_rev7_front_ring': A['ring'], 'groky_rev7_usbc_carrier': A['usb_carrier'],
              'groky_rev7_gasket': r5.make_gasket(), 'groky_rev7_pod_front_dayton': A['pod_front'],
              'groky_rev7_pod_cup_dayton': A['pod_cup'], 'groky_rev7_pod_seal_dayton': make_pod_seal()}
    rep = {'revision': 7, 'parts': {}}
    meshes = {}
    for n, m in export.items():
        pm = print_pose(n, m)
        tm = to_trimesh(pm)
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
    scene.export(os.path.join(HERE, 'groky_groky_rev7_plate.3mf'))
    rep['plates'] = {'layout': PLATE_NAMES, 'part_inside_its_256_plate': plate_fit}
    rep.update(checks(A))
    with open(os.path.join(HERE, 'report_rev7.json'), 'w') as fh: json.dump(rep, fh, indent=2)
    print(json.dumps(rep, indent=2))

def checks(A):
    import itertools
    r = {}
    body = A['body']
                                                                                                         
    common = ['body', 'ring', 'gasket_compressed', 'display_proxy', 'usbc1_socket_proxy', 'usbc2_socket_proxy', 'usbc2_plug_proxy',
              'ph2_header_proxy', 'usb_carrier', 'usb_jack_proxy', 'usb_cable_proxy', 'speaker_leads_proxy']
    opts = {'kit_speaker': common + ['kit_speaker_proxy'], 'dayton_nd65': common + ['pod_front', 'pod_cup', 'pod_seal', 'dayton_proxy']}
    intended = [{'usbc1_socket_proxy', 'display_proxy'}, {'usbc2_socket_proxy', 'display_proxy'}, {'ph2_header_proxy', 'display_proxy'},
                {'usbc2_socket_proxy', 'usbc2_plug_proxy'}, {'usbc2_plug_proxy', 'usb_cable_proxy'}, {'ph2_header_proxy', 'speaker_leads_proxy'},
                {'usb_jack_proxy', 'usb_cable_proxy'}, {'usbc1_socket_proxy', 'usbc2_plug_proxy'}]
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
    pairs = [('ring', 'body'), ('ring', 'display_proxy'), ('usb_carrier', 'body'), ('usb_jack_proxy', 'usb_carrier'), ('usb_jack_proxy', 'body'),
             ('usb_carrier', 'pod_front'), ('usb_carrier', 'pod_cup'), ('usb_jack_proxy', 'pod_front'), ('usb_cable_proxy', 'body'),
             ('usb_cable_proxy', 'pod_cup'), ('usb_cable_proxy', 'pod_front'), ('usb_cable_proxy', 'kit_speaker_proxy'), ('speaker_leads_proxy', 'body'),
             ('speaker_leads_proxy', 'pod_cup'), ('speaker_leads_proxy', 'kit_speaker_proxy'), ('kit_speaker_proxy', 'body'),
             ('pod_cup', 'body'), ('pod_front', 'body'), ('pod_cup', 'pod_front'), ('dayton_proxy', 'pod_cup'), ('dayton_proxy', 'pod_front'),
             ('pod_cup', 'display_proxy'), ('pod_cup', 'usbc2_plug_proxy'), ('pod_cup', 'ph2_header_proxy'), ('display_proxy', 'body'),
             ('kit_speaker_proxy', 'display_proxy'), ('pod_cup', 'ring')]
    for a, b in pairs:
        gaps[f'{a} to {b}'] = round(A[a].min_gap(A[b], 20.0), 2)
    r['min_gap_mm'] = gaps
    r['intended_contacts'] = ['ring stop face on the body face', 'display glass on the body ledge', 'compressed gasket between lip and glass',
                              'kit speaker ears on the standoff tops; hook lips on the box front edge (0.2 mm play)',
                              'Dayton: baffle on 4 pads, driver flange on baffle, cup clamp ring on flange, cup lugs under the body hooks',
                              'USB-C carrier lips on the conformal seat, arm lips behind the boss, jack flange between carrier face plate and arm nubs']
               
    rt = A['ring'] ^ slab(0, BODY_FACE_Z - 0.05); bt = body ^ slab(0, BODY_FACE_Z - 0.05)
    v, _ = oe.mesh_tuple(A['ring'])
    lowest = float((-(np.hypot(v[:, 0], v[:, 1]))*math.cos(oe.TH) + v[:, 2]*math.sin(oe.TH)).min() + r5.FOOT_DROP5)
    r['ring'] = {'flutes': FLUTES, 'lip_inner_r': LIP_IN_R, 'glass_overlap_mm': round(oe.GLASS_D/2 - LIP_IN_R, 2),
                 'rev6_glass_overlap_mm': round(oe.GLASS_D/2 - r5.LIP_IN_R, 2), 'outer_edge_round_r': round(EDGE_R, 2),
                 'lip_nose_round_r': NOSE_R, 'flat_crown_r': crown_flat(), 'printable_45deg_tangents': True,
                 'thread_male_zone_z': [round(M_Z[0], 2), round(M_Z[1], 2)], 'thread_engaged_length_mm': round(M_Z[1] - M_Z[0], 2),
                 'turns_to_seat': round((BODY_FACE_Z - M_Z[0])/r5.LEAD, 2), 'thread_gap_below_stop_face_mm': round(rt.min_gap(bt, 5.0), 3),
                 'ring_lowest_above_desk_mm_any_rotation': round(lowest, 2),
                 'gasket_squeeze_pct': round(100*(r5.GASKET_T - r5.GASKET_GAP)/r5.GASKET_T, 1)}
               
    disp = A['display_proxy']
    UP = np.array(oe.UP_N)
    mics = {}
    for a in MIC_ANGLES:
        tip = mic_tip_r(disp, a)
        duct, chan = mic_duct(a, tip)
        ar = math.radians(a); u = np.array([math.cos(ar), math.sin(ar), 0.0])
        r_surf = math.sqrt(R**2 - MIC_Z**2)
        mouth = u*r_surf + np.array([0, 0, MIC_Z])
                                                                                                   
        probe = radial(cyl(3.0, 0, 25, seg=32).rotate((0, 90, 0)).translate((r_surf + 0.6, 0, MIC_Z)), a)
        hits = {k: round((probe ^ A[k]).volume(), 3) for k in ('body', 'ring', 'display_proxy')}
                                                                                 
        sweep = min(duct.min_gap(disp.translate((0, 0, t)), 5.0) for t in np.arange(0, 25.1, 0.5))
        mics[str(a)] = {'port_z': MIC_Z, 'bore_d': MIC_BORE_D, 'countersink_d': MIC_CSK_D,
                        'mouth_xyz': [round(float(c), 1) for c in mouth],
                        'mouth_above_desk_mm': round(float(UP @ mouth + r5.FOOT_DROP5), 1),
                        'mouth_behind_ring_seam_mm': round(BODY_FACE_Z - (MIC_Z + MIC_CSK_D/2), 2),
                        'rev6_port_z': r6.MIC_Z, 'moved_forward_mm': round(MIC_Z - r6.MIC_Z, 2),
                        'duct_tip_r': round(tip, 2), 'duct_channel_z': [MIC_Z - DUCT_CH[1]/2, MIC_Z + DUCT_CH[1]/2],
                        'mic_gap_z_target': [r6.COVER_FRONT_Z, r6.PCB_BACK_Z],
                        'duct_gap_to_display_mm': round(duct.min_gap(disp, 10.0), 2),
                        'duct_gap_during_display_insertion_mm': round(sweep, 2),
                        'duct_gap_to_ring_mm': round(duct.min_gap(A['ring'], 10.0), 2),
                        'duct_gap_to_pod_cup_mm': round(duct.min_gap(A['pod_cup'], 15.0), 2),
                        'duct_gap_to_speaker_leads_mm': round(duct.min_gap(A['speaker_leads_proxy'], 15.0), 2),
                        'free_air_probe_overlap_mm3': hits,
                        'channel_open_to_port_mm3': round((chan ^ radial(cyl(MIC_BORE_D/2, 0, 30, seg=32).rotate((0, 90, 0)).translate((DUCT_BACK_R - 2.0, 0, MIC_Z)), a)).volume(), 3),
                        'bore_roof_to_thread_mm': round((POCKET_TOP - 0.5) - (MIC_Z + MIC_BORE_D/2), 2)}
    r['mics'] = mics
                
    org = USB_AX[0]
    plug = user_plug_proxy()
    vp, _ = oe.mesh_tuple(plug)
    lows = (vp @ UP) + r5.FOOT_DROP5
    car_loc = make_carrier_local()
    fl = to_frame(rrect_prism(FL_POCKET[0], FL_POCKET[1], FL_POCKET[2], Z_FL_FRONT, Z_FL_FRONT + 0.01), USB_F)
                                                                                            
    tmin = 1e9
    for x in np.linspace(-FL_POCKET[0]/2, FL_POCKET[0]/2, 15):
        for y in np.linspace(-FL_POCKET[1]/2, FL_POCKET[1]/2, 9):
            tmin = min(tmin, _surf(*USB_AX, x, y) - Z_FL_FRONT)
    r['usbc'] = {'port_wxh_mm': [PORT_W, PORT_H], 'passes': 'jack flange 22 x 9, typical USB-C plug overmold 12 x 6.5 (Rev 6 proxy 14 x 7.5) and cable',
                 'carrier_wxh_mm': [CAR_W, CAR_H], 'carrier_clearance_per_side_mm': CAR_CLR,
                 'receptacle_opening_mm': list(RCPT_HOLE), 'front_plate_min_thickness_mm': round(tmin, 2),
                 'receptacle_centre_above_desk_mm': round(float(UP @ org + r5.FOOT_DROP5), 1),
                 'user_plug_lowest_above_desk_mm': round(float(lows.min()), 1),
                 'carrier_to_body_overlap_mm3': round((A['usb_carrier'] ^ body).volume(), 4),
                 'jack_to_carrier_overlap_mm3': round((A['usb_jack_proxy'] ^ A['usb_carrier']).volume(), 4),
                 'snap_arm': {'length': ARM_L, 'thickness': ARM_T, 'lip': ARM_LIP, 'nub': ARM_NUB,
                              'strain_pct_max': round(100*1.5*ARM_T*max(ARM_LIP - CAR_CLR, ARM_NUB - (CAR_W/2 - ARM_T - JACK_FLANGE[0]/2))/ARM_L**2, 2)},
                 'tilt_deg': USB_TILT, 'shift_mm': USB_SHIFT}
                   
    def strain(t, d, L): return round(100*1.5*t*d/L**2, 2)
    hook_len = (CATCH_Z + HOOK_LIP_T + HOOK_LIP) - oe.BACK_IN_Z
    pod_len = POD_BUMP_Z - BAFFLE_IN
    zc = BAFFLE_IN + DAY_FLANGE_T
    chamber = pod_cavity() ^ slab(zc, oe.LID_IN)
    spk = A['dayton_proxy']
    rev5_chamber = oe.make_pod()[2]
    r['speakers'] = {'one_body_for_both': True,
                     'kit': {'hooks': 4, 'hook_x': HOOK_X, 'hook_len_mm': round(hook_len, 1), 'hook_beam_t': HOOK_T,
                             'lip_over_box_edge_mm': round(HOOK_LIP - HOOK_CLR, 2), 'hook_strain_pct': strain(HOOK_T, HOOK_LIP - HOOK_CLR, hook_len), 'catch_plane_z': CATCH_Z,
                             'play_mm': HOOK_PLAY, 'pins': '-x round d%.1f, +x %.1f x %.1f (ear pitch 90.2..92)' % (PIN_D, PIN_SLOT_W, PIN_D),
                             'gap_box_to_body_mm': round(A['kit_speaker_proxy'].min_gap(body, 10.0), 2)},
                     'dayton': {'hooks_baffle_to_cup': len(POD_HOOK_ANG), 'pod_hook_len_mm': round(pod_len, 1),
                                'pod_hook_strain_pct': strain(POD_HOOK_R[1] - POD_HOOK_R[0], POD_BUMP - 0.1, pod_len),
                                'flange_t_assumed': DAY_FLANGE_T,
                                'chamber_gross_ml': round(chamber.volume()/1000, 1),
                                'chamber_net_ml_est': round((chamber.volume() - (chamber ^ spk).volume())/1000, 1),
                                'rev5_chamber_gross_ml': round(rev5_chamber.volume()/1000, 1),
                                'rev5_chamber_net_ml_est': round((rev5_chamber.volume() - (rev5_chamber ^ spk).volume())/1000, 1)}}
    return r

if __name__ == '__main__':
    main()
