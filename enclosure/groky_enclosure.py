                      
import math, json, os, sys
import numpy as np
import manifold3d as mf

M, CS = mf.Manifold, mf.CrossSection
HERE = os.path.dirname(os.path.abspath(__file__))

                                                                               
SEG = 160                                      

          
R_OUT       = 70.0                                          
WALL        = 2.5
FACE_Z      = 24.0                               
BACK_Z      = -57.0                                                                                            
SPLIT_Z     = 0.0                                         
TILT_DEG    = 12.0                                    
FOOT_DROP   = 62.0                                                                          

                                                                  
GLASS_D     = 126.0                                                            
DISP_THK    = 15.0                                               
CLR         = 0.4                           
GLASS_RECESS= 0.5                                             
LEDGE_IN_R  = 58.5                                                           
LEDGE_THK   = 2.0
BACK_PCB    = (85.5, 65.0)                                              

                                                                      
MIC_D       = 1.5
MIC_Z       = 16.0                                               
MIC_ANGLES  = (82.0, 98.0)                                     

                                        
INSERT_D    = 4.1
INSERT_DEPTH= 5.7
SCREW_CLR_D = 3.4
SCREW_HEAD_D= 6.2
JOIN_R      = 66.0                                                 
JOIN_ANGLES = (30, 150, 210, 330)
TOWER_D     = 8.5
CBORE_TOP_Z = -18.0                                                 

                                                                                       
SPK_OD      = 64.0
SPK_CUT     = 52.0
SPK_DEPTH   = 48.0
SPK_BOLT_D  = 58.0                                                             
SPK_PILOT_D = 2.5

                                          
POD_IN_R    = 35.0
POD_WALL    = 2.5
GASKET_GAP  = 1.0                                                 
BAFFLE_T    = 4.0
POD_RING_IN_R = SPK_OD/2 + 1.5                                                 
POD_RING_H  = 6.0
POD_MOUNT_R = 39.5                                                                                   
EAR_R       = 4.6
EAR_H       = 7.0
POD_EXTRA   = 1.0                                                                               
POD_FLANGE_R= 50.0
POD_FLANGE_H= 7.0
LID_T       = 3.0
LID_SCREWS  = 6
LID_SCREW_R = 46.0
ORING_R     = (40.5, 42.5)                                            
ORING_DEPTH = 1.2
WIRE_HOLE_D = 3.5

        
GRILLE_R    = 26.5
GRILLE_HOLE = 3.0
GRILLE_PITCH= 4.6

                                                                           
C_BACK      = 80.0                                                                                   
PAD_FILLET  = 8.0                                                         
GRILLE_Y    = 0.0                                  
                                                                                                   
                                                                                                                                                 
                                                                                                  
JACK_Y      = -43.8                                                                
JACK_TILT   = TILT_DEG                                                                                                 
JACK_RECESS = 2.0                                                                                                                       
JACK_FP     = (28.0, 11.4, 3.0)                                                           
JACK_SLOT   = (9.4, 3.8)                               
JACK_HOLE_SP= 17.0                                           
JACK_HOLE_D = 3.2
JACK_FLANGE = (22.0, 9.0, 1.6)                                                        
JACK_BODY   = (12.0, 6.0, 9.5)                                                      
CABLE_D     = 4.5
                                                                                       
PLUG_X      = 34.0
PLUG_EDGE_Y = -33.0                                                          
PLUG_LEN    = 10.5
PLUG_W      = 9.0
PLUG_H      = 6.5                                                                   
PLUG_NOTCH  = 8.0                                         

                                                                                           
                                                                                   
