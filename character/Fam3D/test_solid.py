"""Check 008's cooked visibility/collision branches and the bar clearance."""
import io,struct,math
from test_steps import (asset,trace,slots,labels,resolve_ref,nmap,offsets,
                        an,get,ex,level2,pack,original_id)

names=nmap(asset)
assert names[-2:]==['bHidden','bHiddenInGame']
a=offsets(asset)
assert asset[a[7]:a[8]]==b''.join(pack('Q',i) for i in an.imports)
ops={}
pc=trace['entry']
for op in trace['code']:
 ops[pc]=(op.b,pc+op.n)
 pc+=op.n
parts=['head','eyes','tail','legL','legR','torso','arms']
fields={slots[s]:s for s in parts+['capsule','state','player','collider','gap','patAge','release','recent','wink','contactL','contactR','poll','joy','petSide','near','invite','contactPalm','raisePalm','impact','pressed']}

class Replay:
 def __init__(self):
  self.v={slots[k]:k for k in parts+['capsule']}
  self.v[slots['state']]=0
  self.visible={k:True for k in parts}
  self.enabled,self.response=1,1
  self.calls=[]
 def tick(self,hide='',distance=160,radius=34):
  self.calls.clear()
  def read(fmt):return struct.unpack('<'+fmt,f.read(struct.calcsize('<'+fmt)))
  def field():
   n,idx,num,owner=read('4i')
   assert n==1
   return idx,num,owner
  def expr(ob='actor'):
   tok=read('B')[0]
   if tok in (0,1):
    idx,num,owner=field()
    if tok==0:
     assert owner==3
     return self.v[idx,num]
    if owner==1:
     assert names[idx] in ('Plane','DefaultSceneRoot')
     return names[idx]
    if owner==-7:
     assert names[idx]=='bHidden' and ob=='actor'
     return hide=='actor'
    assert owner==-15 and names[idx]=='bHiddenInGame'
    return hide==ob+'Hidden'
   if tok==0x19:
    target=expr()
    skip,null,owner=read('3I')
    assert skip>0 and not null and not owner
    return expr(target)
   if tok==0x37:return read('d')[0]
   if tok==0x1d:return read('i')[0]
   if tok==0x24:return read('B')[0]
   if tok==0x17:return 'actor'
   if tok==0x20:return resolve_ref(read('i')[0])
   if tok in (0x27,0x28):return tok==0x27
   assert tok in (0x68,0x1c),tok
   fn=resolve_ref(read('i')[0])
   args=[]
   while f.getbuffer()[f.tell()]!=22:args.append(expr())
   f.read(1)
   if fn=='IsValid':return args[0] is not None
   if fn=='IsVisible':return hide!=ob
   if fn=='Not_PreBool':return not args[0]
   if fn=='Greater_DoubleDouble':return args[0]>args[1]
   if fn=='Add_DoubleDouble':return sum(args)
   if fn=='Conv_FloatToDouble':return float(args[0])
   if fn=='GetPlayerCharacter':
    assert args==['actor',0]
    return 'player' if radius else None
   if fn=='GetComponentByClass':
    assert args==['CapsuleComponent'] and ob=='player'
    return 'collider'
   if fn=='GetScaledCapsuleRadius':return {'collider':radius,'capsule':14}[ob]
   if fn=='K2_GetComponentLocation':return {'collider':(0,distance,90),'capsule':(0,0,113)}[ob]
   if fn=='Vector_Distance2D':return math.dist(args[0][:2],args[1][:2])
   self.calls.append((ob,fn,args))
   if fn=='SetVisibility':
    assert ob in parts and args[1]==False
    self.visible[ob]=args[0]
   elif fn=='SetHiddenInGame':assert ob in parts and args==[False,False]
   elif fn=='SetCollisionEnabled':
    assert ob=='capsule'
    self.enabled=args[0]
   elif fn=='SetCollisionResponseToChannel':
    assert ob=='capsule' and args==[2,2]
    self.response=args[1]
   else:raise AssertionError(fn)
  pc=labels['animate']
  for step in range(100):
   if pc in (labels['motion'],labels['done']):break
   buf,pc=ops[pc]
   f=io.BytesIO(buf)
   tok=read('B')[0]
   if tok in (6,7):
    addr=read('I')[0]
    if tok==6 or not expr():pc=addr
   elif tok in (0x5f,15):
    if tok==15:dst=field()
    assert read('B')[0]==0
    k,n,o=field()
    assert (k,n) in fields and o==3
    if tok==15:assert dst==(k,n,o)
    self.v[k,n]=expr()
   else:
    f.seek(0)
    expr()
   assert not f.read()
  assert pc==labels['done' if hide else 'motion']
  assert all(v==bool(not hide) for v in self.visible.values())
  if hide:assert self.enabled==0
  return self.enabled==1 and self.response==2

for radius in [30,34,42]:
 for mode in ['actor','Plane','PlaneHidden','DefaultSceneRoot','DefaultSceneRootHidden']:
  s=Replay()
  assert not s.tick(mode)
  assert not s.tick(mode) and not s.calls
  assert not s.tick(radius=None)
  assert not s.tick(distance=0,radius=radius)
  assert not s.tick(distance=radius+14,radius=radius)
  assert s.tick(distance=radius+15,radius=radius)
  assert s.tick(distance=radius+14,radius=radius) and not s.calls
  assert not s.tick(mode)
  assert s.tick()
  assert s.tick() and not s.calls
assert Replay().tick()
print('All seven added components followed actor, plane and root. Hide/reveal, clearance and stable states passed.')

level=level2(get([5470])[5470])
def one(data,name):return next(x for j,k,p,w,x in ex(data) if name==k)
root=one(level,'DefaultSceneRoot')
_,y,_,sx,sy,sz=struct.unpack_from('<6d',root,9)
half,r=struct.unpack_from('<ff',one(level,'Capsule'),10)
assert (half*sz,r*min(sx,sy,sz))==(100,14)
assert one(level,'Box')==one(get([5470])[5470],'Box')
env=get([5450])[5450]
shelf=one(get([5211])[5211],'SM_Shelf01')
_,cy,_,_,ey,_,_=struct.unpack_from('<7d',shelf,80)
transform=pack('6d',0,-367,43,1.13,1.13,1.13)
assert transform in env
rear=y-14-(-367+1.13*(cy+ey))
assert rear>2*42
print('Rear gap to shelf bounds: %.1f cm. Capsule radius 14 cm. Event box unchanged.'%rear)
