"""Render the meshes using transforms from an actual cooked animation replay."""
from pathlib import Path
import sys
import numpy as np

work = Path('Fam3D/work/preview')
debug = '--pat-debug' in sys.argv
salute = '--salute' in sys.argv
if salute:
    work = Path('Fam3D/work/salute')
if debug:
    work = Path('Fam3D/work/pat_debug/preview')


def prepare():
    if debug:
        import build_solid
        build_solid.out = work.parent
    from soft_model import atlas_soft, face, torso, arms, garment, shell, geometry, rot
    from test_steps import Footwork, slots
    work.mkdir(exist_ok=True)
    atlas_soft().save(work / 'surface.png')
    sim = Footwork()
    def hold(frames, side='', distance=60, height=180):
        for _ in range(frames):
            sim.tick(1/60, 0, look=None, distance=distance, height=height, touch=side)
        return {key: sim.vars[field] for key, field in slots.items()}

    def snapshot(idx, pose, stage, yaw, zoom, center):
        assert int(pose['last']) == stage, (idx, pose['last'], stage)
        pieces = []
        def piece(g, pivot, at, angles=(0,0,0), scale=(1,1,1)):
            v, _, uv, faces, split, _ = g
            roll, pitch, heading = angles
            pos = (v - pivot)[:,[0,2,1]] * [33.2,-33.2,33.2] * scale
            pos = pos @ rot(-roll,-pitch,heading).T + at
            pos[:,2] -= 2  # level root Z = -1 cm, outer scale 0.5
            pos = (pos * [.005,-.005,.005]) @ rot(0,0,yaw).T
            pieces.append((pos,uv,faces[:,::-1],split))

        piece(face(stage, False), [0,10.35,-.1], pose['origin'], pose['hr'])
        piece(face(stage, True), [0,10.35,-.1], pose['eloc'], pose['hr'])
        for g in (torso(), arms(sim.hands)):
            piece(g, [0,8.36,-.41], pose['chestLoc'], pose['chestRot'], pose['chestScale'])
        if idx == 0 or salute:
            piece(shell('BarRoom', *garment()[1]), [0,6.18,0], pose['bloc'],
                  scale=np.array(pose['bscale'])[[0,2,1]] / [2.22,2.22,4.312])
            for leg in ('LegL000','LegR000'):
                piece(geometry(leg), [0,0,0], [0,0,10.424])
            piece(geometry('Tail000'), [0,7.08,.61], pose['tloc'], pose['tr'])
        eye = pieces[1][0].mean(0)
        print(idx, 'face',stage, 'eyes (cm)', np.round(eye*100,1),
              'top',round(pieces[0][0][:,2].max()*100,1))
        vertices=[]; maps=[]; indices=[]; material=[]
        offset=0
        for pos,uv,faces,split in pieces:
            if salute:
                pos -= np.array([.08,0,1.51])
                pos[:,2] = np.maximum(-.67,pos[:,2])
            elif idx:
                # Clip below the shoulders to keep both rows independent.
                pos[:,2] = np.maximum(eye[2]-.35,pos[:,2])
                pos -= np.array([eye[0]*.45,0,eye[2]])
            vertices.append(pos*zoom + center)
            maps.append(uv)
            indices.append(faces + offset)
            material.append(np.arange(len(faces))>=split)
            offset+=len(pos)
        xyz = np.concatenate(vertices).astype('f4')
        uv = np.concatenate(maps).astype('f4')
        uv[:,1] = 1-uv[:,1]
        assert np.isfinite(xyz).all() and np.isfinite(uv).all()
        np.savez(work / f'{idx}.npz', xyz=xyz, uv=uv, tris=np.concatenate(indices).astype('i4'),
                 material=np.concatenate(material).astype('i4'))

    if salute:
        hold(104,distance=65)
        for i,(frames,hand,yaw) in enumerate([(1,'',0),(11,'H',-58),(11,'H',0),(8,'H',15),
                                             (12,'H',0),(2,'HC',-70),(8,'HC',0),(45,'',0)]):
            pose=hold(frames,hand,65)
            print('Arm pose',sim.hands)
            snapshot(i,pose,sim.blink[0],yaw,.87,((i%4-1.5)*1.12,0,.64-1.25*(i//4)))
        return
    pose = hold(70, distance=170)
    snapshot(0, pose, 0, 25, .96, (-1.61,0,-1.02))
    snapshot(1, pose, 0, 0, 1.22, (-.55,0,.58))
    snapshot(2, hold(4,'L'), 5, -5, 1.22, (.51,0,.58))
    snapshot(3, hold(10,'L'), 6, -12, 1.22, (1.50,0,.58))
    snapshot(4, hold(42,'L'), 7, 7, 1.22, (-.55,0,-.45))
    snapshot(5, hold(25), 8, 20, 1.22, (.51,0,-.45))
    snapshot(6, hold(13,'R'), 10, -10, 1.22, (1.50,0,-.45))


def render():
    import bpy
    from math import pi
    bpy.ops.wm.read_factory_settings(use_empty=True)
    s = bpy.context.scene
    s.render.engine = 'CYCLES'
    s.cycles.samples = 6
    s.cycles.use_denoising = False
    s.cycles.transparent_max_bounces = 28
    s.cycles.max_bounces = 1
    s.render.resolution_x, s.render.resolution_y = 1920, 1080
    s.render.resolution_percentage = 100
    s.render.film_transparent = False
    s.view_settings.view_transform = 'Standard'
    s.world = bpy.data.worlds.new('Backdrop')
    s.world.use_nodes = True
    s.world.node_tree.nodes.get('Background').inputs['Color'].default_value = (.046,.025,.047,1)
    img = bpy.data.images.load(str((work / 'surface.png').resolve()))
    img.pack()
    materials = []
    for outline in (False,True):
        m = bpy.data.materials.new('Ink' if outline else 'Masked colour')
        m.use_nodes = True
        m.use_backface_culling = True
        nodes = m.node_tree.nodes
        nodes.clear()
        link = m.node_tree.links.new
        out = nodes.new('ShaderNodeOutputMaterial')
        geo = nodes.new('ShaderNodeNewGeometry')
        emit = nodes.new('ShaderNodeEmission')
        emit.inputs['Color'].default_value = (.001,.00025,.001,1)
        if not outline:
            tex = nodes.new('ShaderNodeTexImage')
            tex.image = img
            link(tex.outputs['Color'], emit.inputs['Color'])
        transparent = nodes.new('ShaderNodeBsdfTransparent')
        mix = nodes.new('ShaderNodeMixShader')
        link(geo.outputs['Backfacing'], mix.inputs[0])
        link(emit.outputs[0], mix.inputs[1])
        link(transparent.outputs[0], mix.inputs[2])
        link(mix.outputs[0], out.inputs['Surface'])
        materials.append(m)
    names=['Exploration','Standby','Surprise','Soft gaze','Head pat','Release','Wink']
    if salute:
        names=['Waiting','Reach','Raise','Open','Ready','Contact side','Recoil','Return']
    for i,name in enumerate(names):
        data=np.load(work / f'{i}.npz')
        v,uv,tri,mat=[data[k] for k in ['xyz','uv','tris','material']]
        mesh=bpy.data.meshes.new(name)
        mesh.vertices.add(len(v))
        mesh.vertices.foreach_set('co',v.ravel())
        mesh.loops.add(tri.size)
        mesh.loops.foreach_set('vertex_index',tri.ravel())
        mesh.polygons.add(len(tri))
        mesh.polygons.foreach_set('loop_start',np.arange(0,tri.size,3,dtype='i4'))
        for m in materials:mesh.materials.append(m)
        mesh.polygons.foreach_set('material_index',mat)
        mesh.uv_layers.new(name='Atlas').data.foreach_set('uv',uv[tri].ravel())
        mesh.update()
        ob=bpy.data.objects.new(name,mesh)
        s.collection.objects.link(ob)
    cam = bpy.data.cameras.new('Preview')
    cam.type='ORTHO'
    cam.ortho_scale=4.60 if salute else 4.18
    s.camera = bpy.data.objects.new('Preview',cam)
    s.collection.objects.link(s.camera)
    s.camera.location=(0,-7,0)
    s.camera.rotation_euler=(pi/2,0,0)
    s.render.filepath=str(((work if debug else Path('.')) / ('salute.png' if salute else 'preview.png')).resolve())
    if debug:
        bpy.context.preferences.filepaths.save_version=0
        for screen in bpy.data.screens:
            for area in screen.areas:
                if area.type=='VIEW_3D':
                    space=area.spaces.active
                    space.region_3d.view_perspective='CAMERA'
                    space.overlay.show_overlays=False
                    space.shading.type='SOLID'
                    space.shading.light='FLAT'
                    space.shading.color_type='TEXTURE'
                    space.shading.show_backface_culling=True
    bpy.ops.wm.save_as_mainfile(filepath=str((work/'poses.blend').resolve()),check_existing=False)
    bpy.ops.render.render(write_still=True)


if __name__=='__main__':
    if 'bpy' in sys.modules:
        render()
    else:
        import subprocess
        prepare()
        subprocess.run([sys.argv[1], '--background','--factory-startup','--disable-autoexec',
                        '--python-exit-code','1','--python',__file__,'--',*sys.argv[2:]],check=True)
