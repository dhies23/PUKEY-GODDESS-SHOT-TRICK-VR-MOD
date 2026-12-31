"""Replay the skirt, left glove and cuff through a full reach and release."""
import sys
from pathlib import Path
base=Path(__file__).resolve().parent
if 'bpy' in sys.modules:
    import numpy as np
    from mathutils.bvhtree import BVHTree
    data=np.load(sys.argv[-1])
    tree=lambda v,f:BVHTree.FromPolygons(v.tolist(),f.tolist(),all_triangles=True)
    worst={}
    gaps=[]
    for i,(id,hand,skirt) in enumerate(zip(data['ids'],data['motion'],data['skirts'])):
        surface=tree(skirt,data['fs'])
        for key in ('glove','cuff'):
            obj=tree(hand,data[key])
            pairs=surface.overlap(obj)
            if pairs:
                k=(int(id),key)
                worst[k]=max(worst.get(k,0),len(pairs))
        if id in range(34,48):
            gaps.append(min(surface.find_nearest(v)[3] for v in hand[data['tips']]))
    print('Skirt intersections (arm pose, material, triangle pairs)',worst)
    print('Closest sampled glove vertex to skirt, cm',min(gaps))
    assert not worst and min(gaps) > .5
else:
    import subprocess
    import tempfile
    from test_steps import Footwork,slots
    from soft_model import sleeve_rest,arms,garment,rot,world,np
    raw,_,labels=sleeve_rest()
    s=Footwork()
    value=lambda k:s.vars[slots[k]]
    skirt,_,_,fs,_=garment()[1]
    cut=(world(skirt)-[0,6.18,0])[:,[0,2,1]]*[33.2,-33.2,33.2]
    _,_,_,f,split,nv=arms(33)
    tris=f[:split]
    kk=labels[tris[:,0]]
    glove=tris[kk==502]
    cuff=tris[(kk==650)&(raw[tris[:,0],0]>.2)]
    poses={k:(arms(k)[0][:nv]-[0,8.36,-.41])[:,[0,2,1]]*[33.2,-33.2,33.2] for k in range(33,67)}
    motion=[];skirts=[];ids=[]
    for i in range(430):
        s.tick(1/60,0,look=None,height=177,distance=65,touch='H' if i%134 in range(36,80) else '')
        if s.hands<33:continue
        roll,pitch,yaw=value('chestRot')
        motion.append(((poses[s.hands]*value('chestScale'))@rot(-roll,-pitch,yaw).T+value('chestLoc'))*.5)
        skirts.append((cut*np.array(value('bscale'))[[0,2,1]]/[2.22,2.22,4.312]+value('bloc'))*.5)
        ids.append(s.hands)
    print('Samples',len(ids),'triangles',len(fs),len(cuff),len(glove))
    with tempfile.TemporaryDirectory(dir=base/'work') as temp:
        cache=Path(temp)/'sleeve.npz'
        np.savez(cache,ids=ids,motion=np.array(motion,'f4'),skirts=np.array(skirts,'f4'),fs=fs,glove=glove,cuff=cuff,tips=np.unique(glove)[::8])
        subprocess.run([sys.argv[1],'-b','--factory-startup','--disable-autoexec',
                        '--python-exit-code','1','-P',__file__,'--',cache],check=True)
