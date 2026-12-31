"""Read-only selection feedback for bar events and matches."""
import ctypes as c
import struct
import time
from typing import NamedTuple
import win32api, win32gui, win32process, win32event, atexit

RAY_GLASS, RAY_INSPECT, RAY_PICKUP = 1, 2, 3
CHECK_STATUS = 1
CHECK_BUTTONS = ('status','hand-check')
COMIC, MATCH = 2, 7

def choice_bounds(room,ident):
    # UiMailbox::layout.choice identifies the hand independently of its position.
    table=room+256
    seq,_,_,count=struct.unpack('<IIQI',c.string_at(table,20))
    if seq&1 or count>44:return None
    ids=struct.unpack('<II',c.string_at(table+1128,8))
    if not ident or ident not in ids:return None
    sides=[None,None]
    for i in range(count):
        l,t,r,b,key=struct.unpack('<ffffI',c.string_at(table+20+20*i,20))
        if key and key in ids:sides[ids.index(key)]=(l,t,r,b)
    side=ids.index(ident)
    if not sides[side] or c.c_uint32.from_address(table).value!=seq:return None
    return side,sides[side],sides[1-side],ids


def hand_target(room,ident):
    table=room+256
    seq,_,_,count=struct.unpack('<IIQI',c.string_at(table,20))
    if not ident or seq&1 or count>44:return None
    duel,status,raised=struct.unpack('<III',c.string_at(table+1136,12))
    hand=c.c_uint32.from_address(table+1208).value
    cards=c.string_at(table+1148,count)
    if ident not in (duel,status,hand) and not any(cards):return None
    order=[]
    target=None
    for i in range(count):
        l,t,r,b,key=struct.unpack('<ffffI',c.string_at(table+20+20*i,20))
        if cards[i]:order.append((l+r,key))
        if key==ident and (cards[i] or key in (duel,status,hand)):
            kind='card' if cards[i] else 'duel' if key==duel else 'hand-check' if key==hand else 'status'
            target=kind,(l,t,r,b)
    if not target:return None
    kind,(l,t,r,b)=target
    point=((l+r)*.5,(t+b)*.5)
    if kind=='duel':
        # The painted label moves on focus; its centred NavButton does not.
        x,y=struct.unpack('<ff',c.string_at(table+1196,8))
        if 0<x<1 and 0<y<1:point=(x,y)
    if c.c_uint32.from_address(table).value!=seq:return None
    return kind,(l,t,r,b),point,raised,tuple(k for _,k in sorted(order))


def pulse(p,key):
    vk,sc=p.SCAN[key]
    if not p._key(vk,sc,True):return False
    p._key_state[key]=True
    try:time.sleep(.046)
    finally:
        if p._key(vk,sc,False):p._key_state[key]=False
    return not p._key_state[key]


def navigate_hand(p,window,room,ident,target,valid):
    kind,_,point,_,order=target
    def current():
        a=hand_target(room,ident)
        if not a or a[0]!=kind or a[4]!=order or not valid() or any(p._key_state.values()):return None
        return a
    def wait_focus(previous):
        end=time.monotonic()+.16
        while True:
            time.sleep(.012)
            a=current()
            if not a or a[3]!=previous or time.monotonic()>=end:return a
    a=current()
    if not a:return False
    if kind in CHECK_BUTTONS:
        def over_button():
            live=current()
            if not live:return False
            l,t,r,b=live[1]
            return l<=point[0]<r and t<=point[1]<b
        return panel_click(window,*point,over_button)
    if a[3]!=ident:
        if not panel_click(window,*point,valid,hover=True):return False
        a=wait_focus(a[3])
    # Follow BeforeStart's explicit card neighbours. Do not send a second
    # navigation key until the game has actually lifted the next card.
    for _ in range(len(order)+1):
        if not a:return False
        focused=a[3]
        if focused==ident:return pulse(p,'Space')
        if not focused:
            # No detectable lift: address just the underlying button. The
            # duel handler itself checks Focused after its one-frame delay.
            return panel_click(window,*a[2],valid)
        if focused not in order:return False
        pos=order.index(focused)
        key='D' if kind=='duel' or order.index(ident)>pos else 'A'
        if not pulse(p,key):return False
        a=wait_focus(focused)
        if not a or a[3]==focused:return False
        if not a[3]:
            if kind!='duel' or pos!=len(order)-1:return False
            time.sleep(.055)
            a=current()
            return bool(a and not a[3] and pulse(p,'Space'))
    return False


