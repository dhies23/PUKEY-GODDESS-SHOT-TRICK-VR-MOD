"""Desktop-only mirror. The VR presenter reads the unmodified window."""
import math
import ctypes as c
from ctypes import wintypes as wt
import os
import time
import win32gui as gui

def monitor_mode(pad,base,hud):
    # Draw publishes the presentation state before the headset's two-second
    # camera debounce. Keep compatibility with older producers during startup.
    mode=pad.u32(base,3840)
    if mode in (1,2,3):return mode
    if pad.u32(base,1032)==1:return 3
    if (pad.u32(base,1024) in (5,7) or pad.u32(base,536)==1 or
            pad.u32(base,552)==1 or os.path.exists(hud)):return 2
    return 1

class Properties(c.Structure):
    _fields_ = [('flags', wt.DWORD), ('dst', wt.RECT), ('src', wt.RECT),
                ('alpha', c.c_ubyte), ('visible', wt.BOOL), ('client', wt.BOOL)]


def crop(width, height, aspect, optics):
    # Invert the left Slate transform so the OS pointer stays in game coordinates.
    mx,my,cx,cy=optics
    sx,sy=.8*mx,.8*my/aspect
    scale=min(1.,(.98-abs(cx))/sx,(.98-abs(cy))/sy)
    sx*=scale
    sy*=scale
    left,top=round(width*(1+cx-sx)/4),round(height*(1-cy-sy)/2)
    right,bottom=round(width*(1+cx+sx)/4),round(height*(1-cy+sy)/2)
    if not (0<=left<right<=width//2 and 0<=top<bottom<=height):
        return wt.RECT(0,0,width//2,height)
    return wt.RECT(left,top,right,bottom)


def projection(pad,base,depth):
    if pad.u32(base,56):
        l,r,u,d=[math.tan(pad.f32(base,i)) for i in (60,64,68,72)]
        if l<0<r and d<0<u and .5<r-l<10 and .5<u-d<10:
            mx,my=2/(r-l),2/(u-d)
            cx,cy=-(l+r)/(r-l),-(u+d)/(u-d)
            if depth>.05:
                cx-=pad.f32(base,92)*mx/depth
                cy-=pad.f32(base,96)*my/depth
            if math.isfinite(cx) and math.isfinite(cy) and max(abs(cx),abs(cy))<.95:
                return mx,my,cx,cy
    return .695,.690,.169,.184


class Desktop:
    def __init__(self, pad):
        self.pad = pad
        try:
            with open(os.path.join(pad.ROOT,'hud_depth')) as f:self.depth=float(f.read())
        except (OSError,ValueError):self.depth=1.6
        self.optics=(.695,.690,.169,.184)
        self.overlay = self.source = 0
        self.thumb = c.c_void_p()
        self.next = 0
        self.layout = None
        self.hud = os.path.join(pad.ROOT, 'hud_dup')

    def hide(self):
        if self.overlay and gui.IsWindowVisible(self.overlay):
            gui.ShowWindow(self.overlay, 0)
        self.layout = None

    def close(self):
        self.layout=None
        self.source=0
        if self.thumb.value:
            c.windll.dwmapi.DwmUnregisterThumbnail(self.thumb)
            self.thumb = c.c_void_p()
        if self.overlay:
            if gui.IsWindow(self.overlay):gui.DestroyWindow(self.overlay)
            self.overlay = 0

    def preview(self, hwnd, movie=False):
        dwm = c.windll.dwmapi
        if not self.overlay:
            # Non-activating, click-through tool window. WGC still reads the game HWND.
            self.overlay = gui.CreateWindowEx(0x080800A0, 'Static', 'PukeVR Monitor',
                0x80000000, 0, 0, 1, 1, hwnd, 0, 0, None)
            gui.SetLayeredWindowAttributes(self.overlay, 0, 255, 2)
        if self.source != hwnd:
            if self.thumb.value:
                dwm.DwmUnregisterThumbnail(self.thumb)
            self.thumb = c.c_void_p()
            hr = dwm.DwmRegisterThumbnail(wt.HWND(self.overlay), wt.HWND(hwnd), c.byref(self.thumb))
            if hr:raise OSError(hr, 'DwmRegisterThumbnail')
            self.source = hwnd
        _, _, w, h = gui.GetClientRect(hwnd)
        x,y = gui.ClientToScreen(hwnd,(0,0))
        if min(w,h)<32:
            self.hide()
            return
        size=wt.SIZE()
        hr=dwm.DwmQueryThumbnailSourceSize(self.thumb,c.byref(size))
        if hr:raise OSError(hr,'DwmQueryThumbnailSourceSize')
        if min(size.cx,size.cy)<32:
            self.hide()
            return
        region=wt.RECT(0,0,size.cx//2,size.cy) if movie else crop(size.cx,size.cy,w/h,self.optics)
        layout=(x,y,w,h,size.cx,size.cy,region.left,region.top,region.right,region.bottom)
        if layout==self.layout and gui.IsWindowVisible(self.overlay):return
        gui.SetWindowPos(self.overlay,0,x,y,w,h,0x14)
        props=Properties(31,wt.RECT(0,0,w,h),region,255,True,True)
        hr=dwm.DwmUpdateThumbnailProperties(self.thumb,c.byref(props))
        if hr:raise OSError(hr,'DwmUpdateThumbnailProperties')
        gui.ShowWindow(self.overlay,8)
        self.layout=layout
        self.pad.log('desktop preview %s'%str(layout))

    def poll(self,base):
        now=time.monotonic()
        if now<self.next:return
        self.next=now+.016
        # Use physical pixels for both the game client and the DWM thumbnail.
        # Restore the input thread's coordinates before it routes clicks.
        dpi=getattr(c.windll.user32,'SetThreadDpiAwarenessContext',None)
        old=None
        try:
            if dpi:
                dpi.restype=c.c_void_p
                old=dpi(c.c_void_p(-4))
            gui.PumpWaitingMessages()
            mode=monitor_mode(self.pad,base,self.hud)
            if mode==1:
                self.hide()
                return
            hwnd=self.pad._game_window()
            if not hwnd or not gui.IsWindowVisible(hwnd) or gui.IsIconic(hwnd):
                self.hide()
                return
            # The XR presenter can show the actual composed left eye, including
            # hands and props. Only yield while that game's mirror is visible.
            eye=gui.FindWindow('PukeVR.LeftEye.084',None)
            if eye and gui.IsWindowVisible(eye) and gui.GetWindow(eye,4)==hwnd:  # GW_OWNER
                self.hide()
                return
            if self.overlay and (hwnd!=self.source or not gui.IsWindow(self.overlay)):
                self.close()
            self.optics=projection(self.pad,base,self.depth)
            self.preview(hwnd,mode==3)
        except Exception as exc:
            self.next=now+.2
            self.close()
            self.pad.log('desktop preview unavailable '+repr(exc))
        finally:
            if old:dpi(c.c_void_p(old))
