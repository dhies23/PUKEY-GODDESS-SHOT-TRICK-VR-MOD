"""Preview the same mesh, pose weights and two-tone palette used in VR."""
import sys
from math import pi, cos, sin

import bpy
from mathutils import Vector as V, Matrix


def color(s):
    def linear(n):
        x = n/255
        return x/12.92 if x <= .04045 else ((x+.055)/1.055)**2.4
    return (*map(linear, bytes.fromhex(s)),1)


def shader(name, lit, shadow=None, hull=False, paint=False):
    mat = bpy.data.materials.new(name)
    mat.diffuse_color = color(lit)
    mat.use_nodes = True
    nodes, links = mat.node_tree.nodes, mat.node_tree.links
    nodes.clear()
    def add(kind, x, y):
        nd = nodes.new("ShaderNode"+kind)
        nd.location = x, y
        return nd
    out = add("OutputMaterial", 740, 0)
    emit = add("Emission", 280, 0)
    emit.inputs[0].default_value = color(lit)
    geo = add("NewGeometry", -640, 0)
    if shadow:
        dot = add("VectorMath", -430, 0)
        dot.operation = 'DOT_PRODUCT'
        dot.inputs[1].default_value = V((-.49, .79, .19)).normalized()
        links.new(geo.outputs['Normal'], dot.inputs[0])
        edge = add("MapRange", -200, 0)
        edge.inputs['From Min'].default_value = .051
        edge.inputs['From Max'].default_value = .085
        light = dot.outputs['Value']
        if paint:
            attr = add("Attribute", -840, -280)
            attr.attribute_name = "Cel paint"
            pigment = add("Math",-420,-200)
            pigment.operation = 'MULTIPLY_ADD'
            links.new(attr.outputs['Fac'],pigment.inputs[0])
            pigment.inputs[1].default_value = 1.86
            links.new(light,pigment.inputs[2])
            light = pigment.outputs[0]
        links.new(light, edge.inputs[0])
        mix = add("MixRGB", 40, 0)
        mix.inputs[1].default_value = color(shadow)
        mix.inputs[2].default_value = color(lit)
        links.new(edge.outputs[0],mix.inputs[0])
        links.new(mix.outputs[0],emit.inputs[0])
    if hull:
        trans = add("BsdfTransparent", 280, 180)
        mix = add("MixShader", 510, 40)
        links.new(geo.outputs['Backfacing'], mix.inputs[0])
        links.new(trans.outputs[0], mix.inputs[1])
        links.new(emit.outputs[0], mix.inputs[2])
        links.new(mix.outputs[0], out.inputs[0])
    else:
        links.new(emit.outputs[0], out.inputs[0])
    return mat


def background(scene):
    group = bpy.data.collections.new("Backdrop")
    scene.collection.children.link(group)
    def plaque(name, points, material, z):
        data = bpy.data.meshes.new(name)
        data.from_pydata([(x,y,z) for x,y in points], [], [tuple(range(len(points)))])
        data.materials.append(material)
        group.objects.link(bpy.data.objects.new(name, data))
    ink = shader("Wine | Base", '48152e')
    silk = shader("Wine | Twill", '571c35')
    foil = shader("Antique foil", 'deac78')
    shade = shader("Wine | Inlay", '37142c')
    plaque("Bordeaux", [(-300,-210),(300,-210),(300,210),(-300,210)],ink,-221)
    for i in range(-10,11):
        x = 42*i
        plaque("Satin", [(x-56,-200),(x-37,-200),(x+75,200),(x+56,200)],silk,-220)
    for k in (-1,1):
        for d in (-1,1):
            def card(points, style, z):
                plaque("Arch", [(k*x,d*y) for x,y in points],style,z)
            card([(171,100),(171,122),(137,145),(227,145),(227,0),(209,0),(209,67)],shade,-212)
            card([(200,0),(201,0),(201,70),(169,101),(169,126),(0,126),(0,125),
                  (168,125),(168,100),(200,69)],foil,-211)
            card([(197,0),(197.37,0),(197.37,69),(166,100),(166,123),(0,123),
                  (0,122.63),(165.63,122.63),(165.63,99.7),(197,68.65)],foil,-210)
            card([(188,98),(190,106),(196,109),(190,112),(188,120),(186,112),
                  (180,109),(186,106)],foil,-209)