KNOB_ENABLE = True
KNOB_U      = float(os.environ.get("KNOB_U", 68.0))                                                                                                                 
KNOB_R      = 10.0                                          
KNOB_RECESS_R = 10.8                                        
KNOB_RECESS_D = float(os.environ.get("KNOB_D", 11.0))                                                       
KNOB_WEB    = 3.0                                                               
KNOB_BOSS_R = 12.2                                                
KNOB_HOLE_D = 7.4                                
KNOB_TAB_W  = 1.6                                       
KNOB_TAB_R  = 4.9                                                        
KNOB_TAB_DEG= 270.0                                                                                                  
BUSH_LEN    = 7.0                                            
NUT_STACK   = 3.4                                                              
KNOB_GAP    = 0.7                                     
KNOB_PROUD  = 0.9                                                             
ENC_BODY    = (13.0, 13.0, 7.0)                                        
ENC_PINS    = (10.0, 6.0, 6.0)                             
KNOB_BORE_D = 6.1                                 
KNOB_BORE_FLAT = 5.3                         
KNOB_TOP_T  = 2.0                                         
KNOB_CAV_R  = 7.8                                                          

                                                                                                   
ENABLE_PR   = "--pr" in sys.argv
PR_CUT      = 50.0
PR_FLANGE   = 55.9
PR_DEPTH    = 38.1
PR_BOLT_D   = 65.0

                                                                            
R_IN        = R_OUT - WALL
TH          = math.radians(TILT_DEG)
UP_N        = (0.0, math.cos(TH), math.sin(TH))                                       
POCKET_R    = GLASS_D/2 + CLR
GLASS_FRONT = FACE_Z - GLASS_RECESS
LEDGE_TOP   = GLASS_FRONT - DISP_THK
LEDGE_BOT   = LEDGE_TOP - LEDGE_THK
BACK_IN_Z   = BACK_Z + WALL
BAFFLE_OUT  = BACK_IN_Z + GASKET_GAP
BAFFLE_IN   = BAFFLE_OUT + BAFFLE_T
SPK_BACK    = BAFFLE_IN + SPK_DEPTH
LID_IN      = SPK_BACK + 1.0 + POD_EXTRA                                                 
LID_OUT     = LID_IN + LID_T
POD_OUT_R   = POD_IN_R + POD_WALL

def cyl(r, z0, z1, r1=None, seg=SEG):
    return M.cylinder(z1 - z0, r, r if r1 is None else r1, seg).translate((0, 0, z0))

def box(x0, y0, z0, x1, y1, z1):
    return M.cube((x1-x0, y1-y0, z1-z0)).translate((x0, y0, z0))

def slab(z0, z1, big=400):
    return box(-big/2, -big/2, z0, big/2, big/2, z1)

def revolve(profile):
    return CS([profile]).revolve(SEG)

def at_angle(m, r, deg):
    a = math.radians(deg)
    return m.translate((r*math.cos(a), r*math.sin(a), 0))

def union(ms):
    return M.batch_boolean(list(ms), mf.OpType.Add)

def foot(m, extra=0.0):
    return m.trim_by_plane(UP_N, -FOOT_DROP + extra)

def along(m, d):
    d = np.array(d, float); d /= np.linalg.norm(d)
    z = np.array([0, 0, 1.0]); v = np.cross(z, d); c = float(z @ d)
    if np.linalg.norm(v) < 1e-9:
        R = np.eye(3) if c > 0 else np.diag([1, -1, -1])
    else:
        vx = np.array([[0, -v[2], v[1]], [v[2], 0, -v[0]], [-v[1], v[0], 0]])
        R = np.eye(3) + vx + vx @ vx * (1/(1+c))
    T = np.hstack([R, np.zeros((3, 1))])
    return m.transform(T.tolist())

def rx(deg, v):
    t = math.radians(deg); y, z = v[1], v[2]
    return np.array([v[0], y*math.cos(t) - z*math.sin(t), y*math.sin(t) + z*math.cos(t)])

def world_to_axis(vw):
    return rx(TILT_DEG, vw)

def stadium(w, h):
    r = h/2
    return CS.batch_hull([CS.circle(r, 40).translate(((w-h)/2, 0)), CS.circle(r, 40).translate((-(w-h)/2, 0))])

CABLE_WAYPOINTS = [(10.0, -48.0, -34.0), (28.0, -49.0, -16.0), (31.0, -47.0, -3.0), (34.0, -44.0, 3.5)]                                              
sphere_out = M.sphere(R_OUT, SEG)
sphere_in  = M.sphere(R_IN, SEG)

def frame(origin, xa, ya, za):
    R = np.array([xa, ya, za], float).T
    return np.hstack([R, np.array(origin, float).reshape(3, 1)])

