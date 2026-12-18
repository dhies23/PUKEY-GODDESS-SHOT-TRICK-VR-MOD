"""Read-only selection feedback for bar events and matches."""
import ctypes as c
import math
import struct
import time
import win32api, win32gui, win32process, win32event, atexit
from game_paths import BUILDS


def panel_click(window,u,v,still_valid):
    # Slate tests the original full client, even if a scaled DWM mirror covers it.
    dpi=getattr(c.windll.user32,'SetThreadDpiAwarenessContext',None)
    old=None
    try:
        if dpi:
            dpi.restype=c.c_void_p
            old=dpi(c.c_void_p(-4))
        _,_,w,h=win32gui.GetClientRect(window)
        if not (0<w<=16384 and 0<h<=16384 and 0<=u<1 and 0<=v<1):return False
        x,y=int(w*u),int(h*v)
        pos=x | (y<<16)
        if not still_valid():return False
        win32api.SetCursorPos(win32gui.ClientToScreen(window,(x,y)))
        win32gui.PostMessage(window,0x200,0,pos)
        time.sleep(.022)
        if not still_valid() or win32gui.GetClientRect(window)!=(0,0,w,h):return False
        # One addressed pair. A global mouse event could land on another window.
        win32gui.PostMessage(window,0x201,1,pos)
        try:time.sleep(.048)
        finally:win32gui.PostMessage(window,0x202,0,pos)
        return True
    finally:
        if old:dpi(c.c_void_p(old))


