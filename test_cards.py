"""Offline replay for BeforeStart_V2: no real cursor moves or keyboard events."""
import ctypes as c
import struct
from unittest.mock import Mock, patch

import cup_assist as helper
import pukevr_pad as pad


def check_discard():
    data=bytearray(1216)
    data[1204:1206]=bytes((1,1))
    data[1087]=1
    struct.pack_into('<I',data,16,1)
    struct.pack_into('<I',data,36,92)
    data[1148]=1
    struct.pack_into('<I',data,1136,96)
    struct.pack_into('<IBBBB',data,740,0x35444e48,8,1,2,1)
    assert helper.discard_state(data)==(2,1)
    assert helper.table_press(data,92,2) and not helper.table_press(data,92,1)
    assert not any(helper.table_press(data,96,h) for h in (0,1,2))
    data[747]=2
    assert helper.table_press(data,96,2) and not helper.table_press(data,96,1)
    data[745]=0
    assert helper.discard_state(data) is None


check_discard()


def replay(width,height):
    buf=c.create_string_buffer(4096)
    base=c.addressof(buf)
    api,gui,proc,timer=Mock(),Mock(),Mock(),Mock()
    gui.GetClientRect.return_value=(0,0,width,height)
    gui.GetForegroundWindow.return_value=12
    proc.GetWindowThreadProcessId.return_value=(0,7)
    clock=Mock(side_effect=lambda:10000+round(stamp*1000))
    struct.pack_into('<I',buf,1024,7)
    struct.pack_into('<I',buf,3860,7)
    struct.pack_into('<III',buf,1176,9,9,9)
    clicks=[]
    keys=[]
    # The objects are deliberately enumerated out of visual order.
    positions={33:(.59,.73),40:(.89,.78),31:(.37,.73),50:(.86,.42),32:(.48,.73)}
    def layout():
        now=clock()
        struct.pack_into('<Q',buf,1096,now)
        struct.pack_into('<IIQI',buf,1280,2,1,now,len(positions))
        for i,(obj,(x,y)) in enumerate(positions.items()):
            struct.pack_into('<ffffI',buf,1300+20*i,x-.053,y-.073,x+.053,y+.073,obj)
        struct.pack_into('<III5B',buf,1280+1136,40,50,focus,115,0,65,0,90)
        struct.pack_into('<ff',buf,1280+1196,.91,.80)
    def sleep(seconds):
        nonlocal stamp
        stamp+=seconds
        layout()
        if event=='page' and keys:struct.pack_into('<I',buf,1296,0)
    def key(vk,scan,down):
        nonlocal focus
        keys.append((vk,down))
        if down and event!='stalled' and vk in (65,68):
            focus=focus+1 if vk==68 else focus-1
            if focus==34:focus=0
            if event=='lost':gui.GetForegroundWindow.return_value=13
        return True
    def post(hwnd,msg,wp,lp):
        nonlocal focus
        assert hwnd==12
        if msg==0x200 and event=='preview':focus=32
        clicks.append((msg,lp&65535,lp>>16))
    gui.PostMessage.side_effect=post
    gui.GetCursorPos.return_value=(0,0)
    gui.ScreenToClient.side_effect=lambda hwnd,point:point
    gui.ClientToScreen.side_effect=lambda hwnd,point:point
    timer.sleep.side_effect=sleep
    timer.monotonic.side_effect=lambda:stamp
    with patch.object(c.windll.kernel32,'GetTickCount64',clock), \
         patch.multiple(helper,win32api=api,win32gui=gui,win32process=proc,win32event=Mock(),time=timer), \
         patch.multiple(pad,_game_window=lambda:12,log=Mock(),_key=key):
        for direct in (False,True):
            for event,ident,focus,expected in [('right',33,31,[68,68,32]),('left',31,32,[65,32]),
                    ('lifted',32,32,[32]),('duel',40,32,[68,68,32]),('stalled',33,31,[68]),
                    ('lost',33,31,[68]),('page',33,31,[68]),('status',50,31,[]),('mouse',40,0,[])]:
                stamp=0;keys.clear();clicks.clear()
                gui.GetForegroundWindow.return_value=12
                route=helper.make_assist(pad)
                layout()
                x,y=positions[ident]
                struct.pack_into('<IffIQ',buf,1144,2 if direct else 0,x,y,ident,clock())
                struct.pack_into('<IIffQ',buf,3800,2,ident,x,y,clock())
                for _ in range(3):assert route(0,base,False,not direct,not direct)==(0,False)
                assert keys==[(vk,down) for vk in expected for down in (True,False)],(event,keys)
                business=[entry for entry in clicks if entry[0]!=0x200]
                if event in ('status','mouse'):
                    assert [m for m,_,_ in business]==[0x201,0x202]
                    u,v=(.91,.80) if event=='mouse' else (x,y)
                    assert all(abs(px-u*width)<1.1 and abs(py-v*height)<1.1 for _,px,py in business)
                else:assert not business,(event,business)
                assert not any(pad._key_state.values())
        route=helper.make_assist(pad)
        event='preview';focus=31;keys.clear();clicks.clear();layout()
        struct.pack_into('<I',buf,1144,0)
        struct.pack_into('<IIffQ',buf,3800,2,32,.48,.73,clock())
        route(0,base,False)
        sleep(.064);struct.pack_into('<Q',buf,3816,clock())
        route(0,base,False);assert not clicks and not keys
        sleep(.011);struct.pack_into('<Q',buf,3816,clock())
        route(0,base,False);route(0,base,False)
        assert [m for m,_,_ in clicks]==[0x200] and not keys and focus==32
        print('PASS card hover only, ordered focus, duel delay, centred status, single confirmation, wrong/stale/lost cancelled',width,height)

        # The grip previews the focused card without publishing a tap. Releasing
        # early stops focus/exits hover and still publishes nothing. make_assist
        # has no grip argument: until C++ commits, the pointer stays live and
        # the bus exports no new tap, so confirm/trigger stay off here.
        event='grip';focus=32;keys.clear();clicks.clear()
        gui.GetForegroundWindow.return_value=12
        layout()
        struct.pack_into('<I',buf,1144,0)
        def hover_cursor(obj):
            struct.pack_into('<IIffQ',buf,3800,2,obj,*positions[obj],clock())
        route=helper.make_assist(pad)
        def no_keys():
            assert all(not down for down in pad._key_state.values())
        def bus_touched():
            return [entry for entry in clicks if entry[0]!=0x200]
        def unchanged_tap(seq):
            assert struct.unpack_from('<I',buf,1144)[0]==seq
        for frame in range(12):
            stamp+=.040;layout();hover_cursor(32)
            assert route(0,base,False)==(0,False)
            assert struct.unpack_from('<I',buf,2424)[0]==32 and struct.unpack_from('<I',buf,3804)[0]==32
        unchanged_tap(0)
        assert not clicks and not keys and not bus_touched() and focus==32
        no_keys()
        stamp+=.012;focus=0;layout();struct.pack_into('<I',buf,3804,0)
        # A physical release just clears the cursor. It emits no Back event.
        assert route(0,base,False)==(0,False)
        unchanged_tap(0)
        assert not clicks and not keys and focus==0
        assert struct.unpack_from('<I',buf,2424)[0]==0 and struct.unpack_from('<I',buf,3804)[0]==0
        no_keys()

        # Let go and grip again. Only the newly published even tapSeq is real;
        # it confirms the keyboard-focused card with one Space press/release.
        focus=32;stamp+=.700;layout()
        hover_cursor(32)
        struct.pack_into('<IffIQ',buf,1144,2,*positions[32],32,clock())
        actual_tap=bytes(buf[1144:1168])
        assert route(0,base,False)==(0,False)
        assert keys==[(32,True),(32,False)],keys
        assert not clicks and focus==32 and bytes(buf[1144:1168])==actual_tap
        assert struct.unpack_from('<I',buf,2424)[0]==32 and struct.unpack_from('<I',buf,3804)[0]==32
        no_keys()
        for frame in range(12):
            stamp+=.040;layout();hover_cursor(32)
            assert route(0,base,False)==(0,False)
            assert keys==[(32,True),(32,False)] and not clicks
            assert bytes(buf[1144:1168])==actual_tap
            assert struct.unpack_from('<I',buf,2424)[0]==32 and struct.unpack_from('<I',buf,3804)[0]==32
        assert keys==[(32,True),(32,False)] and bytes(buf[1144:1168])==actual_tap
        no_keys()
        print('PASS grip preview and release cancel publish no confirmation; new tap confirms once across frames',width,height)

        # A later held preview then release keeps the already-confirmed tapSeq
        # on the bus without replaying its key or clicking. Cancel clears focus.
        for frame in range(3):
            stamp+=.040;layout();hover_cursor(32)
            assert route(0,base,False)==(0,False)
            assert bytes(buf[1144:1168])==actual_tap
            assert keys==[(32,True),(32,False)] and not clicks
            assert focus==32 and struct.unpack_from('<I',buf,2424)[0]==32
            assert struct.unpack_from('<I',buf,3804)[0]==32
            no_keys()
        stamp+=.040;focus=0;layout()
        struct.pack_into('<I',buf,3804,0)
        assert route(0,base,True)==(0,False)
        assert bytes(buf[1144:1168])==actual_tap
        assert keys==[(32,True),(32,False)] and not clicks
        assert struct.unpack_from('<I',buf,2424)[0]==0 and struct.unpack_from('<I',buf,3804)[0]==0
        no_keys()
        print('PASS old committed tapSeq remains live without replay during later preview and cancel',width,height)

        # The other real downstream confirmation is a business mouse pair on a
        # panel button. A distinct new tapSeq gets exactly one pair, never keys.
        focus=32;stamp+=.700;layout()
        hover_cursor(50)
        struct.pack_into('<IffIQ',buf,1144,4,.86,.42,50,clock())
        business_tap=bytes(buf[1144:1168])
        assert route(0,base,False,True,True)==(0,False)
        business=bus_touched()
        assert [m for m,_,_ in business]==[0x201,0x202]
        assert all(abs(px-.86*width)<1.1 and abs(py-.42*height)<1.1 for _,px,py in business)
        assert keys==[(32,True),(32,False)] and focus==32 and not any(pad._key_state.values())
        assert bytes(buf[1144:1168])==business_tap
        focus=50
        held=clicks[:]
        for frame in range(12):
            stamp+=.040;layout();hover_cursor(50)
            assert route(0,base,False,True,True)==(0,False)
            assert clicks==held and keys==[(32,True),(32,False)]
            assert bytes(buf[1144:1168])==business_tap and not any(pad._key_state.values())
        for cancelled in (False,True):
            stamp+=.040
            if cancelled:
                focus=0;layout();struct.pack_into('<I',buf,3804,0)
            else:
                layout();hover_cursor(50)
            assert route(0,base,cancelled)==(0,False)
            assert clicks==held and keys==[(32,True),(32,False)]
            assert bytes(buf[1144:1168])==business_tap and focus==(0 if cancelled else 50)
            assert struct.unpack_from('<I',buf,2424)[0]==(0 if cancelled else 50)
            assert struct.unpack_from('<I',buf,3804)[0]==(0 if cancelled else 50)
            assert not any(pad._key_state.values())
        no_keys()
        assert len(bus_touched())==2
        assert not api.mouse_event.call_count and not api.keybd_event.call_count
        print('PASS one business click pair from a fresh committed tapSeq; held frames and preview cancels add none and leave no keys',width,height)

        # Replay the XR hand-tagged tap alongside the raw controller feed.
        # Neither an empty trigger nor the old board hotspot can submit a card.
        event='hand';focus=32
        struct.pack_into('<BBB',buf,1280+1204,1,1,0)
        struct.pack_into('<B',buf,1280+1087,1)
        for ident,hand,submit in ((32,0,False),(32,1,True),(32,2,True),(32,3,False),
                                  (40,1,False),(40,2,True),(50,1,False)):
            stamp+=.5;focus=32;keys.clear();clicks.clear();layout()
            route=helper.make_assist(pad)
            struct.pack_into('<I',buf,1144,0)
            hover_cursor(ident)
            assert route(0,base,False,True,True)==(0,False)
            if ident==50:
                assert [m for m,_,_ in bus_touched()]==[0x201,0x202]
                clicks.clear()
            else:assert not keys and not bus_touched()
            route(0,base,False)
            stamp+=.4;layout()
            struct.pack_into('<IffIQ',buf,1144,2,*positions[ident],ident|(hand<<24),clock())
            for i in range(4):
                assert route(0,base,False,True,True)==(0,False)
                stamp+=.15;layout()
            assert keys.count((32,True))==keys.count((32,False))==int(submit),(ident,hand,keys)
            assert not bus_touched()
            no_keys()
        route=helper.make_assist(pad)
        struct.pack_into('<I',buf,1144,0)
        struct.pack_into('<IIffQ',buf,3800,2,0,0,0,clock())
        for _ in range(6):
            stamp+=.15;layout()
            assert route(0,base,False,True,True)==(0,False)
        route(0,base,False)
        stamp+=.5
        assert route(0,base,False,True,True)==(0,False)
        route(0,base,False)
        layout();struct.pack_into('<I',buf,1280,3)
        assert route(0,base,False,True,True)==(0,False)
        layout()
        struct.pack_into('<BB',buf,1280+1204,0,0)
        struct.pack_into('<B',buf,1280+1087,0)
        assert route(0,base,False,True,True)==(0,False)
        route(0,base,False)
        assert route(0,base,False,True,True)==(0,True)
        print('PASS card gesture from either hand, right-hand duel, normal status, no empty trigger or held press through transition',width,height)


if __name__=='__main__':
    for size in [(1920,1080),(3840,2160)]:replay(*size)