def render(models, root, palette, rest, finger, thumb, skin):
    scene = bpy.context.scene
    scene.render.engine = 'CYCLES'
    scene.cycles.device = 'CPU'
    scene.cycles.samples = 4 if '--draft' in sys.argv else 16
    scene.cycles.max_bounces = 0
    scene.cycles.transparent_max_bounces = 17
    scene.cycles.use_denoising = False
    scene.render.resolution_x = 1600
    scene.render.resolution_y = 1000
    scene.render.resolution_percentage = 64 if '--draft' in sys.argv else 100
    scene.render.image_settings.file_format='PNG'
    scene.view_settings.view_transform = 'Standard'
    scene.unit_settings.system = 'METRIC'
    scene.unit_settings.scale_length = .001
    scene.render.filepath = str(root/'Gloves.png')
    camdata = bpy.data.cameras.new('Fitting table')
    camdata.type = 'ORTHO'
    camdata.ortho_scale = 430.
    camdata.clip_end = 2200
    cam = bpy.data.objects.new('Fitting table', camdata)
    scene.collection.objects.link(cam)
    cam.location = (0,0,700)
    scene.camera = cam
    mats = [shader(*swatch, paint=i==0) for i,swatch in enumerate(palette)]
    outline = shader("Ink | Silhouette", palette[1][1], hull=True)
    source = bpy.data.collections.new('Pattern / Rest pose / mm')
    scene.collection.children.link(source)
    for ob in models:
        scene.collection.objects.unlink(ob)
        source.objects.link(ob)
        ob.data.materials.append(mats[ob['fabric']])
    source.hide_render = source.hide_viewport = True

    def pose(name, mirror, position, orientation, curls, splay):
        group = bpy.data.collections.new(name)
        scene.collection.children.link(group)
        joints = [list(thumb(curls[0], splay, min(curls[1:3])))] + [list(finger(i,curls[i+1],splay)) for i in range(4)]
        def move(p):
            d,t,w = skin(p)
            if not w:
                return p
            f = t*(len(rest[d])-1)
            j = min(int(f),len(rest[d])-2)
            def node(k):
                old, a,b,c = rest[d][k]
                new, x,y,z = joints[d][k]
                r = p-old
                return new+x*r.dot(a)+y*r.dot(b)+z*r.dot(c)
            return p.lerp(node(j).lerp(node(j+1),f-j),w)
        matrix = Matrix(((0,-.985,0),(0,0,-1),(.81*mirror,0,0)))
        for ang, axis in zip(orientation, 'YXZ'):
            matrix = Matrix.Rotation(ang*pi/180,3,axis) @ matrix
        for ob in models:
            data = ob.data.copy()
            for v in data.vertices:
                v.co = matrix@(move(v.co)+V((0,32,0))) + V(position)
            if mirror == -1:
                data.flip_normals()
            data.update()
            target = bpy.data.objects.new(name+' / '+ob.name, data)
            group.objects.link(target)
            if ob['fabric'] == 1:
                continue
            hull = data.copy()
            size = 1.36
            for v,n in zip(hull.vertices, data.vertices):
                v.co += n.normal*size
            hull.update()
            hull.materials[0] = outline
            group.objects.link(bpy.data.objects.new('Ink / '+ob.name, hull))
    pose("L / Waiting", -1, (-78,-32,0), (-5,-9,-16), (.11,.12,.14,.18,.24),.63)
    pose("R / Selecting", 1, (84,-32,0), (20,-13,19), (.05,.02,.71,.82,.85),.68)
    background(scene)
    for screen in bpy.data.screens:
        for area in screen.areas:
            if area.type == 'VIEW_3D':
                area.spaces.active.region_3d.view_perspective = 'CAMERA'
                area.spaces.active.clip_end = 2500.
                area.spaces.active.overlay.show_overlays = False
                area.spaces.active.shading.color_type = 'MATERIAL'
    scene["Art reference"] = "T_PLAYER_TWOHAND_A/000069, T_PLAYER_HAMMER_A/000012"
    scene["Tracking"] = "Controller space in mm. Clip at wrist. No arm or sleeve."
    bpy.context.preferences.filepaths.save_version = 0
    bpy.ops.wm.save_as_mainfile(filepath=str(root/'Tailcoat.blend'), compress=True)
    bpy.ops.render.render(write_still=True)
