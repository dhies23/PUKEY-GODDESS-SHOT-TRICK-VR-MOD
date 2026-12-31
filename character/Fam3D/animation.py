from build import *
gd=(work / 'format/chunks/000000000000000000000005').read_bytes()
names0=nmap(gd,0); q=16+len(names0)*10+struct.unpack_from('<I',gd,4)[0]
objs={id:(names0[nm&0x3fffffff],parent) for nm,num,id,parent,cdo in struct.iter_unpack('<IIQQQ',gd[q+4:])}
def resolve(id):
 if id not in objs:return str(hex(id))
 s,pr=objs[id]
 return resolve(pr)+'.'+s if pr in objs else s
scripts={resolve(id).removeprefix('/Script/Engine.'):id for id in objs}
bp0=get([156])[156]
def offsets(b):return struct.unpack_from('<15I',b)

from parts import parts,path_for,arm_keys
# A fragment stores its cooked representation and Unreal's in-memory script size.
class Expr:
 def __init__(self,b=b'',n=None):
  self.b=b;self.n=len(b) if n is None else n
 def __add__(self,x):return mathop('Add_DoubleDouble',self,x)
 def __radd__(self,x):return self+x
 def __sub__(self,x):return mathop('Subtract_DoubleDouble',self,x)
 def __rsub__(self,x):return mathop('Subtract_DoubleDouble',x,self)
 def __mul__(self,x):return mathop('Multiply_DoubleDouble',self,x)
 def __rmul__(self,x):return self*x
def join(*aa):
 out=[];size=0
 for x in aa:
  if isinstance(x,int):x=Expr(bytes([x]))
  if isinstance(x,bytes):x=Expr(x)
  out.append(x.b);size+=x.n
 return Expr(b''.join(out),size)
def arg(x):return x if isinstance(x,Expr) else join(0x37,pack('d',x))
def i32(v):return join(0x1d,pack('i',v))
def ref(index):return Expr(pack('i',index),8)
def field(idx,num=0,owner=3):return Expr(pack('4i',1,idx,num,owner),8)
def readvar(idx,num=0):return join(0,field(idx,num))
def instance(idx):return join(1,field(idx,0,1))
def obj(index):return join(0x20,ref(index))
def vec(x=0,y=0,z=0):
 if not any(isinstance(v,Expr) for v in (x,y,z)):return join(0x23,pack('3d',x,y,z))
 return mathop('MakeVector',x,y,z)
def rot(roll=0,pitch=0,yaw=0):
 if not any(isinstance(v,Expr) for v in (roll,pitch,yaw)):return join(0x22,pack('3d',pitch,yaw,roll))
 # UE5.8 MakeRotator still takes three floats, despite FRotator using doubles.
 f32=lambda v:join(0x38,3,v) if isinstance(v,Expr) else join(0x1e,pack("f",v))
 return mathop('MakeRotator',f32(roll),f32(pitch),f32(yaw))
def trans(v,r,sc=None):return mathop('MakeTransform',v,r,sc if sc is not None else vec(1,1,1))
TRUE=join(0x27);FALSE=join(0x28);SELF=join(0x17)
def native(name):
 id=scripts[name]
 if id not in imports:imports.append(id)
 return ref(-1-imports.index(id))
def call(name,*args):
 return join(0x1c,native(name),*[arg(v) for v in args],0x16)
def mathop(name,*args):
 if '.' not in name:name='KismetMathLibrary.'+name
 return join(0x68,native(name),*[arg(v) for v in args],0x16)
def ctx(ob,name,*args):
 op=call(name,*args)
 return join(0x19,ob,pack('I',op.n),bytes(8),op)
def sin(x):return mathop('Sin',x)
def clamp(x,a,b):return mathop('FClamp',x,a,b)
def choose(c,yes,no):return mathop('SelectObject',yes,no,c)
def lt(a,b):return mathop('Less_DoubleDouble',a,b)
def gt(a,b):return mathop('Greater_DoubleDouble',a,b)
def setprop(idx,num,val):
 fld=field(idx,num)
 if idx==24:return join(0x5f,0,fld,val)
 return join(0x0f,fld,0,fld,arg(val))
