                      
import math, json, os
import numpy as np
import groky_enclosure as oe
from groky_enclosure import M, CS, cyl, box, slab, revolve, at_angle, union, to_frame, mf

HERE = oe.HERE
                                                                                     
FACE_Z      = oe.FACE_Z                                                            
BODY_FACE_Z = 18.9                                                                                                            
FOOT_DROP5  = 62.6                                                                                                 
oe.FOOT_DROP = FOOT_DROP5                                 

                            
LIP_T       = 1.8                                            
LIP_IN_R    = oe.GLASS_D/2 - 2.5                                                                                       
GASKET_T    = 1.0                                                                 
GASKET_GAP  = 0.75                                                                               
GASKET_R    = (oe.GLASS_D/2 - 2.3, oe.GLASS_D/2 + 0.2)                                      
GLASS_FRONT = FACE_Z - LIP_T - GASKET_GAP                       
                                                                                                             
                                                                                                   
GLASS_T     = 6.00
DISP_TOTAL  = 15.10
DISP_MAX    = 15.50
BOARD_ROT   = 180.0                                                                                                   
LEDGE_TOP   = GLASS_FRONT - GLASS_T                                                         
LEDGE_BOT   = LEDGE_TOP - oe.LEDGE_THK                                             
LEDGE_IN_R  = oe.LEDGE_IN_R                                    
POCKET_R    = oe.POCKET_R                                                    
SKIRT_BOT   = 9.05                                                                                             
POCKET_TOP  = SKIRT_BOT - 0.4                                                                                    

                                                                                            
PITCH       = 3.5                                                   
STARTS      = 2
LEAD        = PITCH*STARTS                          
T_DEPTH     = 1.0                          
T_CREST     = PITCH/2 - T_DEPTH                                       
T_CLR       = 0.30                                                                             
SKIRT_WALL  = 1.2
M_ROOT      = POCKET_R + SKIRT_WALL                                      
F_CREST     = M_ROOT + T_CLR                                    
F_ROOT      = M_ROOT + T_DEPTH + T_CLR                     
M_Z         = (SKIRT_BOT + 0.25, BODY_FACE_Z - 1.0)                                                   
LEADIN      = 1.0                                                            
TH_SEG      = 360

               
FLUTES      = 48; FLUTE_W = 2.4; FLUTE_D = 0.6
DETENT      = True; DETENT_N = 36; DETENT_H = 0.35; DETENT_R = (F_ROOT + 0.75)

                                                                                                                
MIC_Z       = 7.4                                                                                        
MIC_ANGLES  = (55.3, 131.0)                                                                                  

                                                                              
def _profile(u):
    d = abs((u % PITCH) - PITCH/2)
    if d <= T_CREST/2: return T_DEPTH
    if d >= T_CREST/2 + T_DEPTH: return 0.0
    return T_DEPTH - (d - T_CREST/2)

def thread(r_root, z0, z1):
    pts = []
    for k in range(TH_SEG):
        th = 2*math.pi*k/TH_SEG
        u = z0 - LEAD*th/(2*math.pi)
        r = r_root + _profile(u)
        pts.append((r*math.cos(th), r*math.sin(th)))
    H = z1 - z0
    tw = 360.0*H/LEAD
    return CS([pts]).extrude(H, max(8, int(abs(tw)/4)), tw).translate((0, 0, z0))

                                                                      
def make_ring():
    band = oe.sphere_out ^ slab(BODY_FACE_Z, FACE_Z)
    band = band - cyl(LIP_IN_R, BODY_FACE_Z - 1, FACE_Z + 1) - cyl(POCKET_R, BODY_FACE_Z - 1, FACE_Z - LIP_T)
                                    
    band = band - cyl(LIP_IN_R, FACE_Z - 0.6, FACE_Z + 0.01, r1=LIP_IN_R + 0.61)
    skirt = cyl(M_ROOT, SKIRT_BOT, BODY_FACE_Z + 0.01) - cyl(POCKET_R, SKIRT_BOT - 1, BODY_FACE_Z + 1)
    teeth = thread(M_ROOT - 0.2, M_Z[0], M_Z[1]) - cyl(POCKET_R, M_Z[0] - 1, M_Z[1] + 1)
    leadin = revolve([(0, M_Z[0]), (M_ROOT, M_Z[0]), (M_ROOT + 3, M_Z[0] + 3), (M_ROOT + 3, 40), (0, 40)])
    ring = band + skirt + (teeth ^ leadin)
    cuts = []
    shell = oe.sphere_out - M.sphere(oe.R_OUT - FLUTE_D, oe.SEG)
    for k in range(FLUTES):
        f = shell ^ box(55, -FLUTE_W/2, BODY_FACE_Z + 0.9, 75, FLUTE_W/2, FACE_Z - 0.9)
        cuts.append(f.rotate((0, 0, 360.0*k/FLUTES)))
    if DETENT:                                                                        
        for k in range(DETENT_N):
            v = M.cube((3.0, 0.9, 0.9), True).rotate((45, 0, 0)).translate((DETENT_R, 0, BODY_FACE_Z))
            cuts.append(v.rotate((0, 0, 360.0*k/DETENT_N)))
    return ring - union(cuts)

def make_gasket(t=GASKET_T):
    return cyl(GASKET_R[1], GLASS_FRONT, GLASS_FRONT + t) - cyl(GASKET_R[0], GLASS_FRONT - 1, GLASS_FRONT + t + 1)

                                                                               
                                                                                                                      
                                                                                                                             
                                                                                       
PLUG_RELIEF_DEPTH = 2.0

