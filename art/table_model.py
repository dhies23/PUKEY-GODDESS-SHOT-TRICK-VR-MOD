"""Blender 5.3: blender -b --factory-startup --python-exit-code 1 -P art/table_model.py
Edit the saved model under its named pivot. To export your changes:
blender -b art/Table.blend --python-exit-code 1 -P art/table_model.py -- --export
The gallery and camera transforms never enter the hand-local meshes.
"""
import hashlib
import json
import math
from pathlib import Path
import shutil
import struct
import sys
from collections import defaultdict

import bpy
from mathutils import Vector

ART = Path(__file__).resolve().parent
GAME = ART.parents[2] / 'GameAssets'
OUT = ART / 'originals'
OUT.mkdir(exist_ok=True)
sys.path.insert(0, str(ART))
import cards_model as cards
import tools_model as tools
import blessing_model as blessing

MODES = ['opaque', 'card', 'glass', 'liquid', 'fire', 'decal', 'plunger', 'shard', 'spill']
TITLES = ['','Shot glass','Printed deck','Ice pick','Bell','Lighter','Syringe','Gold key','Hammer','Coin','Flintlock']
FRONTS = [cards.BACK] + list(cards.FRONTS)
INDEX = defaultdict(list)
if GAME.is_dir():
    for src in (GAME / 'Textures').rglob('*.png'):
        INDEX[src.name].append(src)
SOURCES = {}
OLD = json.loads((ART/'sources.json').read_text('utf-8'))['files'] if (ART/'sources.json').exists() else {}


def collect(name, relative=None):
    base = name.replace('/', '_')
    if base in SOURCES:
        return base
    dest = OUT / base
    if GAME.is_dir():
        if relative:
            src = GAME / relative
        elif '/' in name:
            src = GAME / 'Frames' / 'Player' / name
        else:
            found = INDEX[name]
            assert len(found)==1, (name, found)
            src = found[0]
        if not dest.exists() or dest.read_bytes()!=src.read_bytes():
            shutil.copyfile(src, dest)
        relative = src.relative_to(GAME).as_posix()
    else:
        relative = OLD[base]['path']
    digest = hashlib.sha256(dest.read_bytes()).hexdigest()
    if not GAME.is_dir():
        assert digest == OLD[base]['sha256'], base
    SOURCES[base] = {'path': relative, 'sha256': digest}
    return base


def original(name):
    img = bpy.data.images.load(str(OUT / collect(name)), check_existing=True)
    if not img.packed_file:
        img.pack()
    return img


def paint(mat):
    mode = mat.get('mode','opaque')
    img = original(mat['texture'])
    mat.use_nodes = True
    tree = mat.node_tree
    tree.nodes.clear()
    def node(name, x, y):
        obj = tree.nodes.new('ShaderNode' + name)
        obj.location = x,y
        return obj
    link = tree.links.new
    uv = node('TexCoord', -940, 240)
    tex = node('TexImage', -720, 240)
    tex.image = img
    tex.extension = 'EXTEND'
    link(uv.outputs['UV'], tex.inputs[0])
    out = node('OutputMaterial', 440, 240)
    emission = node('Emission', 20, 240)
    color = tex.outputs['Color']
    if mode not in ('card','fire','glass') and mat['texture'] != cards.BACK:
        geo = node('NewGeometry', -720, -130)
        dot = node('VectorMath', -460, -100)
        dot.operation = 'DOT_PRODUCT'
        dot.inputs[1].default_value = Vector((-.42,-.43,.78)).normalized()
        link(geo.outputs['Normal'], dot.inputs[0])
        band = node('MapRange', -240, -110)
        for i, value in enumerate((.11,.20,.74,1.06),1):
            band.inputs[i].default_value = value
        link(dot.outputs['Value'],band.inputs[0])
        link(band.outputs[0],emission.inputs[1])
    link(color, emission.inputs[0])
    shader = emission.outputs[0]
    if mode=='glass':
        mix = node('MixShader',230,230)
        transparent = node('BsdfTransparent',10,20)
        mix.inputs[0].default_value = .16
        link(transparent.outputs[0],mix.inputs[1])
        link(shader,mix.inputs[2])
        shader = mix.outputs[0]
    link(shader, out.inputs[0])
    tree.nodes.active = tex