def navigate_choice(p,window,room,ident,choice,valid):
    side,_,_,ids=choice
    recovering=False
    def current():
        bounds=choice_bounds(room,ident)
        if not bounds or bounds[3]!=ids or not valid() or any(p._key_state.values()):return None
        return bounds

    def focus(bounds):
        _,(l,t,r,b),other,_=bounds
        # The two hands rest at y=.593 and rise by 60/1080 on focus.
        # Moving our own pointer over a hand is NOT evidence of native focus.
        if other and min(t,other[1])>.46 and max(t,other[1])<.63:
            # A hand partway through its return animation can still be ~36 px up.
            if .043<abs(t-other[1])<.09:return 'target' if t<other[1] else 'other'
            return 'off-row' if min(t,other[1])>.57 else 'moving'
        if recovering:return 'moving'
        # Single-sided and nonstandard choices retain UINav's centre signal.
        _,_,w,h=win32gui.GetClientRect(window)
        if not w or not h:return 'unknown'
        x,y=win32gui.ScreenToClient(window,win32gui.GetCursorPos())
        centered=l+.15*(r-l)<=x/w<=r-.15*(r-l) and t<=y/h<=b+.03
        return 'target' if centered else 'unknown'

    def wait_for_hand(either):
        deadline=time.monotonic()+.18
        while True:
            time.sleep(.012)
            bounds=current()
            if not bounds:return None
            state=focus(bounds)
            if state=='target' or (either and state=='other') or time.monotonic()>=deadline:return bounds

    bounds=current()
    if not bounds:return False
    if focus(bounds)=='moving':
        bounds=wait_for_hand(True)
        if not bounds:return False
    if focus(bounds)=='off-row':
        # A/D alone may stay among HelpNav_Coin and its neighbours.
        # Request hover only, then step down through the help rows if necessary.
        recovering=True
        l,t,r,b=bounds[1]
        if not panel_click(window,(l+r)/2,(t+b)/2,valid,hover=True):return False
        bounds=wait_for_hand(True)
        steps=[]
        for key in ('S','Down','S'):
            if not bounds or focus(bounds) in ('target','other'):break
            if not pulse(p,key):return False
            steps.append(key)
            bounds=wait_for_hand(True)
        p.log('choice recovery id=%d down=%s focus=%s'%(ident,','.join(steps) or 'hover',
                                                        focus(bounds) if bounds else 'cancelled'))
        if not bounds:return False
        bounds=current()
        if not bounds:return False
    # Keep the horizontal route for help icons adjacent to a hand. A cursor
    # warp must still never authorize Space if neither hand actually lifts.
    for key in (('D','Right') if side else ('A','Left')):
        if focus(bounds)=='target':break
        if not pulse(p,key):return False
        bounds=wait_for_hand(False)
        if not bounds:return False
    bounds=current()
    return bool(bounds and focus(bounds)=='target' and pulse(p,'Space'))


def dragging(room,now):
    stamp=c.c_uint64.from_address(room+200).value
    return stamp and -16<=now-stamp<140


def panel_click(window,u,v,still_valid,hover=False):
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
        if hover:return True
        time.sleep(.022)
        if not still_valid() or win32gui.GetClientRect(window)!=(0,0,w,h):return False
        # One addressed pair. A global mouse event could land on another window.
        win32gui.PostMessage(window,0x201,1,pos)
        try:time.sleep(.048)
        finally:win32gui.PostMessage(window,0x202,0,pos)
        return True
    finally:
        if old:dpi(c.c_void_p(old))


class Selection(NamedTuple):
    pid: int
    selected: int
    mode: int
    kind: int
    since: int


