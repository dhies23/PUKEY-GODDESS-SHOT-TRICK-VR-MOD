"""Exercise PostMessage on a real off-screen HWND without moving the desktop cursor."""
import ctypes as c
import os
import struct
import time
from unittest.mock import patch, Mock

import win32api
import win32con
import win32gui

import cup_assist
import pukevr_pad as pad


def replay_choices(width,height):
    buf=c.create_string_buffer(4096)
    base=c.addressof(buf)
    # Model the producer and input thread on the same clock. A busy build
    # machine can sleep through an entire snapshot lifetime on a 12 ms wait.
    stamp=10000
    clock=Mock(side_effect=lambda:stamp)
    gui=Mock()
    gui.GetClientRect.return_value=(0,0,width,height)
    gui.GetForegroundWindow.return_value=12
    proc=Mock()
    proc.GetWindowThreadProcessId.return_value=(0,7)
    gui.ScreenToClient.side_effect=lambda hwnd,pt:pt
    struct.pack_into('<I',buf,1024,7)
    struct.pack_into('<I',buf,3860,7)
    struct.pack_into('<III',buf,1176,9,9,9)
    events=[]
    def layout(focus=None):
        now=clock()
        struct.pack_into('<Q',buf,1096,now)
        struct.pack_into('<IIQI',buf,1280,2,1,now,2)
        struct.pack_into('<ffffIffffI',buf,1300,0,.537 if focus==0 else .593,.258,1,72,
                         .776,.537 if focus==1 else .593,1,.998,73)
        struct.pack_into('<II',buf,1280+1128,0 if mode=='center' and side else 72,
                         0 if mode=='center' and not side else 73)
    def key(vk,scan,down):
        events.append((vk,down))
        if down and vk in (65,68):
            if mode=='change':struct.pack_into('<II',buf,1280+1128,0,0)
            if mode=='lost':gui.GetForegroundWindow.return_value=18
            if mode in ('lift','expired'):layout(side)
            if mode=='center':gui.GetCursorPos.return_value=(int(u*width),int(v*height))
        return True
    def sleep(seconds):
        nonlocal stamp
        stamp+=320 if mode=='expired' else round(seconds*1000)
        if mode=='wrong':layout(1-side)
    with patch.object(c.windll.kernel32,'GetTickCount64',clock), \
         patch.multiple(cup_assist,win32gui=gui,win32process=proc,win32event=Mock(),win32api=Mock(),
                        time=Mock(sleep=sleep,monotonic=lambda:stamp/1000)), \
         patch.multiple(pad,_game_window=lambda:12,_key=key,log=Mock()):
        for direct in (True,False):
            for side,(u,v) in enumerate(((.115,.730),(.907,.804))):
                for mode in ('center','lift','lost','change','wrong','already','moved','expired'):
                    route=cup_assist.make_assist(pad)
                    struct.pack_into('<I',buf,1144,0)
                    struct.pack_into('<I',buf,3800,0)
                    gui.GetForegroundWindow.return_value=12
                    gui.GetCursorPos.return_value=(width//2,height//2)
                    layout(side if mode=='already' else 1-side)
                    if mode=='moved':struct.pack_into('<f',buf,1304+side*20,.92)
                    now=clock()
                    if direct:
                        struct.pack_into('<IffIQ',buf,1144,2,u,v,72+side,now)
                    else:
                        struct.pack_into('<IIffQ',buf,3800,2,72+side,u,v,now)
                    events.clear()
                    for _ in range(3):assert route(0,base,False,not direct,not direct)==(0,False)
                    expected=[] if mode in ('already','moved') else [68 if side else 65]
                    if mode=='wrong':expected.append(39 if side else 37)
                    if mode in ('center','lift','already'):expected.append(32)
                    assert events==[(vk,down) for vk in expected for down in (True,False)],(direct,side,mode,events)
                    assert not any(pad._key_state.values()) and not gui.PostMessage.called
        print('PASS WB_Choise A/D + Space, lifted/single centred/already focused, lost, wrong, moved and disabled',width,height)


def replay_reroll_choices(width,height):
    buf=c.create_string_buffer(4096)
    base=c.addressof(buf)
    clock=c.windll.kernel32.GetTickCount64
    clock.restype=c.c_ulonglong
    gui=Mock()
    gui.GetClientRect.return_value=(0,0,width,height)
    gui.GetForegroundWindow.return_value=12
    gui.GetCursorPos.return_value=(0,0)
    proc=Mock()
    proc.GetWindowThreadProcessId.return_value=(0,7)
    gui.ScreenToClient.side_effect=lambda hwnd,pt:pt
    events=[]
    def key(vk,scan,down):
        events.append((vk,down));return True
    with patch.multiple(cup_assist,win32gui=gui,win32process=proc,win32event=Mock(),win32api=Mock(),
                        time=Mock(sleep=lambda s:None,monotonic=time.monotonic)), \
         patch.multiple(pad,_game_window=lambda:12,_key=key,log=Mock()):
        def setup(palm,side,focus,pointer=False,tap=False):
            now=clock()
            struct.pack_into('<I',buf,1024,7)
            struct.pack_into('<I',buf,3860,7)
            struct.pack_into('<III',buf,1176,9,9,9)
            struct.pack_into('<I',buf,1024+12,2)     # RayInspect
            # Over a UI button the presenter hides the world ray (enabled=0)
            # while the requested inspection kind stays RayInspect.
            struct.pack_into('<I',buf,1024+20,0 if pointer else 2)
            struct.pack_into('<I',buf,1024+16,2)
            struct.pack_into('<I',buf,1024+8,0)
            struct.pack_into('<Q',buf,1024+24,now)
            struct.pack_into('<Q',buf,1024+144,now)
            struct.pack_into('<Q',buf,1024+168,now-10)
            struct.pack_into('<I',buf,1024+164,1)
            struct.pack_into('<Q',buf,1096,now)
            struct.pack_into('<IIQI',buf,1280,2,1,now,2)
            struct.pack_into('<ffffIffffI',buf,1300,
                             0,.537 if focus==0 else .593,.258,1,72,
                             .776,.537 if focus==1 else .593,1,.998,73)
            struct.pack_into('<II',buf,1280+1128,72,73)
            struct.pack_into('<B',buf,1280+1086,1 if palm else 0)
            struct.pack_into('<B',buf,1280+1087,0)
            struct.pack_into('<B',buf,1280+1204,1)
            struct.pack_into('<BBB',buf,1280+1205,0,0,0)
            struct.pack_into('<BBBB',buf,1280+1212,0,0,0,0)
            u,v=((.115,.730) if side==0 else (.907,.804))
            if tap:
                struct.pack_into('<IffIQ',buf,1144,2,u,v,(72+side)|((side+1)<<24),now)
            else:
                struct.pack_into('<I',buf,1144,0)
            if pointer:
                struct.pack_into('<IIffQ',buf,3800,2,72+side,u,v,now)
            else:
                struct.pack_into('<I',buf,3800,0)
        for side in (0,1):
            # Gestures on: TablePlay emits a handed tap; keep the native choice navigation.
            events.clear();setup(True,side,side,tap=True)
            route=cup_assist.make_assist(pad)
            assert route(0,base,False)==(0,False)
            assert events==[(32,True),(32,False)],(side,events)
            assert not gui.PostMessage.called
            # Gestures off: the original ray click still reaches 更改/就是它了.
            events.clear();setup(False,side,side,pointer=True)
            route=cup_assist.make_assist(pad)
            assert route(0,base,False,True,False)==(0,False)
            assert events==[(32,True),(32,False)],(side,events)
            assert not gui.PostMessage.called
        print('PASS RayInspect reroll keeps handed palm and original ray choices',width,height)


def replay_held_trigger_transitions(width,height):
    """A trigger held from a panel must not become a fresh Space on the next page."""
    for page in ('story-skip','status-help'):
        buf=c.create_string_buffer(4096)
        base=c.addressof(buf)
        now=20000
        gui,api,proc,event=Mock(),Mock(),Mock(),Mock()
        gui.GetForegroundWindow.return_value=12
        gui.GetClientRect.return_value=(0,0,width,height)
        gui.ScreenToClient.side_effect=gui.ClientToScreen.side_effect=lambda hwnd,pt:pt
        proc.GetWindowThreadProcessId.return_value=(0,7)
        sent=[]
        gui.PostMessage.side_effect=lambda hwnd,msg,wp,lp:sent.append((msg,wp,lp))
        def sleep(seconds):
            nonlocal now
            now+=round(seconds*1000)
        def frame():
            struct.pack_into('<Q',buf,1096,now)
            struct.pack_into('<IIQI',buf,1280,2,1,now,1)
            struct.pack_into('<ffffI',buf,1300,.89,.90,.98,.96,802)
            struct.pack_into('<IffIQ',buf,1144,2,.93,.93,802,now)
        with patch.object(c.windll.kernel32,'GetTickCount64',Mock(side_effect=lambda:now)), \
             patch.multiple(cup_assist,win32api=api,win32gui=gui,win32process=proc,
                            win32event=event,time=Mock(sleep=sleep,monotonic=lambda:now/1000)), \
             patch.multiple(pad,_game_window=lambda:12,_key=Mock(),log=Mock()):
            struct.pack_into('<I',buf,3860,7)
            struct.pack_into('<III',buf,1176,9,9,9)
            struct.pack_into('<I',buf,1180,0)
            if page=='story-skip':
                struct.pack_into('<III',buf,1024,2,0,1)
                frame()
                struct.pack_into('<I',buf,1280+1204,1)
                struct.pack_into('<I',buf,1280+1205,1)
                struct.pack_into('<I',buf,1280+1215,2)
            else:
                struct.pack_into('<III',buf,1024,7,0,0)
                frame()
                buf[1280+1212]=1
            route=cup_assist.make_assist(pad)
            assert route(0,base,False,True,True)==(0,False)
            if page=='story-skip':
                assert [m for m,_,_ in sent if m!=0x200]==[0x201,0x202],(page,sent)
            else:
                assert not sent,page
            # The panel has closed while the same physical trigger is still held.
            sent.clear()
            struct.pack_into('<III',buf,1024,7,0,0)
            now+=70
            frame()
            buf[1280+1204]=0
            buf[1280+1212]=0
            buf[1280+1215]=0
            struct.pack_into('<I',buf,1144,0)
            assert route(0,base,False,True,True)==(0,False),page
            now+=70
            frame()
            assert route(0,base,False,True,True)==(0,False),page
            assert not sent and not pad._key.called,(page,sent)
            # Releasing ends only this press; a later fresh trigger still works.
            assert route(0,base,False,False,False)==(0,False)
            now+=300
            frame()
            assert route(0,base,False,True,True)==(0,True),page
    print('PASS held trigger leaves story skip and status help without falling back to Space',width,height)


def replay_trigger_held_through_menu(width,height):
    """gameplay=false masks confirm; it must not reset a still-held trigger."""
    buf=c.create_string_buffer(4096)
    base=c.addressof(buf)
    now=30000
    with patch.object(c.windll.kernel32,'GetTickCount64',Mock(side_effect=lambda:now)), \
         patch.multiple(cup_assist,win32api=Mock(),win32gui=Mock(),win32process=Mock(),
                        win32event=Mock(),time=Mock()), \
         patch.multiple(pad,_game_window=lambda:12,_key=Mock(),log=Mock()):
        route=cup_assist.make_assist(pad)
        assert route(0,base,False,True,True)==(0,True)
        now+=100
        # Keep a held key down. A light squeeze can precede a real press.
        assert route(0,base,False,True,True)==(0,True)
        assert route(0,base,False,False,False)==(0,False)
        assert route(0,base,False,False,True)==(0,False)
        assert route(0,base,False,True,True)==(0,True)
        # The menu suppresses confirmation, while the same trigger stays down.
        assert route(0,base,False,False,True)==(0,False)
        now+=100
        assert route(0,base,False,True,True)==(0,False)
        now+=100
        assert route(0,base,False,False,False)==(0,False)
        now+=300
        assert route(0,base,False,True,False)==(0,True)
        assert route(0,base,False,False,False)==(0,False)
        now+=300
        assert route(0,base,False,True,True)==(0,True)
    print('PASS one trigger held across menu does not become a second Space on return',width,height)


def run():
    received = []

    def handle(hwnd, msg, wp, lp):
        if msg in (win32con.WM_LBUTTONDOWN, win32con.WM_LBUTTONUP):
            received.append((msg, wp, lp & 65535, lp >> 16))
            return 0
        return win32gui.DefWindowProc(hwnd, msg, wp, lp)

    wc = win32gui.WNDCLASS()
    wc.hInstance = win32api.GetModuleHandle(None)
    wc.lpszClassName = "PukeVR073OfflineMatch"
    wc.lpfnWndProc = handle
    atom = win32gui.RegisterClass(wc)
    buf = c.create_string_buffer(4096)
    base = c.addressof(buf)
    clock = c.windll.kernel32.GetTickCount64
    clock.restype = c.c_ulonglong
    dpi = c.windll.user32.SetThreadDpiAwarenessContext
    dpi.restype = c.c_void_p
    old = dpi(c.c_void_p(-4))
    try:
        for width, height in ((1920, 1080), (3840, 2160)):
            window = win32gui.CreateWindowEx(0, atom, "", win32con.WS_POPUP, 0, 0, width, height,
                                            0, 0, wc.hInstance, None)
            try:
                with patch.object(win32gui, "GetForegroundWindow", return_value=window), \
                     patch.object(win32api, "SetCursorPos"), patch.object(pad, "log"), \
                     patch.object(pad, "_game_window", return_value=window), \
                     patch.object(cup_assist, "win32event", Mock()):
                    route = cup_assist.make_assist(pad)
                    struct.pack_into("<I", buf, 1024, 7)
                    struct.pack_into("<I", buf, 3860, os.getpid())
                    struct.pack_into("<III", buf, 1176, 9, 9, 9)
                    for direct in (True, False):
                        for side, (u, v) in enumerate(((.115, .73), (.907, .804))):
                            time.sleep(.25)
                            now = clock()
                            struct.pack_into("<Q", buf, 1096, now)
                            struct.pack_into("<IIQI", buf, 1280, 2, 1, now, 2)
                            struct.pack_into("<ffffIffffI", buf, 1300,
                                             0, .51, .258, 1, 72, .776, .593, 1, .998, 73)
                            if direct:
                                struct.pack_into("<IffIQ", buf, 1144, 2 + 2*side, u, v, 72+side, now)
                            else:
                                struct.pack_into("<IIffQ", buf, 3800, 8 + 2*side, 72+side, u, v, now)
                            received.clear()
                            for _ in range(3):
                                assert route(0, base, False, not direct, not direct) == (0, False)
                            route(0, base, False)
                            win32gui.PumpWaitingMessages()
                            assert len(received) == 2, received
                            assert [m[:2] for m in received] == [(513, 1), (514, 0)]
                            assert all(abs(x-width*u) <= 1 and abs(y-height*v) <= 1
                                       for _, _, x, y in received), received
                print("PASS Win32 ordinary panel touch + trigger, one down/up on each side", width, height)
            finally:
                win32gui.DestroyWindow(window)
            replay_choices(width,height)
            replay_reroll_choices(width,height)
            replay_held_trigger_transitions(width,height)
            replay_trigger_held_through_menu(width,height)
    finally:
        win32gui.UnregisterClass(wc.lpszClassName, wc.hInstance)
        if old:
            dpi(c.c_void_p(old))


if __name__ == "__main__":
    run()
