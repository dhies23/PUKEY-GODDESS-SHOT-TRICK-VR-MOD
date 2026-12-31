from build import *
FACE_COUNT=11
parts=['BarRoom','Tail000']+[s+str(i).zfill(3) for s in ['Head','Eyes'] for i in range(FACE_COUNT)]
parts += [s+str(i).zfill(3) for s in ['LegL','LegR'] for i in range(47)]+['Torso00']
arm_keys=['Arms%03d'%i for i in range(67)]
def path_for(key):return '/Game/Fam3D/'+key+'/Plane'
def mesh(b,key,v,norm,tex,indices):

 j,k,pos,w,original=list(ex(b))[-1]
 assert k=='Plane' and w==951 and pos+w+4==len(b)
 v=v.copy()
 if key=='BarRoom':
  # Preserve the placed component orientation and center. Lock the foot line in the tick graph.
  v[:,1]-=6.18
  v*=np.array([1,-1,-1])*33.2/np.array([2.22,4.312,2.22])
  norm=normalize(norm*[2.22,-4.312,-2.22])
 else:
  pivot=[0,7.08,.61] if key=='Tail000' else [0,10.35,-.1]
  if key=='Torso00' or key.startswith('Arms'):pivot=[0,8.36,-.41]
  if key.startswith('Leg'):pivot=[0,0,0]
  v=(v-pivot)[:,[0,2,1]]*[33.2,-33.2,33.2]
  norm=normalize(norm[:,[0,2,1]]*[1,-1,1])
 tg=np.cross(np.where((abs(norm[:,1])>.97)[:,None],[0,0,1],[0,1,0]),norm)
 tn=np.column_stack([normalize(tg),np.ones(len(v)),norm,np.ones(len(v))])
 tangent=np.rint(tn*127).astype('i1')
 uv=np.tile(tex,(1,2)).astype('<f2')
 # UE static mesh winding is opposite to the PMX front face.
 idx=indices[:,[0,2,1]].astype('<u4')
 assert idx.max()==len(v)-1
 head=bytearray(original[:249]);tail=bytearray(original[447:])
 N=len(v); M=idx.size
 put(head,145,'I',M//3);put(head,153,'I',N-1)
 ext=np.max(abs(v),axis=0)+.5
 for arr,at in [(head,57),(head,201),(tail,804-447)]:put(arr,at,'4d',*ext,np.linalg.norm(ext))
 stream=pack('BB4I',5,8,12,N,12,N)+v.astype('<f4').tobytes()
 stream+=pack('BB6I',5,0,2,N,0,0,8,N)+tangent.tobytes()+pack('2I',4,N*2)+uv.tobytes()
 stream+=original[413:423]+pack('3I',1,1,M*4)+idx.tobytes()
 put(tail,523-447,'I',N*28+M*4)
 body=head+stream+tail
 name=path_for(key)
 assert len(name)==len(base)
 oldhash=pack("Q",CityHash64(base.lower().encode()))
 newhash=pack("Q",CityHash64(name.lower().encode()))
 header=bytearray(b[:pos].replace(base.encode(),name.encode()).replace(oldhash,newhash));put(header,j+8,'Q',len(body))
 print(key,N,M//3)
 return bytes(header+body+b[-4:])
