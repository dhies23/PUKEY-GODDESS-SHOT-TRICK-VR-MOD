"""Replay the 008 distance calculation and turn graph from the packaged mod."""
import math
from test_steps import Footwork,slots

def value(s,key):return s.vars[slots[key]]
def chest(s):return value(s,'body')+value(s,'twist')
def face(s):return value(s,'body')+value(s,'headturn')

def trial(fps,sign):
 s=Footwork()
 def walk(seconds,distance,yaw=90):
  for i in range(round(seconds*fps)):
   d=distance(i/fps) if callable(distance) else distance
   previous=value(s,'body')
   s.tick(1/fps,sign*yaw,look=None,distance=d)
   assert abs(value(s,'body')-previous)<=195/fps+.001
   assert abs(value(s,'headturn'))<=45.701
   yield sign*chest(s),sign*face(s)
 def hold(*args):return list(walk(*args))[-1]
 hold(.5,390)
 assert not s.steps and not value(s,'engaged')
 history=list(walk(2.4,260))
 # The shoulder starts first. After the initial lead, the head looks beyond it.
 assert any(c>6 and h<c+2 for c,h in history[:round(.4*fps)]), (fps,history[:8])
 assert any(h>c+15 for c,h in history[:fps])
 s.check()
 c,h=history[-1]
 assert abs(c-52)<2 and abs(h-90)<5 and len(s.steps)==2,(c,h,s.steps)
 hold(.8,lambda t:255+15*math.sin(21*t))
 assert len(s.steps)==2
 hold(.7,lambda t:250-160*t)
 c,h=hold(2,140)
 s.check()
 assert abs(c-90)<1 and abs(h-90)<1 and len(s.steps)==4,(c,h,s.steps)
 c,h=hold(2.5,260)
 s.check()
 assert abs(c-52)<2 and abs(h-90)<5 and len(s.steps)==6,(c,h,s.steps)
 hold(.7,lambda t:323+6*math.sin(t*24))
 assert value(s,'engaged') and len(s.steps)==6
 hold(3,390)
 s.check()
 assert not value(s,'engaged') and abs(chest(s))<4 and abs(face(s))<9
 s=Footwork()
 for yaw in (0,30,45,60):
  c,h=hold(1.8,250,yaw)
  assert abs(h-yaw)<5 and abs(c-(yaw-38*math.sin(math.radians(yaw))))<2,(yaw,c,h)
  if yaw<=45:assert not s.steps
 c,h=hold(2,140,60)
 s.check()
 assert abs(c-60)<1 and abs(h-60)<1,(c,h)
 print(fps,sign,'OK: shoulder lead, side glance, approach, retreat, rest and shallow angles')


if __name__ == '__main__':
    for fps in (15,30,60,120,165,240):
        for sign in (-1,1):
            trial(fps,sign)
