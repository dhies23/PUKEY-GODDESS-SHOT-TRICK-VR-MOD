"""Replay the game-thread selection mailbox, buttons and controller presses."""
import ctypes as c
import struct
from unittest.mock import patch,Mock
import cup_assist as a
import pukevr_pad as p


def run():
    buf=c.create_string_buffer(4096)
    address=c.addressof(buf)
    k=a.c.windll.kernel32
    k.GetTickCount64.restype=c.c_ulonglong
    def publish(ident=42,mode=0,age=0,ray_age=0,seq=2):
        now=k.GetTickCount64()
        struct.pack_into('<IIIQ',buf,1024+12,1,2,1,now)
        struct.pack_into('<Q',buf,1168,now-ray_age)
        struct.pack_into('<IIQIII',buf,3856,seq,1,now-age,2,ident,mode)
    api,gui,proc=Mock(),Mock(),Mock()
    gui.GetForegroundWindow.return_value=12
    gui.WindowFromPoint.return_value=999
    gui.GetClientRect.return_value=(0,0,1920,1080)
    gui.ScreenToClient.return_value=(543,210)
    proc.GetWindowThreadProcessId.return_value=(0,1)
    def clicks():
        return [call.args for call in gui.PostMessage.call_args_list if call.args[1]==0x201]
    with patch.multiple(a,win32api=api,win32gui=gui,win32event=Mock(),win32process=proc), patch.multiple(p,_game_window=lambda:12,log=Mock()):
        route=a.make_assist(p)
        for case in [dict(ident=0),dict(age=180),dict(ray_age=150),dict(seq=3),dict(mode=2)]:
            publish(**case)
            assert route(0,address,False,True)==(0,False)
            route(0,address,False)
            assert not clicks() and not p.u32(address,1080)
        publish(mode=1)
        assert route(0,address,False,True)==(0,False)
        assert not p.u32(address,1080) and not clicks()
        route(0,address,False)
        publish()
        assert route(0,address,False,True)==(0,False)
        assert route(0,address,False,True)==(0,False)
        assert not clicks()
        assert not route(0,address,False,False,False)[1]
        publish()
        assert route(0,address,False,True,True)==(0,False) and not clicks()
        assert p.u32(address,1080)
        route(0,address,False)
        publish()
        gui.ScreenToClient.side_effect=lambda *args: publish(44) or (543,210)
        assert route(0,address,False,True)==(0,False)
        gui.ScreenToClient.side_effect=None
        assert not clicks() and not api.mouse_event.called and not api.SetCursorPos.called
        route(0,address,False)
        gui.PostMessage.reset_mock()
        print('PASS mirror, native focus modes, stale, torn, changed and held selection')
        struct.pack_into('<II',buf,1036,0,2)
        struct.pack_into('<I',buf,1044,0)
        gui.ClientToScreen.side_effect=lambda w,pt:pt
        struct.pack_into('<I',buf,1024,7)
        gui.GetCursorPos.return_value=(480,540)
        struct.pack_into('<IQ',buf,1088+4,0,k.GetTickCount64())
        struct.pack_into('<IIQIffffI',buf,1280,2,1,k.GetTickCount64(),1,.20,.42,.35,.58,71)
        struct.pack_into('<IffIQ',buf,1088+56,2,.25,.5,71,k.GetTickCount64())
        route(0,address,False)
        route(0,address,False)
        api.SetCursorPos.assert_called_once_with((480,540))
        assert len(clicks())==1
        assert [m.args[1] for m in gui.PostMessage.call_args_list]==[0x200,0x201,0x202]
        struct.pack_into('<Iff4xQ',buf,1088+56,4,.25,.5,k.GetTickCount64()-350)
        route(0,address,False)
        assert len(clicks())==1
        import time
        time.sleep(.25)
        struct.pack_into('<Q',buf,1096,k.GetTickCount64())
        struct.pack_into('<Q',buf,1288,k.GetTickCount64())
        struct.pack_into('<IIffQ',buf,3800,2,71,.25,.5,k.GetTickCount64())
        assert route(0,address,False,True)==(0,False)
        assert route(0,address,False,True)==(0,False)
        assert len(clicks())==2
        route(0,address,False)
        # A recent cursor can outlive the displayed panel during a transition.
        time.sleep(.25)
        struct.pack_into('<Q',buf,1288,k.GetTickCount64())
        struct.pack_into('<Q',buf,1096,0)
        struct.pack_into('<IIffQ',buf,3800,6,71,.25,.5,k.GetTickCount64())
        assert route(0,address,False,True)==(0,False)
        assert len(clicks())==2, 'clicked a hidden panel'
        route(0,address,False)
        struct.pack_into('<Q',buf,1096,k.GetTickCount64())
        struct.pack_into('<IIffQ',buf,3800,8,71,.25,.5,k.GetTickCount64()-200)
        assert route(0,address,False,True)==(0,False), 'stale target leaked keyboard confirm'
        assert len(clicks())==2
        route(0,address,False)
        struct.pack_into('<IIffQ',buf,3800,10,0,0,0,k.GetTickCount64())
        assert route(0,address,False,True)==(0,True), 'no pointer must allow normal confirm'
        route(0,address,False)
        struct.pack_into('<Q',buf,1288,k.GetTickCount64())
        struct.pack_into('<IffIQ',buf,1144,6,.25,.5,71,k.GetTickCount64()-350)
        struct.pack_into('<IIffQ',buf,3800,12,71,.25,.5,k.GetTickCount64())
        assert route(0,address,False,True)==(0,False), 'old touch masked a fresh ray'
        assert len(clicks())==3
        route(0,address,False)
        time.sleep(.25)
        struct.pack_into('<Q',buf,1096,k.GetTickCount64())
        struct.pack_into('<Q',buf,1288,k.GetTickCount64())
        struct.pack_into('<IIffQ',buf,3800,14,71,.80,.5,k.GetTickCount64())
        assert route(0,address,False,True)==(0,False)
        assert len(clicks())==3
        # Same button and UV but the board moved from two planes onto one.
        route(0,address,False)
        struct.pack_into('<III',buf,1088+88,12,11,11)
        struct.pack_into('<IffIQ',buf,1144,8,.25,.5,71,k.GetTickCount64())
        route(0,address,False)
        struct.pack_into('<IIffQ',buf,3800,16,71,.25,.5,k.GetTickCount64())
        assert route(0,address,False,True)==(0,False)
        assert len(clicks())==3, 'input from a previous layout survived a merge'
        struct.pack_into('<III',buf,1088+88,12,12,12)
        print('PASS pending touch and ray rejected after board merge')
        # Live glasses block the ray but not a physical tap. The desktop mirror
        # intercepts WindowFromPoint, the cursor is warped, the client is 4K.
        route(0,address,False)
        gui.GetClientRect.return_value=(0,0,3840,2160)
        gui.WindowFromPoint.return_value=999
        time.sleep(.26)
        publish()
        struct.pack_into('<Q',buf,1096,k.GetTickCount64())
        struct.pack_into('<Q',buf,1288,k.GetTickCount64())
        struct.pack_into('<IffIQ',buf,1144,10,.25,.5,71,k.GetTickCount64())
        assert route(0,address,False,True)==(0,False)
        assert route(0,address,False,True)==(0,False)
        assert len(clicks())==4 and clicks()[-1]==(12,0x201,1,960|(1080<<16))
        assert not api.mouse_event.called, 'UI tap leaked into a glass or desktop click'
        assert a.win32event.SetEvent.call_count>=2
        assert not a.panel_click(12,.25,.5,Mock(side_effect=[True,False]))
        assert len(clicks())==4, 'clicked after losing foreground'
        print('PASS direct touch with glass selection, 4K mirror, focus loss, no duplicate click')
        time.sleep(.25)  # outside the touch-to-click debounce interval
        assert route(8,address,False)==(8,False)
        publish()
        assert route(0,address,False,True)==(0,False)
        print('PASS stick navigation cannot submit a glass without a grip')

        route=a.make_assist(p)
        gui.PostMessage.reset_mock()
        api.SetCursorPos.reset_mock()
        publish(mode=1)
        assert route(0,address,False,False,True)==(0,False)
        assert route(0,address,False,True,True)==(0,False)
        assert not clicks() and api.SetCursorPos.call_count==1
        assert [m.args[1] for m in gui.PostMessage.call_args_list]==[0x200]
        time.sleep(.025)
        publish(ident=45)
        assert route(0,address,False,True,True)==(0,False) and not clicks()
        route(0,address,False)
        struct.pack_into('<Q',buf,1192,k.GetTickCount64())
        publish(ident=45,ray_age=50)
        assert route(0,address,False,True)==(0,False) and not clicks()
        route(0,address,False)
        time.sleep(.025)
        for target in (45,46,47):
            publish(ident=target)
            assert route(0,address,False,True,True)==(0,False)
            assert route(0,address,False,True,True)==(0,False)
            assert not clicks() and p.u32(address,1080)
            route(0,address,False)
        print('PASS pointer wake once, no delayed click, old hand invalidated, three different glass IDs')

        # The mouse ray terminates on a live UI button even during glass selection.
        publish()
        struct.pack_into('<I',buf,1044,0)
        struct.pack_into('<Q',buf,1096,k.GetTickCount64())
        struct.pack_into('<Q',buf,1288,k.GetTickCount64())
        struct.pack_into('<IIffQ',buf,3800,18,71,.25,.5,k.GetTickCount64())
        assert route(0,address,False,True,True)==(0,False)
        assert len(clicks())==1 and clicks()[-1]==(12,0x201,1,960|(1080<<16))
        print('PASS panel ray has priority over glass selection with no second confirmation')
        route(0,address,False)
        time.sleep(.26)
        publish(ident=47)
        gui.ScreenToClient.return_value=(-1,210)
        api.SetCursorPos.reset_mock()
        assert route(0,address,False,True,True)==(0,False)
        assert len(clicks())==1 and not api.SetCursorPos.called
        route(0,address,False)
        time.sleep(.03)
        publish(ident=47)
        def swap_hand(*args):
            struct.pack_into('<Q',buf,1192,k.GetTickCount64())
            return 512,240
        gui.ScreenToClient.side_effect=swap_hand
        assert route(0,address,False,True,True)==(0,False)
        assert len(clicks())==1
        print('PASS no trigger click or cursor warp after switching hands or leaving the client')

        route=a.make_assist(p)
        gui.ScreenToClient.side_effect=None
        gui.ScreenToClient.return_value=(500,500)
        api.SetCursorPos.reset_mock()
        gui.PostMessage.reset_mock()
        publish(0,mode=1)
        route(0,address,False)
        time.sleep(.083)
        publish(0,mode=1)
        route(0,address,False)
        assert api.SetCursorPos.call_count==1 and not clicks()
        for ident in (45,46,0,47,0):
            time.sleep(.02)
            publish(ident)
            route(0,address,False)
            assert p.u32(address,1080)==bool(ident)
        assert api.SetCursorPos.call_count==1 and not clicks()
        publish(45)
        struct.pack_into('<Q',buf,1224,k.GetTickCount64())
        assert route(0,address,False,True,True)==(0,False) and not clicks()
        assert not p.u32(address,1080)
        struct.pack_into('<Q',buf,1224,0)
        assert route(0,address,False,True,True)==(0,False) and not clicks()
        route(0,address,False)
        publish(45)
        assert route(0,address,False,True,True)==(0,False) and not clicks()
        print('PASS passive hover before trigger, switch/leave, drag lock and no delayed confirmation')

if __name__=='__main__':
    run()
