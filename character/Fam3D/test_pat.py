"""Replay head pats against the cooked graph verified when importing test_steps."""
from math import ceil

from test_steps import Footwork, slots


WINK = {'L': 9, 'R': 10}


class Pat(Footwork):
    def __init__(self, fps, angle):
        super().__init__()
        self.fps = fps
        self.angle = angle
        self.frames = 0

    def __getitem__(self, name):
        return self.vars[slots[name]]

    def play(self, seconds, touch='', distance=60):
        faces = []
        samples = 0
        count = max(1, round(seconds * self.fps))
        for _ in range(count):
            self.tick(1/self.fps, self.angle, look=None, height=186,
                      distance=distance, touch=touch)
            self.frames += 1
            assert self.reads in (0, 4)
            samples += self.reads // 4
            if distance >= 125:
                assert self.reads == self['contactL'] == self['contactR'] == self['recent'] == 0
                assert self['patAge'] == self['release'] == self['wink'] == 0
            elif self.reads:
                assert self['contactL'] == ('L' in touch)
                assert self['contactR'] == ('R' in touch)
            assert 0 <= self['near'] <= 1 and 0 <= self['joy'] <= 1
            assert -1 <= self['petSide'] <= 1 and -18 <= self['bow'] <= 24
            if self.blink[0] == 7 and self['joy'] > .8:
                assert self['origin'] == self['eloc']
            if not faces or self.blink[0] != faces[-1]:
                faces.append(self.blink[0])
        if distance < 125:
            period = ceil(self.fps / 30)
            assert count // period <= samples <= ceil(count / period)
        return faces

    def relaxed(self):
        assert self.blink[0] <= 4 and self['patAge'] == self['wink'] == 0
        assert self['joy'] < .01 and abs(self['petSide']) < .01


def touch_cycle(fps, angle, hand):
    p = Pat(fps, angle)
    # Begin just after a poll. FamTouch keeps contact for 75 ms after the last hit.
    assert p.play(1/fps) == [0]
    assert p.play(ceil(.075 * fps)/fps, hand)[-1] == 5
    faces = p.play(1.4)
    assert 6 in faces and 8 in faces and max(faces) == 8, faces
    p.relaxed()

    # A distinct second touch should still wink after the face has relaxed.
    other = 'L' if hand == 'R' else 'R'
    faces = p.play(.6, other)
    assert [f for f in faces if f > 4] == [WINK[other], 7], faces

    # Brief tracking dropouts must not retrigger the initial flinch or wink.
    assert p.play(.08) == [7]
    assert p.play(.5, other) == [7]
    assert p.play(.45)[-1] == 8
    faces = p.play(.55, hand)
    assert [f for f in faces if f != 8] == [WINK[hand], 7], faces
    p.play(2.6)
    p.relaxed()
    p.check()  # A turn from behind can outlast the first facial reaction.
    assert p['recent'] == 0
    faces = p.play(.8, hand)
    assert [f for f in faces if f > 4] == [5, 6, 7], faces

    # Even a lingering marker must be ignored outside the interaction radius.
    p.play(1.4, hand, 125)
    p.relaxed()
    assert p['near'] < .01 and p.play(.12, hand, 124) == [5]
    return p.frames


def compare_poses(fps):
    # Match the frame and view angle to cancel the idle breathing motion.
    far, near, left, right, both = poses = [Pat(fps, 0) for _ in range(5)]
    assert max(far.play(1, 'LR', 150)) <= 4
    assert max(near.play(1)) <= 4
    assert near['oz'] < far['oz'] - 6 and near['bow'] > far['bow'] + 4
    for p, hand in zip((left, right, both), ('L', 'R', 'LR')):
        assert p.play(1, hand) == [5, 6, 7]
        assert p['joy'] > .99 and p['oz'] < near['oz'] - 1.5
        assert p['bow'] > near['bow'] + 3
    assert left['petSide'] < -.99 and right['petSide'] > .99 and both['petSide'] == 0
    assert left['tilt'] > both['tilt'] + 6 and right['tilt'] < both['tilt'] - 6
    assert both.play(2.5, 'LR') == [7]
    assert both['patAge'] == 3
    return sum(p.frames for p in poses)


def boundary_and_handoff(fps, angle, first):
    p = Pat(fps, angle)
    other = 'L' if first == 'R' else 'R'
    assert p.play(1, first)[-1] == 7
    before = [abs(p[key]) for key in ('near', 'joy', 'petSide')]
    # One frame beyond the radius ends this contact, but not the body's easing.
    assert max(p.play(1/fps, first, 125)) <= 4
    for key, old in zip(('near', 'joy', 'petSide'), before):
        assert 0 < abs(p[key]) < old, (key, old, p[key])
    assert p.play(.5, other, 124) == [5, 6, 7]

    # A new two-hand pat is a soft response, not an arbitrary one-eye wink.
    p.play(.45)
    assert [f for f in p.play(.6, 'LR') if f != 8] == [6, 7]
    assert p['wink'] == 3 and abs(p['petSide']) < .02
    # Handing off a sustained pat should not replay the startle or wink.
    for hand in (first, other):
        assert p.play(.6, hand) == [7]
        assert p['petSide'] * (1 if hand == 'R' else -1) > .9

    # A slightly later second hand also cancels the asymmetric wink.
    p.play(.45)
    assert p.play(.1, first)[-1] == WINK[first]
    assert [f for f in p.play(.55, 'LR') if f != WINK[first]] == [6, 7]
    assert p['wink'] == 3
    p.play(.45)
    assert p.play(.1, other)[-1] == WINK[other]
    assert max(p.play(1/fps, '', 125)) <= 4
    assert p.play(.55, first) == [5, 6, 7]
    p.play(1.3)
    p.relaxed()
    return p.frames


if __name__ == '__main__':
    frames = 0
    for fps, angle, hand in [(15, 0, 'R'), (30, 90, 'L'), (60, -90, 'R'),
                             (72, 179, 'L'), (90, -179, 'R'), (120, 45, 'L'),
                             (165, -45, 'R'), (240, 0, 'L')]:
        frames += compare_poses(fps)
        frames += touch_cycle(fps, angle, hand)
        frames += boundary_and_handoff(fps, angle, hand)
        print('Passed:', fps, 'fps, angle', angle, 'first hand', hand)
    print('Pat replay passed:', frames, 'frames')