def plug_relief():
    return (oe.box(oe.PLUG_X - oe.PLUG_NOTCH, -70, oe.LID_IN - PLUG_RELIEF_DEPTH, oe.PLUG_X + oe.PLUG_NOTCH, oe.PLUG_EDGE_Y + 0.5, oe.LID_IN + 1)
            - oe.cyl(43.5, oe.LID_IN - PLUG_RELIEF_DEPTH - 1, oe.LID_IN + 2))

def cone_void():
    k = math.tan(math.radians(40))
    zl = LEDGE_BOT - (200 - LEDGE_IN_R)/k
    back = revolve([(0, oe.BACK_Z - 5), (200, oe.BACK_Z - 5), (200, zl), (LEDGE_IN_R, LEDGE_BOT),
                    (LEDGE_IN_R, LEDGE_TOP), (0, LEDGE_TOP)])
    chan = cyl(SKIRT_CH_R, POCKET_TOP, LEDGE_TOP + 0.01) - cyl(POCKET_R - SKIRT_LEDGE_CLR, POCKET_TOP - 1, LEDGE_TOP + 1)
    pocket = cyl(POCKET_R, LEDGE_TOP, BODY_FACE_Z + 1)
    return back + chan + pocket
SKIRT_LEDGE_CLR = 0.4                                                                              
SKIRT_CH_R = F_ROOT + 0.3                                                                

                                                                                           
                                                                                                           
                                                                                                                  
KNOB_MODULE   = os.environ.get("KNOB_MODULE", "ec11").lower()
KY_U          = 69.5                                                                                          
KY_ROT        = 180.0                                                                                    
KY_PCB        = (26.0, 19.0, 1.6)
KY_SHAFT_OFF  = (-2.8, 2.2)                                                                                      
KY_ENC        = (12.4, 12.4, 6.5)
KY_TAILS      = 1.5
KY_HDR        = (6.0, 2.8)                                           
KY_DUPONT     = (14.0, 13.0, 5.5)                                                       
KY_CUP_RELIEF = 0.8                                                                                   
KY_WIRE_D     = 2.0                                                                                   
RA_ROW_Y      = 26.0                                                           
RA_PINS_X     = (-2.54, 10.16)                                                
RA_FACE_Z     = 7.15                                             

def set_knob_u(u):
    a = math.radians(u)
    oe.KNOB_U = u
    oe.KNOB_S = np.array([0.0, oe.R_OUT*math.sin(a), -oe.C_BACK*math.cos(a)])
    n = np.array([0.0, math.sin(a)/oe.R_OUT, -math.cos(a)/oe.C_BACK]); n /= np.linalg.norm(n)
    oe.KNOB_F = oe.frame(oe.KNOB_S, (1, 0, 0), (0, n[2], -n[1]), n)

if KNOB_MODULE == "ky040":
    set_knob_u(KY_U)

def ky040_parts():
    L, W, T = KY_PCB; sx, sy = KY_SHAFT_OFF
    pcb = box(-L/2, -W/2, -T, L/2, W/2, 0)
    ex, ey, eh = KY_ENC
    enc = box(-ex/2, -ey/2, 0, ex/2, ey/2, eh)
    bush = cyl(3.5, eh, eh + 7.0, seg=48)
    tails = box(-L/2 + 1, -W/2 + 1, -T - KY_TAILS, L/2 - 1, W/2 - 1, -T)
    hdr = box(L/2 - 2.6, -6.6, 0, L/2 + 0.2, 6.6, KY_HDR[1]) + box(L/2, -6.0, 0.6, L/2 + KY_HDR[0], 6.0, 1.4)
    x0 = L/2 + KY_HDR[0] - 1.0
    dl, dw, dh = KY_DUPONT
    dup = box(x0, -dw/2, -1.0, x0 + dl, dw/2, -1.0 + dh)
                                                                       
    xe = x0 + dl
    bend = box(xe - 6.0, -6.0, -1.0 - 10.0, xe, 6.0, -1.0 + dh)
    out = {"pcb": pcb, "enc": enc, "bush": bush, "tails": tails, "hdr": hdr, "dupont": dup, "bend": bend}
    return {n: (m if n in ("enc", "bush") else m.translate((-sx, -sy, 0))) for n, m in out.items()}

def ky_place(m):
    return m.rotate((0, 0, KY_ROT)).translate((0, 0, oe.KNOB_WEB_Z - KY_ENC[2])).transform(oe.KNOB_F[:3, :4])

def ky_cup_relief():
    d = KY_CUP_RELIEF
    tool = box(-12.0, 37.5 - d, -33.0, 11.5, 47.5, -10.5)
    return tool - cyl(37.5 - d, -60, 10)

def ra_header_proxy():
    x0, x1 = RA_PINS_X[0] - 1.27, RA_PINS_X[1] + 1.27
    zf = RA_FACE_Z
    legs = box(RA_PINS_X[0] - 0.4, RA_ROW_Y - 0.4, zf, RA_PINS_X[1] + 0.4, RA_ROW_Y + 0.4, zf + 3.0)
    plastic = box(x0, RA_ROW_Y - 1.27, zf - 2.5, x1, RA_ROW_Y + 1.27, zf)
    pins = box(RA_PINS_X[0] - 0.4, RA_ROW_Y + 1.27, zf - 1.27 - 0.32, RA_PINS_X[1] + 0.4, RA_ROW_Y + 1.27 + 6.0, zf - 1.27 + 0.32)
    return legs + plastic + pins

