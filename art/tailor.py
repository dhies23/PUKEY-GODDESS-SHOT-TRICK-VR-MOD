"""Blender authoring + static mesh export for the tracked white glove.

Run blender -b --factory-startup --python-exit-code 1 -P tailor.py.
Authoring dimensions are mm. The exported rest positions are metres, prior
to the presenter's side mirror, fit correction and room transform.
"""
from math import cos, exp, pi, sin, sqrt, tau
from pathlib import Path
import sys

import bmesh
import bpy
from mathutils import Vector as V
from mathutils.bvhtree import BVHTree


ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT))
def swatch(source, x, y):
    # Original player movie pixels, with a top-left source origin. Read the
    # stored byte values directly from Blender's normalized PNG buffer.
    path = ROOT / 'originals' / ('T_PLAYER_' + source + '.png')
    image = bpy.data.images.load(str(path), check_existing=True)
    w, h = image.size
    assert (w,h) == (2560,1440)
    offset = 4 * ((h-1-y)*w+x)
    def channel(v):
        return round(255*v)
    return bytes(channel(v) for v in image.pixels[offset:offset+3]).hex()


FRAME = 'TWOHAND_A_000069'
white = swatch(FRAME, 1952, 1054)
crease = swatch(FRAME, 1895, 792)
ink = swatch('DOPING_A_000034', 1356, 338)
PALETTE = (("Glove | Twohand", white, crease), ("Brush ink", ink, ink))
print("Game cel palette", PALETTE, flush=True)
FINGERS = (
    (-3.0, -31.0, 80., 10.4),
    (-23.5, -34., 87., 10.6),
    (-43.5, -30., 80., 10.0),
    (-62.5, -24., 65., 9.2),
)
X, Y, Z = V((1, 0, 0)), V((0, 1, 0)), V((0, 0, 1))


def ramp(x):
    x = max(0., min(1., x))
    return x*x*(3-2*x)


def rgb(hex_triplet):
    return [c/255 for c in bytes.fromhex(hex_triplet)]


def mesh(name, vertices, faces, mat=0):
    data = bpy.data.meshes.new(name)
    data.from_pydata(vertices, [], faces)
    data.update()
    ob = bpy.data.objects.new(name, data)
    bpy.context.collection.objects.link(ob)
    ob['fabric'] = mat
    for p in data.polygons:
        p.use_smooth = True
    return ob


class Loft:
    def __init__(self, steps=24):
        self.verts = []
        self.faces = []
        self.n = steps

    def tube(self, rows):
        n = self.n
        start = len(self.verts)
        for i, row in enumerate(rows):
            a = len(self.verts)
            for j in range(n):
                self.verts.append(row(tau*j/n))
                if i:
                    b, c = a+j, a+(j+1)%n
                    self.faces.append((b-n, c-n, c, b))
        self.faces.extend([tuple(range(start+n-1, start-1, -1)), tuple(range(a, a+n))])

    def build(self, name, mat=0):
        ob = mesh(name, self.verts, self.faces, mat)
        bm = bmesh.new()
        bm.from_mesh(ob.data)
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
        bm.to_mesh(ob.data)
        bm.free()
        return ob


def ring(center, u, v):
    return lambda a: center + u*cos(a) + v*sin(a)


def thumb(curl=0., spread=0., folded=0.):
    # The motion anchors match the VR thumb opposition path.
    o = V((-1., -14., 37.))
    for i in range(11):
        t = i/10
        a = .58+.32*spread*(1-curl)-.51*t
        b = .80+.29*spread*(1-curl)-.84*t-1.12*curl*t
        b += .30*spread*max(0.,1.-curl/.44)
        oppose = min(1., 1.25*curl)*min(1., 1.15*folded)
        a += oppose*(.48+.08*t)
        b += oppose*(-.24+.44*t)
        u = V((cos(a), 0., -sin(a)))
        f = V((-sin(a)*cos(b), sin(b), -cos(a)*cos(b)))
        if i:
            o = o+9*f
        yield o, u, u.cross(f), f


