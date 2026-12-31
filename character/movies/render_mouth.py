"""Blender 5.3, background. Render the speaking poses with the original movie rig."""
from pathlib import Path
import sys
import bpy
from bpy_extras.object_utils import world_to_camera_view
from mathutils import Vector
import json

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(Path(__file__).resolve().parent))
from render import open_take
out = root / 'build/mouth/render'
out.mkdir(parents=True, exist_ok=True)
actors = (1,2,3,4,5,6,8,9,10,13)
frames = [1+48*(slot-1) for slot in actors]
# The mouth table uses the 4K drawing coordinates, even for the 1440p proxy.
W,H = 3840,2160
x,y,w,h = 1824,896,192,112
s = open_take(13)
r = s.render
r.resolution_x,r.resolution_y = W,H
r.use_border = r.use_crop_to_border = True
r.border_min_x,r.border_max_x = (x+.01)/W,(x+w+.01)/W
r.border_min_y,r.border_max_y = (H-y-h+.01)/H,(H-y+.01)/H
r.image_settings.file_format = 'PNG'
s.cycles.samples = 12
dg = bpy.context.evaluated_depsgraph_get()

def centre(n):
    s.frame_set(n)
    mesh = bpy.data.objects['Mouth'].evaluated_get(dg)
    pt = mesh.matrix_world @ (sum((Vector(v) for v in mesh.bound_box), Vector())/8.)
    uv = world_to_camera_view(s,s.camera,pt)
    return [round(uv.x*W,3),round((1-uv.y)*H,3)]


def render(slot, frame, suffix, a, o, u):
    s.frame_set(frame)
    saved = []
    for part in ('Face','Mouth'):
        keys = bpy.data.objects[part].data.shape_keys
        track = keys.animation_data
        saved.append((track,track.action,track.action_slot))
        track.action = None
        for name, weight in zip(('Mouth A','Mouth O','Mouth U'),(a,o,u)):
            keys.key_blocks[name].value = weight
        keys.key_blocks['Smile'].value *= 1.0 - .46*a
    bpy.context.view_layer.update()
    r.filepath = str(out / f'{slot:02}_{suffix}.png')
    bpy.ops.render.render(write_still=True)
    for track,action,channel in saved:
        track.action = action
        track.action_slot = channel


for slot,frame in zip(actors,frames):
    render(slot,frame,'closed',0.,0.,0.)
    flat = slot in (6,8,9,10)
    render(slot,frame,'A1',.30 if flat else .38,.08,.08)
    render(slot,frame,'A2',.71 if flat else .84,.13,0.)
    if slot == 3:
        for suffix, a, o in [('A1_V1',.34,.18),('A1_V2',.40,.08),
                              ('A2_V1',.74,.18),('A2_V2',.88,.06)]:
            render(slot,frame,suffix,a,o,0.)

tracks = {slot:[centre(i) for i in range(frame,frame+48)] for slot,frame in zip(actors,frames)}
s = open_take(19)
dg = bpy.context.evaluated_depsgraph_get()
tracks['still'] = [centre(1)]
(out/'projection.json').write_text(json.dumps(dict(rect=(x,y,w,h), tracks=tracks)),encoding='utf8')

