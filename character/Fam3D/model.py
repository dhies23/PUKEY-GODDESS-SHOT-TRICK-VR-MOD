from pathlib import Path
import numpy as np,zipfile,struct,collections
from PIL import Image
work=Path("Fam3D/work")
z=zipfile.ZipFile(next(Path("梵醺儿模型文件").glob("*a0a75d4f08bf9f6c8d94e79638535c12.zip")))
import io
f=io.BytesIO(z.read(next(i for i in z.filelist if i.filename.endswith('.pmx'))))
r=f.read
def skip(n):f.seek(n,1)
def get(fmt):return struct.unpack('<'+fmt,r(struct.calcsize('<'+fmt)))[0]
I=lambda:get('i')
B=lambda:get('B')
assert r(4)==b'PMX ' and get('f')==2
enc,uv,v,t,m,b,h,rb=r(B())
def txt():return r(I()).decode(['utf-16-le','utf8'][enc])
for _ in range(4):txt()
n=I(); used=collections.Counter(); ty=collections.Counter()
verts=[];ids=np.zeros((n,4),int);weights=np.zeros((n,4))
for ii in range(n):
 verts.append(struct.unpack('<8f',r(32)));skip(uv*16);j=B();ty[j]+=1
 k=[1,2,4,2,4][j]
 ix=struct.unpack('<'+str(k)+{1:'b',2:'h',4:'i'}[b],r(k*b))
 if k==1:w=[1.]
 elif k==2:
  a=get('f');w=[a,1-a]
  if j==3:skip(36)
 else:w=struct.unpack('<4f',r(16))
 ids[ii,:k]=ix;weights[ii,:k]=w
 for idx,wt in zip(ix,w):
  if wt>0:used[idx]+=1
 skip(4)
verts=np.array(verts)
faces=I();tri=np.frombuffer(r(faces*v),dtype='<u'+str(v)).reshape(-1,3)
textures=[txt().replace('\\','/') for _ in range(I())]
def texture(index):
 return Image.open(io.BytesIO(z.read(next(i for i in z.filelist if i.filename.endswith(textures[index]))))).convert('RGBA')
mats=[];ofs=0
for _ in range(I()):
 mat=txt();txt();rgba=struct.unpack('<4f',r(16));skip(28);flags=B();skip(20)
 texture_id=int.from_bytes(r(t),'little',signed=True);skip(t+1);skip(1 if B() else t);txt();size=I()//3
 mats.append((mat,texture_id,flags,ofs,ofs+size,rgba));ofs+=size
bones=[];ik=[];rest=[];parents=[]
for _ in range(I()):
 a=txt();txt();bones.append(a);rest.append(struct.unpack('<3f',r(12)));parents.append(int.from_bytes(r(b),'little',signed=True));skip(4);flag=get('H')
 skip(b if flag&1 else 12)
 if flag&768:skip(b+4)
 if flag&1024:skip(12)
 if flag&2048:skip(24)
 if flag&8192:skip(4)
 if flag&32:
  ik.append(a);skip(b+8)
  for _ in range(I()):
   skip(b)
   if B():skip(24)

rest=np.array(rest)
morph={}
for _ in range(I()):
 a=txt();txt();B();assert B()==1;cnt=I()
 morph[a]=np.frombuffer(r(cnt*(v+12)),dtype=[('vid','<u'+str(v)),('xyz','<3f')])

