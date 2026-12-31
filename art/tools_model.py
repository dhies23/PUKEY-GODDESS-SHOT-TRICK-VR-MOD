"""Eight hand props built from game animation cels, key and coin prints.

The construction tables use millimetres and a Y-up, Z-forward local frame.
Each row carries a line through the source drawing, in original image pixels.
The drawing wraps over both halves of the turned mesh. The two coin faces
have independent UV islands. No generated colour maps are required.
"""

from math import cos, sin, tau, copysign, hypot

import bpy
from mathutils import Vector


X, Y, Z = (Vector(a) for a in ((1, 0, 0), (0, 1, 0), (0, 0, 1)))
PICK = "T_PLAYER_ICEPICK_A/000012.png"
BELL = "T_PLAYER_BELL_A/000012.png"
LIGHTER = "T_PLAYER_LIGHTER_A/000012.png"
FLAME = "T_PLAYER_LIGHTER_A/000045.png"
DOSE = "T_PLAYER_DOPING_A/000034.png"
HAMMER = "T_PLAYER_HAMMER_A/000012.png"
KEY = "T_KEY_I_01_GoldKey.uasset.png"
HEADS = "T_COINFLIP_I_TYPEA.uasset.png"
TAILS = "T_COINFLIP_I_TYPEB.uasset.png"


class _Model:
    def __init__(self, name, kind, *sources):
        self.name, self.kind = name, kind
        self.sources = sources
        self.points, self.faces, self.mapping = [], [], []

    def vertex(self, position):
        x, y, z = position
        self.points.append((x * .001, -z * .001, y * .001))
        return len(self.points) - 1

    def face(self, verts, tex=0, smooth=True):
        # One shared vertex at each lathe pole, independent corner UVs.
        unique = dict(verts)
        self.faces.append(list(unique))
        self.mapping.append((tex, list(unique.values()), smooth))

    def finish(self):
        mesh = bpy.data.meshes.new(self.name)
        mesh.from_pydata(self.points, [], self.faces)
        for index, src in enumerate(self.sources):
            mat = bpy.data.materials.new(self.name + " • " + src.split("/")[-1])
            mat["texture"] = src
            mat["mode"] = "fire" if src == FLAME else "opaque"
            if self.kind == 6 and index == 1:
                mat["mode"] = "plunger"
            mesh.materials.append(mat)
        layer = mesh.uv_layers.new(name="Game art")
        for poly, (tex, uvs, smooth) in zip(mesh.polygons, self.mapping):
            poly.material_index, poly.use_smooth = tex, smooth
            src = self.sources[tex]
            w, h = (900, 1600) if src == KEY else (1000, 1000) if src in (HEADS, TAILS) else (2560, 1440)
            if self.kind == 42: w=h=340
            for loop, (u, v) in zip(poly.loop_indices, uvs):
                layer.data[loop].uv = u / w, 1 - v / h
        mesh.update()
        obj = bpy.data.objects.new(self.name, mesh)
        obj["kind"] = self.kind
        bpy.context.collection.objects.link(obj)
        return obj

    def turn(self, rows, origin=(0, 0, 0), axis=Y, right=X, n=24, depth=1, power=1, tex=0):
        """Turn each contour around an arbitrary shaft with optional squaring."""
        origin, axis, right = Vector(origin), axis.normalized(), right.normalized()
        back = axis.cross(right)
        prev = None
        for h, r, scan, *shift in rows:
            centre = origin + axis*h + right*(shift[0] if shift else 0)
            ring = []
            cx, cy, dx, dy = scan
            for j in range(n):
                a = tau*j/n
                u = copysign(abs(cos(a))**power, cos(a))
                v = copysign(abs(sin(a))**power, sin(a))
                vi = ring[0][0] if not r and ring else self.vertex(centre + r*(right*u + back*v*depth))
                ring.append((vi, (cx + dx*u, cy + dy*u)))
            if prev:
                for j in range(n):
                    self.face((prev[j-1], prev[j], ring[j], ring[j-1]), tex)
            prev = ring


def _section(x, y, ax, ay):
    """Image-space centre line with perpendicular scans, pixel units."""
    size = hypot(ax, ay)
    ax, ay = ax/size, ay/size

    def scan(distance, radius, shift=0):
        return (x+distance*ax-shift*ay, y+distance*ay+shift*ax, -radius*ay, radius*ax)
    return scan


