"""Blender 5.3, background: --python render.py -- [--draft] [take numbers]."""
from pathlib import Path
import sys
import bpy
from mathutils import Matrix, Vector, Quaternion
from math import radians

here = Path(__file__).resolve().parent
root = here.parents[1]
study = root.parents[1] / '梵醺儿_局内动作习作'
extra = study / '原片动作补充'
args = sys.argv[sys.argv.index('--') + 1:]
draft = '--draft' in args
frames = root / 'build' / ('check' if draft else 'frames')
takes = [int(t) for t in args if t.isdigit()]
samples = {1:[1,20], 11:[1,5], 12:[5], 13:[1,812], 14:[9,19,28,37],
           15:[10], 16:[11,29], 17:[1,18,19,31], 18:[7],
           19:[1,26,46,65,73,124,136,145,154,160,166,180], 20:[46,49,52,55,58,61,64]}
actor = 'Gesture  |  Pose Mode'
glass = 'Rosé | Grip'

def open_take(number):
    folder = (study / '局内身体动态' / 'Blender' if number == 1 else
              extra / '连续动作修订' if number == 19 else extra / 'Blender')
    path, = folder.glob(f'{number:02}_*.blend')
    bpy.ops.wm.open_mainfile(filepath=str(path), load_ui=False, use_scripts=False)
    sc = bpy.context.scene
    assert sc.render.fps == 24 and sc.camera.data.type == 'ORTHO'
    bpy.data.objects['Bar mirror'].hide_render = True
    bg = sc.world.node_tree.nodes.get('Background')
    bg.inputs['Color'].default_value = (0, 1, 0, 1)
    bg.inputs['Strength'].default_value = 1
    sc.render.film_transparent = False
    sc.render.resolution_x, sc.render.resolution_y = 2560, 1440
    sc.render.resolution_percentage = 30 if draft else 100
    sc.render.image_settings.compression = 8
    sc.render.dither_intensity = 0
    sc.camera.data.ortho_scale = 1.27
    sc.camera.location.z = 1.407 + 0.349955
    opt = bpy.context.preferences.addons['cycles'].preferences
    opt.compute_device_type = 'OPTIX'
    opt.refresh_devices()
    for dev in opt.devices:
        dev.use = dev.type == 'OPTIX'
    sc.cycles.device = 'GPU' if any(d.use for d in opt.devices) else 'CPU'
    sc.cycles.samples = 4 if draft else 8
    print('SCENE', number, sc.frame_end, sc.cycles.device, flush=True)
    return sc


def smooth(t, a, b):
    u = min(1., max(0., (t - a) / (b - a)))
    return u * u * (3 - 2 * u)


def toast_keys(sc):
    # Use the authored arm chain and grip. The non-cup hand crosses a pole
    # singularity three times in the source. Transport its roll end to end.
    bones = bpy.data.objects[actor].pose.bones
    keys = {}
    for frame in (6, 12, 14, 15, 16, 17, 18, 20, 22, 26):
        sc.frame_set(frame)
        keys[frame] = {b.name:b.matrix.to_quaternion() for b in bones
                       if b.name.startswith(('Upper.', 'Fore.', 'Hand.'))}
    return keys


def toast_pose(t, keys):
    bones = bpy.data.objects[actor].pose.bones
    if 6 < t < 26:
        # Keep the original shoulder and wrist paths but interpolate the
        # wrist in forearm space so the palm cannot flip independently.
        fore, hand = bones['Fore.L'], bones['Hand.L']
        direction = (fore.tail - fore.head).normalized()
        def carry(frame):
            base = keys[frame][fore.name]
            return (base@Vector((0,1,0))).rotation_difference(direction) @ base
        def wrist(frame):
            return keys[frame][fore.name].inverted() @ keys[frame][hand.name]
        weight = smooth(t,6,26)
        arm = carry(6).slerp(carry(26),weight)
        palm = arm @ wrist(6).slerp(wrist(26),weight)
        for bone, rotation in ((fore, arm), (hand, palm)):
            bone.matrix = Matrix.Translation(bone.head) @ rotation.to_matrix().to_4x4()
            bpy.context.view_layer.update()
    if 12 < t < 22:
        # Spread the fast lift over more than two frames. World rotations
        # preserve the upright grip of the bone-parented glass.
        timing = [(12,12),(13,14),(14,15),(15.5,16),(17.5,17),(19,18),(20,20),(22,22)]
        for (a, i), (b, j) in zip(timing, timing[1:]):
            if a <= t <= b:
                for name in ('Upper.R','Fore.R','Hand.R'):
                    bone = bones[name]
                    q = keys[i][name].slerp(keys[j][name], (t-a)/(b-a))
                    bone.matrix = Matrix.Translation(bone.head) @ q.to_matrix().to_4x4()
                    bpy.context.view_layer.update()
                break