def make_assist(p):
    selected_event = win32event.CreateEvent(None, True, False, r"Local\PukeVRUniversalSelection")
    atexit.register(win32event.ResetEvent, selected_event)
    win32event.ResetEvent(selected_event)
    next_check = 0
    signalled = False
    game = None
    build = None
    systems = []
    pid = image = index = 0
    hit = False
    origin = None

    def read(addr,n):
        buf=c.create_string_buffer(n)
        if c.windll.kernel32.ReadProcessMemory(int(game),c.c_void_p(addr),buf,n,None):
            return buf.raw
        return bytes(n)

    def get(addr,n=8):
        return int.from_bytes(read(addr,n),'little')

    def single_glass():
        # UE sparse array: the high water mark includes empty slots. The
        # inline allocation bits distinguish a lone glass in slot 2 from
        # a three-glass match with the same high water mark.
        slots = get(sel+0x70,4)
        if not 0 < slots <= 32 or get(sel+0x90,4) != slots or get(sel+0x88):
            return False
        mask = get(sel+0x78,4) & ((1 << slots)-1)
        return (mask.bit_count() == 1 and
                get(get(sel+0x68)+56*(mask.bit_length()-1)) == target)

    def valid():
        return (build and sel and target and get(sel)==image+build.selector and
                get(sel+16)==get(image+build.selector_class) and get(sel+0xfa,1)==1 and
                get(sel+0xc8)==target and get(target)==image+build.glass and
                single_glass())

    def active_glass():
        if not build or not sel or get(sel)!=image+build.selector or get(sel+16)!=get(image+build.selector_class):
            return ()
        count=get(sel+0x70,4)
        if not 0<count<=32 or get(sel+0x90,4)!=count or get(sel+0x88):
            return ()
        mask,items=get(sel+0x78,4),get(sel+0x68)
        glasses=[get(items+56*i) for i in range(count) if mask & (1<<i)]
        live=tuple(g for g in glasses if g and get(g)==image+build.glass)
        # Keyboard navigation can suppress the mouse flag even during a turn.
        if get(sel+0xfa,1)!=1 and not (get(sel+0xc8) in live and get(sel+0xb8) in live):
            return ()
        return live

    def locate(any_glass=False):
        nonlocal game,pid,image,sel,target,hwnd,build
        hwnd=p._game_window()
        if not hwnd:return False
        current=win32process.GetWindowThreadProcessId(hwnd)[1]
        if current!=pid:
            game=win32api.OpenProcess(0x410,False,current)
            image=win32process.EnumProcessModules(game)[0]
            pid=current
            systems.clear()
            sel=target=0
            build=BUILDS.get(get(image+get(image+60,4)+8,4))
        if not build:return False
        if systems and all(get(obj)==image+build.selector for obj in systems):
            for obj in systems:
                sel=obj
                target=get(sel+0xc8)
                if valid() or (any_glass and active_glass()):return True
            return False
        systems.clear()
        table=image+build.objects
        count=get(table+8,4)
        if not 0<count<=524288:return False
        chunks=get(table)
        for first in range(0,count,65536):
            entries=read(get(chunks+8*(first//65536)),24*min(65536,count-first))
            # Ignore class defaults. Slots may be reused across map changes.
            for candidate, in struct.iter_unpack('<8xQ8x',entries):
                if candidate and get(candidate)==image+build.selector and not get(candidate+8,4)&0x10:
                    systems.append(candidate)
                    if get(candidate+0x70,4):break
            if systems:break
        for obj in systems:
            sel=obj
            target=get(sel+0xc8)
            if valid() or (any_glass and active_glass()):return True
        return False

    previous=0
    deadline=next_step=0
    sel=target=hwnd=0
    offsets=sorted(((x,y) for x in range(-4,5) for y in range(-3,4)),key=lambda xy:sum(t*t for t in xy))
    def search(start,pose):
        nonlocal deadline,next_step,hit,index,origin
        now=time.monotonic()
        if not pose or not valid():
            deadline=0
            return
        yaw=p.head_yaw_deg(pose)
        x,y,z,w=[p.f32(pose,16+4*i) for i in range(4)]
        pitch=math.degrees(math.asin(max(-1,min(1,2*(w*x-y*z)))))
        if yaw is None or abs(yaw)>45 or abs(pitch)>40:
            deadline=0
            return
        if start:
            if win32process.GetWindowThreadProcessId(hwnd)[1]!=pid:return
            p._force_foreground(hwnd)
            origin=win32gui.GetCursorPos()
            deadline,next_step,index,hit=now+6,now,0,False
            p.log('cup start yaw=%.1f pitch=%.1f'%(yaw,pitch))
        if win32gui.GetForegroundWindow()!=hwnd:
            deadline=0
            return
        selected=get(sel+0xb8)==target
        if selected!=hit:
            p.log('cup selected=%s step=%d pose=%.1f,%.1f cursor=%s'%(selected,index,yaw,pitch,win32gui.GetCursorPos()))
            hit=selected
            index=0
        if selected or now<next_step:return
        if index>=len(offsets):
            win32api.SetCursorPos(origin)
            deadline=0
            p.log('cup no hit')
            return
        _,_,width,height=win32gui.GetClientRect(hwnd)
        dx,dy=offsets[index]
        px=width*(.5-.50*math.tan(math.radians(yaw))+.032*dx)
        py=height*.5+width*(.50*math.tan(math.radians(pitch+7))+.035*dy)
        if 2<px<width-2 and 2<py<height-2:
            win32api.SetCursorPos(win32gui.ClientToScreen(hwnd,(int(px),int(py))))
        index+=1
        next_step=now+.065

    pressed = consumed = False
    stick_until = feedback_at = 0
    tick=c.windll.kernel32.GetTickCount64
    tick.restype=c.c_ulonglong
    last_tap=last_click=0
    def target_alive(room,ident,u,v,geometry):
        # Check the current game-thread widget list, even when rendering lags.
        if not ident or p.u32(room,8) or p.u32(room,0)!=7:return False
        if not (0<=u<1 and 0<=v<1):return False
        # The game may still list a button after its last rendered panel vanished.
        bus=room+64
        layout=p.u32(bus,0)
        shown=c.c_uint64.from_address(bus+8).value
        if layout&1 or not shown or not 0<=tick()-shown<110 or geometry!=p.u32(bus,88):return False
        table=room+256
        seq=p.u32(table,0)
        n=p.u32(table,16)
        if seq&1 or not 0<n<=44:return False
        if not 0<=tick()-c.c_uint64.from_address(table+8).value<250:return False
        for i in range(n):
            rect=table+20+20*i
            if p.u32(rect,16)!=ident:continue
            return (p.f32(rect,0)<=u<p.f32(rect,8) and p.f32(rect,4)<=v<p.f32(rect,12)
                    and seq==p.u32(table,0) and layout==p.u32(bus,0))
        return False

    def panel_input(room,blocked,edge,ray_blocked):
        nonlocal last_tap,last_click
        if p.u32(room,0)!=7:return False
        bus=room+64
        seq=p.u32(bus,56)
        direct=seq and not seq&1 and seq!=last_tap
        if direct:
            u,v=p.f32(bus,60),p.f32(bus,64)
            ident=p.u32(bus,68)
            stamp=c.c_uint64.from_address(bus+72).value
            geometry=p.u32(bus,92)
            if seq!=p.u32(bus,56):return edge and not blocked
            last_tap=seq
            direct=bool(ident and 0<=tick()-stamp<110)
        if not direct:
            if not edge or blocked:return False
            if tick()-last_click<200:return True
            if ray_blocked:return False
            cursor=room+2776
            seq=p.u32(cursor,0)
            ident=p.u32(cursor,4)
            u,v=p.f32(cursor,8),p.f32(cursor,12)
            stamp=c.c_uint64.from_address(cursor+16).value
            geometry=p.u32(bus,96)
            if seq&1 or seq!=p.u32(cursor,0):return True
            if not ident:return False
            # Consume a stale pointed press so it cannot confirm a different
            # keyboard-focused choice on the same frame.
            if not 0<=tick()-stamp<110:return True
        def reject(reason):
            p.log('%s skipped button=%d %s'%('touch' if direct else 'ray',ident,reason))
            return True
        if blocked:return reject('cancelled')
        if tick()-last_click<240:return reject('duplicate')
        if not target_alive(room,ident,u,v,geometry):return reject('layout changed')
        window=p._game_window()
        if not window or window!=hwnd:return reject('game window changed')
        if win32gui.GetForegroundWindow()!=window:p._force_foreground(window)
        def valid_panel():
            return (win32gui.GetForegroundWindow()==window and
                    win32process.GetWindowThreadProcessId(window)[1]==pid and
                    target_alive(room,ident,u,v,geometry))
        if not panel_click(window,u,v,valid_panel):return reject('focus or target lost')
        last_click=tick()
        p.log("%s button=%d %.3f %.3f"%("touch" if direct else "ray",ident,u,v))
        return True

    check_at = 0
    def route(direction,pose,cancel,confirm=False):
        nonlocal previous,deadline,pressed,consumed,check_at
        nonlocal next_check,signalled,stick_until,feedback_at
        now=time.monotonic()
        if direction:stick_until=now+.6
        if now>=next_check or (cancel and signalled):
            visible=False
            if not cancel and not deadline:
                try:
                    visible=bool(locate(True))
                except Exception as exc:
                    p.log("selector "+repr(exc))
                    visible=False
            elif not cancel:
                visible=signalled
            next_check=now+(.10 if systems else 1.0)
            if visible!=signalled:
                (win32event.SetEvent if visible else win32event.ResetEvent)(selected_event)
                signalled=visible
                p.log('glass targets=%s'%visible)
        edge=confirm and not pressed
        pressed=confirm
        if not confirm:consumed=False
        try:
            if check_at and time.monotonic()>=check_at:
                check_at=0
                p.log('cup after click active=%s selected=%s'%(bool(valid()),get(sel+0xb8)==target))
            room=pose+1024 if pose else 0
            if room and panel_input(room,cancel,edge,signalled or now<stick_until):
                deadline=0
                c.c_uint32.from_address(room+56).value=0
                consumed=confirm
                return 0,False
            if room and signalled and not cancel and now>=stick_until:
                seq=p.u32(room,16)
                fresh=(not seq&1 and p.u32(room,12) and p.u32(room,20) and
                       0<=tick()-c.c_uint64.from_address(room+24).value<=120 and seq==p.u32(room,16))
                if fresh and edge and win32gui.GetForegroundWindow()!=hwnd:
                    p._force_foreground(hwnd)
                if fresh:
                    deadline=0
                    if edge or now>=feedback_at:
                        glasses=active_glass()
                        ray_stamp=c.c_uint64.from_address(room+144).value
                        hover=0<=tick()-ray_stamp<120 and get(sel+0xb8) in glasses
                        c.c_uint32.from_address(room+56).value=int(hover)
                        feedback_at=now+.035
                        if edge and glasses:
                            consumed=True
                            p.log('glass pointer hover=%s count=%d'%(hover,len(glasses)))
                            if hover and win32gui.GetForegroundWindow()==hwnd and win32gui.WindowFromPoint(win32gui.GetCursorPos())==hwnd:
                                win32api.mouse_event(2,0,0)
                                try:time.sleep(.065)
                                finally:win32api.mouse_event(4,0,0)
                            elif not ray_stamp or tick()-ray_stamp>=120:consumed=False
                    return direction,confirm and not consumed
            if room:
                c.c_uint32.from_address(room+56).value=0
                if direction or cancel:c.c_uint32.from_address(room+60).value=tick()&0xffffffff
            if cancel:deadline=0
            if not direction:previous=0
            start=direction and not previous and not cancel
            if start:
                previous=1 if locate() else -1
                if previous<0:deadline=0
                if previous==1:p.log('cup found slots=%d'%get(sel+0x70,4))
            if edge and not cancel and locate():
                deadline=0
                if get(sel+0xb8)==target and win32gui.GetForegroundWindow()==hwnd and win32gui.WindowFromPoint(win32gui.GetCursorPos())==hwnd:
                    consumed=True
                    p.log('cup manual click %s'%str(win32gui.GetCursorPos()))
                    win32api.mouse_event(2,0,0)
                    try:time.sleep(.065)
                    finally:win32api.mouse_event(4,0,0)
                    check_at=time.monotonic()+.45
                else:p.log('cup confirm missed selected=%s foreground=%s'%(get(sel+0xb8)==target,win32gui.GetForegroundWindow()==hwnd))
            elif edge and not cancel and build and sel and target and get(target)==image+build.glass:
                deadline=0
                p.log('cup normal confirm mask=%x default_selected=%s'%(get(sel+0x78,4),get(sel+0xb8)==target))
            elif (start and previous==1) or time.monotonic()<deadline:
                search(start,pose)
        except Exception as exc:
            deadline=0
            previous=-1
            p.log('cup stopped '+repr(exc))
        return (0 if previous==1 else direction),confirm and not consumed
    return route
