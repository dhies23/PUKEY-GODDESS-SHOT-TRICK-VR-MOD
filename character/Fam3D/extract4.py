import json
import pathlib

import bpy
import numpy as np
dest=pathlib.Path('Fam3D/work/four');dest.mkdir(parents=True,exist_ok=True)
model_parts={'bodyor','clothes','eye','hair','longhair','weiba'}
obs=[bpy.context.scene.objects[name] for name in sorted(model_parts)]
rig=bpy.data.objects['rig']
bones={b.name:[list(b.head_local),list(b.tail_local)] for b in rig.data.bones if b.use_deform}
(dest/'bones.json').write_text(json.dumps(bones))
for i,img in enumerate(bpy.data.images):
 if img.packed_file and img.name.endswith('.tif'):(dest/('%d.tif'%i)).write_bytes(img.packed_file.data)
for o in obs:
 if o.hide_render:continue
 m=o.data
 print('OBJ',o.name,o.hide_render,o.visible_get(),len(m.vertices),len(m.polygons),[x.name for x in m.materials],[(x.type,x.show_viewport) for x in o.modifiers],len(o.vertex_groups),m.shape_keys, list(m.uv_layers.keys()))
 print(np.array(o.matrix_world).round(3),np.array(o.bound_box)[[0,6]])
 m.calc_loop_triangles()
 def arr(ob,attr,num=1,ty='f'):
  a=np.empty(len(ob)*num,ty);ob.foreach_get(attr,a);return a.reshape(-1,num) if num>1 else a
 ids=arr(m.loops,'vertex_index',1,'i')
 uv=arr(m.uv_layers[0].data,'uv',2);print('uv',m.uv_layers.active.name,[l.name for l in m.uv_layers if l.active_render])
 tri=arr(m.loop_triangles,'loops',3,'i')
 mid=arr(m.loop_triangles,'material_index',1,'i')
 xyz=arr(m.vertices,'co',3)
 n=arr(m.vertices,'normal',3)
 w=np.zeros((len(xyz),6),'f')
 labels=np.zeros((len(xyz),6),'i')
 for i,v in enumerate(m.vertices):
  for j,g in enumerate(sorted(v.groups,key=lambda g:-g.weight)[:6]):
   w[i,j]=g.weight;labels[i,j]=g.group
 mat=np.array([a.name for a in m.materials])
 print(o.name,xyz.min(0),xyz.max(0),np.unique(mid,return_counts=True),uv.min(0),uv.max(0))
 np.savez(dest/(o.name+'.npz'),pos=xyz,n=n,ids=ids,uv=uv,tri=tri,mid=mid,mat=mat,world=np.array(o.matrix_world),weight=w,label=labels,groups=np.array([a.name for a in o.vertex_groups]))
