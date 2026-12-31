"""Run the packaged 008 graph with camera positions at multiple rates."""
import math
from test_steps import Footwork,slots

def value(s,key):return s.vars[slots[key]]
def angle(x):return (x+180)%360-180
def trial(fps):
 dt=1/fps
 def play(s,seconds,yaw,look=1,height=187):
  for i in range(round(seconds*fps)):
   old=s.active.copy()
   legs=['leftYaw','rightYaw']
   previous=[value(s,k) for k in legs]
   body=value(s,'body')
   s.tick(dt,yaw(i*dt) if callable(yaw) else yaw,look=look,height=height)
   for j,key in enumerate(legs):
    if not (old[j] or s.active[j]):
     assert abs(value(s,key)-previous[j])<1e-5,(fps,i,key)
   assert abs(value(s,'leftYaw')-value(s,'rightYaw'))<94.001
   assert abs(body-value(s,'body'))<=195*dt+.0001
   assert abs(value(s,'headturn'))<=45.701 and abs(value(s,'eye_x'))<=1.351
 s=Footwork()
 play(s,1,85,look=0)
 play(s,2,24,height=250)
 assert not s.steps and value(s,'bow')<-9 and value(s,'headturn')>8
 play(s,1,-22,height=100)
 assert not s.steps and value(s,'bow')>10 and value(s,'headturn')<-7
 for sign in [-1,1]:
  s=Footwork()
  play(s,3,90*sign)
  s.check()
  assert s.steps==([1,0] if sign>0 else [0,1]) and abs(value(s,'body')-90*sign)<.1
  play(s,1,lambda t:sign*(90+6*math.sin(t*12)))
  assert len(s.steps)==2
  play(s,4,sign*179)
  s.check()
  assert abs(angle(value(s,'body')-179*sign))<.2
  n=len(s.steps)
  play(s,2,lambda t:sign*(180+3*math.sin(30*t)))
  assert n==len(s.steps)
  play(s,1,sign*-170)
  assert n==len(s.steps)
  play(s,5,60,look=0)
  s.check()
  assert abs(angle(value(s,'body')))<3.2
  s=Footwork()
  play(s,.52,sign*95)
  play(s,5,-sign*79)
  s.check()
  assert abs(angle(value(s,'body')+sign*79))<1
 s=Footwork()
 play(s,16,lambda t:45*t)
 play(s,4,0)
 s.check()
 def centered():
  assert abs(angle(value(s,'leftYaw')))<=34.01
  assert abs(angle(value(s,'body')+value(s,'headturn')))<1.5
 assert abs(value(s,'focus')-720)<.1
 centered()
 play(s,3,lambda t:360*t)
 play(s,5,0)
 s.check()
 centered()
 print(fps,'fps OK: idle, gaze, elevation, both leads, rear seam, return, reversal, orbits')


if __name__ == '__main__':
    for fps in (15,30,60,120,165,240):
        trial(fps)