def build():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    cards.build()
    cards.fragments()
    cards.spilled_wine()
    tools.build()
    blessing.build()
    bpy.context.view_layer.update()
    for mat in list(bpy.data.materials):
        if 'texture' in mat:
            paint(mat)
    objects = list(bpy.context.scene.objects)
    for k, name in [*enumerate(TITLES[1:],1), (42,"Blessing doll")]:
        group = bpy.data.collections.new(f'{k:02d}  {name}')
        bpy.context.scene.collection.children.link(group)
        pivot = bpy.data.objects.new(name + ' | grip',None)
        group.objects.link(pivot)
        pivot.empty_display_size = .009
        pivot['grip'] = k
        for obj in objects:
            if obj.get('kind')==k or (k==1 and 10<obj.get('kind',0)<42):
                matrix = obj.matrix_world.copy()
                for collection in list(obj.users_collection):
                    collection.objects.unlink(obj)
                group.objects.link(obj)
                obj.parent = pivot
                obj.matrix_world = matrix
    bpy.context.view_layer.update()


def format_mesh():
    pool = [collect(f) for f in FRONTS]
    assert len(set(pool))==19
    groups = defaultdict(bytearray)
    parts = []
    stats = {}
    bpy.context.view_layer.update()
    graph = bpy.context.evaluated_depsgraph_get()
    for obj in sorted(bpy.context.scene.objects, key=lambda ob:ob.name):
        if 'kind' not in obj:
            continue
        kind = obj['kind']
        assert obj.parent and obj.parent.get('grip')==(kind if kind<=10 or kind==42 else 1)
        world = obj.parent.matrix_world.inverted() @ obj.matrix_world
        normals = world.to_3x3().inverted().transposed()
        evaluated = obj.evaluated_get(graph)
        mesh = evaluated.to_mesh()
        mesh.calc_loop_triangles()
        uv = mesh.uv_layers.active.data
        coords = [world @ v.co for v in mesh.vertices]
        assert all(p.length<.19 for p in coords), obj.name
        assert len(mesh.loop_triangles)>0
        for tri in mesh.loop_triangles:
            mat = mesh.materials[tri.material_index]
            mode = MODES.index(mat.get('mode','opaque'))
            base = collect(mat['texture'])
            if base not in pool:
                pool.append(base)
            key = (kind,mode,pool.index(base))
            assert tri.area>1.e-15,(obj.name,tri.index)
            for loop in tri.loops:
                point = coords[mesh.loops[loop].vertex_index]
                n = (normals @ mesh.corner_normals[loop].vector).normalized()
                u,v = uv[loop].uv
                assert -.0001<=u<=1.0001 and -.0001<=v<=1.0001 and n.length>.99, (obj.name,u,v,n)
                groups[key].extend(struct.pack('<8f',point.x,point.z,-point.y,n.x,n.z,-n.y,u,1-v))
        stats[obj.name] = {'kind':kind,'triangles':len(mesh.loop_triangles)}
        evaluated.to_mesh_clear()
    assert {key[0] for key in groups}==set(range(1,43))
    assert {key[1] for key in groups}.issuperset({1,2,3,4,6})
    data = bytearray()
    for key, block in sorted(groups.items()):
        parts.append(struct.pack('<5I', *key,len(data)//32,len(block)//32))
        data.extend(block)
    assert len(data)%96==0 and len(data)//32<=600000 and len(parts)<=256 and len(pool)<=64
    names = b''.join(struct.pack('<112s',n.encode('ascii')) for n in pool)
    assert all(len(n)<112 for n in pool)
    packed = struct.pack('<4sIII',b'PVM2',len(pool),len(parts),len(data)//32)+names+b''.join(parts)+data
    for name,path in json.loads((ART/'label_sources.json').read_text('utf-8-sig')).items():
        collect(name,'Textures/'+path)
    for key in ('T_PLAYER_DOPING_A/000034.png','T_PLAYER_LIGHTER_A/000012.png','T_PLAYER_RESETSHOT_A/000034.png','T_PLAYER_TWOHAND_A/000069.png'):
        collect(key)
    record = {'format':'PVM2','units':'metres','sourceRoot':'GameAssets','files':SOURCES,'models':stats,
              'images':pool,'cardFronts':FRONTS,'triangles':len(data)//96,'sha256':hashlib.sha256(packed).hexdigest()}
    print('TABLE:',len(data)//96,'triangles,',len(parts),'parts,',len(pool),'textures,',len(SOURCES),'originals')
    return packed, record


def gallery():
    # A small studio with a common origin per tool. The prints along the
    # bottom are instances with material overrides and share the deck's UVs.
    scene = bpy.context.scene
    scene.unit_settings.system = 'METRIC'
    scene.unit_settings.length_unit = 'MILLIMETERS'
    camera = bpy.data.cameras.new("Front")
    cam = bpy.data.objects.new("Prints and props", camera)
    scene.collection.objects.link(cam)
    camera.type='ORTHO'
    camera.ortho_scale=.87
    camera.clip_start=.005
    cam.location=(0,-1.25,.202)
    cam.rotation_euler=(Vector((0,0,.012))-cam.location).to_track_quat('-Z','Y').to_euler()
    scene.camera=cam
    scene.world=bpy.data.worlds.new('Studio')
    scene.world.color=(.019,.011,.017)
    scene.view_settings.view_transform='Standard'
    scene.render.engine='CYCLES'
    scene.cycles.samples=5
    scene.cycles.use_denoising=False
    scene.render.resolution_x=1960
    scene.render.resolution_y=1000
    scene.render.resolution_percentage=100
    scene.render.image_settings.file_format='PNG'
    scene.render.filepath="//Blender.png"
    order = [3,4,5,6,8,7,9,1,2,10]
    for obj in list(scene.objects):
        if 'grip' in obj:
            k=obj['grip']
            if k==42:
                obj.location=(.076,0,.051)
                obj.rotation_euler.z=-.16
                continue
            i=order.index(k)
            obj.location=((-388,-326,-251,-197,-106,-16,34,256,336,197)[i]*.001,0,.087)
            obj.rotation_euler=(0,math.radians([9,0,0,11,-6,0,0,0,4,4][i]),
                                math.radians([0,12,-9,1,10,6,13,0,174,-7][i]))
    tray=bpy.data.collections.new('All ten prints | shared deck')
    scene.collection.children.link(tray)
    model=next(obj for obj in scene.objects if obj.get('kind')==2)
    for i,filename in enumerate(cards.FRONTS[:10]):
        obj=bpy.data.objects.new('Print %02d'%(i+1),model.data)
        tray.objects.link(obj)
        obj.location=((i-4.5)*.073,0,-.089)
        obj.rotation_euler.x=-.15
        mat=bpy.data.materials.new(filename.split('_LEVEL')[0])
        mat['texture']=filename
        mat['mode']='card'
        paint(mat)
        slot=obj.material_slots[0]
        slot.link='OBJECT'
        slot.material=mat
    for screen in bpy.data.screens:
        for a in screen.areas:
            if a.type=='VIEW_3D':
                area=a.spaces.active
                area.region_3d.view_perspective='CAMERA'
                area.clip_start=.002
                area.overlay.show_overlays=False
                area.shading.type='MATERIAL'
    bpy.context.view_layer.update()


if __name__=='__main__':
    check = '--check' in sys.argv
    rebuild = '--export' not in sys.argv and not check
    if rebuild:
        build()
        gallery()
    payload, catalog = format_mesh()
    if check:
        assert payload == (ART/'Table.pvm').read_bytes()
        assert catalog == json.loads((ART/'sources.json').read_text('utf-8'))
        for mat in bpy.data.materials:
            if 'texture' in mat:
                img=next(n.image for n in mat.node_tree.nodes if n.type=='TEX_IMAGE')
                assert img.packed_file and img.packed_file.data==(OUT/mat['texture'].replace('/','_')).read_bytes()
        print('PASS packed originals, saved mesh, all material slots, UV and metre scale')
    else:
        (ART/'Table.pvm').write_bytes(payload)
        (ART/'sources.json').write_text(json.dumps(catalog,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
        if rebuild:
            bpy.context.preferences.filepaths.save_version=0
            bpy.ops.wm.save_as_mainfile(filepath=str(ART/'Table.blend'),compress=True)
        bpy.ops.render.render(write_still=True)
