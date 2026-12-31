"""Offline replay of the Heaven/Hell palm-open request and the pad's native confirm."""
import ctypes as c
import struct
from unittest.mock import Mock, patch

import cup_assist as helper
import pukevr_pad as pad


def replay(case):
    buf=c.create_string_buffer(4096)
    base=c.addressof(buf)
    now=0x100000020 if case in ('tick-wrap','revoked-wrap') else 10000
    api,gui,proc,timer=Mock(),Mock(),Mock(),Mock()
    gui.GetForegroundWindow.return_value=13 if case=='unfocused' else 12
    proc.GetWindowThreadProcessId.return_value=(0,8 if case=='wrong-pid' else 7)
    clock=Mock(side_effect=lambda:now)
    held=dict.fromkeys(pad._key_state,False)
    held['W']=case=='key-held'
    keys=[]
    def key(vk,sc,down):
        keys.append((vk,sc,down))
        return case!='rejected'
    def sleep(seconds):
        nonlocal now
        now+=round(seconds*1000)
    timer.sleep.side_effect=sleep
    timer.monotonic.side_effect=lambda:now/1000

    def frame(episode=17,phase=1,age=0,widget_age=0,owner_age=0,origin=21,request_epoch=None):
        # CoinBus is the final 24 bytes of the 4096-byte head mapping.
        widget=(phase<<62)|(episode<<32)|((now-widget_age)&0xffffffff)
        request=((episode if request_epoch is None else request_epoch)<<32)|((now-age)&0xffffffff)
        struct.pack_into('<QQII',buf,4072,widget,request,origin,(now-owner_age)&0xffffffff)

    with patch.object(c.windll.kernel32,'GetTickCount64',clock), \
         patch.multiple(helper,win32api=api,win32gui=gui,win32process=proc,win32event=Mock(),
                        atexit=Mock(),time=timer,table_enabled=lambda root:case!='disabled'), \
         patch.multiple(pad,_game_window=lambda:12,log=Mock(),_key=key,_key_state=held):
        route=helper.make_assist(pad)
        screen={'menu':0,'opening':1,'story':2,'animation':5,'transient':0}.get(case,helper.MATCH)
        ray={'glass':helper.RAY_GLASS,'inspect':helper.RAY_INSPECT,'pickup':helper.RAY_PICKUP}.get(case,0)
        struct.pack_into('<IIIIII',buf,1024,screen,21,int(case=='cinema'),ray,2,int(case=='aim'))
        struct.pack_into('<IIQ',buf,3856,2,7,now)
        if case=='drag':struct.pack_into('<Q',buf,1224,now)
        if case=='stick-cooldown':
            route(1,base,False)
            now+=200
        options={
            'absent':dict(phase=0),'front':dict(phase=2),'back':dict(phase=3),
            'wrong-epoch':dict(request_epoch=16),'zero-epoch':dict(episode=0),
            'recenter':dict(origin=20),'expired':dict(age=105),'stale-widget':dict(widget_age=165),
            'stale-owner':dict(owner_age=180),'future':dict(age=-1),
            'tick-wrap':dict(age=65,widget_age=73,owner_age=74),
            'last-ms':dict(age=104,widget_age=164,owner_age=179),
        }
        frame(**options.get(case,{}))
        if case=='revoked-wrap':struct.pack_into('<I',buf,4092,0)
        if case=='withdrawn':struct.pack_into('<Q',buf,4080,0)
        # The pad explicitly supplies cancel outside gameplay, including the
        # menu. A live game can briefly have screen==Normal during a flip.
        result=route(int(case=='direction'),base,case in ('menu','cancel'),
                     case=='physical-confirm',case=='trigger')
        if case not in ('disabled','withdrawn'):assert result==(0,False),(case,result)
        pair=[(*pad.SCAN['Space'],down) for down in (True,False)]
        sent=case in ('ok','tick-wrap','last-ms','transient','next-episode')
        expected=pair if sent else pair[:1] if case=='rejected' else []
        assert keys==expected,(case,keys)
        # A blocked request is consumed too. Returning focus, re-centring,
        # or leaving the glass selector cannot deliver an old open later.
        gui.GetForegroundWindow.return_value=12
        proc.GetWindowThreadProcessId.return_value=(0,7)
        held['W']=False
        struct.pack_into('<IIIIII',buf,1024,helper.MATCH,21,0,0,2,0)
        struct.pack_into('<Q',buf,1224,0)
        request=struct.unpack_from('<Q',buf,4080)[0]
        for _ in range(4):
            now+=8
            frame()
            struct.pack_into('<Q',buf,4080,request)
            route(0,base,False)
        assert keys==expected,(case,'replayed',keys)
        if case=='next-episode':
            now+=300
            frame(episode=18)
            route(0,base,False)
            route(0,base,False)
            assert keys==pair*2,keys
        assert not held['Space'] and not gui.PostMessage.called and not api.mouse_event.called,case
        assert all('input cancelled' not in call.args[0] for call in pad.log.call_args_list),case


if __name__=='__main__':
    cases=('ok next-episode last-ms tick-wrap revoked-wrap transient absent withdrawn front back wrong-epoch '
           'zero-epoch recenter expired stale-widget stale-owner future unfocused wrong-pid menu '
           'opening story animation cinema glass inspect pickup aim drag direction stick-cooldown '
           'cancel physical-confirm trigger key-held disabled rejected').split()
    for case in cases:replay(case)
    print('PASS',len(cases),'coin pad cases, single native confirm, stage/focus/gesture guards and tick rollover')