def make_body():
    outer = oe.foot((oe.REAR_OUT_FULL ^ slab(oe.BACK_Z - 1, 0.0)) + (oe.sphere_out ^ slab(0.0, BODY_FACE_Z)))
    inner = (oe.REAR_IN_FULL ^ slab(oe.BACK_IN_Z - 1, 0.0)) + (oe.sphere_in ^ slab(-0.01, POCKET_TOP + 0.01))
    cv = cone_void()
                                                                                                                      
    cavity = oe.foot(inner ^ cv, oe.WALL) + (cv ^ slab(POCKET_TOP - 0.01, BODY_FACE_Z + 2))
    ftool = thread(F_CREST, POCKET_TOP, BODY_FACE_Z + 0.6)
    ftool = ftool + cyl(F_CREST, BODY_FACE_Z - 0.6, BODY_FACE_Z + 0.01, r1=F_CREST + 0.61)                          
    rear_out = oe.REAR_OUT_FULL ^ slab(oe.BACK_Z - 1, 0.0)
    ftool = (ftool ^ slab(LEDGE_TOP, BODY_FACE_Z + 1)) + ((ftool ^ slab(POCKET_TOP - 0.5, LEDGE_TOP + 0.01)) - cyl(POCKET_R, POCKET_TOP - 1, LEDGE_TOP + 1))
    shell = outer - cavity - ftool
    if oe.KNOB_ENABLE:
        boss = to_frame(cyl(oe.KNOB_BOSS_R, oe.KNOB_WEB_Z, 4.0, seg=96), oe.KNOB_F) ^ rear_out
        shell = shell + oe.foot(boss)
    fp = oe.JACK_FP
    remove = to_frame(oe.rrect(fp[0], fp[1], fp[2]).extrude(16.0).translate((0, 0, -8.0)), oe.JACK_F)
    plate = to_frame(oe.rrect(fp[0] + 0.04, fp[1] + 0.04, fp[2]).extrude(oe.WALL).translate((0, 0, oe.JACK_SEAT)), oe.JACK_F)
    shell = (shell - remove) + oe.foot(plate)
    cuts = []
    p = oe.GRILLE_PITCH
    for j in range(-10, 11):
        for i in range(-10, 11):
            x = i*p + (p/2 if j % 2 else 0); y = j*p*math.sqrt(3)/2
            if math.hypot(x, y) + oe.GRILLE_HOLE/2 <= oe.GRILLE_R:
                cuts.append(cyl(oe.GRILLE_HOLE/2, oe.BACK_Z - 1, oe.BACK_IN_Z + 1, seg=20).translate((x, y + oe.GRILLE_Y, 0)))
    for a in (45, 135, 225, 315):
        cuts.append(at_angle(cyl(oe.SCREW_CLR_D/2, oe.BACK_Z - 1, oe.BACK_IN_Z + 1, seg=32), oe.POD_MOUNT_R, a))
        cuts.append(at_angle(cyl(3.3, oe.BACK_Z - 0.01, oe.BACK_Z + 1.6, r1=1.7, seg=40), oe.POD_MOUNT_R, a))
    jc = [oe.stadium(*oe.JACK_SLOT).extrude(14.0).translate((0, 0, -9.0))]
    for sx in (-1, 1):
        jc.append(cyl(oe.JACK_HOLE_D/2, -9.0, 5.0, seg=32).translate((sx*oe.JACK_HOLE_SP/2, 0, 0)))
    cuts += [to_frame(c, oe.JACK_F) for c in jc]
    if oe.KNOB_ENABLE:
        kc = [cyl(oe.KNOB_RECESS_R, oe.KNOB_FLOOR, 30.0, seg=120)]
        tab = box(-oe.KNOB_TAB_W/2, 0, 0, oe.KNOB_TAB_W/2, oe.KNOB_TAB_R, oe.KNOB_WEB + 4).rotate((0, 0, oe.KNOB_TAB_DEG - 90))
        kc.append(cyl(oe.KNOB_HOLE_D/2, oe.KNOB_WEB_Z - 1, oe.KNOB_FLOOR + 1, seg=48) + tab.translate((0, 0, oe.KNOB_WEB_Z - 1)))
        cuts += [to_frame(c, oe.KNOB_F) for c in kc]
    for a in MIC_ANGLES:
        h = cyl(oe.MIC_D/2, 0, 20, seg=24).rotate((0, 90, 0)).translate((LEDGE_IN_R - 2, 0, MIC_Z)).rotate((0, 0, a))
        cuts.append(h)
    body = oe.foot(shell - union(cuts))
    if DETENT:                                                                         
        bump = M.sphere(0.6, 32).translate((DETENT_R, 0, BODY_FACE_Z + DETENT_H - 0.6)) - slab(BODY_FACE_Z - 5, BODY_FACE_Z)
        body = body + (bump + cyl(0.6, BODY_FACE_Z - 0.3, BODY_FACE_Z + 0.001, seg=24).translate((DETENT_R, 0, 0)))
    return body

                                                                                                           
SPK_WIRE_D   = 2.4                                                           
SPK_EXIT     = (0.0, 30.0)                                              
PH2_POS      = (30.0, 22.0)                                                             
PH2_SIZE     = (8.0, 6.0, 2.6)                                                                                                           

def _catmull(P, n=24):
    P = np.vstack([P[0], P, P[-1]]); out = []
    for i in range(1, len(P) - 2):
        p0, p1, p2, p3 = P[i-1], P[i], P[i+1], P[i+2]
        for s in np.linspace(0, 1, n, endpoint=False):
            out.append(0.5*((2*p1) + (-p0+p2)*s + (2*p0-5*p1+4*p2-p3)*s*s + (-p0+3*p1-3*p2+p3)*s**3))
    out.append(P[-2]); return np.array(out)

def bend_radius(P):
    C = _catmull(np.asarray(P, float), 30)
    s = np.r_[0, np.cumsum(np.linalg.norm(np.diff(C, axis=0), axis=1))]
    su = np.linspace(0, s[-1], 400)
    Cu = np.c_[[np.interp(su, s, C[:, i]) for i in range(3)]].T
    R = []
    for i in range(2, len(Cu) - 2):
        a, b, c = Cu[i-2], Cu[i], Cu[i+2]
        ar = 0.5*np.linalg.norm(np.cross(b-a, c-a))
        R.append(np.linalg.norm(b-c)*np.linalg.norm(a-c)*np.linalg.norm(a-b)/(4*ar) if ar > 1e-12 else 1e9)
    return float(min(R)), float(s[-1])

