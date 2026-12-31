"""Offline replay of a card submission, optional target selection and RunSkill."""
import ctypes as c
import os
import struct
from tempfile import TemporaryDirectory
from unittest.mock import Mock, patch

import cup_assist as helper
import pukevr_pad as pad


def replay(case):
    buf=c.create_string_buffer(4096)
    base=c.addressof(buf)
    now=10000
    api,gui,proc,timer=Mock(),Mock(),Mock(),Mock()
    gui.GetClientRect.return_value=(0,0,1920,1080)
    gui.GetForegroundWindow.return_value=12
    gui.ClientToScreen.side_effect=lambda window,pt:pt
    proc.GetWindowThreadProcessId.return_value=(0,7)
    clock=Mock(side_effect=lambda:now)
    keys=[]
    def key(vk,scan,down):
        keys.append((vk,down))
        return case!='rejected'
    def sleep(seconds):
        nonlocal now
        now+=round(seconds*1000)
        if seconds==.022:
            if case=='changed':buf[1280+1214]=3
            if case=='window':gui.GetForegroundWindow.return_value=13
            if case=='recenter':struct.pack_into('<I',buf,1176,21)
            if case=='moved':struct.pack_into('<f',buf,1320,.4)
            if case=='new-touch':struct.pack_into('<I',buf,1144,4)
    timer.sleep.side_effect=sleep
    timer.monotonic.side_effect=lambda:now/1000
    with patch.object(c.windll.kernel32,'GetTickCount64',clock), \
         patch.multiple(helper,win32api=api,win32gui=gui,win32process=proc,win32event=Mock(),
                        time=timer,table_enabled=lambda root:case!='disabled'), \
         patch.multiple(pad,_game_window=lambda:12,log=Mock(),_key=key):
        route=helper.make_assist(pad)
        struct.pack_into('<I',buf,1024,7)
        struct.pack_into('<III',buf,1176,9,9,9)
        struct.pack_into('<Q',buf,1096,now)
        struct.pack_into('<IIQ',buf,3856,2,7,now)
        struct.pack_into('<IIQIffffI',buf,1280,2,1,now,1,.4,.64,.6,.82,31)
        struct.pack_into('<IB',buf,1280+1144,31,90)
        struct.pack_into('<BBB',buf,1280+1204,1,1,0)
        struct.pack_into('<IIQI',buf,3712,3 if case=='torn-deck' else 2,
                         0 if case=='discard' else 1,now-int(case=='stale-deck'),31|(7<<24))
        if case=='ray':
            struct.pack_into('<IIffQ',buf,3800,2,31,.50,.73,now)
            route(0,base,False,True,True)
        elif case!='no-card':
            # Only a finished gesture carries a hand tag in table mode.
            hand=0 if case in ('disabled','finger') else 2
            struct.pack_into('<IffIQ',buf,1144,2,.50,.73,31|(hand<<24),now)
            route(0,base,False)
        if case in ('ray','finger','no-card'):assert not keys,(case,keys)
        elif case!='rejected':assert keys==[(32,True),(32,False)],(case,keys)
        now+=280
        def show(flags=7):
            for off in (1280,2496):
                c.memset(base+off,0,1216)
                buttons=[]
                if flags&2:buttons.append((.02,.90,.16,.96,801))
                if flags&4:buttons.append((.84,.90,.98,.96,802))
                struct.pack_into('<IIQI',buf,off,6,2,now,len(buttons))
                for i,b in enumerate(buttons):struct.pack_into('<ffffI',buf,off+20+20*i,*b)
                buf[off+1214]=flags
            struct.pack_into('<Q',buf,1096,now)
            struct.pack_into('<IIffQ',buf,3800,4,0,0,0,now)
            struct.pack_into('<III',buf,1036,0,2,0)
        if case in ('target','target-timeout'):
            show(0)
            struct.pack_into('<I',buf,1036,1)
            route(0,base,False)
            now+=46000 if case=='target-timeout' else 10500
        if case=='timeout':now+=6500
        if case=='cancel':route(0,base,True)
        if case=='reopened':
            show(0);route(0,base,False)
            buf[1280+1205]=1;route(0,base,False)
        initial=3 if case in ('back','delayed') else 5 if case=='skip-only' else 7
        for step in (0,100,100,100,49):
            now+=step
            show(initial)
            route(0,base,False)
            assert not gui.PostMessage.called,case
        now+=1
        if case=='short':
            show(0)
            route(0,base,False)
        show(5 if case=='skip-only' else 7)
        if case=='story':struct.pack_into('<III',buf,1024,2,0,1)
        if case=='pickup':struct.pack_into('<I',buf,1036,3)
        if case=='item':buf[1280+1213]=1
        if case=='choice':struct.pack_into('<I',buf,1280+1128,802)
        if case=='check':buf[1280+1212]=1
        if case=='movie-flag':buf[1280+1215]=2
        if case=='back':show(3)
        if case=='back-only-layout':struct.pack_into('<I',buf,1296,1)
        if case=='stale':now+=260
        if case=='wrong-pid':struct.pack_into('<I',buf,3860,123)
        if case=='unpainted':buf[2496+1214]=0
        if case=='torn-ui':struct.pack_into('<I',buf,1280,7)
        if case=='duplicate':struct.pack_into('<I',buf,1316,802)
        route(0,base,False)
        if case in ('changed','window','recenter','moved','new-touch','story','pickup','item',
                    'choice','check','movie-flag','wrong-pid','stale','short','ok'):
            gui.GetForegroundWindow.return_value=12
            struct.pack_into('<III',buf,1024,7,0,0)
            struct.pack_into('<I',buf,3860,7)
            for _ in range(7):
                now+=100
                show()
                route(0,base,False)
        for _ in range(5):
            now+=10
            route(0,base,False)
        sent=[e.args for e in gui.PostMessage.call_args_list if e.args[1]!=0x200]
        success=case in ('ok','target','skip-only','delayed')
        assert [m for _,m,_,_ in sent]==([0x201,0x202] if success else []),(case,sent)
        assert all(hwnd==12 and abs((pt&65535)-1920*.91)<1 and abs((pt>>16)-1080*.93)<1
                   for hwnd,m,wp,pt in sent),case
        assert not api.mouse_event.called
        assert all('input cancelled' not in call.args[0] for call in pad.log.call_args_list),case


if __name__=='__main__':
    with TemporaryDirectory() as root:
        assert helper.table_enabled(root)
        with open(os.path.join(root,'frame.ini'),'w',encoding='ascii') as f:
            f.write('[table]\nEnabled=0\n')
        assert not helper.table_enabled(root)
    cases=('ok ray finger target skip-only delayed disabled rejected discard no-card stale-deck torn-deck '
           'changed window recenter moved new-touch story pickup item choice check movie-flag '
           'wrong-pid stale back back-only-layout unpainted torn-ui duplicate timeout target-timeout '
           'cancel reopened short').split()
    for case in cases:replay(case)
    print('PASS',len(cases),'card-to-RunSkill transitions, delayed glass target, manual fallback and cancellation')
