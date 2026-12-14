"""Read-only selection feedback for bar events and matches."""
import ctypes as c
import math
import struct
import time
import win32api, win32gui, win32process, win32event, atexit


def make_assist(p):
    selected_event = win32event.CreateEvent(None, True, False, r"Local\PukeVRUniversalSelection")
    atexit.register(win32event.ResetEvent, selected_event)
    win32event.ResetEvent(selected_event)
    next_check = 0
    signalled = False
    game = None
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
        if not 0 < slots <= 32 or get(sel+0x98,4) != slots or get(sel+0x88):
            return False
        mask = get(sel+0x78,4) & ((1 << slots)-1)
        return (mask.bit_count() == 1 and
                get(get(sel+0x68)+56*(mask.bit_length()-1)) == target)

    def valid():
        return (sel and target and get(sel)==image+0x7858c00 and
                get(sel+16)==get(image+0x8afbf48) and get(sel+0xfa,1)==1 and
                get(sel+0xc8)==target and get(target)==image+0x7907f90 and
                single_glass())

    def active_glass():
        return (target and get(sel+16)==get(image+0x8afbf48) and get(sel+0xfa,1)==1
                and get(target)==image+0x7907f90 and 0<get(sel+0x70,4)<=32)

    def locate(any_glass=False):
        nonlocal game,pid,image,sel,target,hwnd
        hwnd=p._game_window()
        if not hwnd:return False
        current=win32process.GetWindowThreadProcessId(hwnd)[1]
        if current!=pid:
            game=win32api.OpenProcess(0x410,False,current)
            image=win32process.EnumProcessModules(game)[0]
            pid=current
            systems.clear()
        # Only the measured shipping build has these RVAs and object layout.
        if get(image+get(image+60,4)+8,4)!=0xe5534ab5:return False
        if systems and all(get(obj)==image+0x7858c00 for obj in systems):
            for obj in systems:
                sel=obj
                target=get(sel+0xc8)
                if valid() or (any_glass and active_glass()):return True
            return False
        systems.clear()
        table=image+0x891db00
        count=get(table+8,4)
        if not 0<count<=65536:return False
        entries=read(get(get(table)),24*count)
        # Ignore the UE class default object (RF_ClassDefaultObject).
        for i in range(count-1,-1,-1):
            candidate=struct.unpack_from('<Q',entries,i*24+8)[0]
            if candidate and get(candidate)==image+0x7858c00 and not get(candidate+8,4)&0x10:
                systems.append(candidate)
                if get(candidate+0x70,4):break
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
    check_at = 0
    def route(direction,pose,cancel,confirm=False):
        nonlocal previous,deadline,pressed,consumed,check_at
        nonlocal next_check,signalled
        now=time.monotonic()
        if now>=next_check or (cancel and signalled):
            visible=False
            if not cancel and not deadline:
                try:
                    visible=bool(locate(True))
                except Exception:
                    visible=False
            elif not cancel:
                visible=signalled
            next_check=now+(.10 if systems else 1.0)
            if visible!=signalled:
                (win32event.SetEvent if visible else win32event.ResetEvent)(selected_event)
                signalled=visible
                p.log('automatic right stick selection=%s'%visible)
        edge=confirm and not pressed
        pressed=confirm
        if not confirm:consumed=False
        try:
            if check_at and time.monotonic()>=check_at:
                check_at=0
                p.log('cup after click active=%s selected=%s'%(bool(valid()),get(sel+0xb8)==target))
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
            elif edge and not cancel and sel and target and get(target)==image+0x7907f90:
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
