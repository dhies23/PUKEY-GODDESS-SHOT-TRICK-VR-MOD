"""Fam3D standalone IoStore patch for Steam 4150720, build 27430232."""
from ue import *
import numpy as np, json, ispc_texcomp as bc, shutil
from cityhash import CityHash64
from PIL import Image
work=pathlib.Path("Fam3D/work")
target='/Game/Fam3D/BarRoom/Plane'
base='/Engine/BasicShapes/Plane'
def H(name):return struct.pack('<Q',CityHash64(name.lower().encode('utf-16-le')))
def pack(fmt,*a):return struct.pack('<'+fmt,*a)
def put(x,pos,fmt,*vals):struct.pack_into('<'+fmt,x,pos,*vals)
def rename(data):
 namehash=lambda a:pack('Q',CityHash64(a.lower().encode()))
 assert len(base)==len(target) and data.count(base.encode())>0
 assert data.count(namehash(base))==data.count(base.encode())
 return data.replace(base.encode(),target.encode()).replace(namehash(base),namehash(target))
def normalize(arr):
 return arr/np.maximum(1.e-9,np.linalg.norm(arr,axis=1)[:,None])
def level(data):
 buf=bytearray(data)
 j,k,pos,w,x=next(o for o in ex(data) if o[1]=='Plane')
 assert struct.unpack_from('<3d',x,57)==(2.22,4.312,.001)
 put(buf,pos+73,'d',2.22)
 return bytes(buf)
def update_texture(b,blocks):
 assert len(b)==523+len(blocks)+28 and b[504:511]==b'PF_BC7\0'
 return b[:523]+blocks+b[-28:]

def original_id(i):return d[144+i*12:152+i*12]