def to_frame(m, F):
    return m.transform(F.tolist())

                                                                                  
def rear_polygon():
    us = np.linspace(0, math.pi/2, 6001)
    ex, ez = R_OUT*np.sin(us), -C_BACK*np.cos(us)
    ok = ez >= -(-BACK_Z) + 1e-9 if False else ez >= BACK_Z
    def dmin(rc):
        d = np.hypot(ex - rc, ez - (BACK_Z + PAD_FILLET)); d[~ok] = 1e9
        return d.min(), int(d.argmin())
    lo, hi = 0.0, R_OUT
    for _ in range(60):
        mid = (lo + hi)/2
        if dmin(mid)[0] > PAD_FILLET: lo = mid
        else: hi = mid
    rc = (lo + hi)/2; _, iq = dmin(rc)
    cz = BACK_Z + PAD_FILLET
    a1 = math.atan2(ez[iq] - cz, ex[iq] - rc)
    arc = [(rc + PAD_FILLET*math.cos(a), cz + PAD_FILLET*math.sin(a)) for a in np.linspace(-math.pi/2, a1, 24)]
    dome = [(float(ex[k]), float(ez[k])) for k in range(iq, len(us), 40)] + [(R_OUT, 0.0)]
    return [(0.0, BACK_Z)] + arc + dome[1:] + [(R_OUT, 5.0)], rc

_REAR_POLY, REAR_PAD_R = rear_polygon()

def _half(cs):
    return cs ^ CS.square((200, 400)).translate((0, -200))                   

def _build_rear_solids():
    full = _REAR_POLY + [(-r, z) for (r, z) in reversed(_REAR_POLY[1:])]
    cs = CS([full])
    outer = _half(cs).revolve(SEG)
    inner = _half(cs.offset(-WALL, mf.JoinType.Round, 2.0, 96)).revolve(SEG)
    return outer, inner

REAR_OUT_FULL, REAR_IN_FULL = _build_rear_solids()
REAR_OUT = REAR_OUT_FULL ^ slab(BACK_Z - 1, SPLIT_Z)
REAR_IN  = REAR_IN_FULL ^ slab(BACK_IN_Z - 1, SPLIT_Z + 1)

                                                                                   
BACK_FLAT_R = REAR_PAD_R

                                                                  
_ku = math.radians(KNOB_U)
KNOB_S = np.array([0.0, R_OUT*math.sin(_ku), -C_BACK*math.cos(_ku)])
_n = np.array([0.0, math.sin(_ku)/R_OUT, -math.cos(_ku)/C_BACK]); _n /= np.linalg.norm(_n)
KNOB_F = frame(KNOB_S, (1, 0, 0), (0, _n[2], -_n[1]), _n)                                                         
KNOB_FLOOR = -KNOB_RECESS_D                                          
KNOB_WEB_Z = -(KNOB_RECESS_D + KNOB_WEB)                                                              

                                                                                     
_jt = math.radians(JACK_TILT)
JACK_D = np.array([0.0, math.sin(_jt), -math.cos(_jt)])                                         
JACK_P0 = np.array([0.0, JACK_Y, BACK_Z + JACK_RECESS])
JACK_F = frame(JACK_P0, (1, 0, 0), (0, -math.cos(_jt), -math.sin(_jt)), JACK_D)
JACK_SEAT = -WALL                                                                     

def rrect(w, h, r):
    return CS.square((w - 2*r, h - 2*r), True).offset(r, mf.JoinType.Round, 2.0, 48)

                                                                          
def make_bezel():
    body = foot(sphere_out ^ slab(SPLIT_Z, FACE_Z))
                                                                               
    cone_r0 = LEDGE_IN_R + (LEDGE_BOT - SPLIT_Z) * math.tan(math.radians(40))
    void = revolve([(0, SPLIT_Z - 1), (cone_r0 + math.tan(math.radians(40)), SPLIT_Z - 1),
                    (LEDGE_IN_R, LEDGE_BOT), (LEDGE_IN_R, LEDGE_TOP),
                    (POCKET_R, LEDGE_TOP), (POCKET_R, FACE_Z + 1), (0, FACE_Z + 1)])
                                                              
    void = foot(void, WALL)
    b = body - void
    cuts = []
    for a in JOIN_ANGLES:
        cuts.append(at_angle(cyl(INSERT_D/2, SPLIT_Z - 1, SPLIT_Z + INSERT_DEPTH, seg=32), JOIN_R, a))
    for a in MIC_ANGLES:
        h = cyl(MIC_D/2, 0, 20, seg=24).rotate((0, 90, 0))                
        h = h.rotate((0, 0, a)).translate((0, 0, MIC_Z))
        h = h.translate((POCKET_R - 3) * np.array([math.cos(math.radians(a)), math.sin(math.radians(a)), 0]))
        cuts.append(h)
    return b - union(cuts), cone_r0

                                                                               
