from raw4 import *
from build import normalize
from math import sin,cos,pi
bones=json.loads((w/'bones.json').read_text())
boxes={5:(0,0,1108),6:(1108,0,1108),7:(0,1108,1108),8:(1108,1108,1108),9:(0,2216,988),10:(0,3204,1108),11:(1108,2216,1108)}
def tile(k,uv):
 x,y,size=boxes[k]
 return ((uv%1*[1,-1]+[0,1])*(size-10)+[x+5,y+5])/[2220,4312]
def atlas():
 im=Image.new('RGB',(2220,4312),(20,4,14))
 for k,(x,y,s) in boxes.items():
  with Image.open(w/f'{k}.tif') as texture:
   im.paste(texture.convert('RGB').resize((s-10,s-10),Image.Resampling.LANCZOS),(x+5,y+5))
 return im
def data():
 vs=[];nr=[];uv=[];tri=[];ids=[];count=0
 for name,k in zip(names,[5,6,10,7,8,9]):
  a,p,f,c=load(name)
  uv0=a['uv'];loops=a['tri']
  # Split vertices at UV and material boundaries.
  col=k*100+c[f[:,0]]
  if k==5:col=np.where(a['mid']>0,1100+a['mid'],col)
  u,j=np.unique(np.column_stack([f.ravel(),uv0[loops.ravel()],np.repeat(col,3)]),axis=0,return_inverse=True)
  vi=u[:,0].astype(int);ix=u[:,3].astype(int)
  if k==6:
   g=a['groups'][a['label']]
   arm=((np.char.find(g,'arm.')>=0)*a['weight']).sum(1)
   ix[(ix==600)&(arm[vi]>.005)]=650
  vs.append(p[vi]);nr.append(a['n'][vi]);ids.append(ix)
  ts=u[:,1:3].copy()
  for z in np.unique(ix//100):
   sel=ix//100==z;ts[sel]=tile(z,ts[sel])
  uv.append(ts);tri.append(j.reshape(-1,3)+count);count+=len(vi)
 return tuple(map(np.concatenate,(vs,nr,uv,tri,ids)))
def world(p):
 return p[:,[0,2,1]]*7.2482+[0,-.001,0]

def ease(x):
 x=np.clip(x,0,1);return x*x*(3-2*x)
def unit(x):return x/np.linalg.norm(x)
def rot(x,y,z):
 a,b,c=np.deg2rad([x,y,z])
 return np.array([[cos(c),-sin(c),0],[sin(c),cos(c),0],[0,0,1]])@np.array([[cos(b),0,sin(b)],[0,1,0],[-sin(b),0,cos(b)]])@np.array([[1,0,0],[0,cos(a),-sin(a)],[0,sin(a),cos(a)]])
def glove_marks(p,c):
 # Project onto each glove's four distal finger segments, with a clear fabric tip.
 mark=np.zeros((len(p),3));mark[:,0]=-2
 for side,sign,idx in [('L',1,502),('R',-1,503)]:
  which=np.flatnonzero(c==idx)
  v=p[which]
  dist=np.full(len(v),np.inf)
  for key in ['f_index','f_middle','f_ring','f_pinky']:
   h,e=np.array(bones['DEF-'+key+'.03.'+side])
   d=unit(e-h)
   end=v[np.linalg.norm(v-e,axis=1)<.006]
   tip=end[(end-h)@d>((end-h)@d).max()-.002].mean(0)
   d=unit(tip-h)
   axis=unit(np.cross(d,[sign,-.12,.2]))
   up=np.cross(axis,d)
   length=np.linalg.norm(tip-h)
   z=(v-h)@d/length
   along=(v-h)@axis
   depth=(v-h)@up
   radius=np.hypot(along,depth)
   score=np.hypot(radius,length*(z-np.clip(z,0,1)))
   near=(score<dist)&(score<.012)
   dist[near]=score[near]
   mark[which[near]]=np.column_stack([z,along/(.0035 if key=='f_pinky' else .0047),depth*1000])[near]
 return mark
def glove_uv(t,c):
 # Split mirrored UVs for the left and right gloves, keeping all original fingers.
 for idx,x in [(502,1125),(503,1675)]:
  m=c==idx
  t[m]=((t[m]*[2220,4312]-[530,195])*1.2+[x,3815])/[2220,4312]
 return t
def pose():
 p,n,t,f,c=data()
 t=glove_uv(t,c)
 x,y,z=p.T.copy()
 for s in [1,-1]:
  mask=((c==502)|(c==503)|(c==650))&(x*s>0)
  shoulder=np.array([s*.13,.01,1.326])
  elbow=np.array([s*.259,.021,1.221])
  wrist=np.array([s*.446,.003,1.131])
  def align(a,b):
   i,j=unit(a),unit(b);v=np.cross(i,j)
   M=np.array([[0,-v[2],v[1]],[v[2],0,-v[0]],[-v[1],v[0],0]])
   return np.eye(3)+M+M@M/(1+i@j)
  arm=unit([s*.042,.057,-.153])
  fore=unit([-s*.095,.151,-.107])
  ra=align(elbow-shoulder,arm)
  rb=align(ra@(wrist-elbow),fore)@ra
  # Preserve the length of each arm while moving the cuffs behind the waist.
  joint=shoulder+np.linalg.norm(elbow-shoulder)*arm
  palm=joint+np.linalg.norm(wrist-elbow)*fore
  hand=unit([-.082*s, .049+.014*s,-.076+.009*s])
  rc=align(rb@np.array([s*.111,.001,-.076]),hand)@rb
  k=mask
  u=p[k].copy()
  shoulder_mix=ease((s*x[k]-.084)/.092)[:,None]
  elbow_mix=ease((s*x[k]-.216)/.087)[:,None]
  wrist_mix=ease((s*x[k]-.43)/.045)[:,None]
  def mix(a,b,t):return a+t*(b-a)
  upper=(u-shoulder)@ra.T+shoulder
  lower=(u-elbow)@rb.T+joint
  fingers=(u-wrist)@rc.T+palm
  fingers[:,1]+=.008*s
  p[k]=mix(u,mix(mix(upper,lower,elbow_mix),fingers,wrist_mix),shoulder_mix)
  n[k]=mix(n[k],mix(mix(n[k]@ra.T,n[k]@rb.T,elbow_mix),n[k]@rc.T,wrist_mix),shoulder_mix)
 # Keep the lower rear locks just clear of the bent elbows.
 k=c==800
 p[k,2]+=.029*ease((1.29-z[k])/.16)
 # Sweep the tail clear of the floor and bar, preserving its original curl.
 k=c==900
 u=ease((1.04-z[k])/.8)
 p[k,2]+=u*.185
 p[k,1]+=.06*u
 a=-1.08*u
 p[k,0]=x[k]*np.cos(a)-(p[k,1]-.17)*np.sin(a)-.18*np.sin(pi*u)
 p[k,1]=.17+x[k]*np.sin(a)+(p[k,1]-.17)*np.cos(a)
 # Keep the long rear hair with the chest to avoid shoulder clipping.
 # Narrow the lip loop, soften the upward curve, blend the surrounding cheek.
 k=np.isin(c,[1101,1102])
 x0=p[:,0].copy();z0=p[:,2].copy()
 fall=k*ease((.057-abs(x0))/.032)*ease((.025-abs(z0-1.464))/.012)*ease((-.027-p[:,1])/.036)
 p[:,0]*=1-.32*fall
 p[:,2]+=fall*(.0025-(z0-1.458)*.54)
 p[:,1]-=fall*(x0/.024)**2*.0014
 # Separate the two horns' shared mirrored UV islands.
 k=c==505
 t[k]=(t[k]*[2220,4312]+[820,3220])/[2220,4312]
 return p,normalize(n),t,f,c