def _pick():
    m = _Model("Cooldown • ice pick", 3, PICK)
    # Match the broad cap and dark hardwood visible above the fist.
    wood = _section(2088, 248, -2, 5)
    blade = _section(1850, 825, -2, 5)
    m.turn([
        (-76, 0, wood(0, 0)), (-76, 9, wood(3, 62)), (-75.4, 9.9, wood(24, 87)),
        (-74.7, 10, wood(32, 88)), (-65.6, 10, wood(97, 88)),
        (-65, 9.6, wood(109, 84)), (-64.4, 9, wood(116, 73)),
        (-63.5, 9, wood(122, 69)), (-62, 9.45, wood(125, 65)),
        (-29, 8.7, wood(131, 54)), (-24, 8.4, wood(133, 47)),
        (-23, 8, wood(118, 42)), (-23, 0, wood(107, 0)),
    ])
    m.turn([
        (-23.6, 0, blade(3, 0)), (-23.6, 8.6, blade(5, 9)), (-23.2, 9, blade(9, 9)),
        (-21, 9, blade(24, 9)), (-20, 8.3, blade(27, 9)),
        (-18, 4.2, blade(29, 9)), (-17, 3.4, blade(35, 9)),
        (-16, 2.4, blade(42, 9)), (10, 2.1, blade(150, 9)),
        (48, 1.71, blade(301, 9)), (70, 1.13, blade(373, 8)), (82, 0, blade(398, 0)),
    ], n=16)
    return m.finish()


def _bell():
    m = _Model("Madness • silver handbell", 4, BELL)
    s = _section(1276, 1083, 154, -242)
    # Hollow casting. Follow the lip into the bell and back up to the crown.
    m.turn([
        (11, 0, s(150, 0)), (10, 11, s(155, 55)), (4, 17, s(145, 78)),
        (-12, 21, s(123, 85)), (-26, 26, s(84, 107)), (-32, 30, s(65, 116)),
        (-35, 34.2, s(38, 132)), (-36, 35.6, s(14, 150)),
        (-35.9, 36.7, s(8, 154)), (-35, 37, s(9, 154)), (-32, 36.4, s(21, 152)),
        (-30, 35, s(29, 146)), (-26, 32.3, s(52, 131)),
        (-20, 29.1, s(78, 120)), (-16, 27.6, s(96, 112)), (-6, 24.2, s(149, 102)),
        (6, 21.4, s(209, 91)), (10, 20.7, s(227, 89)),
        (13, 19, s(244, 80)), (16.5, 15.2, s(262, 63)), (18.5, 10.6, s(280, 43)),
        (19, 0, s(289, 0)),
    ], n=36)
    m.turn([
        (17.5, 0, s(278, 0)), (18, 10, s(281, 39)), (20.5, 10, s(289, 32)),
        (21, 9.5, s(295, 29, 3)), (21.4, 7.4, s(302, 27, 7)),
        (22.4, 7.1, s(310, 27, 8)), (55, 6.6, s(439, 27, 7)),
        (57, 7.3, s(450, 28, 7)), (61, 8.5, s(452, 26, 7)),
        (65, 7, s(461, 24, 7)), (67, 4.3, s(464, 19, 7)), (68, 0, s(466, 0, 7)),
    ])
    m.turn([
        (-39, 0, s(350, 0)), (-38, 3, s(355, 15)), (-36.5, 4, s(365, 22)),
        (-33.5, 4, s(370, 23)), (-32, 6.6, s(375, 25, 6)), (-28, 8, s(381, 27, 6)),
        (-24, 7, s(389, 25)), (-21, 3, s(394, 16)), (-19, 1.7, s(399, 15)),
        (12, 1.7, s(419, 15)), (12, 0, s(419, 0)),
    ], n=16)
    return m.finish()