def make_rear():
    body = foot(REAR_OUT)
    cavity = foot(REAR_IN, WALL)
    towers = union(at_angle(cyl(TOWER_D/2, BACK_Z, SPLIT_Z, seg=48), JOIN_R, a) for a in JOIN_ANGLES)
    towers = foot(towers ^ REAR_OUT)
    shell = (body - cavity) + towers
    if KNOB_ENABLE:
        boss = to_frame(cyl(KNOB_BOSS_R, KNOB_WEB_Z, 4.0, seg=96), KNOB_F) ^ REAR_OUT
        shell = shell + foot(boss)
                                                                                                            
    fp = JACK_FP
    fp_cs = rrect(fp[0], fp[1], fp[2])
    remove = to_frame(fp_cs.extrude(16.0).translate((0, 0, -8.0)), JACK_F)
    plate = to_frame(rrect(fp[0] + 0.04, fp[1] + 0.04, fp[2]).extrude(WALL).translate((0, 0, JACK_SEAT)), JACK_F)
    shell = (shell - remove) + foot(plate)
    cuts = []
    for a in JOIN_ANGLES:
        cuts.append(at_angle(cyl(SCREW_CLR_D/2, BACK_Z - 30, SPLIT_Z + 1, seg=32), JOIN_R, a))
        cuts.append(at_angle(cyl(SCREW_HEAD_D/2, BACK_Z - 30, CBORE_TOP_Z, seg=40), JOIN_R, a))
                                                                      
    holes = []
    p = GRILLE_PITCH
    for j in range(-10, 11):
        for i in range(-10, 11):
            x = i * p + (p/2 if j % 2 else 0); y = j * p * math.sqrt(3)/2
            if math.hypot(x, y) + GRILLE_HOLE/2 <= GRILLE_R:
                holes.append(cyl(GRILLE_HOLE/2, BACK_Z - 1, BACK_IN_Z + 1, seg=20).translate((x, y + GRILLE_Y, 0)))
    cuts += holes
                                                                    
    for a in (45, 135, 225, 315):
        cuts.append(at_angle(cyl(SCREW_CLR_D/2, BACK_Z - 1, BACK_IN_Z + 1, seg=32), POD_MOUNT_R, a))
        cuts.append(at_angle(cyl(3.3, BACK_Z - 0.01, BACK_Z + 1.6, r1=1.7, seg=40), POD_MOUNT_R, a))
                                                                        
    jc = [stadium(*JACK_SLOT).extrude(14.0).translate((0, 0, -9.0))]
    for sx in (-1, 1):
        jc.append(cyl(JACK_HOLE_D/2, -9.0, 5.0, seg=32).translate((sx*JACK_HOLE_SP/2, 0, 0)))
    cuts += [to_frame(c, JACK_F) for c in jc]
    if KNOB_ENABLE:
        kc = [cyl(KNOB_RECESS_R, KNOB_FLOOR, 30.0, seg=120)]
        tab = box(-KNOB_TAB_W/2, 0, 0, KNOB_TAB_W/2, KNOB_TAB_R, KNOB_WEB + 4).rotate((0, 0, KNOB_TAB_DEG - 90))
        kc.append(cyl(KNOB_HOLE_D/2, KNOB_WEB_Z - 1, KNOB_FLOOR + 1, seg=48) + tab.translate((0, 0, KNOB_WEB_Z - 1)))
        cuts += [to_frame(c, KNOB_F) for c in kc]
    if ENABLE_PR:
        for k in range(-2, 3):
            v = box(-20, -4 + k*7, -1.5, 20, -4 + k*7 + 3.5, 1.5)
            cuts.append(along(v.rotate((90, 0, 0)), (0, -1, 0)).translate((0, -66, -25)))
    return foot(shell - union(cuts)), holes

                                                                                
