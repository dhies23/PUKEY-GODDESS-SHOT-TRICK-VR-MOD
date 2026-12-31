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
    clock=c.windll.kernel32.GetTickCount64
    clock.restype=c.c_ulonglong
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
            if mode=='lift':layout(side)
            if mode=='center':gui.GetCursorPos.return_value=(int(u*width),int(v*height))
        return True
    def sleep(seconds):
        if mode=='wrong':layout(1-side)
        time.sleep(seconds)
    with patch.multiple(cup_assist,win32gui=gui,win32process=proc,win32event=Mock(),win32api=Mock(),
                        time=Mock(sleep=sleep,monotonic=time.monotonic)), \
         patch.multiple(pad,_game_window=lambda:12,_key=key,log=Mock()):
        for direct in (True,False):
            for side,(u,v) in enumerate(((.115,.730),(.907,.804))):
                for mode in ('center','lift','lost','change','wrong','already','moved'):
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
    finally:
        win32gui.UnregisterClass(wc.lpszClassName, wc.hInstance)
        if old:
            dpi(c.c_void_p(old))


if __name__ == "__main__":
    run()