def _lighter():
    m = _Model("Check • engraved lighter", 5, LIGHTER, FLAME)
    scan = _section(1240, 787, -.408, 1)
    face = lambda t, u: scan(t, -u)
    m.turn([
        (-32, 0, face(219, 0)), (-32, 16, face(220, 132)),
        (-31.4, 17.7, face(216, 141)), (-30, 18, face(212, 142)),
        (-20, 18, face(193, 143)), (11, 18, face(17, 142)),
        (12.6, 17.8, face(11, 142)), (13, 16.8, face(8, 135)), (13, 0, face(8, 0)),
    ], depth=.48, power=.16, n=32)
    jet = _section(1155, 736, 43, -92)
    m.turn([
        (12, 0, jet(1, 0)), (12.5, 3.2, jet(4, 15)), (16, 3.2, jet(24, 15)),
        (16.2, 3.65, jet(26, 19)), (17, 3.65, jet(29, 19)),
        (17.5, 3.3, jet(33, 17)), (18, 3.3, jet(36, 17)), (18, 4.6, jet(40, 24)),
        (23, 4.6, jet(74, 23)), (23.4, 4.2, jet(78, 22)), (23.5, 2.5, jet(78, 16)),
        (21.5, 2, jet(36, 14)), (21.5, 0, jet(36, 0)),
    ], (-10, 0, 0), n=20)
    spine = _section(1216, 761, .42, -1)
    m.turn([
        (12, 0, spine(5, 0)), (12, 5.5, spine(10, 39)),
        (15, 5.6, spine(24, 35)), (18, 4.6, spine(50, 24)),
        (25, 4.6, spine(81, 24)), (28, 4, spine(86, 22)), (29, 2, spine(91, 13)), (29, 0, spine(91, 0))
    ], (0, 0, 0), depth=1.54, power=.45)
    cap = _section(1239, 716, 2.6, 1)
    m.turn([
        (-4, 0, cap(0, 0)), (-4, 4.5, cap(0, 19)), (1, 5.4, cap(21, 21)),
        (11, 4.6, cap(87, 14)), (17.7, 3.8, cap(109, 9)), (18.2, 0, cap(109, 0)),
    ], (0, 22, 0), axis=X, right=Y, power=.31)
    m.turn([
        (12, 0, cap(68, 0)), (12, 2.4, cap(68, 12)), (24, 2.4, cap(73, 12)), (24, 0, cap(73, 0)),
    ], (10, 0, 0), n=16)
    # Bent tip and asymmetric combustion cone from the lit lighter cel.
    m.turn([
        (22, 0, (1228, 815, 0, 0)), (23, 2.7, (1228, 810, 14, 0)),
        (24.6, 4, (1228, 802, 20, 0)), (28.5, 4.8, (1229, 785, 26, 0)),
        (32, 4.6, (1230, 760, 25, 0), .13), (38, 3.4, (1232, 725, 19, 0), .42),
        (44, 2.1, (1235, 684, 11, 0), .93), (51, .66, (1238, 634, 4, 0), 1.8),
        (56, 0, (1239, 603, 0, 0), 1.3),
    ], (-10, 0, 0), depth=.85, n=16, tex=1)
    return m.finish()


def _dose():
    m = _Model("Doping • syringe", 6, DOSE, DOSE)
    s = _section(1740, 263, -759, 933)
    # The flanges are independent ridges, and the line of liquid is sampled
    # across the entire diameter of the original printed barrel.
    m.turn([
        (-35, 0, s(0, 0)), (-35, 5.7, s(1, 52)), (-34.6, 6.2, s(4, 56)),
        (-33.4, 6.2, s(9, 49)), (-33, 5.9, s(13, 41)), (-32.8, 4.2, s(17, 36)),
        (-31.9, 3.7, s(28, 34)), (-27, 3.7, s(93, 32)),
        (-26.5, 4.6, s(102, 43)), (-19.5, 4.6, s(215, 43)), (-19.5, 0, s(215, 0)),
    ], tex=1)
    m.turn([
        (-20, 0, s(221, 0)),
        (-20, 7, s(221, 62)), (-19.5, 7.5, s(229, 71)),
        (-18.5, 7.5, s(238, 69)), (-18.3, 5.64, s(248, 52)),
        (-18, 5.5, s(255, 50)), (-14, 5.5, s(318, 50)),
        (-4, 5.5, s(530, 50)), (2, 5.5, s(657, 48, -4)),
        (2.9, 5.5, s(679, 48, -4)), (7.8, 5.5, s(762, 48, -6)),
        (8.5, 5.2, s(777, 42, -6)), (9.1, 3.5, s(789, 27, -5)),
        (10, 1.8, s(800, 13, -5)), (11.7, 1.8, s(809, 11, -5)),
        (12, 2.5, s(816, 14, -8)), (12.45, 2.3, s(821, 14, -8)),
        (12.7, 1.7, s(835, 10, -8)), (15, 1.7, s(866, 10, -8)),
        (15.2, 2.1, s(872, 12, -8)), (16.2, 2, s(886, 13, -8)),
        (16.9, 1.25, s(898, 10, -6)), (18, 1.1, s(919, 8, -6)), (18.2, 0, s(920, 0, -6)),
    ])
    steel = _section(1158, 987, -169, 202)
    m.turn([(18, 0, steel(8, 0)), (18, .64, steel(11, 2, -3)),
            (31, .53, steel(214, 2, -2)), (34, .44, steel(246, 2)), (35, 0, steel(255, 0), .32)], n=12)
    return m.finish()


