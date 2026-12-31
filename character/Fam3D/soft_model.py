"""Fit the original V3 PMX face to V4. Preserve the V4 atlas outside the old face tiles."""
import pose2 as pmx
import portrait
from parts4 import *

size=np.array([2220,4312])
black=[1710,3580]/size
def atlas_soft():
 pic=Image.open(w/'atlas4.png').convert('RGBA')
 old=Image.open(work/'atlas3.png').convert('RGBA')
 pic.paste(old.crop((1340,1460,2220,2340)),(1200,2320))
 pic.paste(old.crop((1460,0,2220,760)),(180,3380))
 pic.paste(old.crop((1460,1380,1492,1408)),(970,4000))
 # The PMX blush strokes use a separate solid pigment in the atlas gutter.
 pic.paste((144,48,82,255),(1004,3996,1020,4012))
 return portrait.paint(pic)

def compact(p,n,uv,f,c):
 used,inv=np.unique(f.ravel(),return_inverse=True)
 return p[used],n[used],uv[used],inv.reshape(-1,3),c[used]

@lru_cache(None)
def hair():
 p,n,t,f,c=local('Head')
 p=p.copy()
 k=c[f[:,0]]
 # Leave a collar insert below the PMX neck. Discard V4 skull and all facial layers.
 keep=((k>=504)&(k<800))|((k==501)&(world(p)[f,1].mean(1)<10.24))
 p,n,t,f,c=compact(p,n,t,f[keep],c)
 x,y,z=p.T.copy()
 bangs=np.isin(c,[701,702,706,707])
 p[:,1]-=bangs*.025*ease((-.002-y)/.052)*ease((1.69-z)/.09)
 # Sweep the cheek strands away from the profile and the corners of the smile.
 edge=np.isin(c,[704,705])*ease((-.002-y)/.052)
 p[:,0]+=.020*edge*np.sign(x)
 p[:,1]-=.003*edge
 p[:,1]+=.009*(c==701)*ease((1.53-z)/.05)
 t=t.copy()
 t[c==702]=portrait.streak(p[c==702])/size
 return shell('Head',p,n,t,f,c)

# Fam STANDBY_A_TYPEA #01, #07, #02, #05 and #03, plus a mirrored wink.
# Keep the iris separate from the eyelid so the gaze can still track the player.
expressions=[
 [('にっこり',.32),('にこり',.20),('まばたき',blink)]
 for blink in (0.,.26,.55,.82,1)
]+[
 [('びっくり',.58),('上',.48),('瞳小',.42),('お',.88)],
 [('半目',.92),('にっこり',.43),('にこり',.28)],
 [('笑い',1.),('にっこり',.78),('にこり',.44)],
 [('笑い',.53),('にっこり',.62),('にこり',.35)],
 [('ウィンク２',1.),('にっこり',.87),('にこり',.44)],
 [('ウィンク２右',1.),('にっこり',.87),('にこり',.44)]
]
assert len(expressions)==len([s for s in parts if s.startswith('Head')])

