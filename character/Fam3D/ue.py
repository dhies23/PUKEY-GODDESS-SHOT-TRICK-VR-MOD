"""Read only the requested chunks from the user's unmodified, supported Steam build."""
import collections, ctypes, hashlib, io, os, pathlib, re, struct, subprocess, sys
root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / 'build/character_deps'))
sys.path.insert(0, str(root))
from game_paths import discover_game

tool_dir = pathlib.Path(os.environ.get('PUKEVR_RETOC_DIR', r'B:\ vr mod nicode\tools\retoc'))
retoc = tool_dir / 'retoc.exe'
p = discover_game(override=os.environ.get('FAM3D_GAME_ROOT')).parents[2] / 'Content/Paks/PUKEY_GODDESS_SHOT_TRICK-Windows.utoc'
d = p.read_bytes()
TOCHASH = '6a4290fe24af158daa1630ae76bb4a34b855ae01df088b4e911c7aec40ba89e0'
if hashlib.sha256(d).hexdigest() != TOCHASH:
    raise ValueError('Unsupported game archive. This build targets Steam 27430232 only.')
u=lambda off: struct.unpack_from('<I',d,off)[0]
n=u(24); m=u(28); ib=144+22*n+4*(u(84)+u(96)); idir=ib+12*m+u(36)*u(40)
cur=idir+4+u(idir)
def getarr(fmt):
 global cur
 sz=struct.calcsize(fmt)
 cnt=u(cur); cur+=4
 ar=list(struct.iter_unpack(fmt,d[cur:cur+cnt*sz]))
 cur+=cnt*sz
 return ar
dirs=getarr('<iiii')
files=getarr('<iii')
names=[]
for _ in range(u(cur)):
 cur+=4
 l=struct.unpack_from('<i',d,cur)[0]
 cur+=4
 names.append(d[cur:cur+l-1].decode() if l>0 else d[cur:cur-2*l-2].decode('utf16'))
 cur+=(l if l>0 else -2*l)-4
paths={}
def visit(i,path):
 while i!=-1:
  j,k,i,v=dirs[i]
  full=path+(names[j]+'/' if j!=-1 else '')
  if k!=-1:visit(k,full)
  while v!=-1:
   name,v,idx=files[v]
   paths[idx]=(full+names[name]).replace('PUKEY_GODDESS_SHOT_TRICK/Content/Bacchus/','')
visit(0,'')
def loc(i):
 x=144+12*n+i*10
 return int.from_bytes(d[x:x+5],'big'),int.from_bytes(d[x+5:x+10],'big')
def blocks(i):
 a,b=loc(i)
 for j in range(a//65536,(a+b+65535)//65536):
  x=ib+j*12
  yield [int.from_bytes(d[x+y:x+z],'little') for y,z in [(0,5),(5,8),(8,11),(11,12)]]

# No network or Node runtime needed. Oodle is already next to the local retoc tool.
_decompress = ctypes.WinDLL(str(tool_dir / 'oo2core_9_win64.dll')).OodleLZ_Decompress
_ptr, _size, _int = ctypes.c_void_p, ctypes.c_ssize_t, ctypes.c_int
_decompress.argtypes = [_ptr, _size, _ptr, _size, _int, _int, _int, _ptr, _size,
                        _ptr, _ptr, _ptr, _size, _int]
_decompress.restype = _size
methods = [b'None'] + [d[ib + 12*m + i*u(40):ib + 12*m + (i+1)*u(40)].rstrip(b'\0')
                      for i in range(u(36))]

def get(ids):
    result = {}
    with p.with_suffix('.ucas').open('rb') as src:
        for i in ids:
            if not 0 <= i < n:
                raise IndexError(i)
            start, length = loc(i)
            buf = bytearray()
            for off, packed, size, method in blocks(i):
                src.seek(off)
                data = src.read(packed)
                if len(data) != packed or size > 65536:
                    raise ValueError(f'Invalid block for {i}')
                if method == 0:
                    if packed != size:
                        raise ValueError(f'Invalid raw block for {i}')
                    buf.extend(data)
                elif methods[method] == b'Oodle':
                    dst = ctypes.create_string_buffer(size + 64)
                    got = _decompress(data, packed, dst, size, 1, 0, 0, None, 0,
                                      None, None, None, 0, 3)
                    if got != size:
                        raise ValueError(f'Unexpected decompressed size for {i}: {got}')
                    buf.extend(dst.raw[:size])
                else:
                    raise ValueError(f'Unsupported block method {methods[method]!r}')
            skip = start % 65536
            result[i] = bytes(buf[skip:skip + length])
            if len(result[i]) != length:
                raise ValueError(f'Short read for {i}')
    return result

def nmap(b,pos=60):
 n,size=struct.unpack_from('<II',b,pos)
 start=pos+16+8*n
 ptr=start+n*2; ret=[]
 for i in range(n):
  l=int.from_bytes(b[start+2*i:start+2*i+2],'big')
  w=(l&32767)*(2 if l>>15 else 1)
  ret.append(b[ptr:ptr+w].decode('utf-16-le' if l>>15 else 'utf8'));ptr+=w
 assert ptr-start-n*2==size
 return ret
def deps(b):
 start=struct.unpack_from('<I',b,48)[0]
 if start>=struct.unpack_from('<I',b,4)[0]:return []
 return [x.replace('/Game/Bacchus/','') for x in nmap(b,start)]

def ex(b):
 nm=nmap(b); start,end=struct.unpack_from('<II',b,32)
 pos=struct.unpack_from('<I',b,4)[0]
 for j in range(start,end,72):
  offset,size,k,num,parent=struct.unpack_from('<QQIIi',b,j)
  yield (j,nm[k],pos+offset,size,b[pos+offset:pos+offset+size])
