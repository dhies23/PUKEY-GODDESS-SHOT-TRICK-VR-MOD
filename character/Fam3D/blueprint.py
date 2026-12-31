import animation as anim
from animation import *
def blueprint(cap=False,soft=False,side_look=False,solid=False):
 graph,entry=compile_graph(cap=cap,soft=soft,side_look=side_look,solid=solid)
 mesh_keys=parts[1:]+(arm_keys if soft else [])
 b=rename(bp0)
 a=list(offsets(b))
 header=bytearray(b[:a[7]])
 if solid:
  # Append the two native visibility field names without renumbering existing
  # properties or changing the alignment of the package's import tables.
  def batch(items):
   return (pack('IIQ',len(items),sum(map(len,items)),0xc1640000)
           +b''.join(pack('Q',CityHash64(z.lower().encode())) for z in items)
           +b''.join(struct.pack('>H',len(z)) for z in items)+''.join(items).encode())
  old=nmap(b)
  start=60
  end=start+len(batch(old))
  assert header[start:end]==batch(old)
  header[start:end]=batch(old+visibility_fields)
  shift=len(header)-a[7]
  assert shift==40
  a[6]+=shift
  a[7]+=shift
 im=b''.join(pack('Q',i) for i in anim.imports)
 entries=bytearray(b[a[8]:a[9]])
 bundle=b[a[9]:a[10]]
 dep=bytearray(b[a[10]:a[11]])
 extras=len(mesh_keys)
 # Add hard dependencies on mesh exports for the generated animation graph.
 put(dep,40+12,'I',2+extras)
 for i in range(3,11):
  put(dep,20*i,'I',struct.unpack_from('<I',dep,20*i)[0]+extras)
 depentries=b[a[11]:a[11]+14*4]+b''.join(pack('i',-66-i) for i in range(extras))+b[a[11]+14*4:a[12]]
 names=nmap(b,a[12])+[path_for(k) for k in mesh_keys]
 ns=pack('IIQ',len(names),sum(map(len,names)),0xc1640000)
 ns+=b''.join(pack('Q',CityHash64(z.lower().encode())) for z in names)
 ns+=b''.join(struct.pack('>H',len(z)) for z in names)+''.join(names).encode()+bytes(len(names)*4)
 assert ns[16:40]==b[a[12]+16:a[12]+40]
 payload=bytearray()
 for i,(j,k,off,size,x) in enumerate(ex(b)):
  if i==2:x=graph
  if k=='ReceiveTick':
   assert struct.unpack_from('<I',x,109)[0]==10
   x=x[:109]+pack('I',entry)+x[113:]
  put(entries,72*i,'QQ',len(payload),len(x))
  payload.extend(x)
 a[8]=len(header)+len(im);a[9]=a[13]=a[14]=a[8]+len(entries)
 a[10]=a[9]+len(bundle);a[11]=a[10]+len(dep);a[12]=a[11]+len(depentries);a[1]=a[12]+len(ns)
 put(header,0,'15I',*a)
 result=bytes(header+im+entries+bundle+dep+depentries+ns+payload+b[-4:])
 assert len(result)==a[1]+len(payload)+4 and nmap(result,a[12])==names and len(list(ex(result)))==11
 return result
def package(i):return H(path_for(i)) if type(i)==str else original_id(i)
def filepath(i):return 'PUKEY_GODDESS_SHOT_TRICK/Content/'+(path_for(i)[6:]+'.uasset' if type(i)==str else 'Bacchus/'+paths[i])
def level2(data):
 buf=bytearray(level(data))
 j,k,v,w,x=next(o for o in ex(data) if o[1]=='Capsule')
 assert struct.unpack_from('<ff',x,10)==(200.,60.)
 put(buf,v+14,'f',28.)
 assert next(e for e in ex(buf) if e[1]=='Box')[-1]==next(e for e in ex(data) if e[1]=='Box')[-1]
 return bytes(buf)

def header2(ids,header,container,keys,graph,ink):
 count=struct.unpack_from('<I',header,16)[0];off=20+count*8
 fixed=bytearray(16*len(ids));extra=bytearray()
 for j,i in enumerate(ids):
  key=2754 if type(i)==str else i
  item=(header.index(original_id(key),20,off)-20)//8
  start=off+4+item*16
  cnt,rel,shader,_=struct.unpack_from('<4I',header,start)
  assert not shader
  if cnt:
   refs=header[start+rel:start+rel+cnt*8]
   if type(i)==str:
    assert refs==H('/Engine/EngineMaterials/WorldGridMaterial')
    refs=H(ink)
   if i==156:
    refs=refs.replace(original_id(2754),package('BarRoom'))+b''.join(package(s) for s in keys[1:])
    bp=mod_bp if graph is None else graph
    assert refs==b''.join(H(name) for name in nmap(graph,struct.unpack_from('<I',graph,48)[0]))
   put(fixed,j*16,'II',len(refs)//8,len(fixed)+len(extra)-j*16);extra.extend(refs)
 data=header[:8]+H(container)+pack('I',len(ids))+b''.join(map(package,ids))
 data+=pack('I',len(fixed)+len(extra))+fixed+extra+bytes(20)
 return data+pack('QQI',len(data)+16,4,0)
