"""Retarget study 09 to the exploration jacket. Units are bind-space metres."""
from functools import lru_cache
import numpy as np
from model4 import ease,unit


def align(a,b):
    i,j=unit(a),unit(b)
    x,y,z=np.cross(i,j)
    m=np.array([[0,-z,y],[z,0,-x],[-y,x,0]])
    return np.eye(3)+m+m@m/(1+i@j)


def basis(f,n):
    f=unit(f)
    t=unit(np.cross(f,n))
    return np.column_stack((f,np.cross(t,f),t))


def track(frame,keys):
    times=list(keys)
    values=np.array(list(keys.values()))
    if frame>=times[-1]:
        return values[-1]
    i=np.searchsorted(times,frame,side='right')-1
    dt=times[i+1]-times[i]
    u=(frame-times[i])/dt
    def tangent(k):
        if k==0 or k+1==len(times):
            return 0
        return (values[k+1]-values[k-1])/(times[k+1]-times[k-1])
    return (values[i]*(1-ease(u))+values[i+1]*ease(u)
            +u*(1-u)*dt*((1-u)*tangent(i)-u*tangent(i+1)))


# Keep the exploration shoulder, elbow and wrist identical to model4.pose.
A=np.array([.13,.01,1.326])
B=np.array([.259,.021,1.221])
W=np.array([.446,.003,1.131])
upper,lower=np.linalg.norm(B-A),np.linalg.norm(W-B)
back=unit([.042,.057,-.153])
ref=basis([.852,0,-.523],[-.523,0,-.852])


@lru_cache(None)
def joints(i):
    # Early poses use FK so the elbow stays low as the hand clears the skirt.
    # Blend into the study's IK targets before the palm opens towards the player.
    goal=track(max(i,14),{14:(.222,-.18,1.11),
        17:(.21,-.205,1.182),21:(.213,-.224,1.324),25:(.238,-.262,1.418),
        28:(.246,-.305,1.438),29:(.247,-.312,1.44),33:(.243,-.287,1.432)})
    pole=np.array([.56,-.5,-1])
    line=unit(goal-A)
    dist=min(np.linalg.norm(goal-A),upper+lower-.001)
    along=(upper**2+dist**2-lower**2)/(2*dist)
    joint=A+line*along+unit(pole-line*(pole@line))*np.sqrt(upper**2-along**2)
    palm=A+dist*line
    if i<18:
        arm=track(i,{0:back,4:(.33,.43,-.86),8:(.47,.30,-.84),
                     12:(.44,.11,-.89),15:(.46,.04,-.89),18:(.45,-.09,-.88)})
        fore=track(i,{0:unit([-.095,.151,-.107]),3:(-.16,.73,-.67),
                      5:(.15,.52,-.84),8:(.50,.02,-.86),11:(.41,-.56,-.735),
                      14:(.1,-.92,-.38),17:(0,-1,.01),18:(.02,-.98,.18)})
        blend=ease((i-13)/5)
        v=unit(arm)*(1-blend)+unit(joint-A)*blend
        u=unit(fore)*(1-blend)+unit(palm-joint)*blend
        joint=A+upper*unit(v)
        palm=joint+lower*unit(u)
    ra=align(B-A,joint-A)
    rb=align(ra@(W-B),palm-joint)@ra
    f=track(i,{0:(-.62756,.53997,-.56039),3:(-.33,.51,-.81),
        6:(.12,.18,-.99),9:(.19,-.52,-.84),12:(.19,-.94,-.35),
        14:(.18,-.96,.12),17:(.18,-.76,.64),21:(.115,-.42,.97),
        25:(.02,-.26,1),29:(.04,-.17,1)})
    # Limit sideways deviation through the lift. The open palm leads only
    # at the end, where wrist extension is needed to face the player.
    lead=.24+.76*ease((i-14)/11)+.76*(1-ease(i/5))
    f=unit(unit(palm-joint)*(1-lead)+unit(f)*lead)
    if i<22:
        # Transport the glove with the forearm. Interpolating a world-space
        # palm normal through the down-to-forward turn causes a sudden roll.
        roll=track(i,{0:(-2,),4:(2,),8:(-18,),12:(-40,),
                      14:(-36,),17:(-12,),20:(12,),22:(14,)})[0]
        x,y,z=f
        m=np.array([[0,-z,y],[z,0,-x],[-y,x,0]])
        q=np.deg2rad(roll)
        rc=(np.eye(3)+np.sin(q)*m+(1-np.cos(q))*(m@m))@align(rb@ref[:,0],f)@rb
    else:
        rc=basis(f,[-.14,-1,0])@ref.T
    # Share hand twist with the sleeve, unwrapping through the elbow turn.
    axis=unit(palm-joint)
    twist=align(rc@(W-B),axis)@rc@rb.T
    cross=np.array([twist[2,1],twist[0,2],twist[1,0]])-np.array([twist[1,2],twist[2,0],twist[0,1]])
    angle=np.arctan2(axis@cross,np.trace(twist)-1)
    if i:
        last=joints(i-1)[-1]
        angle+=2*np.pi*round((last-angle)/(2*np.pi))
    x,y,z=axis
    m=np.array([[0,-z,y],[z,0,-x],[-y,x,0]])
    theta=angle*.52*ease(i/12)
    rb=(np.eye(3)+np.sin(theta)*m+(1-np.cos(theta))*(m@m))@rb
    return joint,palm,ra,rb,rc,angle


def lift_arm(i,p,n,raw,norm,c):
    if not i:
        return
    joint,palm,ra,rb,rc,_=joints(i)
    k=((c==502)|(c==650))&(raw[:,0]>0)
    u=raw[k]
    x=u[:,0,None]
    above,bend,wrist=[ease((x-a)/width) for a,width in ((.084,.092),(.216,.087),(.43,.045))]
    def blend(original,top,low,hand):
        v=top+(low-top)*bend
        return original+above*(v+(hand-v)*wrist-original)
    fingers=(u-W)@rc.T+palm+[0,.008*(1-ease(i/8)),0]
    p[k]=blend(u,(u-A)@ra.T+A,(u-B)@rb.T+joint,fingers)
    v=norm[k]
    n[k]=blend(v,v@ra.T,v@rb.T,v@rc.T)
