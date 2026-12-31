"""Replay the two-stage drink and WaitPickKeyItems without a live game."""
import ctypes as c
from itertools import product
import struct
from unittest.mock import Mock, patch

import cup_assist as a
import pukevr_pad as pad


def replay():
    data=c.create_string_buffer(4096)
    base=c.addressof(data)
    now=10000
    api,gui,proc=Mock(),Mock(),Mock()
    gui.GetForegroundWindow.return_value=12
    gui.GetClientRect.return_value=(0,0,3840,2160)
    gui.GetCursorPos.return_value=(580,410)
    gui.ScreenToClient.side_effect=gui.ClientToScreen.side_effect=lambda w,p:p
    proc.GetWindowThreadProcessId.return_value=(0,7)
    def frame(kind,ident,start,ray=None,draw=None):
        struct.pack_into('<IIIQ',data,1036,kind,2,kind if draw is None else draw,now)
        struct.pack_into('<Q',data,1168,now if ray is None else ray)
        struct.pack_into('<IQ',data,1188,2,9500)
        struct.pack_into('<IIQIIIB3xQ',data,3856,2,7,now,2,ident,0,kind==a.RAY_PICKUP,start)
    def press(down=True):
        assert route(0,base,False,down,down)==(0,False)
    def clicks(n):
        events=[m.args[1] for m in gui.PostMessage.call_args_list if m.args[1]!=0x200]
        assert events==[0x201,0x202]*n,events
        assert not pad._key.called and not api.mouse_event.called
    with patch.object(c.windll.kernel32,'GetTickCount64',Mock(side_effect=lambda:now)), \
         patch.multiple(a,win32api=api,win32gui=gui,win32process=proc,win32event=Mock(),time=Mock()), \
         patch.multiple(pad,_game_window=lambda:12,_key=Mock(),log=Mock()):
        assert a.wake_pointer(12,7,base+1024)
        api.SetCursorPos.assert_called_once_with((1858,1002))
        gui.GetCursorPos.return_value=(1858,1002)
        assert a.wake_pointer(12,7,base+1024)
        api.SetCursorPos.assert_called_with((1981,1002))
        assert not a.wake_pointer(12,8,base+1024)
        gui.GetCursorPos.return_value=(580,410)
        route=a.make_assist(pad)
        frame(1,50478,9900)
        press();clicks(0)
        assert pad.u32(base,1080)
        def grip(seq,ident,stage):
            struct.pack_into('<IIQQQII',data,1240,seq,ident,now,stage,9500,2,1)
            press(False)
        grip(12,50478,9900);clicks(1)
        # The game can cycle the selector in 30 ms while a mouse down/up lasts 48 ms.
        now+=48
        frame(1,50478,10030,ray=10000)
        press();press(False);press();clicks(1)
        assert not pad.u32(base,1080)
        now+=27
        frame(1,50450,10030)
        press();clicks(1)
        assert pad.u32(base,1080)
        press(False);press();press();clicks(1)
        grip(14,50450,10030);clicks(2)
        press(False)
        print('PASS 30 ms reselection, trigger ignored, two distinct stage-checked grip requests')

        now+=1000
        frame(3,91,now-10,draw=1)
        press();press(False);clicks(2)
        frame(3,91,now-10)
        press();clicks(3)
        now+=60
        frame(3,92,now-15)
        press();clicks(3);press(False);press();clicks(4)
        now+=80
        frame(3,93,now-20)
        press(False);press();clicks(5)
        print('PASS reject old glass beam, two separate key presses, fragment without battle HUD')

        now+=100
        frame(0,0,0)
        struct.pack_into('<I',data,1024,7)
        struct.pack_into('<Q',data,1096,now)
        struct.pack_into('<IIQIffffI',data,1280,4,1,now,1,.4,.82,.6,.89,78)
        struct.pack_into('<B',data,1280+1213,1)
        struct.pack_into('<IIffQ',data,3800,4,78,.5,.85,now)
        press();clicks(5);press(False);press();press();clicks(6)
        assert gui.PostMessage.call_args_list[-1].args[3]&65535==1920
        press(False)
        now+=300
        frame(3,91,now-20)
        struct.pack_into('<I',data,1024,0)
        def close_on_validation(window,pt):
            frame(3,91,now)
            return pt
        gui.ScreenToClient.side_effect=close_on_validation
        press();clicks(6)
        print('PASS no carried ItemGet OK click and no confirmation across same-ID stage replacement')

        gui.ScreenToClient.side_effect=lambda w,p:p
        for i,(page,button,x) in enumerate([(7,801,.07),(7,802,.92),(2,901,.92)]):
            now+=400;frame(0,0,0)
            struct.pack_into('<III',data,1024,page,32,page==2)
            struct.pack_into('<Q',data,1096,0 if page==2 else now)
            struct.pack_into('<I',data,1176,48)
            struct.pack_into('<I',data,1184,32 if page==2 else 48)
            struct.pack_into('<IIQIffffI',data,1280,6,2,now,1,x-.055,.90,x+.055,.956,button)
            struct.pack_into('<BBB',data,1280+1213,0,7 if page==7 else 0,2 if page==2 else 0)
            if page==7:
                struct.pack_into('<IIffQ',data,3800,6,0,.5,.5,now)
                press(False);press();press();clicks(6+i)
            struct.pack_into('<IIffQ',data,3800,6,button,x,.93,now)
            press(False);press();press();clicks(7+i)
            assert abs((gui.PostMessage.call_args_list[-1].args[3]&65535)-x*3840)<1.1
        now+=400;frame(0,0,0)
        struct.pack_into('<Q',data,1288,now)
        struct.pack_into('<Q',data,3816,now)
        struct.pack_into('<I',data,1028,33)
        press(False);press();clicks(9)
        now+=300;frame(1,45,now-30)
        struct.pack_into('<II',data,1032,0,1)
        def lift(seq,ident,start,ray=9500,hand=2,kind=1):
            struct.pack_into('<IIQQQII',data,1240,seq,ident,now,start,ray,hand,kind)
            press(False)
        lift(2,45,9900)
        lift(4,46,now-30)
        lift(6,45,now-30,hand=1)
        lift(8,45,now-30,ray=9400)
        clicks(9)
        lift(10,45,now-30)
        press(False);clicks(10)
        assert pad.u32(base,3824)==10
        print('PASS single native lift with stage, target, hand, generation and ack checks')
        print('PASS skill Back, Skip and Comic Skip at original client coordinates, recenter rejects old movie ray')
        stage=now-30
        assert route(8,base,False)==(8,False)
        now+=350;frame(1,45,stage)
        lift(16,45,stage);clicks(10)
        now+=260;frame(1,45,stage)
        lift(18,45,stage);clicks(11)
        assert pad.u32(base,3824)==18
        print('PASS recentered stick accepts the next grip without a trigger')

        now+=300;frame(3,45,stage)
        assert route(8,base,False)==(8,False)
        now+=300;frame(3,45,stage)
        lift(20,45,stage,kind=3);clicks(11)
        now+=350;frame(3,45,stage)
        lift(22,45,stage,kind=3);clicks(12)
        assert pad.u32(base,3824)==22
        now+=300;frame(3,45,stage)
        assert route(8,base,False)==(8,False)
        now+=300;frame(3,45,stage)
        press();clicks(12);press(False)
        now+=350;frame(3,45,stage)
        press();clicks(13);press(False)
        now+=300;frame(3,45,stage)
        assert route(8,base,False)==(8,False)
        now+=100;frame(3,45,stage)
        assert route(0,base,True,True,True)==(0,False)
        route(0,base,False);clicks(13)
        struct.pack_into('<III',data,1024,0,0,0)
        frame(0,0,0)
        assert route(0,base,False,True,True)==(0,True)
        now+=700;frame(3,45,stage)
        assert route(0,base,False,True,True)==(0,False)
        press(False);clicks(13)
        print('PASS held trigger stays consumed across pickup appear, cooldown/cancel guard and trigger alone')
        # A selector, its ray and its stable selection sample are published
        # separately. A trigger held from exploration can reach them in any order.
        for kind,draw in ((0,3),(3,0),(3,3)):
            now+=300;frame(0,0,0)
            assert route(0,base,False,True,True)==(0,True)
            frame(kind,45,stage,draw=draw)
            struct.pack_into('<I',data,3856,3)  # in-progress write
            press();clicks(13)
            frame(0,0,0)
            press();press(False);clicks(13)
            frame(kind,45,stage,draw=draw)
            now+=160  # stale selection snapshot
            press();press(False);clicks(13)
        print('PASS no fallback Space on partial, torn or stale pickup frames')

        # Include positive controls at ages 0 and 129 ms and the two
        # neighbouring invalid ages. Run without a live cursor or game.
        c.memset(base,0,len(data))
        route=a.make_assist(pad)
        pairs=[(kind,draw) for kind in (0,1,3) for draw in (0,1,3) if kind or draw]
        cases=delivered=0
        for case in product(pairs,(0,129,130,600),(0,1),(0,1),(0,72),(0,1),(0,1,2)):
            (kind,draw),age,torn,mode,hit,held,action=case
            gui.PostMessage.reset_mock()
            now+=800;frame(0,0,0)
            press(False)
            if held:assert route(0,base,False,True,True)==(0,True)
            frame(kind,hit,now-600,draw=draw)
            struct.pack_into('<I',data,3856,3 if torn else 4)
            struct.pack_into('<Q',data,3864,now-age)
            struct.pack_into('<I',data,3880,mode)
            assert not route(8 if action==1 else 0,base,action==2,True,True)[1],case
            now+=20;frame(0,0,0)
            press()
            valid=kind==draw==3 and age<130 and hit and not (held or action or torn or mode)
            clicks(int(bool(valid)))
            delivered+=bool(valid)
            cases+=1
        assert delivered==2
        print('PASS',cases,'trigger transitions with only',delivered,'fresh positive pickup controls delivered')



