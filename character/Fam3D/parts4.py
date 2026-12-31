from model4 import *
from build import *
from parts import mesh,parts,path_for
from functools import lru_cache
ink='/Engine/EngineDebugMaterials/BlackUnlitMaterial'
source=get([2754])[2754]
def outlined(b,split,baseverts):
 # Add a second static material slot and section for the inverted ink hull.
 # The actor overrides only slot zero. Slot one uses the engine's one-sided black material.
 buf=bytearray(b)
 a=list(struct.unpack_from('<15I',b))
 j,_,offset,_,x=list(ex(b))[-1]
 assert deps(b)==['/Engine/EngineMaterials/WorldGridMaterial']
 assert x[4:8]==x[-44:-40]==pack('I',1) and x[133:137]==pack('I',1)
 assert x[8:11]==bytes([128,11,16]) and x[-40:-36]==pack('i',-5)
 head=bytearray(x[:249])
 total=struct.unpack_from('<I',head,145)[0]
 nv=struct.unpack_from('<I',head,153)[0]+1
 put(head,4,'I',2);put(head,133,'I',2)
 put(head,145,'I',split);put(head,153,'I',baseverts-1)
 sec=pack('10I',1,split*3,total-split,baseverts,nv-1,0,0,0,1,1)
 slot=bytearray(x[8:43]);put(slot,11,'I',1);put(slot,19,'I',1)
 tail=bytearray(x[-40:]);put(tail,8,'I',1)
 body=head[:43]+slot+head[43:177]+sec+head[177:]+x[249:-428]+bytes(12)+x[-428:-44]+pack('I',2)+x[-40:]+tail
 put(buf,j+8,'Q',len(body))
 assert buf[a[6]:a[7]]==H('WorldGridMaterial')
 buf[a[6]:a[7]]=H('BlackUnlitMaterial')
 ns=pack('IIQQ',1,len(ink),0xc1640000,CityHash64(ink.lower().encode()))+struct.pack('>H',len(ink))+ink.encode()+bytes(4)
 put(buf,4,'I',a[12]+len(ns))
 out=bytes(buf[:a[12]]+ns+buf[a[1]:offset]+body+b[-4:])
 assert deps(out)==[ink] and list(ex(out))[-1][-1]==body
 return out
def step(v,stage,s):
 if stage==0:return v
 lead=stage<24;u=(stage if lead else stage-23)/24
 arc=sin(pi*u)**1.42
 bend=(17 if lead else 15)*arc
 reach=(-3.2 if lead else 3.1)*arc+1.05*arc*(2*u-1)
 ankle=(-5.4*sin(2*pi*u)-1.55*arc)*arc
 a,b,h=[np.array(bones['DEF-'+key+('.L' if s==1 else '.R')][0]) for key in ['thigh','shin','foot']]
 ra=rot(-bend-reach,-s*2.05*arc,0)
 rb=ra@rot(1.93*bend,0,0)
 rc=rot(-ankle,0,0)
 thigh=(v-a)@ra.T+a
 shin=(v-b)@rb.T+(b-a)@ra.T+a
 foot=(v-h)@rc.T+(h-b)@rb.T+(b-a)@ra.T+a
 m=ease((b[2]+.052-v[:,2])/.104)[:,None]
 v2=thigh*(1-m)+shin*m
 l=ease((h[2]+.033-v[:,2])/.066)[:,None]
 result=v2*(1-l)+foot*l
 result[:,2]+=max(0,v[:,2].min()+.007*arc-result[:,2].min())
 return result
@lru_cache(None)
def base4():
 p,n,t,f,c=pose()
 k=c[f[:,0]];v=p[f].mean(1)
 leg=((k==500)&(v[:,2]<.93))|(k==508)|(k==509)
 waist=(k==601)|((k==600)&(v[:,2]<1.14))|((k==500)&~leg)
 head=np.isin(k,[501,504,505,506,507,1101,1102,1103])|((k>=700)&(k<800))|((k>=1002)&(k<1010))
 eye=(k==1000)|(k==1001)
 masks={'BarRoom':waist,'Tail':k==900,'Eyes':eye,'LegL':leg&(v[:,0]>0),'LegR':leg&(v[:,0]<=0),'Head':head,'Torso':~(waist|head|eye|leg|(k==900))}
 assert np.all(np.sum(list(masks.values()),axis=0)==1)
 return p,n,t,f,c,masks
@lru_cache(None)
def local(kind):
 p,n,t,f,c,masks=base4()
 use,ids=np.unique(f[masks[kind]].ravel(),return_inverse=True)
 return p[use],n[use],t[use],ids.reshape(-1,3),c[use]
def geometry(key):
 kind=key.rstrip('0123456789')
 p,n,t,f,c=local(kind)
 if kind.startswith('Leg'):
  # The 008 release uses the same yaw sign for both baked leg pose sequences.
  p=step(p,int(key[-3:]),1)
  assert p[:,2].min()>.001
 return shell(kind,p,n,t,f,c)

def shell(kind,p,n,t,f,c):
 # Average across UV seams, keep thin gloved fingers and lashes readable.
 smooth=np.zeros_like(n)
 v=p[f];fn=np.cross(v[:,1]-v[:,0],v[:,2]-v[:,0])
 for j in range(3):np.add.at(smooth,f[:,j],normalize(fn))
 _,inv=np.unique(np.round(p,6),axis=0,return_inverse=True)
 normals=np.zeros_like(n);np.add.at(normals,inv,smooth)
 n=normalize(normals[inv]+n*.3)
 width=np.full(len(p),.00255)
 width[np.isin(c,[502,503])]=.00115
 width[(c>=700)&(c<800)]=.0022
 width[(c>=1000)&(c<1100)]=.00042
 width[c==1102]=.00145
 width[c==501]=.0014
 width[c==500]=.0021
 if kind=='Eyes':width[:]=.0007
 mask=~np.isin(c[f[:,0]],[1300,1101,1103,1004,1005,1008,1009])
 if kind=='Head':
  x,y,z=p[f].mean(1).T
  mask&=~((c[f[:,0]]==1102)&(abs(x)<.09)&(z>1.48)&(z<1.57)&(y<-.018))
 if kind.startswith('Leg'):mask&=p[f,2].mean(1)<.875
 idx,inv=np.unique(f[mask,::-1].ravel(),return_inverse=True)
 outer=p[idx]+n[idx]*width[idx,None]
 if kind.startswith('Leg'):outer[:,2]=np.maximum(.001,outer[:,2])
 xyz=np.vstack((p,outer));uv=np.vstack((t,np.tile([1710/2220,3580/4312],(len(idx),1))))
 normals=np.vstack((n,-n[idx]))
 faces=np.vstack((f,inv.reshape(-1,3)+len(p)))
 return world(xyz),normals[:,[0,2,1]],uv,faces[:,::-1],len(f),len(p)
def cook(key):
 p,n,t,f,split,nv=geometry(key)
 return outlined(mesh(source,key,p,n,t,f),split,nv)
