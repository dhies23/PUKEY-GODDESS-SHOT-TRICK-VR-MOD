"""Offline replay for check buttons, status hover and return to glass selection."""
import ctypes as c
import struct
from unittest.mock import Mock, patch

import cup_assist as helper
import pukevr_pad as pad


def replay(width,height,direct):
    buf=c.create_string_buffer(4096)
    base=c.addressof(buf)
    now=10000
    api,gui,proc=Mock(),Mock(),Mock()
    gui.GetForegroundWindow.return_value=12
    gui.GetClientRect.return_value=(0,0,width,height)
    gui.GetCursorPos.return_value=(0,0)
    gui.ScreenToClient.side_effect=gui.ClientToScreen.side_effect=lambda hwnd,pt:pt
    proc.GetWindowThreadProcessId.return_value=(0,7)
    messages=[]
    gui.PostMessage.side_effect=lambda hwnd,msg,wp,lp:messages.append((msg,lp&65535,lp>>16))
    struct.pack_into('<I',buf,1024,7)
    struct.pack_into('<III',buf,1176,9,9,9)
    taps=0
    def ui(page=0):
        struct.pack_into('<Q',buf,1096,now)
        buttons=[(.87,.89,.99,.97,78)] if page else [(.75,.538,.999,.993,32),
                 (.812,.444,1,.524,45),(.812,.530,1,.609,46)]
        struct.pack_into('<IIQI',buf,1280,2,1,now,len(buttons))
        for i,b in enumerate(buttons):struct.pack_into('<ffffI',buf,1300+20*i,*b)
        struct.pack_into('<IIII',buf,1280+1128,0,0 if page else 32,0,0 if page else 46)
        struct.pack_into('<IB',buf,1280+1208,0 if page else 45,page)
        struct.pack_into('<IIQIII',buf,3856,2,7,now,0,0,0)
    def point(ident,u,v):
        nonlocal taps
        struct.pack_into('<IIffQ',buf,3800,2,ident,u,v,now)
        if direct:
            taps+=2
            struct.pack_into('<IffIQ',buf,1144,taps,u,v,ident,now)
        for _ in range(3):assert route(0,base,False,not direct,not direct)==(0,False)
        route(0,base,False)
    def beam(since,age=0):
        struct.pack_into('<IIIQ',buf,1036,2,2,2,now-age)
        struct.pack_into('<Q',buf,1168,now)
        struct.pack_into('<IQ',buf,1188,2,since)
    def check_click(u,v):
        assert [m for m,x,y in messages if m!=0x200]==[0x201,0x202],messages
        assert all(abs(x-u*width)<=1 and abs(y-v*height)<=1 for m,x,y in messages if m!=0x200)
        messages.clear()
    with patch.object(c.windll.kernel32,'GetTickCount64',Mock(side_effect=lambda:now)), \
         patch.multiple(helper,win32api=api,win32gui=gui,win32process=proc,win32event=Mock(),time=Mock()), \
         patch.multiple(pad,_game_window=lambda:12,_key=Mock(),log=Mock()):
        route=helper.make_assist(pad)
        for ident,v,cy in [(45,.48,.484),(46,.54,.5695)]:
            ui()
            point(ident,.85,v)
            check_click(.906,cy)
            now+=350
        ui(1)
        struct.pack_into('<IIffQ',buf,3800,4,0,0,0,now)
        start=now-20
        beam(start)
        for i in range(25):
            ui(1);beam(start)
            assert route(0,base,False,i%3==1,True)==(0,False)
            now+=15
        assert [m for m,x,y in messages]==[0x200] and not api.mouse_event.called
        assert not pad._key.called and not pad.u32(base,1080)
        messages.clear()
        # Never wake another process, or a stale/dragging/hidden panel.
        gui.GetForegroundWindow.return_value=13;beam(now-1);route(0,base,False)
        gui.GetForegroundWindow.return_value=12;beam(now-2,200);route(0,base,False)
        beam(now-3);struct.pack_into('<Q',buf,1224,now);route(0,base,False)
        now+=300;beam(now-4);route(0,base,False)
        ui(2);beam(now-5);route(0,base,False)
        assert not messages
        ui(1);struct.pack_into('<I',buf,1044,0)
        point(78,.92,.93);check_click(.92,.93)
        now+=350;ui(1);beam(now-30)
        struct.pack_into('<IIffQ',buf,3800,4,0,0,0,now)
        assert route(0,base,False,True,True)==(0,False)
        # A late inspection ray cannot become glass confirmation on the next draw.
        now+=30;ui();struct.pack_into('<I',buf,1036,1)
        struct.pack_into('<IIQIII',buf,3856,2,7,now,3,90,0)
        assert route(0,base,False,True,True)==(0,False)
        struct.pack_into('<I',buf,1044,1)
        assert route(0,base,False,True,True)==(0,False)
        assert all(m==0x200 for m,x,y in messages) and not pad._key.called
        print('PASS check buttons, hover only, interruption, Back and no carried glass press',width,height,'touch' if direct else 'ray')