def finger(j, curl=0., spread=0.):
    by, bz, length, _ = FINGERS[j]
    o = V((4., by, bz))
    a = -j*(.006+.109*spread)*(1-.87*curl)
    u = V((0., cos(a), sin(a)))
    z = V((0., sin(a), -cos(a)))
    for i in range(13):
        t = (i-.5)/12
        b = curl*(1.12+1.47/(1+exp(-27*(t-.445)))+.88/(1+exp(-27*(t-.747)))) if i else 0.
        f = z*cos(b)-X*sin(b)
        if i:
            o = o+f*(length/12)
        yield o, X*cos(b)+z*sin(b), u, f


REST = [list(thumb())] + [list(finger(j)) for j in range(4)]


def skin(p):
    if p.z >= 39:
        return -1, 0., 0.
    # The thumb web and first phalanx turn gradually out of the palm.
    if p.x < -4 and p.y > -17 and p.z > -56:
        q = min(range(11), key=lambda j: (REST[0][j][0]-p).length_squared)
        c, _, _, f = REST[0][q]
        t = min(1., max(0., q*.1 + (p-c).dot(f)/90))
        distance = min((p-a[0]).length for a in REST[0])
        weight = ramp((t-.13)/.48)*ramp((18.5-distance)/7.5)*ramp((-4-p.x)/6)
        if weight > .015:
            return 0, t, weight
    if p.z > -12:
        return -1, 0., 0.
    d = min(range(1, 5), key=lambda j: abs((p-REST[j][0][0]).dot(REST[j][0][2])))
    c, _, _, f = REST[d][0]
    length = FINGERS[d-1][2]
    dist = (p-c).dot(f)
    # Pin the web where two fingers share a vertex; release it just past the gap.
    overlap = min(abs((p-a[0][0]).dot(a[0][2])) for i,a in enumerate(REST[1:],1) if i!=d)
    web = max(ramp((overlap-9.8)/5.2),ramp((dist-11.)/12.))
    return d, min(1., max(0., dist/length)), ramp((dist+5.)/17.)*web


def palm(z, cx, cy, rx, ry, pinch):
    def cross_section(a):
        c, s = cos(a), sin(a)
        # Flat planes across the back. Round the two lobes either side
        # of the palm crease and keep the edge below the thumb narrow.
        lift = ramp((z+31)/32)*ramp((47-z)/17)
        pad = lift*(3.0*exp(-((s-.52)/.36)**2)+2.0*exp(-((s+.68)/.32)**2))
        x = cx+rx*c*(1+.21*s*s) - max(-c,0.)*(pad-.85*lift)
        y = cy+ry*s+.52*lift*cos(3*a)
        return V((x,y,z+pinch*(2.5*s-.9*cos(3*a))))
    return cross_section