def tube(P, d, smooth=True):
    P = np.asarray(P, float)
    if smooth:
        C = _catmull(P, 16)
    else:
        C = [P[0]]
        for a, b in zip(P[:-1], P[1:]):
            n = max(1, int(np.linalg.norm(b - a)/1.0))
            C += [a + (b - a)*t/n for t in range(1, n+1)]
        C = np.array(C)
    return union(oe.capsule(C[i], C[i+1], d/2) for i in range(len(C) - 1))

def speaker_path():
    zc = (oe.LID_OUT + LEDGE_BOT)/2                                                                    
    x0, y0 = SPK_EXIT; x1, y1 = PH2_POS
    return [np.array([x0, y0, oe.LID_IN - 1.0]), np.array([x0, y0, oe.LID_OUT + 0.3]), np.array([x0 + 2, y0 - 1.0, zc]),
            np.array([14.0, 30.0, zc]), np.array([24.0, 27.0, zc]), np.array([x1, y1 + 3.0, zc]), np.array([x1, y1, zc]),
            np.array([x1, y1, LEDGE_BOT - 0.3])]

def make_speaker_leads():
    return tube(speaker_path(), SPK_WIRE_D)

def make_ph2_proxy():
    x, y = PH2_POS; sx, sy, h = PH2_SIZE
    return box(x - sx/2, y - sy/2, LEDGE_BOT - h, x + sx/2, y + sy/2, LEDGE_BOT)

USB_CABLE_D = 4.0
USB_TARGET  = 2                                                                                  

PLUG_LEN    = 12.95                                                                                        
USB_ROUTE   = [(0.00, -46.63, -41.70), (0.55, -47.39, -38.09), (1.09, -48.15, -34.48), (1.64, -48.91, -30.87), (2.18, -49.67, -27.26), (2.73, -50.43, -23.65), (3.27, -51.20, -20.05), (3.82, -51.96, -16.44), (4.36, -52.72, -12.83), (4.91, -53.48, -9.22), (5.45, -54.24, -5.61), (6.00, -55.00, -2.00), (6.13, -54.99, -1.28), (6.26, -54.97, -0.58), (6.39, -54.92, 0.08), (6.53, -54.86, 0.73), (6.68, -54.79, 1.35), (6.83, -54.70, 1.94), (6.98, -54.59, 2.51), (7.14, -54.48, 3.05), (7.30, -54.34, 3.58), (7.47, -54.19, 4.08), (7.63, -54.03, 4.55), (7.80, -53.86, 5.01), (7.97, -53.67, 5.45), (8.15, -53.47, 5.86), (8.32, -53.26, 6.26), (8.49, -53.04, 6.63), (8.67, -52.81, 6.99), (8.84, -52.56, 7.32), (9.02, -52.31, 7.64), (9.19, -52.05, 7.94), (9.36, -51.77, 8.23), (9.53, -51.49, 8.49), (9.70, -51.20, 8.74), (9.87, -50.90, 8.98), (10.04, -50.60, 9.20), (10.20, -50.28, 9.40), (10.36, -49.96, 9.59), (10.52, -49.64, 9.77), (10.67, -49.30, 9.93), (10.82, -48.96, 10.09), (10.96, -48.62, 10.22), (11.10, -48.27, 10.35), (11.24, -47.92, 10.47), (11.37, -47.56, 10.57), (11.49, -47.20, 10.67), (11.61, -46.84, 10.75), (11.72, -46.47, 10.83), (11.82, -46.10, 10.89), (11.92, -45.73, 10.95), (12.01, -45.36, 11.00), (12.09, -44.98, 11.04), (12.16, -44.61, 11.08), (12.22, -44.23, 11.11), (12.28, -43.86, 11.13), (12.33, -43.49, 11.15), (12.36, -43.11, 11.16), (12.39, -42.74, 11.17), (12.40, -42.37, 11.18), (12.41, -42.00, 11.18)]
SPK_ROUTE   = [(0.00, 31.00, 5.00), (-2.00, 31.00, 5.00), (-4.00, 31.00, 5.00), (-6.00, 31.00, 5.00), (-8.00, 31.00, 5.00), (-10.00, 31.00, 5.00), (-12.00, 31.00, 5.00), (-14.00, 31.00, 5.00), (-16.00, 31.00, 5.00), (-18.00, 31.00, 5.00), (-20.00, 31.00, 5.00), (-22.00, 31.00, 5.00), (-24.00, 31.00, 5.00), (-26.00, 31.00, 5.00), (-28.00, 31.00, 5.00), (-30.00, 31.00, 5.00), (-32.00, 31.00, 5.00), (-34.00, 31.00, 5.00), (-36.00, 31.00, 5.00), (-37.89, 30.90, 5.05), (-39.66, 30.60, 5.17), (-41.31, 30.15, 5.38), (-42.83, 29.55, 5.64), (-44.20, 28.84, 5.95), (-45.43, 28.04, 6.30), (-46.49, 27.18, 6.68), (-47.37, 26.28, 7.07), (-48.08, 25.37, 7.48), (-48.59, 24.47, 7.87), (-48.91, 23.61, 8.25), (-49.01, 22.81, 8.60), (-48.89, 22.10, 8.91), (-48.54, 21.50, 9.17), (-47.94, 21.05, 9.38), (-47.10, 20.75, 9.50), (-46.00, 20.65, 9.95), (-43.80, 20.65, 10.35)]
                                                                                                 
                                                                                                    
                                                                                                       