def _hammer():
    m = _Model("Breakthrough • court mallet", 8, HAMMER)
    handle = _section(1230, 737, -91, -322)
    m.turn([
        (-91, 0, handle(0, 0)), (-91, 9, handle(4, 33)), (-90, 10, handle(8, 37)),
        (-87, 10.4, handle(14, 38)), (-84, 10, handle(19, 38)),
        (-70, 9.6, handle(55, 36)), (8, 7.4, handle(132, 31)),
        (14, 7, handle(157, 30)), (14.6, 7.6, handle(166, 31)),
        (18, 7.6, handle(181, 32)), (19, 7, handle(187, 29)),
        (20, 6.9, handle(191, 29)), (35, 7.1, handle(254, 27)),
        (36, 10.3, handle(265, 37)), (38, 11.2, handle(271, 38)),
        (41, 11.2, handle(280, 39)), (43, 12.4, handle(288, 41)),
        (47, 12.4, handle(307, 44)), (47, 0, handle(307, 0)),
    ])
    s = _section(1005, 525, 212, -300)
    # The central drum, rolled shoulders and smaller collars are one continuous section.
    half = [(0, 21, s(205, -82, -3)), (12, 21, s(246, -88)),
            (14, 23.4, s(251, -98)), (15, 24.6, s(257, -102)),
            (23, 24.6, s(282, -101)), (25, 24.1, s(290, -99)),
            (26, 22.5, s(297, -93)), (27, 20.8, s(305, -87)),
            (31, 20.8, s(320, -83)), (32, 21.6, s(325, -85)),
            (35, 21.6, s(335, -86)), (36, 21, s(340, -84)),
            (38, 21, s(343, -84)), (39.5, 23, s(351, -85)),
            (41, 23.8, s(354, -82)), (49, 23.8, s(362, -76)),
            (51.4, 22.5, s(369, -66)), (52, 21.3, s(372, -55)), (52, 0, s(378, 0))]
    m.turn([(-h, r, uv) for h, r, uv in half[:0:-1]]+half,
           (0, 65, 0), axis=X, right=Y, n=32)
    return m.finish()