def face(stage,eye):
 xyz=pmx.verts[:,:3].copy()
 strokes=stage!=5
 for name,weight in expressions[stage]+([('照れ',1. if stage>=7 else .65)] if strokes else []):
  if eye and name!='瞳小':continue
  delta=pmx.morph[name]
  xyz[delta['vid']]+=weight*delta['xyz']
 xyz[:,1]+=.025
 xyz[:,2]+=.073
 rest=pmx.verts[:,:3]+[0,.025,.073]
 brow=np.zeros(len(xyz),bool)
 brow[pmx.morph['にこり']['vid']]=True
 x,y,z=xyz.T.copy()
 jaw=ease((10.56-y)/.20)*ease((-.29-z)/.23)
 xyz[:,1]+=.032*jaw*np.exp(-(x/.165)**2)
 xyz[:,0]*=1+.07*jaw
 if eye:
  xyz[:,1]=11.01+(xyz[:,1]-11.01)*.95
  xyz[:,0]=np.sign(x)*.345+(x-np.sign(x)*.345)*.96
 # Tuck the neck inside the V4 collar.
 a=ease((10.39-xyz[:,1])/.20)
 xyz[:,1]-=.12*a
 xyz[:,2]+=.027*a
 portrait.fit(xyz,rest,brow,eye)
 pieces=[]
 for j in ([5] if eye else [4,7]+([16] if strokes else [])):
  _,_,_,start,end,_=pmx.mats[j]
  vi,ix=np.unique(pmx.tri[start:end].ravel(),return_inverse=True)
  v=xyz[vi];norm=pmx.verts[vi,3:6];tex=pmx.verts[vi,6:8]
  if j==16:
   uv=np.tile([1012/2220,4004/4312],(len(v),1))
   pieces.append((v,norm,uv,ix.reshape(-1,3),len(ix)//3,len(v)))
   continue
  offset,scale={4:([1204,2324],872),5:([184,3384],752),7:([974,3384],[320,690])}[j]
  uv=(tex*scale+offset)/size
  if j==5 and stage==5:
   uv[v[:,0]<0]+=[1600,-200]/size
  ix=ix.reshape(-1,3)
  if j==7:
   pieces.append((v,norm,uv,ix,len(ix),len(v)))
   continue
  # Restrict the shell to the silhouette. No black polygons across moving lids.
  h=v[ix].mean(1)
  mask=np.ones(len(ix),bool) if eye else (h[:,1]<10.72)|(abs(h[:,0])>.55)
  used,inv=np.unique(ix[mask,::-1],return_inverse=True)
  q=v[used]+norm[used]*(.001 if eye else .008)
  pieces.append((np.vstack([v,q]),np.vstack([norm,-norm[used]]),
    np.vstack([uv,np.tile(black,(len(q),1))]),np.vstack([ix,inv.reshape(-1,3)+len(v)]),len(ix),len(v)))
 if not eye:pieces.append(hair())
 return combine(pieces)

def combine(pieces):
 # A cooked static mesh needs all colour vertices before the outline section.
 v=[];n=[];t=[];f=[];count=0
 for outer in [False,True]:
  for p,norm,uv,ix,split,nv in pieces:
   use=slice(nv,None) if outer else slice(None,nv)
   triangles=ix[split:]-nv if outer else ix[:split]
   if not len(triangles):continue
   f.append(triangles+count)
   v.append(p[use]);n.append(norm[use]);t.append(uv[use]);count+=len(v[-1])
  if not outer:verts=count;faces=sum(map(len,f))
 return np.vstack(v),np.vstack(n),np.vstack(t),np.vstack(f),faces,verts


@lru_cache(None)
def garment():
 p,n,t,f,c,m=base4()
 p,n,c=p.copy(),n.copy(),c.copy()
 raw,norm,*_=data()
 # Two UV copies at the hem carried a stray arm weight in the source.
 bad=(c==650)&(raw[:,2]<1.)
 assert bad.sum()==2
 p[bad],n[bad],c[bad]=raw[bad],norm[bad],600
 waist=m['BarRoom']|np.any(bad[f],axis=1)
 return (compact(p,n,t,f[m['Torso']&~waist],c),compact(p,n,t,f[waist],c))

@lru_cache(None)
def torso_data():
 p,n,t,f,c=garment()[0]
 p=p.copy()
 k=(c==600)&(p[:,2]<1.16)&(abs(p[:,0])<.16)
 p[k,2]-=.031*ease((1.16-p[k,2])/.024)
 p[k,0]*=.96
 sleeve=np.isin(c[f[:,0]],[502,503,650])
 return p,n,t,f,c,sleeve

def torso():
 p,n,t,f,c,sleeve=torso_data()
 return shell('Torso',*compact(p,n,t,f[~sleeve],c))

@lru_cache(None)
def sleeve_rest():
 # Follow both compactions back to the bind pose, preserving the split UVs.
 raw,norm,_,f,c=data()
 m=base4()[-1]
 waist=m['BarRoom']|np.any(((c==650)&(raw[:,2]<1.))[f],axis=1)
 garment_ids=np.unique(f[m['Torso']&~waist])
 _,_,_,faces,_,sleeve=torso_data()
 ids=garment_ids[np.unique(faces[sleeve])]
 return raw[ids],norm[ids],c[ids]

def arms(index):
 p,n,t,f,c,sleeve=torso_data()
 p,n,t,f,c=compact(p,n,t,f[sleeve],c)
 if index>=33:
  from salute import lift_arm
  raw,norm,labels=sleeve_rest()
  assert np.array_equal(c,labels)
  lift_arm(index-33,p,n,raw,norm,c)
  return shell('Torso',p,n,t,f,c)
 # Hold the shoulder seam exactly. Move both gloves as one rigid clasp.
 # The upper arm follows partway, with most flexion below the elbow.
 k=index/16.-1
 hand=(c==502)|(c==503)
 flex=ease((1.23-p[:,2])/.075)*.31+.69*ease((1.18-p[:,2])/.106)
 flex=np.where(hand,1.,flex)
 pivot=np.array([0.,.245,1.018])
 delta=np.array([.018*k,.003*k+.003*k*k,.005*k+.003*k*k])
 turned=(p-pivot)@rot(-1.35*k,3.7*k,-2.6*k).T+pivot+delta
 p+=(turned-p)*flex[:,None]
 return shell('Torso',p,n,t,f,c)

def cook_soft(key):
 if key=='BarRoom':g=shell('BarRoom',*garment()[1])
 elif key=='Torso00':g=torso()
 elif key.startswith('Arms'):g=arms(int(key[-3:]))
 else:g=face(int(key[-3:]),key.startswith('Eyes'))
 v,n,t,f,split,nv=g
 return outlined(mesh(source,key,v,n,t,f),split,nv)
