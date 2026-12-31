"""Offline replay for BeforeStart_V2: no real cursor moves or keyboard events."""
import ctypes as c
import struct
from unittest.mock import Mock, patch

import cup_assist as helper
import pukevr_pad as pad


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


if __name__=='__main__':
    for size in [(1920,1080),(3840,2160)]:replay(*size)