def glass_sample(room,now):
    if not room:return None
    kind=c.c_uint32.from_address(room+12).value
    if kind not in (RAY_GLASS,RAY_PICKUP):return None
    address=room+2832
    seq,pid,tick,count,selected,mode,pickup,since=struct.unpack('<IIQIIIB3xQ',c.string_at(address,40))
    if (seq&1 or seq!=c.c_uint32.from_address(address).value or
            pickup!=int(kind==RAY_PICKUP) or since>tick or c.c_uint32.from_address(room+8).value or
            not pid or not 0<=now-tick<130 or not 0<count<=32 or mode>1):
        return None
    return Selection(pid,selected,mode,kind,since)


def wake_pointer(window,pid,room):
    # UE ignores cursor-over while the selector is in navigation mode. A single
    # move inside a clear part of the game client switches it back to mouse input.
    if not window or win32gui.GetForegroundWindow()!=window or win32process.GetWindowThreadProcessId(window)[1]!=pid:
        return False
    _,_,w,h=win32gui.GetClientRect(window)
    if not (640<=w<=16384 and 360<=h<=16384):return False
    table=room+256
    seq,_,_,count=struct.unpack('<IIQI',c.string_at(table,20))
    if seq&1 or count>44:return False
    rects=[struct.unpack('<ffff',c.string_at(table+20+20*i,16)) for i in range(count)]
    cursor=win32gui.GetCursorPos()
    for u,v in ((.5,.50),(.51,.50),(.45,.56),(.55,.56)):
        if any(l-.01<=u<=r+.01 and t-.01<=v<=b+.01 for l,t,r,b in rects):continue
        x,y=int(w*u),int(h*v)
        point=win32gui.ClientToScreen(window,(x,y))
        if point==cursor:continue
        if seq!=c.c_uint32.from_address(table).value or win32gui.GetForegroundWindow()!=window:return False
        win32api.SetCursorPos(point)
        win32gui.PostMessage(window,0x200,0,x|(y<<16))
        return True
    return False


def glass_click(window,pid,valid):
    # Keep the cursor still. The native deprojection supplies the controller ray.
    if not window or win32gui.GetForegroundWindow()!=window:
        return False
    x,y=win32gui.ScreenToClient(window,win32gui.GetCursorPos())
    _,_,width,height=win32gui.GetClientRect(window)
    if not (0<=x<width<=16384 and 0<=y<height<=16384):
        return False
    if win32process.GetWindowThreadProcessId(window)[1]!=pid or not valid():
        return False
    pos=x | (y<<16)
    win32gui.PostMessage(window,0x201,1,pos)
    try:
        time.sleep(.048)
    finally:
        win32gui.PostMessage(window,0x202,0,pos)
    return True


