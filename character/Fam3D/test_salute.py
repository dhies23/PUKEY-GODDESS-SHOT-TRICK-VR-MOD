"""Replay invitation/contact against the cooked graph and check its glove in cm."""
import subprocess
import tempfile
from pathlib import Path
from test_pat import Pat
from soft_model import arms, sleeve_rest, rot, np, cook_soft
from blueprint import package, retoc, work
from build_solid import out, tag
from salute import A, joints, upper, lower, ref, unit


def check_bones():
    def angle(a,b):
        return np.rad2deg(np.arccos(np.clip(unit(a)@unit(b),-1,1)))
    last = joints(0)[4]
    measures = []
    for i in range(34):
        j,w,ra,rb,rc,_ = joints(i)
        a,b = j-A,w-j
        assert abs(np.linalg.norm(a)-upper) < 1e-6 and abs(np.linalg.norm(b)-lower) < 1e-6
        for rotation in (ra,rb,rc):
            assert np.allclose(rotation.T@rotation,np.eye(3),atol=1e-6)
            assert np.linalg.det(rotation) > .99999
        lift = angle(a,[0,0,-1])
        bend = angle(a,b)
        wrist = angle(b,rc@ref[:,0])
        side = abs(90-angle(b,rc@ref[:,2]))
        turn = np.rad2deg(np.arccos(np.clip((np.trace(last.T@rc)-1)*.5,-1,1)))
        # Pose 40 crosses the side of the skirt in both directions.
        if i <= 13:
            assert lift < 35 and wrist < 17, (i,lift,wrist)
        assert 5 < bend < 110 and wrist < 50 and side < 20 and turn < 20, i
        measures.append([lift,bend,wrist,side,turn])
        last = rc
    print('34 poses, max upper/elbow/wrist/deviation/step (deg)',np.round(np.max(measures,axis=0),1))
    print('Arms040 (deg)',np.round(measures[7],1))


def check_geometry():
    with tempfile.TemporaryDirectory(dir=work) as tmp:
        chunks = Path(tmp)/'readback'
        subprocess.run([retoc,'unpack-raw',out/(tag+'.utoc'),chunks],check=True)
        for index in range(33,67):
            key = 'Arms%03d' % index
            blob = chunks/'chunks'/(package(key).hex()+'00000001')
            assert blob.read_bytes() == cook_soft(key), key
    last = arms(16)[0]
    for index in range(33, 67):
        xyz, normals, uv, faces, _, count = arms(index)
        assert all(np.isfinite(channel).all() for channel in (xyz, normals, uv))
        assert faces.min() == 0 and faces.max() == len(xyz)-1
        step = np.linalg.norm(last[:count]-xyz[:count],axis=1).max()/7.2482
        assert step < (.0001 if index == 33 else .10 if index < 62 else .018), (index, step)
        last = xyz
    hand = sleeve_rest()[-1] == 502
    return (arms(62)[0][:count][hand]-[0,8.36,-.41])[:,[0,2,1]]*[33.2,-33.2,33.2]


def play(fps, angle, mesh):
    p = Pat(fps, angle)
    p.play(2.7, distance=65)
    p.play(.25, 'C', 65)
    assert p.hands <= 32 and p['impact'] == 0
    p.play(.32, 'H', 65)
    assert 42 <= p.hands <= 51, p.hands
    p.play(.6, '', 65)
    assert p.hands <= 32 and p['impact'] == 0
    p.play(.28, 'L', 65)
    p.play(.70, 'H', 65)
    assert p.hands == 62 and p['impact'] == 0, (p.hands, p['raisePalm'])
    roll, pitch, heading = p['chestRot']
    surface = ((mesh*p['chestScale']) @ rot(-roll,-pitch,heading).T+p['chestLoc'])*.5
    surface = (surface-[0,0,1]) @ rot(0,0,p['body']-angle).T
    gap = np.linalg.norm(surface-[32,42,173],axis=1).min()
    assert gap < 6, (angle, gap)
    faces = p.play(.18,'HC',65)
    assert 7 in faces and p.hands >= 65 and p['pressed'] == 1
    assert p['origin'] == p['eloc']
    p.play(1,'HC',65)
    assert p['impact'] == 0 and p.hands == 62 and p.blink[0] <= 4
    p.play(.2,'H',65)
    p.play(.2,'HC',65)
    assert p['impact'] == 0
    p.play(.28,'LHC',65)
    assert p['impact'] == p['pressed'] == 0 and p.hands < 58
    p.play(1, 'HC', 150)
    assert p.hands <= 32 and p['raisePalm'] == p['invite'] == p['contactPalm'] == 0
    p.play(.72, 'H', 65)
    p.play(.10, 'HC', 65)
    assert p['impact'] > .7
    p.play(.12, '', 65)
    assert p.hands > 62
    p.play(1.3, '', 65)
    assert p.hands <= 32 and p['impact'] == p['pressed'] == 0
    return p.frames, gap


if __name__ == '__main__':
    check_bones()
    mesh = check_geometry()
    total = 0
    for fps, angle in [(15,0),(30,90),(60,-90),(72,179),(90,-179),(120,45),(165,-45),(240,0)]:
        frames, gap = play(fps, angle, mesh)
        print(f'{fps} fps, {angle} deg, nearest glove vertex {gap:.2f} cm from contact centre')
        total += frames
    print('High five passed:', total, 'frames')