def glove():
    form = Loft(32)
    form.tube([palm(*row) for row in [
        (-42, 3, -28, 4.5, 18, .7), (-38, 3, -29, 9.8, 31, .72),
        (-34, 2.8, -31, 12.2, 36, .84), (-29, 2.7, -32, 13.8, 39.2, .72),
        (-20, 2, -32.7, 15.1, 40.8, .55), (-7, 1, -33, 16.1, 41.2, .32),
        (4, .5, -32, 17.6, 40.1, .2), (15, 1, -32.5, 18.3, 38.9, .46),
        (26, 2, -32, 18.8, 35.8, 1.02), (33.5, 2, -32, 18, 32.5, 1.23),
        (36.5, 2, -32, 17.7, 31.6, 1.22), (38, 2, -32, 18.7, 32.2, 1.19),
        (40.1, 2, -32, 18.9, 32.5, 1.04), (42, 2, -32, 18.2, 31.7, .98),
        (44.8, 2, -32, 17.9, 30.7, .79), (46.6, 2, -32, 17.1, 30.0, .65),
        (47.4, 2, -32, 15.8, 28.6, .53), (47.8, 2, -32, 13.2, 25.4, .34),
        (48.1, 2, -32, 9, 18, .24), (48.3, 2, -32, 2, 4, .06),
    ]])
    for j, (by, bz, length, radius) in enumerate(FINGERS):
        o, u, v, f = REST[j+1][0]
        # Soft cloth drapes and catches on the two bending joints.
        rows = []
        for t, k in [
            (-.23,.57),(-.13,.89),(-.06,1.02),(.016,1.04),(.13,1.01),(.28,.965),
            (.387,.963),(.409,1.012),(.438,1.005),(.458,.914),(.485,.964),
            (.54,.932),(.648,.914),(.695,.90),(.728,.92),(.752,.842),
            (.785,.889),(.84,.905),(.926,.871),(.984,.83),(1.,.793),
        ]:
            r = radius*k
            c = o + f*(t*length)
            # The film uses broad, mildly faceted finger pads with a
            # short taper and a crease in the silhouette at each joint.
            def pad(a,c=c,r=r,t=t,u=u,v=v):
                dx,dy = cos(a),sin(a)
                return c + u*(dx*r*(1+.115*dy*dy)) + v*(dy*r*.935*(1+.18*dx*dx))
            rows.append(pad)
        for i in range(1, 8):
            a = i*1.56/7
            r = .793*radius
            rows.append(ring(o+f*(length+r*sin(a)), u*(r*cos(a)), v*(r*.93*cos(a))))
        form.tube(rows)
    rows = []
    for (c, u, v, f), r in zip(REST[0], [11, 14.5, 16., 16.55, 15.7, 14.9, 13.5, 12.35, 11.85, 11.7, 10.5]):
        rows.append(ring(c, u*r, v*(r*.95)))
    for i in range(1, 8):
        a = i*1.56/7
        rows.append(ring(c+f*(r*sin(a)), u*(r*cos(a)), v*(r*.95*cos(a))))
    form.tube(rows)
    ob = form.build("01 | Player hand")
    bpy.context.view_layer.objects.active = ob
    ob.select_set(True)
    ob.data.remesh_voxel_size = .54
    ob.data.remesh_voxel_adaptivity = 0.
    bpy.ops.object.voxel_remesh()
    sm = ob.modifiers.new('Blend webs', 'SMOOTH')
    sm.factor, sm.iterations = .65, 4
    bpy.ops.object.modifier_apply(modifier=sm.name)
    ob.data.calc_loop_triangles()
    dm = ob.modifiers.new('Game topology', 'DECIMATE')
    dm.ratio = min(1., 10500/len(ob.data.loop_triangles))
    bpy.ops.object.modifier_apply(modifier=dm.name)
    for p in ob.data.polygons:
        p.use_smooth = True
    ob.data.update()
    return ob


