"""Build the hand deck and shot glass in Blender. All paint comes from the game.

Geometry is dimensioned in mm below. Blender stores metres, Z up, front -Y.
The material texture names are resolved by the shared table exporter.
"""
from math import cos, sin, pi, tau

import bpy


FRONTS = ["T_CARD_I_" + name + "_LEVEL1.uasset.png" for name in (
    "00_Check_010", "00_Twohand_020", "01_Cooldown_030", "01_Demonblessing_090",
    "01_Madnessbell_060", "01_Breakthrough_080", "01_Doping_110",
    "01_Heavenhell_050", "01_Pukeykiss_070", "01_Resetshot_100",
)]
FRONTS += [f"T_CARD_I_02_{name}_LEVEL{level}.uasset.png"
    for name in ("Demonliver_500", "Baddrunk_510") for level in range(1, 5)]
BACK = "T_CARD_I_99_Background.uasset.png"
GLASS = "T_GLASS_A_TYPEB_0001.uasset.png"


def _material(name, image, mode):
    mat = bpy.data.materials.new(name)
    mat["texture"] = image
    mat["mode"] = mode
    return mat


class _Mesh:
    def __init__(self):
        self.verts = []
        self.faces = []
        self.attrs = []

    def vertex(self, xyz):
        self.verts.append(tuple(c * .001 for c in xyz))
        return len(self.verts) - 1

    def face(self, indices, material, uvs, smooth=False):
        self.faces.append(indices)
        self.attrs.append((material, uvs, smooth))

    def finish(self, name, kind, materials):
        mesh = bpy.data.meshes.new(name)
        mesh.from_pydata(self.verts, [], self.faces)
        for mat in materials:
            mesh.materials.append(mat)
        layer = mesh.uv_layers.new(name="Game art")
        for face, (mat, uvs, smooth) in zip(mesh.polygons, self.attrs):
            face.material_index = mat
            face.use_smooth = smooth
            for loop, uv in zip(face.loop_indices, uvs):
                layer.data[loop].uv = uv
        mesh.update()
        obj = bpy.data.objects.new(name, mesh)
        obj["kind"] = kind
        bpy.context.collection.objects.link(obj)
        return obj


def _card():
    # Rounded cuts and a small rolled edge keep the stock visible at grazing angles.
    mesh = _Mesh()
    contours = []
    for depth, inset in ((.45, .18), (.37, .035), (.24, 0),
                         (-.24, 0), (-.37, .035), (-.45, .18)):
        ring = []
        for k, (cx, cz) in enumerate(((28.3, 44.3), (-28.3, 44.3),
                                      (-28.3, -44.3), (28.3, -44.3))):
            for step in range(6):
                a = (k + step / 5) * pi / 2
                ring.append(mesh.vertex((cx + (3.2 - inset) * cos(a), -depth,
                                         cz + (3.2 - inset) * sin(a))))
        contours.append(ring)
    # Omit the transparent bleed of the 452 x 800 assets. Reverse the back
    # in UV space so it reads correctly when the wrist turns over.
    for side, ring in enumerate((contours[0], contours[-1][::-1])):
        centre = mesh.vertex((0, .45 if side else -.45, 0))
        def print_uv(i):
            x, _, z = mesh.verts[i]
            return ((226 + (-1 if side else 1) * x * 211 / .03132) / 452,
                    (400 + z * 385 / .04732) / 800)
        for a, b in zip(ring, ring[1:] + ring[:1]):
            tri = (centre, a, b)
            mesh.face(tri, side, [print_uv(i) for i in tri])
    # The narrow red outer border on the printed back also supplies the edge.
    for k, (front, back) in enumerate(zip(contours, contours[1:])):
        for i in range(len(front)):
            j = (i + 1) % len(front)
            def edge_uv(s, t):
                return ((15 + s * 2) / 452, (.05 + .9 * t / len(front)))
            mesh.face((front[i], back[i], back[j], front[j]), 1,
                      [edge_uv(k, i), edge_uv(k+1, i), edge_uv(k+1, i+1), edge_uv(k, i+1)], True)
    return mesh.finish("Trick • printed card", 2, [
        _material("Trick • face", FRONTS[0], "card"),
        _material("Trick • reverse and cut edge", BACK, "opaque"),
    ])


