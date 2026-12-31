from model import *
# Pose in MMD coordinates with linear blend skinning.
def rotation(x=0,y=0,z=0):
 a,b,c=np.radians([x,y,z]);ca,cb,cc=np.cos([a,b,c]);sa,sb,sc=np.sin([a,b,c])
 return np.array([[cc,-sc,0],[sc,cc,0],[0,0,1]])@np.array([[cb,0,sb],[0,1,0],[-sb,0,cb]])@np.array([[1,0,0],[0,ca,-sa],[0,sa,ca]])
def bake(bend=0,reach=0,ankle=0,open_leg=0):
 pose={'頭':rotation(4,0,-5),'上半身2':rotation(-3,3,1)}
 # Curl the tail down and right, away from the bar backdrop
 last=np.eye(3)
 for i,(tilt,swing) in enumerate([(16,16),(40,24),(52,43),(55,56),(58,65),(60,68),(68,70),(81,73),(106,77),(129,78)]):
  target=rotation(0,swing)@rotation(tilt)
  pose['尻尾%02d'%(i+1)]=last.T@target;last=target
 for side,s in [('左',1),('右',-1)]:
  pose[side+'足D']=rotation(bend+reach,0,open_leg*s)
  pose[side+'ひざD']=rotation(-1.93*bend)
  pose[side+'足首D']=rotation(.93*bend-reach+ankle,0,-open_leg*s)
  pose[side+'腕']=rotation(-15,0,-17*s)
  pose[side+'ひじ']=rotation(-22,0,-45*s)
  pose[side+'手首']=rotation(6,0,-18*s)
  for f1 in ['人','中','薬','小']:
   for num in ['１','２','３']:pose[side+f1+'指'+num]=rotation(0,0,-8*s)
 rot=np.zeros((len(bones),3,3));off=np.zeros_like(rest)
 for i,(nm,pr) in enumerate(zip(bones,parents)):
  rot[i]=pose.get(nm,np.eye(3))
  if pr>=0:
   rot[i]=rot[pr]@rot[i]
   off[i]=off[pr]+rot[pr]@rest[i]-rot[i]@rest[i]
 xyz=verts[:,:3].copy()
 for a,amount in [('にっこり',.32),('にこり',.20)]:
  sel=morph[a];xyz[sel['vid']]+=amount*sel['xyz']
 R=(rot[ids]*weights[:,:,None,None]).sum(1)
 T=(off[ids]*weights[:,:,None]).sum(1)
 return np.einsum('nij,nj->ni',R,xyz)+T,np.einsum('nij,nj->ni',R,verts[:,3:6])
def atlas():
 im=Image.new('RGBA',(2220,4312))
 # Reserve a gutter on every side of each tile
 boxes=[(0,0,1460,1460),(1340,1460,880,880),(1460,0,760,760),(1460,760,328,698),(0,1460,1340,1340),(0,2800,1512,1512),(1340,2340,460,460),(1830,800,64,64),(1512,2800,708,1508),(1940,800,64,64)]
 for j,(x,y,w,h) in enumerate(boxes):
  pic=texture(j).resize((w-8,h-8),Image.Resampling.LANCZOS)
  im.paste(pic,(x+4,y+4))
 us=[];fs=[];vs=[];ns=[];count=0
 xyz,norm=bake()
 for mat,idx,flags,st,en,color in mats:
  assert idx>=0
  src,indices=np.unique(tri[st:en].ravel(),return_inverse=True)
  x,y,w,h=boxes[idx]
  tex=(verts[src,6:8]*[w-8,h-8]+[x+4,y+4])/[2220,4312]
  us.append(tex);vs.append(xyz[src]);ns.append(norm[src]);fs.append(indices.reshape(-1,3)+count);count+=len(src)
 pos,normal,uv,index=map(np.concatenate,(vs,ns,us,fs))
 im.save(work/'atlas.png')
 print('size',len(pos),len(index),pos.min(0),pos.max(0))
 np.savez(work/'data.npz',pos=pos,normal=normal,uv=uv,index=index)
if __name__=='__main__':atlas()