from scipy.interpolate import BSpline
def L(P): P=np.asarray(P,float); return float(np.linalg.norm(np.diff(P,axis=0),axis=1).sum())
def resample(P,ds=0.5):
    P=np.asarray(P,float); d=np.linalg.norm(np.diff(P,axis=0),axis=1); keep=np.r_[True,d>1e-9]; P=P[keep]
    s=np.r_[0,np.cumsum(np.linalg.norm(np.diff(P,axis=0),axis=1))]
    t=np.linspace(0,s[-1],max(2,int(np.ceil(s[-1]/ds))+1)); return np.c_[[np.interp(t,s,P[:,i]) for i in range(3)]].T
def bspline(ctrl,k=3,ds=0.5):
    C=np.asarray(ctrl,float); n=len(C)
    t=np.r_[[0]*k, np.linspace(0,1,n-k+1), [1]*k]
    u=np.linspace(0,1,4000); P=BSpline(t,C,k)(u); return resample(P,ds)
def coil_insert(P, idx, r, u_hint, pitch, decay=15.0, turns=1.0, n=160):
    P=np.asarray(P,float); p=P[idx]
    t=P[idx+1]-P[idx-1]; t/=np.linalg.norm(t)
    u=np.asarray(u_hint,float); u=u-np.dot(u,t)*t; u/=np.linalg.norm(u)
    w=np.cross(t,u); c=p+r*u
    ph=np.linspace(0,2*np.pi*turns,n)
    E=np.array([c - r*u*np.cos(f) + r*t*np.sin(f) + w*pitch*f/(2*np.pi*turns) for f in ph])
    rest=P[idx+1:].copy()
    s=np.r_[0,np.cumsum(np.linalg.norm(np.diff(np.vstack([p,rest]),axis=0),axis=1))][1:]
    rest += np.outer(np.clip(1-s/decay,0,1), w*pitch)
                                                          
    return resample(np.vstack([P[:idx], E, rest]))
def bendprof(P,win=1.5):
    Q=resample(P,0.25); w=int(win/0.25); out=[]
    for i in range(w,len(Q)-w):
        a,b,c=Q[i-w],Q[i],Q[i+w]
        A=np.linalg.norm(b-a);B=np.linalg.norm(c-b);C=np.linalg.norm(c-a)
        ar=0.5*np.linalg.norm(np.cross(b-a,c-a))
        out.append((A*B*C/(4*ar) if ar>1e-9 else 1e9, i*0.25, Q[i]))
    return out
def smooth(P, win=3.0, iters=3, ds=0.5, ramp=8.0):
    Q=resample(P,ds); k=max(1,int(win/ds)); n=len(Q)
    s=np.arange(n)*ds; wgt=np.clip(np.minimum(s, s[-1]-s)/ramp, 0, 1)[:, None]
    for _ in range(iters):
        R=Q.copy()
        for i in range(k,n-k): R[i]=Q[i-k:i+k+1].mean(axis=0)
        Q=Q+(R-Q)*wgt
    return resample(Q,ds)

USB_COIL = dict(near=(2.7, -50.4, -23.6), shift=-12, r=6.5, u=(1.0, 0.0, 0.0), pitch=4.5)                                           
                                                                                                                    
                                                                                                                    
SPK_EXIT_ANG = 240.0
SPK_EXIT_Z   = -28.0
SPK_GROMMET_D = 3.5
_c, _s = math.cos(math.radians(SPK_EXIT_ANG)), math.sin(math.radians(SPK_EXIT_ANG))
SPK_CTRL = [(37.5*_c, 37.5*_s, -28.0), (41*_c, 41*_s, -28.0), (45*_c, 45*_s, -27.5),
            (-34, -39, -26), (-44, -30, -22), (-52, -16, -14), (-56, 0, -6), (-55, 14, 2), (-52, 20, 8),
            (-47, 20.65, 9.9), (-43.8, 20.65, 10.35)]
SPK_COIL = dict(s=12.0, r=6.0, u=(0.0, 0.0, -1.0), pitch=3.0)

def usb_route(coil=True):
    U0 = resample(USB_ROUTE)
    if not coil: return U0
    i = int(np.argmin(np.linalg.norm(U0 - np.array(USB_COIL["near"]), axis=1))) + USB_COIL["shift"]
    return smooth(coil_insert(U0, i, USB_COIL["r"], USB_COIL["u"], USB_COIL["pitch"], decay=20))

def speaker_route(coil=True):
    S0 = bspline(SPK_CTRL)
    if not coil: return S0
    return smooth(coil_insert(S0, int(SPK_COIL["s"]/0.5), SPK_COIL["r"], SPK_COIL["u"], SPK_COIL["pitch"], decay=15))

def trimmed(P, a, b):
    s = np.r_[0, np.cumsum(np.linalg.norm(np.diff(P, axis=0), axis=1))]
    return P[(s >= a) & (s <= s[-1] - b)]

def cable_tube(P, d):
    return tube(np.asarray(P)[::2], d, smooth=False)

def usb_path():
    S, E = oe.jack_cable_path()
    return [S] + [np.array(w) for w in oe.CABLE_WAYPOINTS] + [E]

                                                                         
STEP_FRONT = 3.63                                     
def dz(step_z):
    return GLASS_FRONT - (STEP_FRONT - step_z)

def brot(x, y):
    return (-x, -y) if BOARD_ROT == 180.0 else (x, y)

def bbox_part(b):
    x0, y0, x1, y1 = b
    if BOARD_ROT == 180.0:
        x0, y0, x1, y1 = -x1, -y1, -x0, -y0
    return x0, y0, x1, y1

                                                                                       