def folds(ob):
    # Tapering strokes projected onto the finished topology stay on the fabric.
    tree = BVHTree.FromPolygons([v.co for v in ob.data.vertices], [p.vertices[:] for p in ob.data.polygons])
    verts, faces = [], []
    def mark(p0, p1, p2, width, side=-1, count=14):
        start = len(verts)
        a, b, c = [V(p) for p in (p0, p1, p2)]
        for i in range(count+1):
            t = i/count
            uv = a*(1-t)**2 + b*2*(1-t)*t + c*t*t
            d = ((b-a)*(1-t)+(c-b)*t).normalized()
            w = V((-d.y, d.x))*width*(.25+.75*sin(t*pi)**.52)*.5
            for u, v in [uv-w, uv+w]:
                p, n, _, _ = tree.ray_cast(V((60.*side, u, v)), X*(-side))
                if p is None or (i and (p-verts[-2]).length>4.6):
                    del verts[start:]
                    return
                verts.append(p+n*.19)
        for i in range(count):
            j = start+i*2
            face = (j, j+2, j+3, j+1)
            faces.append(face if side == 1 else tuple(reversed(face)))
    for j, (y, z, length, radius) in enumerate(FINGERS):
        for t, width in [(.447, 1.73), (.752, 1.5)]:
            b = z-length*t
            m = y-j*.006*length*t
            r = radius*(.745 if t < .5 else .6)
            mark((m-r,b-.85),(m-1,b+4.65),(m+r,b-.89-j*.26),width)
            mark((m-r*.93,b-1.2),(m-2,b+3.2),(m+3,b+.71),1.41,1,10)
            if t < .5:
                mark((m-r,b+1.55),(m-r*.45,b+4.4),(m+1,b+2.63),.91,-1,7)
        mark((y-radius*.8,z+1.),(y,z-3.1),(y+radius*(.8 if j else .34),z+1.8),1.42)
    # The drawing has a fork at the base of the thumb and a short,
    # broken diagonal over the heel of the little finger.
    mark((-61,-18),(-53,-19),(-33,4),1.48,-1,23)
    mark((-31,10),(-20,-10),(-4,-13.5),1.93,-1,24)
    mark((-5,-13.15),(1,-14.6),(6,-15.1),1.41,-1,18)
    mark((-39,28),(-35,20),(-32,14),1.37)
    mark((-21,-22),(-11,-22),(-2,-20),1.41)
    mark((-5,-14),(5,-17),(12,-10),1.06)
    mark((5.7,-23),(13,-19),(21,-21),1.42)
    mark((8,-24),(13,-21),(16,-22),.89)
    mark((7,-24),(14,-21),(20,-23),1.43,1)
    mark((1,1.5),(8,-1),(17,1),1.56,1)
    mark((3,-2),(11,-4),(17,.6),1.14,1)
    mark((4,-36),(-4,-32),(-7,-26),1.72,1)
    mark((-28,-35),(-22,-32),(-19,-28),1.4,1)
    mark((-52,-30),(-46,-29),(-44,-24),1.23,1)
    mark((4,25),(-1,16),(-14,13),1.61,1)
    mark((-1,18),(-3,12),(-14,13),1.12,1)
    mark((-1,11),(-12,-1),(-11,-10),1.42,1)
    mark((-11,3),(-18,-9),(-17,-13),1.06,1)
    mark((-57,32),(-37,42),(-13,34),1.6,-1,30)
    mark((-48,34),(-40,38),(-32,37),.97)
    mark((-60,30),(-40,40),(-22,34),1.61,1,24)
    mark((-21,35),(-10,37),(-4,30),1.22,1)
    return mesh("02 | Ink contour folds", verts, faces, 1)


def save_mesh(objects):
    def f(value):
        return ("%.7f" % value) + "f"
    count = 0
    with (ROOT/'tailored_mesh.inc').open('w', encoding='ascii', newline='\n') as stream:
        stream.write("// Blender rest mesh. Regenerate with art/tailor.py. Do not edit.\n")
        for name, idx in [('tailorColors',1), ('tailorShadows',2)]:
            stream.write('static const float '+name+'[][3] = {\n')
            for swatch in PALETTE:
                stream.write('    {'+','.join(f(v) for v in rgb(swatch[idx]))+'},\n')
            stream.write('};\n')
        stream.write('static const TailorVertex tailorMesh[] = {\n')
        for ob in objects:
            data = ob.data
            data.calc_loop_triangles()
            m = ob["fabric"]
            stream.write('// '+ob.name+'\n')
            points=[]
            field=data.attributes.get("Cel paint")
            for v in data.vertices:
                p = v.co
                d,t,w = skin(p)
                bias = field.data[v.index].value if field else 0.
                assert p.z < 50. and m in (0,1)
                assert abs(v.normal.length-1)<.002, (ob.name, v.index, v.normal)
                points.append('    {'+','.join(f(q) for q in (*(.001*p),*v.normal))
                              +f',{m},{d},'+f(t)+','+f(w)+','+f(bias)+'},\n')
            for tri in data.loop_triangles:
                for index in tri.vertices:
                    stream.write(points[index])
                count += 1
            print(f"{ob.name}: {len(data.loop_triangles)}")
        stream.write('};\n')
    tip = min((v.co for v in objects[0].data.vertices if skin(v.co)[0]==1), key=lambda p:p.z)
    print(f"Total: {count} triangles. Index tip: {tip} mm", flush=True)
    assert abs(tip.z+119) < 1.5
    assert 4000 <= count <= 14000


if __name__ == '__main__':
    bpy.ops.wm.read_factory_settings(use_empty=True)
    body = glove()
    from hand_paint import bake
    bake(body, ROOT, REST, FINGERS, skin)
    models = [body, folds(body)]
    save_mesh(models)
    if '--mesh-only' not in sys.argv:
        from studio import render
        render(models, ROOT, PALETTE, REST, finger, thumb, skin)
