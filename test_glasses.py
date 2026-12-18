"""Simulate the actual sparse glass list, with no mouse or game access."""
import ctypes as c
import struct
from unittest.mock import patch,Mock
import cup_assist as a
import pukevr_pad as p


def run(stamp=0xe5534ab5):
    objects,selector,cls,glass={
        0xe5534ab5:(0x891db00,0x7858c00,0x8afbf48,0x7907f90),
        0x8ed99cff:(0x891bb00,0x78579f0,0x8af9f48,0x7907000),
    }[stamp]
    buf=c.create_string_buffer(4096)
    address=c.addressof(buf)
    image=0x140000000
    sel=0x110000
    slots=0x200000
    memory={}
    def put(key,value,size=8):
        memory[key]=value.to_bytes(size,'little')
    put(image+60,256,4)
    put(image+264,stamp,4)
    put(image+objects,0x30000)
    put(image+objects+8,1,4)
    put(0x30000,0x40000)
    memory[0x40000]=struct.pack('<QQQ',0,sel,0)
    put(sel,image+selector)
    put(sel+16,0x123456)
    put(image+cls,0x123456)
    put(sel+0xfa,1,1)
    put(sel+0x68,slots)
    put(sel+0x70,3,4)
    put(sel+0x90,3,4)
    put(sel+0x98,0xffffffff,4)  # first free slot, not array length
    put(sel+0x78,5,4)
    for i in range(3):
        put(slots+56*i,0x70000+i*256)
        put(0x70000+i*256,image+glass)
    put(sel+0xc8,0x70000)
    put(sel+0xb8,0x70100)
    def read(proc,key,dst,n,count):
        dst.raw=memory.get(key.value,bytes(n))
        return 1
    k=a.c.windll.kernel32
    struct.pack_into('<IIIQ',buf,1024+12,1,2,1,k.GetTickCount64())
    struct.pack_into('<Q',buf,1024+144,k.GetTickCount64())
    api=Mock()
    gui=Mock()
    gui.GetForegroundWindow.return_value=gui.WindowFromPoint.return_value=12
    proc=Mock()
    proc.GetWindowThreadProcessId.return_value=(0,1)
    proc.EnumProcessModules.return_value=[image]
    def clicks():
        return [call.args for call in gui.PostMessage.call_args_list if call.args[1]==0x201]
    with patch.multiple(a,win32api=api,win32gui=gui,win32event=Mock(),win32process=proc), patch.object(
        k,'ReadProcessMemory',side_effect=read), patch.multiple(p,_game_window=lambda:12,log=Mock()):
        api.OpenProcess.return_value=1
        route=a.make_assist(p)
        cells={n:v.cell_contents for n,v in zip(route.__code__.co_freevars,route.__closure__)}
        put(sel+0x78,7,4)
        put(sel+0xfa,0,1)
        assert cells["locate"](True) and len(cells["active_glass"]())==3
        put(sel+0xfa,1,1)
        put(sel+0x78,5,4)
        assert route(0,address,False,True)==(0,False)
        assert not api.mouse_event.called
        route(0,address,False)
        put(sel+0xb8,0x70200)
        assert route(0,address,False,True)==(0,False)
        assert [x.args[0] for x in api.mouse_event.call_args_list]==[2,4]
        assert p.u32(address,1080)==1
        route(0,address,False,True)
        assert api.mouse_event.call_count==2
        route(0,address,True)
        assert not p.u32(address,1080)
        gui.GetClientRect.return_value=(0,0,1920,1080)
        gui.ClientToScreen.side_effect=lambda w,pt:pt
        put(sel+0xfa,0,1)
        put(sel+0xb8,0)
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
        put(sel+0xfa,1,1)
        put(sel+0xb8,0x70200)
        gui.GetClientRect.return_value=(0,0,3840,2160)
        gui.WindowFromPoint.return_value=999
        time.sleep(.26)
        struct.pack_into('<Q',buf,1096,k.GetTickCount64())
        struct.pack_into('<Q',buf,1288,k.GetTickCount64())
        struct.pack_into('<IffIQ',buf,1144,10,.25,.5,71,k.GetTickCount64())
        assert route(0,address,False,True)==(0,False)
        assert route(0,address,False,True)==(0,False)
        assert len(clicks())==4 and clicks()[-1]==(12,0x201,1,960|(1080<<16))
        assert api.mouse_event.call_count==2, 'UI tap leaked into a glass or desktop click'
        assert a.win32event.SetEvent.call_count>=2
        assert not a.panel_click(12,.25,.5,Mock(side_effect=[True,False]))
        assert len(clicks())==4, 'clicked after losing foreground'
        print('PASS direct touch with glass selection, 4K mirror, focus loss, no duplicate click')
        proc.GetWindowThreadProcessId.return_value=(0,2)
        put(image+264,0,4)
        assert not cells['locate'](True) and not cells['active_glass']()
        print("PASS ray confirmation, hold suppression and empty-space rejection")
        print("PASS one touch per approach and stale input rejection")
    print('PASS sparse glass slots, hover, one click per press, cancellation')


if __name__=='__main__':
    run()
    run(0x8ed99cff)