PCB_XY      = (-42.75, -37.0, 42.75, 28.0)
USBC_XY     = [(-31.68, 21.52, -22.10, 29.05), (-17.20, 21.52, -7.62, 29.05)]                                            
USBC_STEP_Z = (-8.72, -4.56)
PH2_XY      = (33.26, -24.60, 41.76, -16.70)                                                         
PH2_STEP_Z  = (-11.07, -5.47)
USBA_XY     = (31.03, -3.05, 43.26, 10.05)                                                      
STUDS       = [(39.25, 17.0), (39.25, -17.0), (-39.25, 17.0), (-39.25, -17.0)]
STUD_R      = 2.66
OUTER_HOLES = [(37.5, 39.25), (37.5, -39.25), (-37.5, 39.25), (-37.5, -39.25)]                                           

def _rbox(b, z0, z1):
    x0, y0, x1, y1 = bbox_part(b)
    return box(x0, y0, z0, x1, y1, z1)

def make_display():
                                                                                           
    import trimesh
    tm = trimesh.load(os.path.join(HERE, "specs", "display_vox.stl"), process=True)
    from manifold3d import Mesh
    mm = M(Mesh(np.asarray(tm.vertices, dtype=np.float32), np.asarray(tm.faces, dtype=np.uint32)))
    if BOARD_ROT == 180.0:
        mm = mm.rotate((0, 0, 180))
    mm = mm.translate((0, 0, GLASS_FRONT - STEP_FRONT))
                                                                                                                 
    mm = mm ^ cyl(oe.GLASS_D/2, -100, 100)
    mm = mm ^ slab(-100, GLASS_FRONT)
    mm = mm - (cyl(200, LEDGE_TOP - 3.0, LEDGE_TOP) - cyl(LEDGE_IN_R - 0.5, LEDGE_TOP - 4, LEDGE_TOP + 1))
    return mm

def make_display_connectors():
    out = {}
    for i, b in enumerate(USBC_XY):
        out[f"usbc{i+1}_socket_proxy"] = _rbox(b, dz(USBC_STEP_Z[0]), dz(USBC_STEP_Z[1]))
                                                                                                                     
        x0, y0, x1, y1 = bbox_part(b)
        zc = dz(sum(USBC_STEP_Z)/2)
        sgn = -1.0 if BOARD_ROT == 180.0 else 1.0
        ye = y0 if sgn < 0 else y1
        if i + 1 != USB_TARGET:
            continue
        ya, yb = sorted([ye + sgn*0.6, ye + sgn*PLUG_LEN])
        out[f"usbc{i+1}_plug_proxy"] = box(x0 - 1.0, ya, zc - 3.25, x1 + 1.0, yb, zc + 3.25)
    out["ph2_header_proxy"] = _rbox(PH2_XY, dz(PH2_STEP_Z[0]), dz(PH2_STEP_Z[1]))
    return out

                                                                                                                      
                                                                                                                     
KY_CTRL = [(-28.0, 33.5, -24.0), (-28.0, 36.0, -24.0), (-24.0, 38.0, -20.0), (-20.0, 42.0, -16.0), (-16.0, 46.0, -12.0),
           (-14.0, 50.0, -8.0), (-13.0, 53.0, -3.0), (-11.0, 54.5, 1.0), (-8.0, 54.0, 4.0), (-3.0, 52.0, 4.9),
           (2.0, 47.0, 4.9), (4.0, 42.0, 4.9), (4.0, 34.0, 4.9)]
KY_COIL = dict(s=9.0, r=6.5, u=(-1.0, 0.0, 0.0), pitch=3.0)                                         

def ky_route(coil=True):
    P0 = bspline(KY_CTRL)
    if not coil: return P0
    return smooth(coil_insert(P0, int(KY_COIL["s"]/0.5), KY_COIL["r"], KY_COIL["u"], KY_COIL["pitch"], decay=12))

def build_all():
    oe.LEDGE_TOP = LEDGE_BOT                                                                                
    body = make_body(); ring = make_ring()
    cup, lid, chamber, _ = oe.make_pod()
    cup = cup - plug_relief()
                                                                                               
    cup = cup - cyl(SPK_GROMMET_D/2, 0, 6, seg=24).rotate((0, 90, 0)).translate((oe.POD_OUT_R - 3.5, 0, SPK_EXIT_Z)).rotate((0, 0, SPK_EXIT_ANG))
    lid = lid + cyl(oe.WIRE_HOLE_D/2 + 0.01, oe.LID_IN, oe.LID_OUT, seg=24).translate((0, 30, 0))
    _, spk = oe.make_proxies()
    hw = oe.make_hw_proxies()
    hw.pop("plug_proxy", None)                                                                                    
    hw.pop("cable_proxy", None)
    hw.update(make_display_connectors())
    hw["usb_cable_proxy"] = cable_tube(usb_route(), USB_CABLE_D)
    hw["speaker_leads_proxy"] = cable_tube(speaker_route(), SPK_WIRE_D)
    if KNOB_MODULE == "ky040":
        cup = cup - ky_cup_relief()
        hw.pop("encoder_proxy", None)
        kp = ky040_parts()
        hw["ky040_proxy"] = ky_place(kp["pcb"] + kp["enc"] + kp["bush"] + kp["tails"] + kp["hdr"])
        hw["ky040_dupont_proxy"] = ky_place(kp["dupont"] + kp["bend"])
        hw["ra_header_proxy"] = ra_header_proxy()
        hw["ky040_wires_proxy"] = cable_tube(ky_route(), KY_WIRE_D)
    knob_local = oe.make_knob()
    parts = {"body": body, "ring": ring, "gasket": make_gasket(), "pod_cup": cup, "pod_lid": lid, "knob": knob_local}
    asm = {"body": body, "ring": ring, "gasket_compressed": make_gasket(GASKET_GAP - 0.002), "pod_cup": cup, "pod_lid": lid,
           "knob": oe.place_knob(knob_local), "display_proxy": make_display(), "speaker_proxy": spk, **hw}
    return parts, asm, chamber, spk

