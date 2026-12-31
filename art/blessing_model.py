"""Sitting familiar. mm in the same right-handed, Y-up frame as the other tools."""
from math import sin, cos, pi
from mathutils import Vector
from tools_model import _Model, X, Y, Z

PRINT = "GUI_Item_340pxSQ_StuffedAnimal.uasset.png"
# BP_InteractObject_Rabbit -> S_Rabbit_Temp. Sample its exact colour ramps.
INK=(80,144)
COAT=(196,91)
SHADE=(103,144)
VELVET=(177,246)
FUR=(240,217)
IVORY=(270,211)
ROSE=(248,209)
JET=(120,178)
MAGENTA=(86,153)
WHITE=(171,159)
BRASS=(132,258)

def build():
    m=_Model('Blessing | velvet familiar',42,PRINT)
    def sweep(rows,n=16,axis=Z):
        # Parallel cross-sections along an arched horn, tuft or limb.
        P=[Vector(row[0]) for row in rows]
        before=None
        for i,(p,r,d,pixel) in enumerate(rows):
            t=(P[min(i+1,len(P)-1)]-P[max(i-1,0)]).normalized()
            across=axis.cross(t).normalized()
            front=t.cross(across)
            ring=[]
            for j in range(n):
                a=2*pi*j/n
                x,z=cos(a),sin(a)
                v=ring[0] if ring and not r else m.vertex(P[i]+across*r*x+front*d*z)
                spread=.64
                ring.append(v)
            if before:
                for j in range(n):
                    # Stacked colour swatches, never cross a transparent boundary.
                    indices=[before[j-1],before[j],ring[j],ring[j-1]]
                    m.face([(idx,(pixel[0]+spread*u,pixel[1]+spread*v))
                            for idx,u,v in zip(indices,(-1,1,1,-1),(-1,-1,1,1))])
            before=ring
    def oval(pos,rad,col,tilt=0,n=16,bands=10):
        x,y,z=pos
        w,h,d=rad
        # Soft stuffed forms, with independent UVs around the poles.
        a=Vector((cos(tilt),sin(tilt),0))
        b=Vector((-sin(tilt),cos(tilt),0))
        rows=[]
        for i in range(bands+1):
            angle=pi*(i/bands-.5)
            s=cos(angle) if i and i<bands else 0
            c=col if isinstance(col[0],int) else col[min(len(col)-1,int(i*len(col)/(bands+1)))]
            rows.append((Vector((x,y,z))+b*(h*sin(angle)),w*s,d*s,c))
        sweep(rows,n)
    # Broad, soft jaw and domed forehead. Full back of head, no billboard.
    m.turn([(h,r,(132,v,span,0)) for h,r,v,span in [
        (-18,0,192,0),(-17,11,191,9),(-15,19,186,13),(-12,26,181,17),
        (-8,31,161,17),(-3,33,146,16),(4,32.5,133,18),(11,31,113,21),
        (17,28,99,34),(23,23,90,31),(27,16,84,23),(29,10,78,13),
        (30,0,72,0)]],n=40,depth=.78)
    oval((0,-33,-3),(17,22,14),(SHADE,VELVET,COAT),n=24)
    for s in (-1,1):
        def path(rows,n=16):
            sweep([((s*x,y,z),r,d,p) for x,y,z,r,d,p in rows],n)
        # The ear arches run back, then flare out into two frosted tips.
        path([(12,19,-9,0,0,COAT),(15,24,-9,3.8,3.7,COAT),
              (18,29,-9,4,4.2,COAT),(22,31,-9,4.3,4.5,COAT),
              (26,31,-8,4.7,4.9,COAT),(30,28,-7,5.0,5.2,COAT),
              (33,22,-7,5.5,5.6,COAT),(34,14,-7,6.0,5.3,COAT),
              (35,3,-7,5.6,4.8,COAT),(36,-6,-7,6,4.4,COAT),
              (36,-12,-6,6.2,4.2,ROSE),(36,-17,-5,5.8,3.6,FUR),
              (36,-23,-4,4.5,3,IVORY),(37,-28,-3,2.7,2,IVORY),
              (39,-33,-2,0,0,IVORY)],20)
        path([(34,-4,-7,0,0,COAT),(36,-9,-7,4.6,4,COAT),(39,-14,-7,6,4,ROSE),
              (42,-18,-7,5.3,3.6,FUR),(46,-21,-6,4,2.7,FUR),
              (51,-23,-5,2,1.4,FUR),(55,-23,-4,0,0,IVORY)])
        for dy,dx in [(7,9),(-7,6)]:
            path([(27,-7+dy*.08,0,0,0,SHADE),(30,-6+dy*.12,0,3.6,3.8,SHADE),
                  (33,-6+dy*.34,0,3.7,3.1,FUR),(32+dx*.6,-6+dy*.7,0,2.5,2,IVORY),
                  (32+dx,-6+dy,0,0,0,IVORY)],12)
        # Convex black eyes with raised pink irises and bright catchlights.
        oval((s*15,1.5,20.4),(9.45,11.4,4.45),JET,-s*.24,24)
        oval((s*14.8,1.5,20.95),(7.75,9.5,4.25),((182,145),INK,INK),-s*.24,24)
        oval((s*12.7,-1.8,24.92),(1.72,2.15,.82),MAGENTA,-s*.22)
        oval((s*12.5,-1.45,25.6),(.83,1.06,.41),WHITE,-s*.22,12,8)
        # Haunch and pale soles, both front paws and their pointed toes.
        oval((s*17.8,-45,2),(9.6,8.4,10.1),(SHADE,(178,248),VELVET),s*.48)
        oval((s*21.5,-46,8.9),(5.6,8.1,4.4),(IVORY,FUR,FUR),-s*.72)
        path([(12,-19,0,0,0,COAT),(12,-23,4,5.8,5,COAT),(10,-31,8,6,5.5,VELVET),
              (8,-40,11,5.2,5.3,VELVET),(7,-47,13,5.4,5.6,(190,270)),
              (7,-51,14,5.7,6,FUR),(7,-54,14,0,0,IVORY)])
        for i in (-1,0,1):
            oval((s*(7+3.2*i),-51.9,16-i*i),(2.65,3.4-.3*i*i,4.1),(IVORY,FUR),s*i*.32,12,8)
    # Tiny nose, ruff, velvet bow and hanging brass charm.
    oval((0,-4.8,25.13),(2.35,1.18,1.13),JET)
    oval((0,-5.6,25),(1.05,1.34,1),JET)
    oval((0,-19,3),(15.9,6.6,12.4),((153,238),FUR,IVORY),n=24)
    for j in range(-3,4):
        oval((j*3.7,-24+abs(j)*1.55,11-abs(j)*1.45),(3.7,5.5,3.3),(IVORY,(147,230)),j*.18)
    for s in (-1,1):
        oval((s*3.9,-19.6,16.5),(3.9,2.5,1.65),INK,s*.3)
    oval((0,-19.6,17.3),(1.8,1.8,1.3),JET)
    oval((0,-34,11.7),(2.4,4,1.4),BRASS)
    oval((0,-33.7,13),(.71,.84,.41),JET,n=10,bands=6)
    sweep([((9,-46,-8),0,0,COAT),((14,-47,-10),4,3,COAT),((22,-48,-12),3.3,3,ROSE),
           ((28,-47,-12),3.8,3.5,FUR),((31,-44,-11),4,4,FUR),((31,-40,-11),3.3,3,FUR),
           ((29,-37,-10),1.9,1.7,IVORY),((26,-35,-10),0,0,IVORY)])
    oval((29,-39,-10),(5,4.6,4),FUR)
    # Feet at -50 mm. Centre the bounding box on the grip pivot.
    m.points=[(x,y,z+.005) for x,y,z in m.points]
    m.finish()