def make_pod():
    cup = cyl(POD_OUT_R, BAFFLE_OUT, LID_IN)
    cup = cup + cyl(POD_FLANGE_R, LID_IN - POD_FLANGE_H, LID_IN)
                                                                           
    cup = cup + cyl(POD_OUT_R, LID_IN - POD_FLANGE_H - (POD_FLANGE_R - POD_OUT_R), LID_IN - POD_FLANGE_H, r1=POD_FLANGE_R)
                                  
    cup = cup - (cyl(POD_OUT_R + 5, BAFFLE_OUT - 1, BAFFLE_OUT + 1.5) - cyl(POD_OUT_R - 1.5, BAFFLE_OUT - 1, BAFFLE_OUT, r1=POD_OUT_R + 0.01) - cyl(POD_OUT_R+0.01, BAFFLE_OUT, BAFFLE_OUT + 1.5))
    cavity = cyl(POD_IN_R, BAFFLE_IN + POD_RING_H, LID_IN + 1) + cyl(POD_RING_IN_R, BAFFLE_IN, BAFFLE_IN + POD_RING_H + 0.01)
    cup = cup + union(at_angle(cyl(EAR_R, BAFFLE_OUT, BAFFLE_OUT + EAR_H), POD_MOUNT_R, a) for a in (45, 135, 225, 315))
    cup = cup - cavity
    cuts = [cyl(SPK_CUT/2, BAFFLE_OUT - 1, BAFFLE_IN + 1),
            cyl(SPK_CUT/2 + 2.0, BAFFLE_OUT - 0.01, BAFFLE_OUT + 2.0, r1=SPK_CUT/2)]                        
    for k in range(4):
        cuts.append(at_angle(cyl(SPK_PILOT_D/2, BAFFLE_IN - 2.0, BAFFLE_IN + 1, seg=20), SPK_BOLT_D/2, 45 + 90*k))
    for a in (45, 135, 225, 315):
        cuts.append(at_angle(cyl(INSERT_D/2, BAFFLE_OUT - 1, BAFFLE_OUT + INSERT_DEPTH, seg=32), POD_MOUNT_R, a))
    for k in range(LID_SCREWS):
        cuts.append(at_angle(cyl(INSERT_D/2, LID_IN - INSERT_DEPTH, LID_IN + 1, seg=32), LID_SCREW_R, 30 + 360/LID_SCREWS*k))
    cuts.append(cyl(ORING_R[1], LID_IN - ORING_DEPTH, LID_IN + 1) - cyl(ORING_R[0], LID_IN - ORING_DEPTH - 1, LID_IN + 2))
    pr_proxy = None
    if ENABLE_PR:
        y_pad = -(POD_OUT_R - 2)
        cuts.append(along(cyl(PR_CUT/2, 0, 10), (0, -1, 0)).translate((0, y_pad + 3, (BAFFLE_IN + LID_IN)/2)))
        pr_proxy = along(cyl(PR_CUT/2, 0, PR_DEPTH), (0, 1, 0)).translate((0, y_pad, (BAFFLE_IN + LID_IN)/2))
    cup = cup - union(cuts)

    lid = cyl(POD_FLANGE_R, LID_IN, LID_OUT)
    lc = [at_angle(cyl(SCREW_CLR_D/2, LID_IN - 1, LID_OUT + 1, seg=32), LID_SCREW_R, 30 + 360/LID_SCREWS*k) for k in range(LID_SCREWS)]
    lc.append(at_angle(cyl(WIRE_HOLE_D/2, LID_IN - 1, LID_OUT + 1, seg=24), 30, 90))
    notch = box(PLUG_X - PLUG_NOTCH, -70, LID_IN - 1, PLUG_X + PLUG_NOTCH, PLUG_EDGE_Y + 0.5, LID_OUT + 1) - cyl(43.5, LID_IN - 2, LID_OUT + 2)
    lc.append(notch)
    lid = lid - union(lc)
    chamber = cavity ^ slab(BAFFLE_IN, LID_IN)                                                   
    return cup, lid, chamber, pr_proxy

                                                                                                      