visibility_fields=['bHidden','bHiddenInGame']

def compile_graph(debug=None,cap=False,soft=False,side_look=False,solid=False):
 assert not solid or side_look
 assert not side_look or (cap and soft)
 global imports
 a=offsets(bp0)
 imports=[k[0] for k in struct.iter_unpack('<Q',bp0[a[7]:a[8]])]
 assets={}
 for j,key in enumerate(parts[1:]+(arm_keys if soft else [])):
  imports.append(0x8000000000000001|((j+3)<<32))
  assets[key]=obj(-len(imports))
 original=list(ex(bp0))[2][-1]
 assert original[1314:1322]==pack('II',1694,2362) and original[3681:3684]==b'\x04\x0b\x53'
 # Add typed persistent locals to this instance's Ubergraph frame.
 prop=bytearray()
 extra=[]
 def var(kind=26):
  at,length={26:(1130,43),24:(715,47),14:(245,47),13:(386,47)}[kind]
  num=100+len(extra)
  item=bytearray(original[at:at+length]);assert struct.unpack_from('<I',item,8)[0]==kind
  put(item,12,'I',num);prop.extend(item);extra.append((kind,num))
  e=readvar(kind,num);e.slot=(kind,num)
  return e
 code=[];labels={};jumps=[];entry=1693
 def emit(op):code.append(op)
 def here():return entry+sum(o.n for o in code)
 def mark(key):labels[key]=here()
 def go(key,unless=None):
  jumps.append((len(code),key))
  emit(join(6 if unless is None else 7,bytes(4),unless or b''))
 def assign(e,val):emit(setprop(*e.slot,val))
 def temp(val,kind=26):
  x=var(kind);assign(x,val);return x
 plane=instance(43)
 def move(ob,v,r):
  emit(ctx(ob,'SceneComponent.K2_SetRelativeLocationAndRotation',v,r,FALSE,readvar(23),FALSE))
 def scale(ob,v):
  emit(ctx(ob,'SceneComponent.SetRelativeScale3D',v))
 def setmesh(ob,asset):emit(ctx(ob,'StaticMeshComponent.SetStaticMesh',asset))
 def valid(ob):return mathop('KismetSystemLibrary.IsValid',ob)
 mat=var(24)
 def component(ob,key):
  assign(ob,call('Actor.AddComponentByClass',obj(-18),FALSE,join(0x2b,pack("10d",0,0,0,1,0,0,0,1,1,1)),FALSE))
  emit(ctx(ob,'SceneComponent.SetMobility',join(0x24,2)))
  emit(ctx(ob,'PrimitiveComponent.SetCollisionEnabled',join(0x24,0)))
  emit(ctx(ob,'PrimitiveComponent.SetCastShadow',FALSE))
  setmesh(ob,assets[key])
  emit(ctx(ob,'PrimitiveComponent.SetMaterial',i32(0),mat))
 head,eyes,tail=var(24),var(24),var(24)
 patAge,release,recent,wink,contactL,contactR,poll,joy,petSide,near=[var() for _ in range(10)]
 patState=(patAge,release,recent,wink,contactL,contactR,poll,joy,petSide,near)
 invite,contactPalm,raisePalm,impact,pressed=[var() for _ in range(5)]
 patState+=(invite,contactPalm,raisePalm,impact,pressed)
 legL,legR,torso=var(24),var(24),var(24)
 if soft:arms=var(24)
 if solid:
  state=var() # 0 initial, -1 hidden, 1 waiting for clearance, 2 solid
  go('missingPlane',valid(plane))
 else:go('done',valid(plane))
 go('init',valid(head));go('animate')
 mark('init')
 assign(mat,ctx(plane,'PrimitiveComponent.GetMaterial',i32(0)))
 emit(ctx(plane,'PrimitiveComponent.SetCollisionEnabled',join(0x24,0)))
 capsule=temp(call('Actor.GetComponentByClass',join(0x20,native('CapsuleComponent'))),24)
 go('noCapsule',valid(capsule))
 emit(ctx(capsule,'PrimitiveComponent.SetCollisionResponseToChannel',join(0x24,2),join(0x24,1)))
 mark('noCapsule')
 for ob,key in zip([head,eyes,tail,legL,legR,torso],['Head000','Eyes000','Tail000','LegL000','LegR000','Torso00']):component(ob,key)
 if soft:component(arms,'Arms016')
 for shoe in (legL,legR):
  emit(ctx(shoe,'SceneComponent.K2_SetRelativeLocation',vec(0,0,10.424),FALSE,readvar(23),FALSE))
 mark('animate')
 if solid:
  # Read the original actor and component flags; never write the game's
  # visibility source, event volume or actor-wide collision switch.
  root=instance(29)
  hidden,hiddenGame=range(len(nmap(bp0)),len(nmap(bp0))+2)
  assert imports[6]==scripts['Actor'] and imports[14]==scripts['SceneComponent']
  def component_hidden(ob):
   op=join(1,field(hiddenGame,owner=-15))
   return join(0x19,ob,pack('I',op.n),bytes(8),op)
  def overridden(flag):
   return mathop('Not_PreBool',flag)
  def show_parts(flag):
   for ob in (head,eyes,tail,legL,legR,torso,arms):
    emit(ctx(ob,'SceneComponent.SetVisibility',TRUE if flag else FALSE,FALSE))
    if flag:emit(ctx(ob,'SceneComponent.SetHiddenInGame',FALSE,FALSE))
  go('hideParts',overridden(join(1,field(hidden,owner=-7))))
  for ob in (plane,root):
   go('hideParts',valid(ob))
   go('hideParts',ctx(ob,'SceneComponent.IsVisible'))
   go('hideParts',overridden(component_hidden(ob)))
  go('showParts',gt(state,1.5))
  go('motion')
  mark('showParts')
  go('restoreParts',gt(state,.5))
  go('clearance')
  mark('restoreParts')
  show_parts(True)
  assign(state,1)
  mark('clearance')
  go('motion',valid(capsule))
  # Two overlapping capsules must be allowed to separate on spawn/reveal.
  player=temp(mathop('GameplayStatics.GetPlayerCharacter',SELF,i32(0)),24)
  go('motion',valid(player))
  collider=temp(ctx(player,'Actor.GetComponentByClass',join(0x20,native('CapsuleComponent'))),24)
  go('motion',valid(collider))
  def radius(ob):
   return mathop('Conv_FloatToDouble',ctx(ob,'CapsuleComponent.GetScaledCapsuleRadius'))
  gap=temp(mathop('Vector_Distance2D',ctx(collider,'SceneComponent.K2_GetComponentLocation'),
                  ctx(capsule,'SceneComponent.K2_GetComponentLocation')))
  go('motion',gt(gap,radius(collider)+radius(capsule)+.5))
  emit(ctx(capsule,'PrimitiveComponent.SetCollisionResponseToChannel',join(0x24,2),join(0x24,2)))
  emit(ctx(capsule,'PrimitiveComponent.SetCollisionEnabled',join(0x24,1)))
  assign(state,2)
  go('motion')
  mark('missingPlane')
  go('done',valid(head))
  mark('hideParts')
  go('done',gt(state,-.5))
  show_parts(False)
  for value in patState:assign(value,0)
  assign(state,-1)
  go('done',valid(capsule))
  emit(ctx(capsule,'PrimitiveComponent.SetCollisionEnabled',join(0x24,0)))
  go('done')
  mark('motion')
 emit(setprop(18,0,mathop('GameplayStatics.GetPlayerCameraManager',SELF,i32(0))))
 go('done',valid(readvar(18)))
 emit(setprop(14,0,ctx(readvar(18),'PlayerCameraManager.GetCameraLocation')))
 emit(setprop(21,0,call('Actor.K2_GetActorLocation')))
 delta=temp(mathop('Subtract_VectorVector',readvar(14),readvar(21)),14)
 emit(mathop('BreakVector',delta,readvar(5),readvar(6),readvar(7)))
 dx,dy,dz=[readvar(i) for i in (5,6,7)]
 dt=temp(clamp(mathop('Conv_FloatToDouble',readvar(40)),0,.08))
 t=var();assign(t,t+dt)
 def smooth(target,rate):
  v=var()
  assign(v,v+(target-v)*clamp(dt*rate,0,1))
  return v
 distance=temp(mathop('Vector_Distance2D',readvar(14),readvar(21)))
 mark('range')
 proximity=temp(clamp((365-distance)*(.00625),0,1))
 look=smooth(proximity*proximity*(3-2*proximity),4.8)
 mark('angles')
 direction=temp(mathop('DegAtan2',dx*(-1),dy) if cap else clamp(mathop('DegAtan2',dx*(-1),clamp(dy,1,5000)),-93,93))
 elevation=temp(clamp(mathop('DegAtan2',dz-187,clamp(distance,40,5000)),-20,16))
 # Let the eyes lead the neck, then let the shoulders catch up. Distances in cm.
 leftYaw,rightYaw,phaseStep,lastLeg,fromYaw,toYaw,liftStage=[var() for i in range(7)]
 pending=var();settle=var();leadDelay=var();transfer=var()
 mark('tracking')
 if cap:
  # Track on a continuous yaw axis. A rear crossing must not flip the head.
  def delta_angle(a):
   return mathop('DegAtan2',mathop('DegSin',a),mathop('DegCos',a))
  focus=var();engaged=var();home=var()
  go('checkExit',gt(look,.26 if side_look else .58))
  assign(engaged,1)
  mark('checkExit')
  go('selectAim',lt(look,.10 if side_look else .26))
  go('selectAim',gt(engaged,.5))
  assign(engaged,0)
  assign(home,toYaw-delta_angle(toYaw))
  mark('selectAim')
  aim=temp(home)
  go('focusAim',gt(engaged,.5))
  assign(aim,focus+delta_angle(direction-focus))
  # A sprint around the bar should not leave several revolutions queued up.
  # Use the committed landing as the reference, with rear hysteresis.
  lag=temp(aim-toYaw)
  go('focusAim',gt(lag*lag,205**2))
  assign(aim,toYaw+delta_angle(lag))
  mark('focusAim')
  # Four short damping substeps keep the gaze responsive at low frame rates.
  def follow(v,target,rate):
   a=temp(1-dt*(rate*.25))
   assign(v,target+(v-target)*(a*a*a*a))
   return v
  follow(focus,aim,24)
  neckAim=follow(var(),focus,10)
  stance=focus
  if side_look:
   # Keep a shoulder toward the bar. A sine offset preserves the continuous
   # yaw across +/-180 and vanishes when approaching from straight ahead.
   u=temp(clamp((distance-155)*(1/70),0,1))
   sideways=follow(var(),u*u*(3-2*u),15)
   stance=temp(focus-38*sideways*mathop('DegSin',focus))
   # Start turning the shoulders before letting the head turn independently.
   elapsed=var()
   assign(elapsed,engaged*clamp(elapsed+dt,0,.50))
   progress=temp(clamp((elapsed-.18)*3.125,0,1))
   lead=temp(engaged*sideways*(1-progress*progress*(3-2*progress)))
   shoulderAim=follow(var(),neckAim+sideways*(stance-neckAim),7)
   stepSide=var()
  else:shoulderAim=follow(var(),neckAim,7)
  pelvisAim=follow(var(),shoulderAim,6)
 else:
  focus=smooth(direction*look,15)
  neckAim=smooth(focus,10)
  shoulderAim=smooth(neckAim,7)
  pelvisAim=smooth(shoulderAim,5.5)
 sway=temp(sin(.87*t+.49*sin(.38*t)))
 planted=temp((leftYaw+rightYaw)*.5)
 goal=temp((pelvisAim if cap else .92*pelvisAim)+(1-look)*2.9*sway)
 limit=12 if cap else 16
 targetYaw=temp(planted+clamp(goal-planted,-limit,limit))
 body=var()
 if cap:
  assign(body,body+clamp((targetYaw-body)*10,-195,195)*dt)
 else:
  assign(body,body+clamp((targetYaw-body)*9,-129,129)*dt)
 mark('tracked')
 actorrot=temp(rot(yaw=body),13)
 emit(call('Actor.K2_SetActorRotation',actorrot,FALSE))
 # EX_JumpIfNot jumps on false. Reserve the second step for the opposite leg.
 mark('footBegin')
 weight=temp(0);lower=temp(0)
 go('legs',gt(dt,0))
 go('advanceStep',lt(phaseStep,.000001))
 go('newPair',gt(pending,.5))
 # Transfer weight across both planted feet before bringing the other foot in.
 handoff=.065 if cap else .115
 recovery=.19 if cap else .34
 assign(transfer,clamp(transfer-dt,0,handoff))
 assign(weight,(1-2*lastLeg)*4.2);assign(lower,1.85)
 go('legs',lt(transfer,.000001))
 assign(pending,0)
 assign(lastLeg,1-lastLeg)
 go('advanceStep')
 mark('newPair')
 assign(settle,clamp(settle-dt,0,recovery))
 go('legs',lt(settle,.000001))
 intended=temp((stance if cap else .92*focus)-leftYaw)
 turned=temp(body-leftYaw)
 if cap:
  # Narrow the dead zone on disengagement so the feet return to the bar.
  # Allow a pair begun in the side pose to realign when the player closes in.
  threshold=20+14*(1-sideways)*(1-stepSide) if side_look else 34
  go('cancelTurn',gt(intended*intended,16+engaged*(threshold*threshold-16)))
 else:go('cancelTurn',gt(intended*intended,400))
 go('cancelTurn',gt(intended*turned,0))
 go('cancelTurn',gt(turned*turned,4+engaged*32 if cap else 36))
 go('leadR',lt(intended,0))
 assign(lastLeg,0);go('prepare')
 mark('leadR');assign(lastLeg,1)
 mark('prepare')
 assign(leadDelay,leadDelay+dt)
 assign(weight,(2*lastLeg-1)*4.65);assign(lower,2.1)
 go('legs',gt(leadDelay,.105 if cap else .16))
 assign(leadDelay,0)
 span=94 if cap else 106
 if side_look:assign(stepSide,sideways*engaged)
 assign(fromYaw,leftYaw);assign(toYaw,fromYaw+clamp(intended,-span,span))
 assign(pending,1)
 go('advanceStep')
 mark('cancelTurn');assign(leadDelay,0);go('legs')
 mark('advanceStep')
 # Only extend the lead foot toward a moving target early in the arc.
 go('swing',gt(pending,.5))
 go('swing',lt(phaseStep,.53))
 change=temp(fromYaw+clamp((stance if cap else .92*focus)-fromYaw,-span,span)-toYaw)
 go('swing',gt(change*(toYaw-fromYaw),0))
 assign(toYaw,toYaw+clamp(change,-230*dt,230*dt))
 mark('swing')
 assign(phaseStep,clamp(phaseStep+dt*(2.5 if cap else 2.22-.22*pending),0,1))
 # Bias the first lift late and the recovery lift early using V4's own poses.
 arc=temp(phaseStep+(.82-1.55*pending)*phaseStep*(1-phaseStep)) if cap else phaseStep
 travel=temp(clamp((arc-.08)*1.19,0,1))
 foot=temp(fromYaw+(toYaw-fromYaw)*travel*travel*(3-2*travel))
 go('moveRight',lt(lastLeg,.5))
 assign(leftYaw,foot);go('lift')
 mark('moveRight');assign(rightYaw,foot)
 mark('lift')
 lift=temp(sin(arc*3.14159265))
 unload=temp(clamp((arc-.65)*2.86,0,1))
 assign(weight,(2*lastLeg-1)*(4.2+.45*pending)*(1-unload*unload*(3-2*unload)))
 assign(lower,(1.75+.35*pending)*(1-.81*lift))
 # Shared rest pose and 23 samples per arc. Binary dispatch bounds tick cost.
 stage=temp(arc*24+.5)
 frame=temp(0)
 go('dispatch',gt(stage,.999999))
 go('dispatch',lt(stage,24))
 assign(frame,stage+(1-pending)*23)
 mark('dispatch')
 def choose_frame(lo,hi):
  if lo<hi:
   mid=(lo+hi)//2
   go('above%d'%mid,lt(frame,mid+1))
   choose_frame(lo,mid);mark('above%d'%mid);choose_frame(mid+1,hi)
   return
  i=lo
  go('landing',mathop('NotEqual_DoubleDouble',liftStage,i))
  go('shoeR%d'%i,lt(lastLeg,.5))
  setmesh(legL,assets['LegL%03d'%i]);go('stage%d'%i)
  mark('shoeR%d'%i);setmesh(legR,assets['LegR%03d'%i])
  mark('stage%d'%i);assign(liftStage,i);go('landing')
 choose_frame(0,46)
 mark('landing');go('legs',gt(phaseStep,.999999))
 assign(phaseStep,0);assign(transfer,handoff);assign(settle,recovery)
 go('legs',lt(pending,.5))
 assign(leftYaw,toYaw);assign(rightYaw,toYaw)
 mark('legs')
 lean=smooth(weight,12);sink=smooth(lower,11)
 # Both hands publish only while touching. Skip filesystem calls at a distance.
 # Limit polling to 30 Hz even when the headset runs at 120+ Hz.
 mark('affection')
 def flag(side):
  name=join(0x1f,('Paks/~mods/PukeVR_FamPat'+side+'.flag').encode('ascii')+b'\0')
  path=mathop('KismetStringLibrary.Concat_StrStr',mathop('BlueprintPathsLibrary.ProjectContentDir'),name)
  return mathop('BlueprintPathsLibrary.FileExists',path)
 def damp(v,target,rate):
  assign(v,v+(target-v)*clamp(dt*rate,0,1))
 approach=temp(clamp((110-distance)*(1/48),0,1))
 damp(near,approach*approach*(3-2*approach),5.4)
 go('away',lt(distance,125))
 assign(poll,poll-dt)
 go('evaluate',lt(poll,.00001))
 assign(poll,1/30)
 for hand,sideName in [(contactL,'L'),(contactR,'R'),(invite,'H'),(contactPalm,'C')]:
  assign(hand,0)
  go('no'+sideName,flag(sideName))
  assign(hand,1)
  mark('no'+sideName)
 go('evaluate')
 mark('away')
 # A range exit ends the gesture immediately. Keep near, joy and petSide
 # alive so the torso and neck ease back instead of snapping to rest.
 for value in (contactL,contactR,poll,recent,patAge,release,wink,invite,contactPalm):assign(value,0)
 mark('evaluate')
 assign(recent,clamp(recent-dt,0,3))
 go('noPat',gt(contactL+contactR,.5))
 go('firstPat',gt(patAge,0))
 go('firstPat',lt(release,.15))
 go('keepPat')
 mark('firstPat')
 assign(patAge,0)
 assign(wink,0)
 go('keepPat',gt(recent,0))
 assign(wink,1+contactR)
 mark('keepPat')
 # Repeat response: 1/2 wink left/right, 3 soften both eyes. Latch the
 # two-hand response if the other glove arrives one poll later.
 go('agePat',gt(wink,.5))
 go('agePat',gt(contactL+contactR,1.5))
 assign(wink,3)
 mark('agePat')
 assign(patAge,clamp(patAge+dt,0,3))
 assign(release,0)
 assign(recent,2.35)
 go('react')
 mark('noPat')
 go('react',gt(patAge,0))
 assign(release,clamp(release+dt,0,1))
 assign(patAge,clamp(patAge+dt,0,3))
 go('react',gt(release,.64))
 assign(wink,0)
 assign(patAge,0)
 mark('react')
 active=temp(clamp(patAge*20,0,1)*clamp((.61-release)*2.6,0,1))
 damp(joy,active*clamp((patAge-.08)*5,0,1),8.5)
 damp(petSide,contactR-contactL,7)
 startle=temp(clamp(patAge*14,0,1)*clamp((.25-patAge)*7,0,1)*clamp(1-wink,0,1))
 # H is a sustained invitation. C is accepted only at the end of the reach.
 # Finish the compression even when the player pulls away on impact.
 assign(impact,clamp(impact-dt*1.8,0,1))
 go('palmClear',gt(contactL+contactR,.5))
 assign(impact,0)
 go('lowerPalm')
 mark('palmClear')
 go('lowerPalm',gt(invite,.5))
 assign(raisePalm,clamp(raisePalm+dt*1.60,0,1))
 go('palmDone',gt(raisePalm,.97))
 go('palmDone',gt(contactPalm,.5))
 go('palmDone',lt(pressed,.5))
 assign(pressed,1)
 assign(impact,1)
 go('palmDone')
 mark('lowerPalm')
 assign(pressed,0)
 go('palmDone',lt(impact,.42))
 assign(raisePalm,clamp(raisePalm-dt*1.32,0,1))
 mark('palmDone')
 recoil=temp(clamp((1-impact)*4.5,0,1)*clamp((impact-.44)*3.4,0,1))
 glance=temp(4*raisePalm*(1-raisePalm))
 mark('balanced')
 for shoe,angle in [(legL,leftYaw),(legR,rightYaw)]:
  localYaw=temp(angle-body)
  sr=temp(rot(yaw=localYaw),13)
  emit(ctx(shoe,'SceneComponent.K2_SetRelativeRotation',sr,FALSE,readvar(23),FALSE))
 residual=temp((aim if cap else direction*look)-body)
 twist=smooth(clamp(shoulderAim-body,-10 if cap else -13,10 if cap else 13)+(1-look)*1.3*sway,10)
 side=temp(lean*(-.31)+.42*sway)
 if side_look:
  face=temp(clamp(.94*(neckAim-body),-41,41)+(1-look)*4.7*sin(t*.61+.7))
  headturn=follow(var(),face+lead*(twist-face),19)
 elif cap:
  headturn=follow(var(),clamp(.94*(neckAim-body),-41,41)+(1-look)*4.7*sin(t*.61+.7),19)
 else:headturn=smooth(clamp(.94*(neckAim-body),-36,36)+(1-look)*4.7*sin(t*.61+.7),12)
 # Ease the collar and the neck together. Leave the feet and event box planted.
 bend=temp(6.6*near+1.7*joy)
 bow=smooth(clamp(look*elevation*(-.78)+1.45*sin(t*1.56+.12*sin(t*.84))
            +5.0*near+joy*(5.4+1.7*sin(t*4.3))-6.2*startle,-18,24),8)
 tilt=temp(2.2*sin(t*.78)+.8*sin(t*1.67)-look*1.4-6.8*petSide*joy+1.8*joy*sin(t*3.2)+2.0*raisePalm+2.6*recoil)
 # Chest excursion is largest at shoulder height. Feet remain at floor height.
 breath=temp(sin(1.77*t+.22*sin(.83*t))+.1*sin(3.54*t-.42))
 rise=temp(.0065*breath)
 bscale=temp(vec(2.22+.007*breath,4.312*(1+rise),2.22+.023*breath),14)
 bloc=temp(vec(lean,0,215.6+205.176*rise-sink),14)
 scale(plane,bscale)
 emit(ctx(plane,'SceneComponent.K2_SetRelativeLocation',bloc,FALSE,readvar(23),FALSE))
 chestLoc=temp(vec(lean,13.612,287.976+277.552*rise-sink-1.9*near),14)
 chestRot=temp(rot(bend,side,twist),13)
 chestScale=temp(vec(1+.003*breath,1+.010*breath,1+rise-.055*near),14)
 move(torso,chestLoc,chestRot);scale(torso,chestScale)
 if soft:
  move(arms,chestLoc,chestRot);scale(arms,chestScale)
 turnSin=temp(mathop('DegSin',twist))
 ox=temp(lean+.58*sway+10.292*turnSin-1.15*side)
 oy=temp(3.32+.55*breath+5.15*turnSin*turnSin-1.15*side*turnSin+1.1*bend)
 oz=temp(354.044+343.62*rise-sink-6.6*near-1.9*joy+1.2*startle)
 origin=temp(vec(ox,oy,oz),14)
 hr=temp(rot(bow,tilt,headturn),13)
 move(head,origin,hr)
 eye_x=smooth(clamp((residual-headturn)*(-.16)-.006*(residual if cap else focus)+.24*sin(.93*t)*(1-look)+.98*glance,-1.35,1.35),23 if cap else 14)
 eye_z=smooth(clamp((look*elevation+bow)*.16,-1.1,1.1),12)
 # Recentre irises while the lids close to prevent edge peeking.
 gaze=temp(1-clamp(joy*1.5+impact*5,0,1))
 eloc=temp(vec(ox+eye_x*gaze,oy+eye_x*gaze*mathop('DegSin',headturn),oz+eye_z*gaze),14)
 move(eyes,eloc,hr)
 tloc=temp(vec(lean,-20.252,245.456+235.056*rise-sink),14)
 tr=temp(rot(temp(4.2*sin(1.54*t+.2)),temp(2.1*sin(t*1.55)),temp(8*sin(1.14*t)+4*sin(.45*t+.1)-.54*twist+joy*10*sin(4.2*t))),13)
 move(tail,tloc,tr)
 if soft:
  # Secondary motion of the clasp lags the chest during a turn.
  mark('handStart')
  drift=temp(.57*sin(1.38*t+.28*sin(.65*t))+.17*sin(.71*t-.4)+.14*breath)
  swing=smooth(clamp(drift-.032*twist-.058*lean+.21*joy*sin(t*3.5),-1,1),6.0)
  poseIndex=temp(16.5+16*swing)
  go('normalHands',gt(raisePalm,.001))
  assign(poseIndex,33.5+29*raisePalm+4*recoil)
  mark('normalHands')
  handPrev=var()
  def pickHands(lo,hi):
   if lo<hi:
    mid=(lo+hi)//2
    go('upperHand%d'%mid,lt(poseIndex,mid+1))
    pickHands(lo,mid)
    mark('upperHand%d'%mid)
    pickHands(mid+1,hi)
   else:
    go('handDone',mathop('NotEqual_DoubleDouble',handPrev,lo-16))
    setmesh(arms,assets[arm_keys[lo]])
    assign(handPrev,lo-16)
    go('handDone')
  pickHands(0,len(arm_keys)-1)
  mark('handDone')
 # Only swap geometry when an eyelid crosses a threshold.
 phase=temp(sin(1.67*t+.41*sin(.71*t)-1.2))
 last=var()
 go('headLogic',gt(impact,.24))
 go('face7')
 mark('headLogic')
 go('natural',gt(patAge,0))
 go('relaxFace',lt(release,.28))
 go('immerse',lt(patAge,.32))
 go('surpriseFace',gt(wink,.5))
 go('face6',lt(wink,2.5))
 go('face10',lt(wink,1.5));go('face9')
 mark('surpriseFace')
 go('face6',lt(patAge,.145));go('face5')
 mark('immerse');go('face7')
 mark('relaxFace');go('face8')
 mark('natural')
 for i,limit in [(4,.998),(3,.993),(2,.987),(1,.977),(0,-2)]:
  go('step%d'%i,gt(phase,limit));go('face%d'%i)
  mark('step%d'%i)
 go('face0')
 for i in range(11):
  mark('face%d'%i)
  go('done',mathop('NotEqual_DoubleDouble',last,i))
  setmesh(head,assets['Head%03d'%i]);setmesh(eyes,assets['Eyes%03d'%i])
  assign(last,i)
  go('done')
 mark('done')
 emit(join(4,11,83))
 for i,key in jumps:
  op=code[i];op.b=op.b[:1]+pack('I',labels[key])+op.b[5:]
 if debug is not None:
  slots={k:v.slot for k,v in locals().copy().items() if isinstance(v,Expr) and hasattr(v,'slot')}
  debug.update(code=code,labels=labels,entry=entry,slots=slots,assets=assets)
 extra_code=join(*code)
 before=bytearray(original[:1314])
 put(before,14,'I',28+len(extra))
 script=original[1322:3683]+extra_code.b
 print('Animation graph',len(extra),'locals',len(imports),'imports',len(script),'bytes',here(),'in-memory')
 return bytes(before+prop+pack('II',here(),len(script))+script+original[3684:]),entry

