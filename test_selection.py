"""Replay the two-stage drink and WaitPickKeyItems without a live game."""
import ctypes as c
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
        route=a.make_assist(pad)
        frame(1,50478,9900)
        press();clicks(1)
        # The game can cycle the selector in 30 ms while a mouse down/up lasts 48 ms.
        now+=48
        frame(1,50478,10030,ray=10000)
        press();press(False);press();clicks(1)
        assert not pad.u32(base,1080)
        now+=27
        frame(1,50450,10030)
        press();clicks(1)
        assert pad.u32(base,1080)
        press(False);press();press();clicks(2)
        press(False)
        print('PASS 30 ms reselection, stale first ray rejected, held trigger and exact second click')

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
        print('PASS skill Back, Skip and Comic Skip at original client coordinates, recenter rejects old movie ray')


if __name__=='__main__':
    replay()