def lower_glass(t):
    # No preview tabletop on the game's keying plane. Solve elbow position for a
    # lower release, keeping the palm, fingers and glass rigidly aligned.
    obj = bpy.data.objects
    rig = obj[actor]
    cup = obj[glass]
    amount = smooth(t, 121, 146)
    drop = Vector((0, .048, -.132)) * amount
    # Only the empty cup tips away at release. Pivot the entire grip at
    # its base, allowing the wrist to stay in line with the forearm.
    turn = smooth(t, 130, 147)
    q = Quaternion((1,0,0),radians(24)*turn)
    base = cup.location.copy()
    cup.location += drop
    cup.rotation_quaternion = q @ cup.rotation_quaternion
    if t >= 175:
        return
    upper, fore, hand = [rig.pose.bones[key+'.R'] for key in ('Upper','Fore','Hand')]
    a, b, w = [bone.head.copy() for bone in (upper,fore,hand)]
    release = 1-smooth(t, 152, 163)
    hand_turn = Quaternion((1,0,0),radians(24)*turn*release)
    goal = base + hand_turn@(w-base) + drop * (1 - smooth(t, 150, 167))
    # Swing outside the skirt on the way back, preventing a sharp elbow
    # hike as the forearm crosses from in front of the body to behind it.
    goal += Vector((-.028, 0, -.060)) * smooth(t,155,165) * (1-smooth(t,165,175))
    line = (goal - a).normalized()
    d = (goal - a).length
    l, r = (b-a).length, (w-b).length
    if d >= l+r-.002:
        assert t >= 151, (t, d, l+r)
        d = l+r-.002
        goal = a + line*d
    along = (l*l + d*d - r*r) / (2*d)
    pole = ((b-a) - line*(b-a).dot(line)).normalized()
    elbow = a + line*along + pole*(l*l-along*along)**.5
    m = hand.matrix.copy()
    q1 = (b-a).rotation_difference(elbow-a) @ upper.matrix.to_quaternion()
    q2 = (w-b).rotation_difference(goal-elbow) @ fore.matrix.to_quaternion()
    for bone, pos, q in [(upper,a,q1), (fore,elbow,q2), (hand,goal,hand_turn@m.to_quaternion())]:
        bone.matrix = Matrix.Translation(pos) @ q.to_matrix().to_4x4()
        bpy.context.view_layer.update()
    assert (hand.head-goal).length < .0001


def shapes():
    for part in ('Face','Mouth','Blush','Irises','Body and gloves','Dress','Back hair'):
        for key in list(bpy.data.objects[part].data.shape_keys.key_blocks)[1:]:
            yield (part, key.name), key


def cheer_b_end():
    sc = open_take(17)
    sc.frame_set(31)
    obj = bpy.data.objects
    bones = obj[actor].pose.bones
    relative = bones['Hand.R'].matrix.inverted() @ obj[glass].matrix_world
    return ({b.name: b.matrix_basis.copy() for b in bones},
            {name: k.value for name, k in shapes()}, relative)


def bridge_b(t, start):
    # Start B's first sip on the exact high-toast pose, then join the sip
    # before the lip touches the rim. The glass follows the wrist throughout.
    poses, values, relative = start
    obj = bpy.data.objects
    bones = obj[actor].pose.bones
    cup = obj[glass]
    w = smooth(t,46,65)
    rel = bones['Hand.R'].matrix.inverted() @ cup.matrix_world
    for b in bones:
        b.matrix_basis = poses[b.name].lerp(b.matrix_basis,w)
    for name, key in shapes():
        key.value = values.get(name, 0)*(1-w) + key.value*w
    bpy.context.view_layer.update()
    cup.matrix_world = bones['Hand.R'].matrix @ relative.lerp(rel,w)
    bpy.context.view_layer.update()


def hold_pose(with_shapes):
    # Cycles re-evaluates actions when render starts. Temporarily unlink only the
    # tracks overridden by this pass, keeping the evaluated source pose intact.
    obj = bpy.data.objects
    data = [obj[actor], obj[glass]]
    if with_shapes:
        data.extend(o.data.shape_keys for o in obj if o.type == 'MESH' and o.data.shape_keys)
    saved = []
    for item in data:
        anim = item.animation_data
        if anim and anim.action:
            saved.append((anim, anim.action, anim.action_slot))
            anim.action = None
    return saved


for take in (takes or samples) if __name__ == '__main__' else ():
    if take == 20:
        start = cheer_b_end()
    sc = open_take(19 if take == 20 else take)
    if take == 17:
        keys = toast_keys(sc)
    times = range(46,65) if take == 20 else range(1, sc.frame_end + 1)
    for t in (samples[take] if draft else times):
        if not draft and (take == 13 and 723 <= t <= 768 or take == 19 and t > 181):
            continue
        target = frames / str(take) / f'{t:04}.png'
        changed = (take == 17 and 6<t<26) or (take == 19 and 130<t<=181)
        if not draft and target.is_file() and not ('--refresh-arms' in args and changed):
            continue
        sc.frame_set(t)
        tracks = []
        if take == 19 and t > 121:
            tracks = hold_pose(False)
            lower_glass(t)
        elif take == 20:
            tracks = hold_pose(True)
            bridge_b(t, start)
        elif take == 17:
            if 6<t<26:
                tracks = hold_pose(False)
                toast_pose(t,keys)
            sc.camera.location.z = 1.756955 + .035*smooth(t,12,18)*(1-smooth(t,18,25))
        bpy.context.view_layer.update()
        sc.render.filepath = str(target)
        bpy.ops.render.render(write_still=True)
        for anim, action, slot in tracks:
            anim.action = action
            anim.action_slot = slot
