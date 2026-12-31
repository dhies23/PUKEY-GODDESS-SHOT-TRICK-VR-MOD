"""Replay 0.7.3.2's help/OK/choice sequence with simulated UI feedback only."""
import ctypes as c
import struct
from unittest.mock import Mock, patch

import cup_assist as helper
import pukevr_pad as pad


def replay(width,height,direct,side,mode,hand=None):
    buf=c.create_string_buffer(4096)
    base=c.addressof(buf)
    now=10000
    ids=(48176,48132)
    target=ids[side]
    focus=None
    settling=0
    help_open=False
    taps=0
    pressed=[]
    messages=[]
    api,gui,proc=Mock(),Mock(),Mock()
    gui.GetClientRect.return_value=(0,0,width,height)
    gui.GetForegroundWindow.return_value=12
    gui.ScreenToClient.side_effect=gui.ClientToScreen.side_effect=lambda hwnd,pt:pt
    proc.GetWindowThreadProcessId.return_value=(0,7)
    struct.pack_into('<I',buf,1024,7)
    struct.pack_into('<I',buf,3860,7)
    struct.pack_into('<III',buf,1176,9,9,9)

    def layout():
        if help_open:
            buttons=[(.44,.62,.56,.72,47692)]
        else:
            buttons=[(.001,.56 if now<settling else .537 if focus==0 else .593,.259,1,ids[0]),
                     (.750,.537 if focus==1 else .593,.999,1,ids[1]),
                     (.18,.35,.22,.40,48072),(.92,.18,.97,.25,48076)]
        struct.pack_into('<Q',buf,1096,now)
        struct.pack_into('<IIQI',buf,1280,2,1,now,len(buttons))
        for i,button in enumerate(buttons):struct.pack_into('<ffffI',buf,1300+20*i,*button)
        struct.pack_into('<II',buf,1280+1128,*((0,0) if help_open else ids))
        if hand is not None:
            struct.pack_into('<B',buf,1280+1204,1)
            struct.pack_into('<BB',buf,1280+1086,not help_open,0x80 if help_open else 0)

    def sleep(seconds):
        nonlocal now
        now+=round(seconds*1000)
        if not (mode=='stale' and pressed):layout()

    def post(hwnd,msg,wp,lp):
        nonlocal focus
        assert hwnd==12
        messages.append(msg)
        if msg==0x200:
            # A cursor warp alone must never count as native game focus.
            gui.GetCursorPos.return_value=(lp&65535,lp>>16)
            if mode=='hover' and not help_open and (lp>>16)>.74*height:focus=side

    def key(vk,sc,down):
        nonlocal focus,help_open,ids
        pressed.append((vk,down))
        if down and vk in (83,40):
            if mode=='reopen':help_open=True
            if mode=='lost':gui.GetForegroundWindow.return_value=13
            if mode=='different':ids=(ids[0]+side,ids[1]+1-side)
            if mode=='drag':struct.pack_into('<Q',buf,1224,now)
            if mode in ('down','transition'):focus=side
            if mode=='opposite':focus=1-side
            if mode=='arrow' and vk==40:focus=side
            if mode=='two_rows' and pressed.count((83,True))==2:focus=side
        if down and vk in (65,68) and (focus is not None or mode=='adjacent'):focus=int(vk==68)
        if down and vk==32:assert not help_open and focus==side
        return True

    def point(ident,u,v):
        nonlocal taps
        layout()
        if direct:
            taps+=2
            tag=(hand or 0) if ident==target else 0
            struct.pack_into('<IffIQ',buf,1144,taps,u,v,ident|(tag<<24),now)
        struct.pack_into('<IIffQ',buf,3800,2,ident,u,v,now)
        for _ in range(3):assert route(0,base,False,not direct,not direct)==(0,False)
        route(0,base,False)
        sleep(.31)

    gui.PostMessage.side_effect=post
    with patch.object(c.windll.kernel32,'GetTickCount64',Mock(side_effect=lambda:now)), \
         patch.multiple(helper,win32api=api,win32gui=gui,win32event=Mock(),win32process=proc,
                        time=Mock(sleep=sleep,monotonic=lambda:now/1000)), \
         patch.multiple(pad,_game_window=lambda:12,log=Mock(),_key=key):
        route=helper.make_assist(pad)
        if side:point(48076,.945,.211)
        else:point(48072,.198,.386)
        help_open=True
        point(47692,.511,.673)
        assert messages==[0x200,0x201,0x202]*2 and not pressed
        help_open=False
        messages.clear()
        if mode=='transition':settling=now+70
        point(target,*((.776,.772) if side else (.253,.744)))
        assert not any(pad._key_state.values())
        return messages,pressed


if __name__=='__main__':
    for size in ((1920,1080),(3840,2160)):
        for direct in (False,True):
            for side in (0,1):
                for mode in ('hover','down','opposite','arrow','two_rows','transition','adjacent',
                             'stuck','reopen','lost','different','drag','stale'):
                    messages,pressed=replay(*size,direct,side,mode)
                    assert messages==[0x200],messages
                    expected={'hover':[32],'down':[83,32],'opposite':[83,68 if side else 65,32],
                              'arrow':[83,40,32],'two_rows':[83,40,83,32],'transition':[83,32],
                              'adjacent':[83,40,83,68 if side else 65,32],
                              'stuck':[83,40,83,68 if side else 65,39 if side else 37]}.get(mode,[83])
                    assert pressed==[(vk,d) for vk in expected for d in (True,False)],(mode,side,direct,pressed)
        print('PASS 52 help/OK replays: both choices by touch/ray, focus recovery, cancel, no double confirm',*size)
        for side in (0,1):
            for direct,hand in ((True,side+1),(True,2-side),(True,0),(True,3),(False,0)):
                messages,pressed=replay(*size,direct,side,'opposite',hand)
                if hand==side+1:
                    assert messages==[0x200]
                    assert pressed==[(vk,d) for vk in (83,68 if side else 65,32) for d in (True,False)]
                else:
                    assert not messages and not pressed,(direct,side,hand,pressed)
        print('PASS same-hand trigger only, opposite hand, missing/invalid tag and old ray rejected, Help still opens',*size)
