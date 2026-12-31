import ctypes, struct, tempfile, json
from pathlib import Path
from unittest.mock import Mock, patch
import pukevr_pad as p
import desktop_view, cup_assist

def test_direct():
    actions=json.loads(Path('frame_input/actions.json').read_text())['actions']
    bindings=Path('frame_input/frame_bindings.json').read_text()
    assert len(actions)==22 and all(a['name'] in bindings for a in actions)
    hands={a['name']:a['skeleton'] for a in actions if a['type']=='skeleton'}
    assert set(hands.values())=={'/skeleton/hand/left','/skeleton/hand/right'}
    for binding in json.loads(Path('frame_input/actions.json').read_text())['default_bindings']:
        profile=json.loads((Path('frame_input')/binding['binding_url']).read_text())
        assert profile['controller_type']==binding['controller_type']
        records=profile['bindings']['/actions/frame']['skeleton']
        assert len(records)==2
        for record in records:
            side=hands[record['output']].split('/')[-1]
            assert record['path']==f'/user/hand/{side}/input/skeleton/{side}'
    buf=ctypes.create_string_buffer(1024)
    base=ctypes.addressof(buf)
    struct.pack_into('<III',buf,p.OFF_WORLD,p.MAGIC_WORLD,0,1)
    events=[]
    with tempfile.TemporaryDirectory() as tmp:
        flag=Path(tmp,'pad_on')
        flag.touch()
        frames=iter([(0,1,0,0,0),(0,1,0,0,0),(0,0,1,0,0),(0,0,0,0,2),
                     (0,0,0,0,256),(1,0,0,0,0),(0,0,0,1,0),(0,0,0,0,1)])
        clock=[0.]
        def poll(_):
            clock[0]+=.2
            try:x,y,l,r,b=next(frames)
            except StopIteration:
                if clock[0]>2.4:flag.unlink()
                return
            struct.pack_into('<II6fIf',buf,p.OFF_PAD,p.MAGIC_PAD,int(clock[0]*10)*2,x,y,0,0,l,r,b,0)
        user=Mock()
        user.GetForegroundWindow.return_value=42
        with patch.multiple(p,ROOT=tmp,_user32=user,open_section=lambda:(1,base),
                _game_window=lambda:42,log=lambda *a:None,
                _key=lambda vk,sc,d:events.append((vk,d)) or True),patch.object(
                desktop_view,'Desktop',return_value=Mock(poll=poll)),patch.object(
                cup_assist,'make_assist',return_value=lambda d,b,c,i=False,trigger=False:(d,i)),patch.object(
                p.time,'monotonic',side_effect=lambda:clock[0]):
            p.main()
        assert [k for k,d in events if d]==[87,32,27,38,68,32],events
        assert not any(p._key_state.values())
        assert events[-1]==(32,False)
        assert abs(p.movement(0,1,90)[0]-1)<.001
        struct.pack_into('<I',buf,p.OFF_PAD+4,3)
        assert p.read_input(base) is None
        print('PASS 20 controls, two hands across four profiles, movement, both triggers, A/B, D-pad, held keys, timeout and incomplete writes')
def test_held_menu():
    # Pump real input frames through the helper, including ConfirmButton,
    # cup_assist and keyboard edge generation. Never send OS input/events.
    for mode in ("A","right","left","quick tap"):
        with tempfile.TemporaryDirectory() as tmp:
            flag=Path(tmp,"pad_on")
            flag.touch()
            Path(tmp,"buttons_only").touch()
            buf=ctypes.create_string_buffer(4096)
            base=ctypes.addressof(buf)
            clock=[100.]
            events=[]
            user=Mock()
            user.GetForegroundWindow.return_value=42
            frames=[(True,True),(False,mode!="quick tap"),(True,mode!="quick tap"),
                    (True,False),(True,False),(True,False),(True,False),(True,False),
                    (True,True),(True,False),(False,False),(False,True),(True,True)]
            def poll(_):
                clock[0]+=.025
                if not frames:
                    flag.unlink()
                    return
                world,held=frames.pop(0)
                left=float(held and mode=="left")
                right=float(held and mode=="right")
                buttons=int(held and not (left or right))
                struct.pack_into("<III",buf,p.OFF_WORLD,p.MAGIC_WORLD,0,int(world))
                struct.pack_into("<II6fIf",buf,p.OFF_PAD,p.MAGIC_PAD,100-len(frames)*2,
                                 0,0,0,0,left,right,buttons,0)
            def key(vk,sc,d):
                events.append((len(frames),vk,d))
                return True
            with patch.multiple(p,ROOT=tmp,_user32=user,open_section=lambda:(1,base),
                    _game_window=lambda:42,_force_foreground=lambda _:None,log=lambda *a:None,
                    _key=key,_menu_enter=Mock()),patch.object(desktop_view,"Desktop",
                    return_value=Mock(poll=poll)),patch.object(cup_assist,"win32event",Mock()),\
                    patch.object(p.time,"monotonic",side_effect=lambda:clock[0]),patch.object(p.time,"sleep"):
                p.main()
                assert p._menu_enter.call_count==1
            assert events==[(12,32,True),(11,32,False),(4,32,True),(2,32,False)],(mode,events)
            assert not any(p._key_state.values())
    print("PASS real helper A, each trigger, short hold pulse and menu press isolation")

if __name__=='__main__':
    test_direct()
    test_held_menu()