PRINT_FLIP = {"ring": True}                          

def print_pose(n, m):
    if PRINT_FLIP.get(n): m = m.rotate((180, 0, 0))
    b = m.bounding_box()
    return m.translate((-(b[0]+b[3])/2, -(b[1]+b[4])/2, -b[2]))

PLATES = {                                                                             
    "body": (0, 128, 128), "ring": (1, 69, 69), "gasket": (1, 190, 190), "pod_cup": (2, 70, 70), "pod_lid": (2, 186, 186), "knob": (2, 210, 50)}

def main():
    parts, asm, chamber, spk = build_all()
    rep = {}
    inter = {}
    names = list(asm)
    skip = [{"jack_proxy", "usb_cable_proxy"}, {"usbc1_plug_proxy", "usb_cable_proxy"}, {"usbc2_plug_proxy", "usb_cable_proxy"},
            {"usbc1_socket_proxy", "usbc1_plug_proxy"}, {"usbc2_socket_proxy", "usbc2_plug_proxy"}, {"ph2_header_proxy", "speaker_leads_proxy"},
            {"usbc1_socket_proxy", "display_proxy"}, {"usbc2_socket_proxy", "display_proxy"}, {"ph2_header_proxy", "display_proxy"},
            {"usbc1_socket_proxy", "usbc2_plug_proxy"}, {"usbc2_socket_proxy", "usbc1_plug_proxy"}]
    if KNOB_MODULE == "ky040":                                                                                                                                       
        skip += [{"ky040_proxy", "ky040_dupont_proxy"}, {"ky040_dupont_proxy", "ky040_wires_proxy"}, {"ky040_proxy", "ky040_wires_proxy"},
                 {"ra_header_proxy", "ky040_wires_proxy"}, {"ra_header_proxy", "display_proxy"}]
    for i in range(len(names)):
        for j in range(i+1, len(names)):
            if {names[i], names[j]} in skip: continue
            v = (asm[names[i]] ^ asm[names[j]]).volume()
            if v > 1e-3: inter[f"{names[i]} x {names[j]}"] = round(v, 3)
    rep["interference_mm3"] = inter
    rep["intended_contacts"] = ["ring to body at the stop face (z = body face)", "display on the body ledge", "compressed gasket between lip and glass"]
    gaps = {}
    pairs = [("ring", "body"), ("ring", "display_proxy"), ("gasket_compressed", "display_proxy"), ("ring", "gasket_compressed"),
             ("usb_cable_proxy", "body"), ("usb_cable_proxy", "pod_cup"), ("usb_cable_proxy", "pod_lid"), ("usb_cable_proxy", "display_proxy"),
             ("usb_cable_proxy", "ring"), ("speaker_leads_proxy", "body"), ("speaker_leads_proxy", "pod_cup"), ("speaker_leads_proxy", "pod_lid"),
             ("speaker_leads_proxy", "display_proxy"), ("speaker_leads_proxy", "ring"), ("speaker_leads_proxy", "usb_cable_proxy"),
             ("usbc1_plug_proxy", "body"), ("usbc2_plug_proxy", "body"), ("usbc1_plug_proxy", "pod_lid"), ("usbc2_plug_proxy", "pod_lid"),
             ("usbc1_plug_proxy", "pod_cup"), ("usbc2_plug_proxy", "pod_cup"), ("usbc1_plug_proxy", "ring"), ("usbc2_plug_proxy", "ring"),
             ("ph2_header_proxy", "pod_lid"), ("jack_proxy", "pod_cup"), ("encoder_proxy", "pod_cup"), ("knob", "body"),
             ("display_proxy", "pod_lid"), ("display_proxy", "pod_cup"), ("display_proxy", "body"), ("speaker_proxy", "pod_cup"), ("ring", "pod_lid")]
    for a, b in pairs:
        if a in asm and b in asm:
            gaps[f"{a} to {b}"] = round(asm[a].min_gap(asm[b], 20.0), 3)
    cr = {"usb_cable_d": USB_CABLE_D, "speaker_bundle_d": SPK_WIRE_D, "usb_target_socket": USB_TARGET, "board_rotation_deg": BOARD_ROT,
          "speaker_exit": f"grommet hole d{SPK_GROMMET_D} in pod cup wall at {SPK_EXIT_ANG} deg, z {SPK_EXIT_Z}; lid hole filled"}
    for nm, fn, d, ends in (("usb", usb_route, USB_CABLE_D, (4, 4)), ("speaker", speaker_route, SPK_WIRE_D, (3, 3))):
        P = fn(); P0 = fn(False)
        mb = min(bendprof(P), key=lambda x: x[0])
        cr[f"{nm}_length_mm"] = round(L(P), 1); cr[f"{nm}_slack_coil_extra_mm"] = round(L(P) - L(P0), 1)
        cr[f"{nm}_coil"] = USB_COIL if nm == "usb" else SPK_COIL
        cr[f"{nm}_min_bend_radius_mm"] = round(mb[0], 1); cr[f"{nm}_min_bend_at"] = [round(float(v), 1) for v in mb[2]]
        mid = cable_tube(trimmed(P, *ends), d)
        own = "usb_cable_proxy" if nm == "usb" else "speaker_leads_proxy"
        cr[f"{nm}_clearance_mm_excluding_end_{ends[0]}mm"] = {k: round(mid.min_gap(asm[k], 10.0), 2) for k in asm if k != own}
    rep["cable_routes"] = cr
                                                                                    
    rt = asm["ring"] ^ slab(0, BODY_FACE_Z - 0.05); bt = asm["body"] ^ slab(0, BODY_FACE_Z - 0.05)
    gaps["ring thread to body thread (below the stop face)"] = round(rt.min_gap(bt, 5.0), 3)
    gaps["ring skirt bore to raised ledge (radial, design)"] = SKIRT_LEDGE_CLR
    global TH_SEG
    coarse = TH_SEG
    TH_SEG = 1440
    ring_f = make_ring(); body_f = make_body()
    TH_SEG = coarse
    rf = ring_f ^ slab(0, BODY_FACE_Z - 0.05); bf = body_f ^ slab(0, BODY_FACE_Z - 0.05)
    rep["thread_clearance_fine_mm"] = {"segments": 1440, "ring_thread_to_body_thread": round(rf.min_gap(bf, 5.0), 3),
                                       "overlap_ring_x_body_mm3": round((ring_f ^ body_f).volume(), 4),
                                       "design_flank_normal_gap": round(T_CLR*math.cos(math.radians(45)), 3)}
    rep["min_clearance_mm"] = gaps
    v, f = oe.mesh_tuple(asm["ring"])
    rep["ring_lowest_above_desk_mm_any_rotation"] = round(float((-(np.hypot(v[:, 0], v[:, 1])*math.cos(oe.TH)) + v[:, 2]*math.sin(oe.TH)).min() + FOOT_DROP5), 2)
    vol = chamber.volume()/1000; sd = (spk ^ chamber).volume()/1000
    rep["chamber_gross_ml"] = round(vol, 1); rep["chamber_net_ml_est_cad_proxy"] = round(vol - sd, 1)
    rep["thread"] = dict(type="2-start right-hand trapezoidal, 45 deg flanks", pitch=PITCH, lead=LEAD, starts=STARTS, depth=T_DEPTH,
                         crest_flat=T_CREST, radial_clearance=T_CLR, flank_normal_gap=round(T_CLR*math.cos(math.radians(45)), 3),
                         male_root_crest_dia=[2*M_ROOT, 2*(M_ROOT+T_DEPTH)], female_crest_root_dia=[2*F_CREST, 2*F_ROOT],
                         male_zone_z=[round(M_Z[0], 2), round(M_Z[1], 2)], female_zone_z=[round(POCKET_TOP, 2), BODY_FACE_Z],
                         travel_first_contact_to_seat_mm=round(BODY_FACE_Z - M_Z[0], 2),
                         turns_to_seat=round((BODY_FACE_Z - M_Z[0])/LEAD, 2))
    rep["stack_z"] = dict(face=FACE_Z, lip_underside=FACE_Z - LIP_T, glass_front=GLASS_FRONT, ledge_top=LEDGE_TOP, pcb_back=LEDGE_BOT,
                          body_face_stop=BODY_FACE_Z, skirt_end=SKIRT_BOT, pod_lid_front=oe.LID_OUT, mic_z=MIC_Z,
                          gasket_squeeze_pct=round(100*(GASKET_T - GASKET_GAP)/GASKET_T, 1))
    rep["parts"] = {}
    suffix = "" if KNOB_MODULE == "ec11" else "_" + KNOB_MODULE
    if KNOB_MODULE == "ky040":
        ky = {"knob_module": "KY-040 rotary encoder module, PCB rotated 180 deg about the shaft, held by its bushing nut in the knob recess",
              "knob_axis_elevation_deg_from_back": KY_U,
              "pod_cup_relief_depth_mm": KY_CUP_RELIEF,
              "board_end": "single-row 2.54 mm right-angle male header plugged into the 40-pin socket through the rear-cover window, pins toward +y; 5 thin wires soldered to the underside of the horizontal pins"}
        for k in ("ky040_proxy", "ky040_dupont_proxy", "ra_header_proxy"):
            for n in asm:
                if n != k and {n, k} not in skip:
                    gaps[f"{k} to {n}"] = round(asm[k].min_gap(asm[n], 10.0), 2)
        P = ky_route(); P0 = ky_route(False)
        ky["wire_route_length_mm"] = round(L(P), 1)
        ky["wire_slack_loop_extra_mm"] = round(L(P) - L(P0), 1)
        ky["wire_bundle_model_d"] = KY_WIRE_D
        mb = min(bendprof(P), key=lambda x: x[0]); ky["wire_min_bend_radius_mm"] = round(mb[0], 1)
        mid = cable_tube(trimmed(P, 3, 3), KY_WIRE_D)
        ky["wire_clearance_mm_excluding_end_3mm"] = {k: round(mid.min_gap(asm[k], 10.0), 2) for k in asm if k != "ky040_wires_proxy"}
        rep["ky040"] = ky
    if KNOB_MODULE != "ec11": rep["knob_module"] = KNOB_MODULE
    out = os.path.join(HERE, "stl", "rev5" + suffix); os.makedirs(out, exist_ok=True)
    import trimesh
    scene = trimesh.Scene()
    for n, m in parts.items():
        pm = print_pose(n, m)
        vv, ff = oe.mesh_tuple(pm)
        tm = trimesh.Trimesh(vv, ff, process=True)
        b = pm.bounding_box()
        rep["parts"][n] = {"volume_cm3": round(m.volume()/1000, 1), "watertight": bool(tm.is_watertight), "genus": m.genus(),
                           "print_bbox_mm": [round(b[3]-b[0], 1), round(b[4]-b[1], 1), round(b[5]-b[2], 1)]}
        tm.export(os.path.join(out, f"{n}.stl"))
        pl, px, py = PLATES[n]
        t2 = tm.copy(); t2.apply_translation([px + 280*pl, py, 0])
        scene.add_geometry(t2, node_name=n, geom_name=n)
    scene.export(os.path.join(HERE, f"groky_plate_rev5{suffix}.3mf"))
    with open(os.path.join(HERE, f"report_rev5{suffix}.json"), "w") as fh: json.dump(rep, fh, indent=2)
    print(json.dumps(rep, indent=2))

if __name__ == "__main__":
    main()
