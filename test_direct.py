import ctypes, struct, tempfile, json
from pathlib import Path
from unittest.mock import Mock, patch
import pukevr_pad as p
import desktop_view, cup_assist

def test_direct():
    actions=json.loads(Path('frame_input/actions.json').read_text())['actions']
    bindings=Path('frame_input/frame_bindings.json').read_text()
    assert len(actions)==20 and all(a['name'] in bindings for a in actions)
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
                cup_assist,'make_assist',return_value=lambda d,b,c,i=False:(d,i)),patch.object(
                p.time,'monotonic',side_effect=lambda:clock[0]):
            p.main()
        assert [k for k,d in events if d]==[87,32,27,38,68,32],events
        assert not any(p._key_state.values())
        assert events[-1]==(32,False)
        assert abs(p.movement(0,1,90)[0]-1)<.001
        struct.pack_into('<I',buf,p.OFF_PAD+4,3)
        assert p.read_input(base) is None
        print('PASS 20 bindings, movement, both triggers, A/B, D-pad, held keys, timeout and incomplete writes')
if __name__=='__main__':test_direct()
