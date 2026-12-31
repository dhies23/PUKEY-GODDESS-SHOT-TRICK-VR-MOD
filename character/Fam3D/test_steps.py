"""Regression check for generated UE footwork instructions and their jump destinations."""
import animation as an
from blueprint import *
import math, operator, tempfile, collections

from build_solid import out, tag

cap = soft = side_look = solid = True
trace={}
graph,_=an.compile_graph(trace,cap=cap,soft=soft,side_look=side_look,solid=solid)
# Check the actual cooked graph against the test input.
with tempfile.TemporaryDirectory(dir=work) as tmp:
 folder=pathlib.Path(tmp)/'readback'
 subprocess.run([retoc,'unpack-raw',out/(tag+'.utoc'),folder],check=True)
 asset=(folder/'chunks'/(original_id(156).hex()+'00000001')).read_bytes()
 assert list(ex(asset))[2][-1]==graph
 assert level2(get([5470])[5470])==(folder/'chunks'/(original_id(5470).hex()+'00000001')).read_bytes()
names={idx:key for key,idx in scripts.items()}
def resolve_ref(i):return names[an.imports[-i-1]].split('.')[-1]
func={'FClamp':lambda v,l,h:max(l,min(h,v)),'Sin':math.sin,'Add_DoubleDouble':operator.add,
'Multiply_DoubleDouble':operator.mul,'Subtract_DoubleDouble':operator.sub,'Greater_DoubleDouble':operator.gt,
'Less_DoubleDouble':operator.lt,'NotEqual_DoubleDouble':operator.ne}
func.update(DegCos=lambda v:math.cos(math.radians(v)),DegAtan2=lambda y,x:math.degrees(math.atan2(y,x)))
labels=trace['labels']
start=labels['range' if side_look else 'angles' if cap else 'tracking'];end=labels['done']
ops={};pc=trace['entry']
for op in trace['code']:
 if start<=pc<end:ops[pc]=(op.b,pc+op.n)
 pc+=op.n
slots=trace['slots']
meshes={v.b:k for k,v in trace['assets'].items()}
class Footwork:
 def __init__(self):
  self.vars=collections.defaultdict(float);self.active=[0,0];self.steps=[];self.updates=0
  self.blink=[0,0]
  self.hands=16
 def tick(self,dt,focus,body=None,look=1,height=187,distance=150,touch=''):
  self.reads=0
  vs=self.vars
  vs[slots['dt']]=dt;vs[slots['direction']]=focus;vs[slots['t']]+=dt
  if look is not None:vs[slots['look']]=look
  if cap:
   vs[5,0]=-distance*math.sin(math.radians(focus))
   vs[6,0]=distance*math.cos(math.radians(focus))
   vs[7,0]=height
   vs[slots['distance']]=distance
  if body is not None:vs[slots['focus']]=focus;vs[slots['body']]=body
  def expr():
   tok=f.read(1)[0]
   if tok==0:
    count,k,num,owner=struct.unpack('<4i',f.read(16));assert count==1 and owner==3
    return vs[k,num]
   if tok==0x38:
    assert f.read(1)==bytes([3])
    return expr()
   if tok==0x1e:return struct.unpack('<f',f.read(4))[0]
   if tok==0x37:return struct.unpack('<d',f.read(8))[0]
   if tok==0x1f:
    return b''.join(iter(lambda:f.read(1),b'\x00')).decode('ascii')
   if tok==0x68:
    fn=resolve_ref(struct.unpack('<i',f.read(4))[0]);vals=[]
    while f.getbuffer()[f.tell()]!=22:vals.append(expr())
    f.read(1)
    if fn in ['MakeVector','MakeRotator']:return tuple(vals)
    if fn=='ProjectContentDir':return 'Content/'
    if fn=='Concat_StrStr':return ''.join(vals)
    if fn=='FileExists':
     self.reads+=1
     assert vals[0] in ['Content/Paks/~mods/PukeVR_FamPat'+c+'.flag' for c in 'LRHC']
     return vals[0][-6] in touch
    if fn=='DegSin':return math.sin(math.radians(vals[0]))
    return func[fn](*vals)
   raise ValueError(tok)
  pc=start if body is None else labels['footBegin']
  if side_look and body is None and look is not None:pc=labels['angles']
  blink_code=False
  for step in range(480):
   if pc==end:break
   if pc>=labels['balanced'] and not blink_code and not (soft and labels['handStart']<=pc<labels['handDone']):
    data,nextpc=ops[pc]
    if data[0]!=15:
     if pc>=labels['handDone']:raise ValueError(pc)
     pc=nextpc;continue
    if struct.unpack_from('<ii',data,5)==slots['phase']:blink_code=True
   if pc==labels['tracked']:pc=labels['footBegin']
   if pc==end:break
   data,pc=ops[pc];f=io.BytesIO(data);tok=f.read(1)[0]
   if tok==15:
    dst=f.read(16);assert f.read(1)==b'\x00' and f.read(16)==dst
    k,num=struct.unpack_from('<ii',dst,4);vs[k,num]=expr()
   elif tok in (6,7):
    addr=struct.unpack('<I',f.read(4))[0]
    if tok==6 or not expr():pc=addr
   elif tok==25:
    assert f.read(1)==b'\x00';slot=struct.unpack_from('<ii',f.read(16),4)
    f.read(12);assert f.read(1)==b'\x1c' and resolve_ref(struct.unpack('<i',f.read(4))[0])=='SetStaticMesh'
    key=meshes[f.read(5)];assert f.read(1)==bytes([22])
    if soft and slot==slots['arms']:
     assert key.startswith('Arms') and not f.read()
     self.hands=int(key[-3:])
     continue
    if blink_code:
     side=[slots['head'],slots['eyes']].index(slot)
     assert key[:4]==['Head','Eyes'][side] and not f.read()
     self.blink[side]=int(key[-3:])
     continue
    side=[slots['legL'],slots['legR']].index(slot)
    assert key[:4]==['LegL','LegR'][side]
    stage=int(key[-3:]);self.updates+=1
    assert stage!=self.active[side] and self.active[1-side]==0
    if not self.active[side]:self.steps.append(side)
    if stage:assert (stage<24)==bool(vs[slots['pending']])
    self.active[side]=stage
   else:raise ValueError(tok)
   assert not f.read()
  assert pc==end
  if soft:assert self.hands==vs[slots['handPrev']]+16==int(vs[slots['poseIndex']])
  assert self.blink[0]==self.blink[1]==vs[slots['last']]
  if vs[slots['phaseStep']]==0:assert self.active==[0,0]
 def check(self):
  v=self.vars
  assert v[slots['phaseStep']]==v[slots['pending']]==v[slots['liftStage']]==0
  assert v[slots['leftYaw']]==v[slots['rightYaw']]
  assert len(self.steps)%2==0 and all(a!=b for a,b in zip(self.steps[::2],self.steps[1::2]))
  assert self.active==[0,0]