def _turn(name, profile, materials):
    """Revolve a closed section with a single pole at each end.

    Each row gives height, radius, material and a sprite-space UV projection.
    The last two fields apply to the strip from that row to the next one.
    """
    mesh = _Mesh()
    sides = 48
    angles = [tau * i / sides for i in range(sides)]
    rings = []
    for z, r, *_ in profile:
        if r:
            ring = [mesh.vertex((r*sin(a), -r*cos(a), z)) for a in angles]
        else:
            ring = [mesh.vertex((0, 0, z))] * sides
        rings.append(ring)
    for k, (bottom, top) in enumerate(zip(rings, rings[1:])):
        _, r0, mat, project = profile[k]
        r1 = profile[k+1][1]
        for i in range(sides):
            j = (i+1) % sides
            # Each reflection strip has its own UV island, with a seam on
            # the shared edge to avoid interpolating through the wine sprite.
            uv_map = project
            if isinstance(project, tuple):
                uv_map = project[int(abs(sin((i+.5)*tau/sides)) > .7071)]
            corners = [(bottom[i], i, 0), (bottom[j], j, 0), (top[j], j, 1), (top[i], i, 1)]
            if not r0:
                del corners[1]
            if not r1:
                del corners[2]
            uvs = []
            for idx, step, row in corners:
                x, y, _ = mesh.verts[idx]
                u, v = uv_map(angles[step], row, x*1000, y*1000)
                uvs.append((u/1200, 1-v/1200))
            mesh.face([c[0] for c in corners], mat, uvs, True)
    return mesh.finish(name, 1, materials)


def _band(y0, x0, y1, x1):
    # Reproject one band of the animated glass onto two curved half shells.
    # Changing the span with height follows the converging strokes of the sprite.
    def uv(a, row, x, y):
        return (599 + sin(a) * (x1 if row else x0), y1 if row else y0)
    return uv


def _disc(cx, cy, sx, sy):
    return lambda a, row, x, y: (cx + x * sx, cy - y * sy)


def _crystal(level0, level1):
    # Reuse the vertical reflections painted along the original glass's sides.
    # Both sides wrap continuously around the bowl, including its reverse.
    def uv(a, row, x, y):
        level = level1 if row else level0
        s = sin(a)
        edge = (abs(s) - .7071) / .2929
        pixel = 715 - 188 * level
        if s > 0:
            return (704 + 41 * level + (33 - 16 * level) * edge, pixel)
        return (492 - 42 * level - (30 - 15 * level) * edge, pixel)
    return _band(411-46*level0, 135, 411-46*level1, 135), uv


def _glass():
    # A recessed heel and a polished step separate the heavy foot from the
    # bowl. Keep the grip origin, 51 mm rim diameter and 80 mm height fixed.
    trim, wall = 0, 1
    base = _disc(599, 830, 5.4, 1.64)
    floor = _disc(599, 794, 5.1, .48)
    return _turn("Glass • tapered bowl and heavy foot", [
        (-39.35, 0, trim, base),
        (-39.35, 12.9, trim, base),
        (-39.88, 14.4, trim, base),
        (-40, 15.2, trim, _band(881, 47, 876, 82)),
        (-40, 16.2, trim, _band(876, 82, 870, 88)),
        (-39.55, 17.4, trim, _band(870, 88, 862, 94)),
        (-38.7, 18.1, trim, _band(862, 94, 852, 102)),
        (-38.05, 18.29, trim, _band(451, 40, 449, 28)),
        (-37.45, 18.32, trim, _band(852, 102, 846, 107)),
        (-36.9, 18.21, trim, _band(846, 107, 810, 117)),
        (-33.55, 18.45, trim, _band(810, 117, 798, 117)),
        (-32.85, 18.60, trim, _band(798, 117, 790, 109)),
        (-32.40, 18.68, trim, _band(782, 74, 785, 59)),
        (-31.90, 18.70, trim, _band(785, 59, 796, 110)),
        (-31.2, 18.67, trim, _band(795, 117, 784, 111)),
        (-30.6, 18.7, trim, _band(784, 111, 771, 105)),
        (-29.85, 18.74, wall, _crystal(0, .47)),
        (1.25, 21.73, wall, _crystal(.47, 1)),
        (36.5, 25.13, wall, _band(378, 111, 365, 94)),
        (37.08, 25.22, trim, _band(444, 20, 446, 27)),
        (37.55, 25.38, trim, _band(451, 50, 449, 44)),
        (38.07, 25.48, trim, _band(449, 44, 448, 35)),
        (38.56, 25.5, trim, _band(448, 35, 451, 27)),
        (39.08, 25.44, trim, _band(317, 23, 320, 45)),
        (39.46, 25.28, trim, _band(320, 45, 322, 41)),
        (39.76, 25.0, trim, _band(322, 41, 323, 37)),
        (39.94, 24.65, trim, _band(323, 37, 324, 29)),
        (40, 24.31, trim, _band(324, 29, 326, 21)),
        (39.90, 23.92, trim, _band(326, 21, 332, 40)),
        (39.67, 23.6, trim, _band(444, 26, 446, 20)),
        (39.32, 23.38, trim, _band(446, 20, 445, 29)),
        (38.9, 23.30, trim, _band(445, 29, 444, 23)),
        (38.31, 23.24, wall, _band(348, 93, 365, 112)),
        (36.7, 23.08, wall, _band(365, 112, 407, 121)),
        (-29.8, 16.53, trim, _band(770, 73, 781, 92)),
        (-30.3, 16.39, trim, _band(781, 92, 790, 100)),
        (-30.7, 15.91, trim, floor),
        (-30.95, 15.1, trim, floor),
        (-30.95, 0),
    ], [_material("Glass • rim and foot", GLASS, "opaque"),
        _material("Glass • crystal", GLASS, "glass")])