def reroll_replay(width,height):
    """The reroll page keeps its choices, but uses native status-style hover."""
    buf=c.create_string_buffer(4096)
    base=c.addressof(buf)
    now=20000
    api,gui,proc,event=Mock(),Mock(),Mock(),Mock()
    gui.GetForegroundWindow.return_value=12
    gui.GetClientRect.return_value=(0,0,width,height)
    gui.GetCursorPos.return_value=(0,0)
    gui.ScreenToClient.side_effect=gui.ClientToScreen.side_effect=lambda hwnd,pt:pt
    proc.GetWindowThreadProcessId.return_value=(0,7)
    messages=[]
    gui.PostMessage.side_effect=lambda hwnd,msg,wp,lp:messages.append((msg,lp&65535,lp>>16))
    struct.pack_into('<I',buf,1024,7)       # screen = MATCH
    struct.pack_into('<I',buf,3860,7)       # selection/process owner pid
    struct.pack_into('<III',buf,1176,9,9,9) # geometry for Match

    def stamp_page(valid=True,choices=(72,73),palm=True):
        struct.pack_into('<Q',buf,1096,now) # TouchBus layoutTime
        struct.pack_into('<IIQI',buf,1280,2,1,now if valid else now-300,2)
        struct.pack_into('<ffffIffffI',buf,1300,
                         .02,.80,.24,.88,72,.76,.80,.98,.88,73)
        struct.pack_into('<II',buf,1280+1128,*choices)
        struct.pack_into('<B',buf,1280+1086,int(bool(palm)))
        struct.pack_into('<B',buf,1280+1087,0)     # not duel/covered
        struct.pack_into('<B',buf,1280+1204,1)     # battle
        struct.pack_into('<BBB',buf,1280+1205,0,0,0) # card/explore/handPage
        struct.pack_into('<BBBB',buf,1280+1212,0,0,0,0) # check/item/skill/story

    def stamp_ray(kind=2,enabled=2,age=0,since=None):
        struct.pack_into('<I',buf,1024+12,kind)
        struct.pack_into('<I',buf,1024+20,enabled)
        struct.pack_into('<Q',buf,1024+24,now-age)
        struct.pack_into('<I',buf,1024+16,2)
        struct.pack_into('<I',buf,1024+8,0)        # not blocked
        struct.pack_into('<Q',buf,1024+144,now-age) # rayTime
        struct.pack_into('<Q',buf,1024+168,now-10 if since is None else since)
        struct.pack_into('<I',buf,1024+164,2)       # rayHand

    with patch.object(c.windll.kernel32,'GetTickCount64',Mock(side_effect=lambda:now)), \
         patch.multiple(helper,win32api=api,win32gui=gui,win32process=proc,win32event=event,time=Mock()), \
         patch.multiple(pad,_game_window=lambda:12,_key=Mock(),log=Mock()):
        route=helper.make_assist(pad)
        ray_start=now-10
        stamp_page();stamp_ray(since=ray_start)
        assert route(0,base,False)==(0,False)
        assert messages==[(0x200,int(width*.484),int(height*.464))],messages
        logs=[str(call) for call in pad.log.call_args_list]
        assert any('reroll hover: native cursor trace active' in s for s in logs),logs
        assert any('reroll hover: pointer requested' in s for s in logs),logs
        assert not pad._key.called and not event.SetEvent.called and not api.mouse_event.called

        # A trigger while the ray is off the UI choices still never becomes a glass click.
        messages.clear();now+=20;stamp_page();stamp_ray(since=ray_start)
        assert route(0,base,False,True,True)==(0,False)
        assert not messages and not pad._key.called and not event.SetEvent.called

        # A stale/non-inspection page must not wake the pointer even after 750 ms.
        messages.clear();now+=1000
        stamp_page(valid=False);stamp_ray(age=200,since=now-100)
        assert route(0,base,False)==(0,False)
        assert not messages and not pad._key.called and not event.SetEvent.called
        now+=20;stamp_page();stamp_ray(since=now-10)
        assert route(0,base,False)==(0,False)
        assert messages==[(0x200,int(width*.484),int(height*.464))],messages

        # A glass mailbox left behind by the previous selection stage is ignored
        # while the reroll page is live, even before the C++ ray kind catches up.
        messages.clear();pad._key.reset_mock();event.SetEvent.reset_mock()
        now+=20;stamp_page();stamp_ray(kind=1,enabled=1)
        struct.pack_into('<IIQIII',buf,3856,2,7,now,3,45,0)
        struct.pack_into('<BB',buf,3884,0,0)
        struct.pack_into('<Q',buf,3888,now-5)
        assert route(0,base,False)==(0,False)
        assert not event.SetEvent.called and not messages and not pad._key.called
        assert route(0,base,False,True,True)==(0,False)
        assert not event.SetEvent.called and not messages and not pad._key.called

        # Leaving the reroll page restores ordinary glass selection.
        now+=20;stamp_page(choices=(0,0),palm=False);stamp_ray(kind=1,enabled=1)
        struct.pack_into('<Q',buf,3864,now)
        struct.pack_into('<Q',buf,3888,now-5)
        assert route(0,base,False)==(0,False)
        assert event.SetEvent.called and not messages and not pad._key.called
        print('PASS reroll choices keep native hover without glass event or accidental click',width,height)


if __name__=='__main__':
    for size in ((1920,1080),(3840,2160)):
        for direct in (False,True):replay(*size,direct)
        reroll_replay(*size)