def make_proxies():
    disp = cyl(GLASS_D/2, LEDGE_TOP + 2, GLASS_FRONT) + box(-BACK_PCB[0]/2, -BACK_PCB[1]/2, LEDGE_TOP, BACK_PCB[0]/2, BACK_PCB[1]/2, LEDGE_TOP + 2)
    spk = (cyl(SPK_OD/2, BAFFLE_IN, BAFFLE_IN + 3) +
           cyl(SPK_CUT/2 - 1, BAFFLE_IN + 3, BAFFLE_IN + 22, r1=20) +
           cyl(19, BAFFLE_IN + 22, SPK_BACK))
    return disp, spk

def capsule(a, b, r=CABLE_D/2):
    return M.batch_hull([M.sphere(r, 24).translate(tuple(a)), M.sphere(r, 24).translate(tuple(b))])

JACK_FLANGE_Z = (JACK_SEAT - JACK_FLANGE[2], JACK_SEAT)                                             
JACK_BODY_Z   = (JACK_SEAT - JACK_FLANGE[2] - JACK_BODY[2], JACK_SEAT - JACK_FLANGE[2])
JACK_INNER_END = to_frame(M.cube((0.01, 0.01, 0.01)), JACK_F)                            

def jack_cable_path():
    S = (JACK_F @ np.array([0.0, 0.0, JACK_BODY_Z[0], 1.0]))
    zt = LEDGE_TOP - 0.2 - PLUG_H/2
    return S, np.array([PLUG_X, PLUG_EDGE_Y - PLUG_LEN, zt])

def make_hw_proxies():
    jack = (stadium(8.94, 3.26).extrude(WALL + 0.3).translate((0, 0, JACK_SEAT))
            + box(-JACK_FLANGE[0]/2, -JACK_FLANGE[1]/2, JACK_FLANGE_Z[0], JACK_FLANGE[0]/2, JACK_FLANGE[1]/2, JACK_FLANGE_Z[1])
            + box(-JACK_BODY[0]/2, -JACK_BODY[1]/2, JACK_BODY_Z[0], JACK_BODY[0]/2, JACK_BODY[1]/2, JACK_BODY_Z[1]))
    jack = to_frame(jack, JACK_F)
    zt = LEDGE_TOP - 0.2
    plug = box(PLUG_X - PLUG_W/2, PLUG_EDGE_Y - PLUG_LEN, zt - PLUG_H, PLUG_X + PLUG_W/2, PLUG_EDGE_Y, zt)
    S, E = jack_cable_path()
    pts = [S] + [np.array(w) for w in CABLE_WAYPOINTS] + [E]
    cable = union(capsule(pts[i], pts[i+1]) for i in range(len(pts) - 1))
    out = {"jack_proxy": jack, "plug_proxy": plug, "cable_proxy": cable}
    if KNOB_ENABLE:
        enc = (box(-ENC_BODY[0]/2, -ENC_BODY[1]/2, KNOB_WEB_Z - ENC_BODY[2], ENC_BODY[0]/2, ENC_BODY[1]/2, KNOB_WEB_Z)
               + box(-ENC_PINS[0]/2, -ENC_PINS[1]/2, KNOB_WEB_Z - ENC_BODY[2] - ENC_PINS[2], ENC_PINS[0]/2, ENC_PINS[1]/2, KNOB_WEB_Z - ENC_BODY[2])
               + cyl(3.0, KNOB_WEB_Z, KNOB_WEB_Z + BUSH_LEN, seg=48))                 
        out["encoder_proxy"] = to_frame(enc, KNOB_F)
    return out

                                                                                                   
KNOB_CROWN_R = 60.0                                                                                   
KNOB_H = KNOB_RECESS_D - KNOB_GAP + KNOB_PROUD
BUSH_TOP_LOCAL = (BUSH_LEN - KNOB_WEB) - KNOB_GAP                                          
KNOB_CAV_H = BUSH_TOP_LOCAL + 0.4                                                                
KNOB_BORE_END = KNOB_H - KNOB_TOP_T
SHAFT_ABOVE_BUSHING = KNOB_BORE_END - BUSH_TOP_LOCAL                                               
KNOB_ENGAGE = KNOB_BORE_END - KNOB_CAV_H