def fragments():
    """The 51 x 80 mm glass split along shared ragged seams, in the grip frame."""
    from random import Random
    rng = Random(6174)
    mat = _material("Glass • fresh fracture", GLASS, "shard")
    # Every third sample is a vertical fracture. Alternate the slopes of the
    # circumferential breaks and share every endpoint between neighbouring shells.
    bands = []
    for i, h in enumerate((-30.6, -8, 15, 40)):
        ring = []
        for j in range(24):
            a = (j + rng.uniform(-.25, .25) + (i%2)*.54)*tau/24
            height = h if i in (0,3) else h+rng.uniform(-8.6,8.6)
            r = 18.7 + (height+30.6)*.0963
            ring.append([(rr*cos(a),rr*sin(a),height) for rr in (r,r-2.17)])
        bands.append(ring)
    # Sides use the painted reflections. Newly exposed facets use the lip glint.
    def panel(v, edge=False):
        for tri in ((0,1,2),(0,2,3)) if len(v)==4 else ((0,1,2),):
            face = [v[k] for k in tri]
            uv = []
            for vi in face:
                x,y,z = (c*1000 for c in m.verts[vi])
                u,vv = (599+x*1.1,448+y*.06) if edge else (599+x*4.1,411-(z+31)*.62)
                uv.append((u/1200, 1-vv/1200))
            m.face(face,0,uv)
    def shard(i):
        ob = m.finish("Glass • fragment %02d" % (i+1), 11+i, [mat])
        ob.hide_render = True
        ob.hide_set(True)
        # Every mesh encloses a volume, including the thin upper rim.
        import bmesh
        bm = bmesh.new()
        bm.from_mesh(ob.data)
        assert all(e.is_manifold and e.is_contiguous for e in bm.edges), ob.name
        assert bm.calc_volume(signed=True)>1.e-9, ob.name
        bm.free()
    for i in range(3):
        for j in range(8):
            m = _Mesh()
            a,b = [[tuple(m.vertex(v) for v in ring[k%24]) for k in range(j*3,j*3+4)]
                   for ring in bands[i:i+2]]
            for k in range(3):
                l,r = a[k:k+2]
                s,t = b[k:k+2]
                panel((l[0],r[0],t[0],s[0]))
                panel((r[1],l[1],s[1],t[1]))
                panel((l[1],r[1],r[0],l[0]),True)
                panel((s[0],t[0],t[1],s[1]),True)
            panel((a[0][0],b[0][0],b[0][1],a[0][1]),True)
            panel((a[-1][1],b[-1][1],b[-1][0],a[-1][0]),True)
            shard(8*i+j)
    for j in range(4):
        m = _Mesh()
        a,b = [[m.vertex((x*scale,y*scale,h))
                for k in range(j*6,j*6+7) for x,y,_ in [bands[0][k%24][0]]]
               for scale,h in ((.88,-40),(1,-30.6))]
        low,high = m.vertex((0,0,-40)),m.vertex((0,0,-30.6))
        for k in range(6):
            panel((a[k],a[k+1],b[k+1],b[k]))
            panel((a[k+1],a[k],low),True)
            panel((b[k],b[k+1],high),True)
        panel((low,a[0],b[0],high),True)
        panel((a[-1],low,high,b[-1]),True)
        shard(24+j)