def make_assist(p):
    selected_event = win32event.CreateEvent(None, True, False, r"Local\PukeVRUniversalSelection")
    atexit.register(win32event.ResetEvent, selected_event)
    win32event.ResetEvent(selected_event)
    pressed = consumed = False
    signalled = False
    stage = None
    stick_until = 0
    tick=c.windll.kernel32.GetTickCount64
    tick.restype=c.c_ulonglong
    last_tap=last_click=0
    wake_at=0
    wake_pid=0
    idle_since=0
    navigation=False
    last_hit=0
    preview_id=preview_start=0
    inspect_since=inspect_wake=0
    inspect_live=False
    def panel_page(room):
        screen=p.u32(room,0)
        if p.u32(room,8):return screen==COMIC and c.c_ubyte.from_address(room+256+1215).value==COMIC
        return screen==MATCH

    def target_alive(room,ident,u,v,geometry,side=None):
        # Check the current game-thread widget list, even when rendering lags.
        if not ident or not panel_page(room) or dragging(room,tick()):return False
        if not (0<=u<1 and 0<=v<1):return False
        # The game may still list a button after its last rendered panel vanished.
        bus=room+64
        layout=p.u32(bus,0)
        shown=c.c_uint64.from_address(bus+8).value
        # The movie is placed by the presenter, not by the match Slate pass.
        story=p.u32(room,0)==COMIC
        if story:
            if geometry!=p.u32(room,4):return False
        elif layout&1 or not shown or not 0<=tick()-shown<110 or geometry!=p.u32(bus,88):return False
        table=room+256
        seq=p.u32(table,0)
        n=p.u32(table,16)
        if seq&1 or not 0<n<=44:return False
        if not 0<=tick()-c.c_uint64.from_address(table+8).value<250:return False
        for i in range(n):
            rect=table+20+20*i
            if p.u32(rect,16)!=ident:continue
            if isinstance(side,str):
                data=hand_target(room,ident)
                match=data and data[0]==side
            elif side is not None:
                match=p.u32(table,1128+4*side)==ident
            else:
                match=(p.f32(rect,0)<=u<p.f32(rect,8) and p.f32(rect,4)<=v<p.f32(rect,12)
                       and ident not in (p.u32(table,1128),p.u32(table,1132)))
            return (match and seq==p.u32(table,0) and panel_page(room) and
                    (story and geometry==p.u32(room,4) or not story and layout==p.u32(bus,0)))
        return False

    def panel_input(room,blocked,edge,casting,stick_busy):
        nonlocal last_tap,last_click,preview_id,preview_start
        page=panel_page(room)
        if not page or blocked or casting or stick_busy:preview_id=0
        if not page:return False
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
            if blocked:return False
            if edge and tick()-last_click<200:return True
            if casting:return False
            cursor=room+2776
            seq=p.u32(cursor,0)
            ident=p.u32(cursor,4)
            u,v=p.f32(cursor,8),p.f32(cursor,12)
            stamp=c.c_uint64.from_address(cursor+16).value
            geometry=p.u32(bus,96)
            if seq&1 or seq!=p.u32(cursor,0):return edge
            if not ident:
                preview_id=0
                return False
            if not edge:
                if stick_busy or pressed or tick()-last_click<240 or not 0<=tick()-stamp<110:return False
                if preview_id!=ident:
                    preview_id,preview_start=ident,tick()
                if preview_start and tick()-preview_start>=65:
                    target=hand_target(room,ident)
                    preview_start=0
                    if target and target[3]!=ident:
                        win=p._game_window()
                        def live():
                            return (win and win32gui.GetForegroundWindow()==win and
                                    win32process.GetWindowThreadProcessId(win)[1]==p.u32(room,2836) and
                                    p.u32(cursor,4)==ident and target_alive(room,ident,u,v,geometry,target[0]))
                        if live():panel_click(win,*target[2],live,hover=True)
                return False
            if stick_busy and not choice_bounds(room,ident):
                hit=hand_target(room,ident)
                if not hit or hit[0] not in CHECK_BUTTONS:return False
            # Consume a stale pointed press so it cannot confirm a different
            # keyboard-focused choice on the same frame.
            if not 0<=tick()-stamp<110:return True
        def reject(reason):
            p.log('%s skipped button=%d %s'%('touch' if direct else 'ray',ident,reason))
            return True
        if blocked:return reject('cancelled')
        if tick()-last_click<240:return reject('duplicate')
        choice=choice_bounds(room,ident)
        target=hand_target(room,ident)
        side=choice[0] if choice else target[0] if target else None
        if target:
            l,t,r,b=target[1]
            if not (l-.08<=u<=r+.08 and t-.1<=v<=b+.1):return reject('hand target moved')
        if choice:
            l,t,r,b=choice[1]
            # Check the original hit before navigation moves the focused hand.
            if not (l-.025<=u<=r+.025 and t-.08<=v<=b+.08):return reject('choice moved')
        if not target_alive(room,ident,u,v,geometry,side):return reject('layout changed')
        window=p._game_window()
        if not window:return reject('game window changed')
        pid=win32process.GetWindowThreadProcessId(window)[1]
        if pid!=p.u32(room,2836):return reject('game owner changed')
        if win32gui.GetForegroundWindow()!=window:p._force_foreground(window)
        def valid_panel():
            return (win32gui.GetForegroundWindow()==window and
                    win32process.GetWindowThreadProcessId(window)[1]==pid and
                    target_alive(room,ident,u,v,geometry,side))
        if target:
            sent=navigate_hand(p,window,room,ident,target,valid_panel)
            last_click=tick()
            p.log('%s %s id=%d sent=%s'%('touch' if direct else 'ray',side,ident,sent))
            return True
        if choice:
            sent=navigate_choice(p,window,room,ident,choice,valid_panel)
            last_click=tick()
            p.log('%s choice=%s id=%d space_sent=%s'%('touch' if direct else 'ray',
                  'right' if side else 'left',ident,sent))
            return True
        if not panel_click(window,u,v,valid_panel):return reject('focus or target lost')
        last_click=tick()
        p.log("%s button=%d %.3f %.3f"%("touch" if direct else "ray",ident,u,v))
        return True

    def ray_fresh(room):
        seq=p.u32(room,16)
        stamp=c.c_uint64.from_address(room+24).value
        ray=c.c_uint64.from_address(room+144).value
        since=c.c_uint64.from_address(room+168).value
        now=tick()
        return (not seq&1 and p.u32(room,20) and 0<=now-stamp<120 and
                0<=now-ray<120 and ray>since and seq==p.u32(room,16))

    def inspect_hover(room,now):
        nonlocal inspect_since,inspect_wake,inspect_live
        table=room+256
        seq=p.u32(table,0)
        stamp=c.c_uint64.from_address(table+8).value
        since=c.c_uint64.from_address(room+168).value
        if (seq&1 or not 0<=now-stamp<250 or p.u32(room,8) or p.u32(room,12)!=RAY_INSPECT or
                p.u32(room,20)!=RAY_INSPECT or not 0<=now-c.c_uint64.from_address(room+24).value<120 or
                not since or c.c_ubyte.from_address(table+1212).value!=CHECK_STATUS or seq!=p.u32(table,0)):
            return
        if since!=inspect_since:
            inspect_since,inspect_wake,inspect_live=since,0,False
        # The game owns BP_Drink.OnBegin/EndCursorOver. A click would instead
        # send Drink.Selected. Only wake mouse mode, never press a button here.
        live=ray_fresh(room)
        if live and not inspect_live:p.log('status hover: native cursor trace active')
        inspect_live=live
        if not inspect_wake or (not live and now-inspect_wake>=750):
            pid=p.u32(room,2836)
            if pid and wake_pointer(p._game_window(),pid,room):
                inspect_wake=now
                p.log('status hover: pointer requested hand=%d'%p.u32(room,164))

    def route(direction,pose,cancel,confirm=False,trigger=False):
        nonlocal pressed,consumed,signalled,stick_until,wake_at,wake_pid,last_hit,idle_since,navigation
        nonlocal stage
        room=pose+1024 if pose else 0
        now=tick()
        if direction or cancel:
            stick_until=now+600
            if room:c.c_uint32.from_address(room+60).value=now&0xffffffff
        edge=confirm and not pressed
        pressed=confirm
        if not confirm:consumed=False
        if room and dragging(room,now):
            if confirm:consumed=True
            last_hit=0
            c.c_uint32.from_address(room+56).value=0
            return 0,False
        inspecting=bool(room and (p.u32(room,20)==RAY_INSPECT or (p.u32(room,0)==7 and
                        (p.u32(room,12)==RAY_INSPECT or c.c_ubyte.from_address(room+256+1212).value==CHECK_STATUS))))
        sample=None if cancel or inspecting else glass_sample(room,now)
        visible=bool(sample)
        label='pickup' if sample and sample.kind==RAY_PICKUP else 'glass'
        current=(sample.pid,sample.kind,sample.since) if sample else None
        if current!=stage:
            stage=current
            navigation=False
            wake_at=wake_pid=idle_since=last_hit=0
            if room:c.c_uint32.from_address(room+56).value=0
            if sample:p.log('%s stage=%d mode=%d'%(label,sample.since,sample.mode))
        if visible!=signalled:
            (win32event.SetEvent if visible else win32event.ResetEvent)(selected_event)
            signalled=visible
            p.log('selection targets=%s'%visible)
        if direction and visible:navigation=True
        if trigger and now>=stick_until:navigation=False
        if room and (not sample or sample.mode or p.u32(room,20)!=sample.kind or now<stick_until):
            last_hit=0
            c.c_uint32.from_address(room+56).value=0
        try:
            casting=bool(room and p.u32(room,20))
            if room and panel_input(room,cancel,edge,casting,now<stick_until):
                consumed=confirm
                return 0,False
            # A trigger in the gap between Back and Skip must not become Space.
            # Keep the physical confirm button available for native navigation.
            if (room and trigger and edge and p.u32(room,0)==MATCH and
                    c.c_ubyte.from_address(room+256+1214).value and
                    0<=now-c.c_uint64.from_address(room+264).value<250):
                consumed=True
                return direction,False
            if inspecting:
                consumed=confirm
                wake_pid=idle_since=0
                if not cancel and p.u32(room,0)==7 and now>=stick_until and casting:inspect_hover(room,now)
                return direction,False
            if sample and casting and p.u32(room,20)!=sample.kind:
                if edge:consumed=True
                return direction,False
            if not sample or not casting or now<stick_until or navigation:
                wake_pid=0
                idle_since=0
            elif sample.mode==1 or not ray_fresh(room) or (trigger and not sample.selected):
                last_hit=0
                c.c_uint32.from_address(room+56).value=0
                if not idle_since:idle_since=now
                # BeginCursorOver drives the glass colour. Wake it during aim,
                # before confirming. Never sweep the desktop on ordinary misses.
                pose_age=now-c.c_uint64.from_address(room+24).value
                waiting=trigger or now-idle_since>=65
                if waiting and 0<=pose_age<120 and now-wake_at>(750 if wake_pid==sample.pid else 250):
                    if wake_pointer(p._game_window(),sample.pid,room):
                        wake_at,wake_pid=now,sample.pid
                        p.log('%s pointer requested during %s, waiting for a fresh native hit'%(label,'pull' if trigger else 'aim'))
                if trigger or sample.mode==0 or waiting:
                    if edge:consumed=True
                    return direction,False
            else:
                idle_since=0
            # Gamepad focus is not a cursor hit. Direction input and Space
            # remain native until the selector switches back to mouse mode.
            if sample and now>=stick_until and sample.mode==0 and not navigation:
                pid,selected=sample.pid,sample.selected
                since=c.c_uint64.from_address(room+168).value
                def ready():
                    after=max(wake_at,since,sample.since)
                    return (p.u32(room,20)==sample.kind and p.u32(room,12)==sample.kind and
                            ray_fresh(room) and c.c_uint64.from_address(room+168).value==since and
                            c.c_uint64.from_address(room+144).value>after and
                            c.c_uint64.from_address(room+2840).value>after)
                hovered=bool(selected and ready())
                c.c_uint32.from_address(room+56).value=int(hovered)
                hit=selected if hovered else 0
                if hit!=last_hit:
                    p.log('%s target=%d hand=%d'%(label,hit,p.u32(room,164)))
                    last_hit=hit
                if edge and casting:
                    consumed=True
                    def valid():
                        return glass_sample(room,tick())==sample and ready()
                    sent=hovered and glass_click(p._game_window(),pid,valid)
                    if hovered and not sent and trigger and valid() and now-wake_at>250:
                        wake_at,wake_pid=now,pid
                        wake_pointer(p._game_window(),pid,room)
                    p.log('%s ray target=%d delivered=%s'%(label,hit,sent))
            elif edge and casting and not visible and not cancel:
                # A queued press from before a scene change must not become Space.
                consumed=True
            if edge and trigger and visible and not casting and now>=stick_until:
                consumed=True
        except Exception as exc:
            if edge:consumed=True
            p.log('input cancelled '+repr(exc))
        return direction,confirm and not consumed
    return route