def _key():
    m = _Model("Goddess • gold key", 7, KEY)
    # The gold key drawing has two complete circles and three broken arcs.
    # Preserve the empty spaces between them, including the centres of the bits.
    pole = Vector((0, -26.2, 0))
    scale = .080
    def arc(radius, width, lo=0, hi=360, count=48):
        rings = []
        closed = hi-lo == 360
        for j in range(count + int(not closed)):
            a = (lo+(hi-lo)*j/count)*tau/360
            out = X*cos(a)+Y*sin(a)
            loop = []
            for k in range(8):
                c, d = cos(tau*k/8), sin(tau*k/8)
                p = pole + scale*(out*(radius+c*width)+Z*(d*width))
                # Follow the painted bevel on the key shaft around each hoop.
                uv = (450+7.5*c, 1020+180*(1+sin(a)))
                loop.append((m.vertex(p), uv))
            rings.append(loop)
        for left, right in zip(rings, rings[1:]+rings[:int(closed)]):
            for k in range(8):
                m.face((left[k-1], right[k-1], right[k], left[k]))
        if not closed:
            m.face(rings[0], smooth=False)
            m.face(rings[-1][::-1], smooth=False)
    arc(130, 12)
    arc(52, 8.6, count=24)
    arc(180, 6.85, 0, 62, 15)
    arc(180, 6.85, 118, 180, 15)
    arc(180, 6.85, 222, 318, 26)
    shaft = lambda y: (450, y, 7.3, 0)
    # Radial points, including the five four-pointed rosettes.
    for degrees in (-90, -45, -135, 30, 150, 0, 180, 62, 118):
        a = degrees*tau/360
        out = X*cos(a)+Y*sin(a)
        side = Y*cos(a)-X*sin(a)
        if degrees in (0, 180, 62, 118):
            m.turn([(9.4, 0, shaft(1170)), (10.45, 1.88, shaft(1160)), (17.45, 0, shaft(1040))],
                   pole, out, side, n=6, depth=.6)
            continue
        m.turn([(9.65, 0, shaft(1030)), (10.4, 1.8, shaft(1080)),
                (12.5, .71, shaft(1190)), (13.1, 1.2, shaft(1230)), (13.56, .71, shaft(1240)),
                (14.35, 1.1, shaft(1260)), (17.3, .64, shaft(1300)),(18.6, 0, shaft(1320))], pole, out, side, n=8)
        centre = pole+out*18.4
        loop = []
        for k in range(8):
            a = k*tau/8
            r = 1.61 if k%2 else 3.44
            loop.append((m.vertex(centre+r*(out*cos(a)+side*sin(a))), (450+17*cos(a), 477+16*sin(a))))
        for sgn in (-1,1):
            tip = (m.vertex(centre+Z*(sgn*1.21)), (451, 475))
            for k in range(8):
                m.face((tip,loop[k-1],loop[k])[::sgn], smooth=False)
    m.turn([
        (-22.65, 0, shaft(1090)), (-22.55, .51, shaft(1100)), (-16.45, .51, shaft(1110)),
        (-15.9, .91, shaft(1118)), (-13.91, .91, shaft(1140)), (-13.4, 3.2, shaft(1150)),
        (-13, 3.2, shaft(1160)), (-12.8, .91, shaft(1210)), (-10.5, .91, shaft(1240)),
        (-10, 2.08, (450, 923, 20, 0)), (-9.5, 2.1, (450, 930, 21, 0)),
        (-9.3, 2.81, (450, 936, 27, 0)), (-7.2, 2.2, (450, 961, 21, 0)),
        (-7, 1.8, (450, 967, 18, 0)), (-6.55, 1.9, (450, 974, 19, 0)),
        (-6.3, 1.82, (450, 982, 17, 0)), (-5.8, 1.57, shaft(998)),
        (37, 1.57, shaft(1506)), (37.9, .85, shaft(1516)),
        (38.4, 1.1, shaft(1518)), (39, 1.01, shaft(1519)), (39.35, 0, shaft(1520)),
    ], n=12)
    m.turn([(3.9, 0, shaft(1000)), (4.3, .66, shaft(1100)),
            (10.5, .66, shaft(1200)), (10.8, 0, shaft(1280))], n=8, origin=pole, axis=-Y)
    for x0, y0, x1, y1 in [(0,27.4,7.25,30.9),(2,24.9,2.8,34),
                           (4.4,24.9,5.55,34),(6.65,24.9,7.65,34),
                           (4.4,24.9,8.4,25.84),(4.4,33.1,8.4,34),
                           (7.5,25.8,8.4,27.82),(7.5,30.67,8.4,33.15)]:
        x0,x1,y0,y1=x0*1.49-.22,x1*1.49+.22,y0-1.05,y1-.31
        w=(x1-x0)*.5
        m.turn([(y0,0,shaft(1010)),(y0,w,shaft(1120)),(y1,w,shaft(1290)),(y1,0,shaft(1330))],
               ((x1+x0)*.5,0,0),n=8,power=.10,depth=1.06/w)
    return m.finish()


def _coin():
    m = _Model("Heaven and Hell • coin", 9, HEADS, TAILS)
    prev = None
    # Use the complete face prints, including their contrasting denominations.
    for h, r, radius in ((-1.17,0,0),(-1.17,13,219),(-1.45,13.6,226),
                         (-1.5,14.6,239),(-1.1,15,244),(1.1,15,244),
                         (1.5,14.6,239),(1.45,13.6,226),(1.17,13,219),(1.17,0,0)):
        ring = []
        for j in range(48):
            x,y = cos(j*tau/48), sin(j*tau/48)
            vi = ring[0][0] if not r and ring else m.vertex((r*x,r*y,h))
            ring.append((vi,(500+radius*x,500-radius*y)))
        if prev:
            for j in range(48):
                face = (prev[j-1],prev[j],ring[j],ring[j-1])
                if h<=1.1:
                    face = [(i,(1000-u,v)) for i,(u,v) in face]
                m.face(face,int(h<=1.1),False)
        prev = ring
    return m.finish()