def spilled_wine():
    """A bead, a spreading volume and the open splash crown. All dimensions in mm."""
    wine = _material("Wine • burst and wet edge", GLASS, "spill")
    def sculpt(kind, name, rows, deform):
        m = _Mesh()
        n = 72 if kind==41 else 36 if kind==40 else 12
        prev = None
        for row,(r,h,v) in enumerate(rows):
            ring = []
            for j in range(n):
                a = tau*j/n
                radius,z = deform(row,a,r,h)
                if kind==41 and row==len(rows)-1:
                    idx = start[j][0]
                else:
                    idx = ring[0][0] if not r and ring else m.vertex((radius*sin(a),-radius*cos(a),z))
                ring.append((idx,((599+74*sin(a)*min(r/6,1))/1200,1-v/1200)))
            if prev:
                for j in range(n):
                    face = dict((prev[j-1],prev[j],ring[j],ring[j-1]))
                    # Triangulate the uneven crown explicitly for flat normals.
                    corners = list(face)
                    for k in range(1,len(corners)-1):
                        ids = [corners[0],corners[k],corners[k+1]]
                        m.face(ids,0,[face[i] for i in ids])
            if row==0: start=ring
            prev = ring
        ob = m.finish("Wine • "+name, kind, [wine])
        ob.hide_render=True
        ob.hide_set(True)
        import bmesh
        bm=bmesh.new()
        bm.from_mesh(ob.data)
        assert all(e.is_manifold and e.is_contiguous for e in bm.edges), name
        assert bm.calc_volume(signed=True)>0, name
        bm.free()
    sculpt(39,"droplet",[(0,-6,460),(2,-3.8,462),(3.9,.5,467),(4,1.5,477),
                            (3,3.5,485),(1.25,4.6,478),(0,4.8,479)],lambda i,a,r,z:(r,z))
    def pool(row,a,r,z):
        return r*(1+.085*sin(3*a)+.10*sin(5*a-1)+.04*cos(9*a)),z
    sculpt(40,"spreading pool",[(0,0,460),(15.7,0,461),(18.3,.16,465),(19.7,.72,464),
        (20,.94,475),(19.6,1,480),(18,.99,465),(12,.99,461),(0,.99,460)],pool)
    def splash(row,a,r,z):
        crest = (.5+.5*cos(9*a))**2*(.62+.38*sin(4*a+1))
        bend = .82+.18*cos(3*a-.7)
        return r*bend+crest*z*.51, z*(.46+crest*1.28)
    # Traverse up the outside and back down the inside, sharing the root seam.
    sculpt(41,"splash crown",[(14,0,462),(19,.6,463),(22,8,466),(29,19,470),
        (32,23,476),(31,23.6,480),(27,19,476),(19,8,463),(14,0,462)],splash)


def _wine():
    # Preserve the shader's 16 mm + 0.096 * height radius at the outer edge.
    # The raised wetting line curves down to a flat centre. The painted top
    # ellipse is just 16 pixels high. Use the bowl's larger reflection for
    # the centre and wrap the ellipse's white glints round its curved edge.
    surface = _disc(588, 550, 4.66, 2.95)
    edge = _band(481, 138, 471, 131)
    return _turn("Glass • wine and meniscus", [
        (-30, 0, 0, _disc(599, 758, 2.1, .3)),
        (-30, 16, 0, _band(756, 46, 724, 88)),
        (-25, 16.48, 0, _band(724, 88, 627, 110)),
        (-6, 18.304, 0, _band(627, 110, 530, 129)),
        (14, 20.224, 0, _band(530, 129, 486, 136)),
        (27.7, 21.5392, 0, _band(486, 136, 479, 139)),
        (28.65, 21.6304, 0, _band(479, 139, 474, 137)),
        (29, 21.664, 0, _band(474, 137, 469, 119)),
        (28.94, 21.44, 0, _band(469, 119, 473, 112)),
        (28.68, 21.15, 0, edge),
        (28.35, 20.65, 0, _band(482, 130, 474, 137)),
        (28.24, 19.9, 0, _band(482, 133, 488, 124)),
        (28.2, 18.8, 0, surface),
        (28.2, 0),
    ], [_material("Wine • body and surface", GLASS, "liquid")])


def build():
    return [_card(), _glass(), _wine()]