def make_knob():
    crown = M.sphere(KNOB_CROWN_R, 160).translate((0, 0, KNOB_H - KNOB_CROWN_R))
    cap = cyl(KNOB_R, 0, KNOB_H + 1) ^ crown ^ slab(0, KNOB_H + 1)
    ridges = [at_angle(cyl(0.65, -1, KNOB_H + 1, seg=16), KNOB_R + 0.1, 360/28*k) for k in range(28)]
    cavity = cyl(KNOB_CAV_R, -1, KNOB_CAV_H, seg=64)
    flat_x = KNOB_BORE_FLAT - KNOB_BORE_D/2                                                                               
    bore = cyl(KNOB_BORE_D/2, KNOB_CAV_H - 1, KNOB_BORE_END, seg=48) ^ box(-5, -5, KNOB_CAV_H - 2, KNOB_BORE_FLAT - KNOB_BORE_D/2, 5, KNOB_BORE_END + 1)
    return cap - union(ridges) - cavity - bore

def place_knob(local):
    return to_frame(local.translate((0, 0, KNOB_FLOOR + KNOB_GAP)), KNOB_F)

def mesh_tuple(m):
    g = m.to_mesh()
    return np.asarray(g.vert_properties)[:, :3].astype(np.float64), np.asarray(g.tri_verts).astype(np.int64)