def replay_pair():
    """Run the native two-glass state machine and the real input router together."""
    from pathlib import Path
    import os
    dll=c.CDLL(str(Path(__file__).resolve().parent/'build'/'test_pair_bridge.dll'))
    dll.startPair.restype=c.c_void_p
    gui,api,proc=Mock(),Mock(),Mock()
    gui.GetForegroundWindow.return_value=12
    gui.GetClientRect.return_value=(0,0,3840,2160)
    gui.GetCursorPos.return_value=(580,410)
    gui.ScreenToClient.side_effect=gui.ClientToScreen.side_effect=lambda w,p:p
    proc.GetWindowThreadProcessId.return_value=(0,os.getpid())
    trials=0
    with patch.object(c.windll.kernel32,'GetTickCount64',Mock(side_effect=lambda:now)), \
         patch.multiple(a,win32api=api,win32gui=gui,win32process=proc,win32event=Mock(),time=Mock()), \
         patch.multiple(pad,_game_window=lambda:12,_key=Mock(),log=Mock()):
        for hz,lag,ignored in product((60,72,80,90,120,144),(0,120,950,2300),(0,1,2)):
            now=1032
            base=dll.startPair()
            assert base
            route=a.make_assist(pad)
            events=[]
            def posted(window,message,button,pos):
                if message==0x200:return
                # A delivery ACK must still be absent during both window messages.
                assert pad.u32(base,3824)!=pad.u32(base,1240)
                events.append((message,pad.u32(base,1244),pad.u32(base,1272)))
            gui.PostMessage.side_effect=posted
            def frame(page,action=0,taken=0):
                nonlocal now
                now+=round(1000/hz)
                phase=dll.framePair(now,page,action,taken)
                assert phase>=0,(phase,hz,lag,ignored,page,now)
                # prepareHands masks trigger values during every captured frame.
                # Also inject raw pulls on the live chooser to test router fallback.
                down=bool(page and action&8)
                assert route(0,base,False,down,down)==(0,False)
                assert not pad._key.called and not api.mouse_event.called
                return phase
            for stage in (1,2):
                if stage==2:
                    for _ in range(hz//4):assert frame(0,taken=1)
                for attempt in range(1+(stage==ignored)):
                    before=len(events)
                    for _ in range(hz*4):
                        action=3 if stage==1 and attempt==0 else 0
                        assert frame(stage,action)
                        if len(events)>before:break
                    assert events[before:]==[(0x201,80+stage,stage),(0x202,80+stage,stage)],(events,hz,lag,ignored)
                    assert pad.u32(base,3824)==pad.u32(base,1240)
                # Even a lingering chooser cannot turn the same gesture, trigger,
                # or a new squeeze/lift into a third selection.
                for i in range(1+round(lag*hz/1000)):
                    action=8 if i<3 else 0 if i<6 else 2 if i<10 else 6
                    assert frame(stage,action,1)
            for _ in range(hz//3):phase=frame(0,taken=1)
            assert not phase and len(events)==4+2*bool(ignored),(phase,events,hz,lag,ignored)
            trials+=1
            gui.PostMessage.reset_mock()
            pad.log.reset_mock()
    print('PASS',trials,'native + Python pair replays at 60-144 Hz, 0-2300 ms residual selector, no extra picks or Space, bounded ignored-click recovery')


if __name__=='__main__':
    import sys
    if '--pair' in sys.argv:replay_pair()
    else:replay()