def _reset():
    # Resetshot cel 34. X is the long axis in the gallery. The grip pivot
    # lives inside the wooden stock. The runtime aligns -X with the aim ray.
    m = _Model("Reset • flintlock", 10, "T_PLAYER_RESETSHOT_A/000034.png")
    def scan(x,y,dx=0,dy=0):
        return 1110+x,270+y,dx,dy
    def metal(t,r=0):
        return scan(124+.804*t,102+.594*t,.594*r,-.804*r)
    m.turn([
        (-137,0,metal(18)),(-137,10,metal(21,31)),(-138,11,metal(23,35)),
        (-138,15,metal(24,41)),(-136,16,metal(26,46)),(-133,15,metal(30,43)),
        (-130,13,metal(39,41)),(-126,12,metal(53,40)),(-124,13,metal(61,43)),
        (-123,14,metal(66,45)),(-121,14,metal(73,46)),(-120,12,metal(80,41)),
        (-118,11,metal(85,37)),(-76,10,metal(214,35)),(-73,12,metal(223,32)),
        (-72,12,metal(226,30)),(-71,0,metal(228))
    ], (0,39,0),axis=X,right=Y,n=32)
    def steel(x,y,w=0):
        return scan(x,y,.61*w,-.79*w)
    m.turn([
        (-81,0,steel(300,235)),(-81,11,steel(301,241,31)),(-77,14,steel(326,252,37)),
        (-74,17,steel(344,264,46)),(-71,18,steel(351,276,68)),(-64,18,steel(369,296,69)),
        (-63,18.7,steel(376,301,57)),(-60,18.7,steel(384,310,57)),(-59,17,steel(390,315,64)),
        (-24,17,steel(438,345,65)),(-22,18,steel(444,350,63)),(-19,18,steel(449,352,63)),
        (-17,16,steel(453,355,55)),(-17,0,steel(455,358)),
    ], (0,36,0),axis=X,right=Y,n=20,power=.44,depth=.7)
    m.turn([
        (-49,0,scan(612,646),16),(-48,13,scan(606,634,26,0),16),
        (-46,17,scan(598,628,43,0),15),(-42,18,scan(593,608,52,0),15),
        (-23,16,scan(579,558,53,0),9),(-12,14,scan(568,528,50,0),5),
        (2,14,scan(540,496,52,0),0),(13,15,scan(505,463,48,0),-7),
        (24,20,scan(495,439,46,0),-14),(35,21,scan(486,409,43,0),-17),
        (45,17,scan(482,385,17,0),-17),(48,8,scan(483,375,12,0),-19),
        (48,0,scan(495,371),-19),
    ],n=24,depth=.75,power=.74)
    # The guard follows the silhouette beneath the square lock.
    dark=scan(401,346,7,-12)
    edge=scan(339,174,4,-7)
    def strut(a,b,r,patch=dark):
        u,v=Vector(a),Vector(b)
        d=(v-u).length
        m.turn([(-.55,0,patch),(-.35,r,patch),(d+.35,r,patch),(d+.55,0,patch)],
               u,axis=v-u,right=Z,n=10,depth=.69)
    rail=[(-28+19*cos(j*tau/24),18-23*sin(j*tau/24),0) for j in range(13)]
    for a,b in zip(rail,rail[1:]):
        strut(a,b,2.6)
    strut((-28,24,0),(-32,11,0),2.3)
    strut((-32,11,0),(-37,9,0),1.9)
    # Lock pin, flared pan, frizzen and curved hammer.
    m.turn([(-15,0,dark),(-15,3,edge),(-14,5,dark),(-12,6,edge),
            (12,6,edge),(14,5,dark),(15,3,edge),(15,0,dark)],(-65,42,0),axis=Z,right=Y,n=16)
    m.turn([(0,0,dark),(0,9,dark),(5,7,dark),(28,5,dark),(32,2,edge),(32,0,dark)],
           (-58,49,0),axis=Y,right=X,n=14,depth=.68)
    m.turn([(0,0,dark),(0,5,dark),(3,10,edge),(4,10,dark),(5,0,dark)],
           (-68,52,0),n=20,depth=.68)
    strut((-31,50,0),(-14,61,0),5)
    strut((-14,61,0),(-18,73,0),4)
    strut((-30,69,0),(-8,72,0),5,edge)
    strut((-17,72,0),(-15,85,0),4)
    strut((-20,84,0),(-11,85,0),4,edge)
    return m.finish()



def build():
    return [_pick(), _bell(), _lighter(), _dose(), _key(), _hammer(), _coin(), _reset()]