def main():
    bezel, cone_r0 = make_bezel()
    rear, _ = make_rear()
    cup, lid, chamber, pr_proxy = make_pod()
    disp, spk = make_proxies()
    hw = make_hw_proxies()
    knob_local = make_knob()
    knob_asm = place_knob(knob_local)
    parts = {"bezel": bezel, "rear_shell": rear, "pod_cup": cup, "pod_lid": lid}
    if KNOB_ENABLE:
        parts["knob"] = knob_local                                                                                       
    proxies = {"display_proxy": disp, "speaker_proxy": spk, **hw}

    report = {}
                                     
    checks = {}
    solids = dict(parts, **proxies)
    if KNOB_ENABLE:
        solids["knob"] = knob_asm
    names = list(solids)
    for i in range(len(names)):
        for j in range(i+1, len(names)):
            if {names[i], names[j]} in ({"jack_proxy", "cable_proxy"}, {"plug_proxy", "cable_proxy"}):
                continue                                                           
            v = (solids[names[i]] ^ solids[names[j]]).volume()
            if v > 1e-3:
                checks[f"{names[i]} x {names[j]}"] = round(v, 3)
    if pr_proxy is not None:
        checks["PR proxy x speaker"] = round((pr_proxy ^ spk).volume(), 1)
    report["interference_mm3"] = checks
    gaps = {}
    for a, b in [("cable_proxy", "pod_cup"), ("cable_proxy", "pod_lid"), ("cable_proxy", "rear_shell"), ("cable_proxy", "bezel"),
                 ("jack_proxy", "pod_cup"), ("plug_proxy", "pod_lid"), ("plug_proxy", "bezel"), ("plug_proxy", "rear_shell"),
                 ("encoder_proxy", "pod_cup"), ("encoder_proxy", "bezel"), ("knob", "rear_shell"), ("knob", "bezel")]:
        if a in solids and b in solids:
            gaps[f"{a} to {b}"] = round(solids[a].min_gap(solids[b], 20.0), 2)
    report["min_clearance_mm"] = gaps
    vol = chamber.volume() / 1000.0
    spk_disp = (spk ^ chamber).volume() / 1000.0
    report["chamber_gross_ml"] = round(vol, 1)
    report["speaker_proxy_inside_chamber_ml"] = round(spk_disp, 1)
    report["chamber_net_ml_est"] = round(vol - spk_disp, 1)
    allm = union([v for k, v in parts.items() if k != "knob"])
    bb = allm.rotate((-TILT_DEG, 0, 0)).bounding_box()
    report["assembled_bbox_world_mm"] = {"x": round(bb[3]-bb[0], 1), "up": round(bb[4]-bb[1], 1), "depth": round(bb[5]-bb[2], 1)}
                        
    UPN = np.array([0.0, math.cos(math.radians(TILT_DEG)), math.sin(math.radians(TILT_DEG))])
    def above_foot(y, z):                                                                                 
        return float(np.dot(UPN, [0, y, z]) + FOOT_DROP)
    plug_len_out = 20.0                                                                                  
                                                                                                 
    lows = []
    for L in (0.0, plug_len_out):
        for hz in (-3.5, 3.5):
            q = JACK_F @ np.array([0.0, hz, L, 1.0]); lows.append(above_foot(q[1], q[2]))
    ku = KNOB_F @ np.array([0, 0, KNOB_PROUD, 1.0])
    report["back_panel"] = dict(
        pad_flat_radius_mm=round(REAR_PAD_R, 1), pad_plane_z=BACK_Z, dome_semi_axes=[R_OUT, R_OUT, C_BACK], fillet_mm=PAD_FILLET,
        jack_y_mm=JACK_Y, grille_y_mm=GRILLE_Y, knob_centre_yz=[round(float(KNOB_S[1]), 1), round(float(KNOB_S[2]), 1)], all_at_x_mm=0.0,
        knob_axis_elevation_deg_from_back=KNOB_U,
        jack_gap_below_grille_mm=round(GRILLE_Y - GRILLE_R - (JACK_Y + JACK_FP[1]/2), 1),
        plug_lowest_point_above_desk_mm=round(min(lows), 1),
        jack_centre_above_desk_mm=round(above_foot(*(JACK_F @ np.array([0, 0, 0, 1.0]))[1:3]), 1),
        knob_top_proud_mm=KNOB_PROUD, knob_dia_mm=2*KNOB_R, recess_depth_mm=KNOB_RECESS_D,
        max_shaft_above_bushing_end_mm=round(SHAFT_ABOVE_BUSHING, 2),
        knob_engage_mm=round(KNOB_ENGAGE, 2),
        bushing_end_proud_of_floor_mm=round(BUSH_LEN - KNOB_WEB, 2))
    report["parts"] = {}
    SFX = "_pr" if ENABLE_PR else ""
    os.makedirs(os.path.join(HERE, "stl" + SFX), exist_ok=True)
    import trimesh
    for n, m in {**parts, **proxies}.items():
        v, f = mesh_tuple(m)
        if n in parts:
            tm = trimesh.Trimesh(v, f, process=True)
            b = m.bounding_box()
            report["parts"][n] = {"volume_cm3": round(m.volume()/1000, 1),
                                  "watertight": bool(tm.is_watertight), "genus": m.genus(),
                                  "print_bbox_mm": [round(b[3]-b[0], 1), round(b[4]-b[1], 1), round(b[5]-b[2], 1)]}
            tm.apply_translation([0, 0, -b[2]])
            tm.export(os.path.join(HERE, "stl" + SFX, f"{n}.stl"))
    
                                                                        
    layout = {"bezel": (72, 72), "rear_shell": (184, 184), "pod_cup": (198, 58), "pod_lid": (58, 198), "knob": (245, 125)}
    scene = trimesh.Scene()
    for n, (px, py) in layout.items():
        if n not in parts: continue
        tm = trimesh.load(os.path.join(HERE, "stl" + SFX, f"{n}.stl"))
        tm.apply_translation([px, py, 0])
        scene.add_geometry(tm, node_name=n, geom_name=n)
    scene.export(os.path.join(HERE, f"groky_plate{SFX}.3mf"))
    report["derived"] = dict(pocket_r=POCKET_R, ledge_top_z=LEDGE_TOP, baffle_out_z=BAFFLE_OUT,
                             speaker_back_z=SPK_BACK, lid_z=(LID_IN, LID_OUT), board_back_gap=LEDGE_TOP - LID_OUT,
                             cone_r0=round(cone_r0, 2), PR_enabled=ENABLE_PR)
    with open(os.path.join(HERE, f"report{SFX}.json"), "w") as fh:
        json.dump(report, fh, indent=2)
    print(json.dumps(report, indent=2))

if __name__ == "__main__":
    main()
