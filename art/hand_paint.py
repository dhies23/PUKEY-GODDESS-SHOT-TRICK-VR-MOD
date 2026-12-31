"""Sample the game's Twohand palm art into a rest-space lighting field.
All coordinates in the finger paths below are pixel landmarks in frame 69,
relative to (1550, 570). The frame is needed only during Blender export.
"""
from math import cos, pi
import bpy
import numpy as np


def smooth(x):
    t = min(1., max(0., x))
    return (3. - 2.*t)*t*t


# Finger root, two folds and tip along each painted digit.
PATHS = (
    ((540,419),(506,347),(486,275),(479,143)),
    ((427,442),(399,350),(367,270),(337,135)),
    ((318,473),(301,396),(277,304),(252,181)),
    ((210,520),(199,447),(188,368),(209,239)),
)
WIDTHS = (52,52,47,40)


class HandPaint:
    def __init__(self, root, rest, fingers):
        self.rest = rest
        self.fingers = fingers
        path = root / 'originals/T_PLAYER_TWOHAND_A_000069.png'
        im = bpy.data.images.load(str(path), check_existing=True)
        assert tuple(im.size) == (2560,1440)
        raw = np.empty(im.size[0]*im.size[1]*4, dtype=np.float32)
        im.pixels.foreach_get(raw)
        # Sample only the light and shadow pigments. Ignore the frame, green
        # matte and ink. Creases and outlines come from the deformed geometry.
        rgb = raw.reshape(1440,2560,4)[::-1][570:1236,1550:2384,:3]
        self.light = (rgb[:,:,0] > .81) & (rgb[:,:,1] > .69)
        self.silk = self.light | ((rgb[:,:,0] > .42) & (rgb[:,:,1] < .69))
        assert self.light[484,402] and self.silk[222,345]
        bpy.data.images.remove(im)

    def value(self, u, v, r):
        i,j = round(u),round(v)
        if i < r or j < r or i >= 834-r or j >= 666:
            return -.85
        area = np.s_[j-r:j+r+1,i-r:i+r+1]
        count = self.silk[area].sum()
        return (2.*self.light[area].sum()/max(count,1) - 1.) if count else -.85

    def front(self, p, d, t, w):
        # Palm fan. Follow the oblique crease through the index web into
        # the thenar pad, with the little-finger side lower in the drawing.
        u = 410 + 5.65*(p.y+32) + .64*(p.z+12)
        v = 466 + 4.1*(p.z+30) - 1.33*(p.y+32)
        value = self.value(u, v, 18)
        # Separate the three islands of white around the two palm folds
        # even where an edge falls between the sparse vertices of the palm.
        y,z = p.y,p.z
        diagonal = -14 + .017*(6-y)**2
        short = 4.5+.74*(y+31)
        top = min(z+26-.008*(y+24)**2, diagonal-z-3, short-z-3, 4-y, y+62)
        inner = min(z-diagonal-3, 28-z-.019*(y+26)**2, 4-y-.008*(z-2)**2)
        outer = min(z-short-3, 9-z-.012*(y+46)**2, y+65, -37-y)
        shape = min(1.,max(-1.,max(top,inner,outer)*.32))
        value = .36*value+.64*shape
        # Keep a narrow penumbra on the two painted palm folds.
        if -40<y<4 and -23<z<22:
            value = min(value,(abs(z-diagonal)-4.4)*.29)
        if -61<y<-29 and -24<z<12:
            value = min(value,(abs(z-short)-4.1)*.24)
        if d>0:
            # The original fingers are bent. Unroll each one independently
            # so the light patches travel with that finger as it curls in VR.
            y,z,length,radius = self.fingers[d-1]
            local = (p-self.rest[d][0][0]).dot(self.rest[d][0][2])/radius
            path = PATHS[d-1]
            knots = (0.,.45,.75,1.09)
            a = 0 if t < .45 else 1 if t < .75 else 2
            b = (t-knots[a])/(knots[a+1]-knots[a])
            u,v = (k*(1-b)+l*b for k,l in zip(path[a],path[a+1]))
            u += WIDTHS[d-1]*local
            finger = self.value(u, v-10*local, 12)
            edge = min((t-.121)*9,(.417-t)*11,.78-abs(local+.06))
            if t<.44:
                finger = .49*finger+.51*max(-1.,min(1.,edge*3.8))
            if t < .08:
                # The base of a finger spans the web. Measure its shadow
                # along the bone, independent of the skin weight boundary.
                value += (-.82-value)*smooth((t+.014)*13)
            else:
                value += (finger-value)*smooth((t-.04)*22)
        elif d==0:
            k = min(10,round(t*10))
            center,x,y,_ = self.rest[0][k]
            local = (p-center).dot(y)
            thumb = self.value(546+222*t-95*t*t + local*4.4,520-305*t+local*1.65,12)
            # White wedge just below the transverse thumb fold.
            wedge = 1.24-((t-.517)/.17)**2-((local+3)/9.4)**2
            value += (.36*thumb+.64*max(-1.,wedge)-value)*w
        return value

    def shade(self,p,n,d,t,w):
        # The reverse side uses the oblique division across the knuckles
        # visible when holding the hammer. No regular screen-space hatching.
        dorsal = .68 - .026*abs(p.y+8) - .012*(p.z+20) + .13*cos(.13*p.z-.11*p.y)
        if d>0:
            dorsal = (1.-w)*dorsal+w*(.41*cos((t-.36)*pi*3)+.10 - .007*abs(p.y+8))
        elif d==0:
            dorsal = dorsal*(1.-w)+w*(.32*cos((t-.44)*pi*5)+.29)
        dorsal = min(.85,max(-.95,dorsal))
        inside = self.front(p,d,t,w)
        side = smooth(.5-1.25*n.x)
        pigment = dorsal + (inside-dorsal)*side
        if d==0:
            # On the exposed side of the thumb, a tapered glint follows
            # the fold as it turns over the index on a tool handle.
            center,_,y,_ = self.rest[0][min(10,round(t*10))]
            u = (p-center).dot(y)
            glint = .95-((t-.69)/.29)**2-((u-8.)/6.5)**2
            pigment += w*(max(pigment,glint)-pigment)
        return min(1.,max(-1.,pigment))*(.56+.44*abs(n.x))


def bake(ob, root, rest, fingers, skin):
    paint = HandPaint(root, rest, fingers)
    field = ob.data.attributes.new('Cel paint','FLOAT','POINT')
    for v in ob.data.vertices:
        field.data[v.index].value = paint.shade(v.co,v.normal,*skin(v.co))
    # Blend local residuals along edges of the same continuous surface.
    # Close fingers never bleed paint across a gap or onto another finger.
    values = np.array([q.value for q in field.data])
    pairs = np.array([list(e.vertices) for e in ob.data.edges])
    a,b = np.concatenate((pairs,pairs[:,::-1])).T
    counts = np.bincount(a)
    for _ in range(2):
        values = .54*values + .46*np.bincount(a,weights=values[b])/counts
    field.data.foreach_set("value",values.astype(np.float32))
