"""Desktop-only mirror. The VR presenter reads the unmodified window."""
import math
import ctypes as c
from ctypes import wintypes as wt
import os
import time
import win32gui as gui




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
    return wt.RECT(round(width*(1+cx-sx)/4),round(height*(1-cy-sy)/2),
                   round(width*(1+cx+sx)/4),round(height*(1-cy+sy)/2))


def projection(pad,base,depth):
    if pad.u32(base,56):
        l,r,u,d=[math.tan(pad.f32(base,i)) for i in (60,64,68,72)]
        if l<0<r and d<0<u and .5<r-l<10 and .5<u-d<10:
            mx,my=2/(r-l),2/(u-d)
            cx,cy=-(l+r)/(r-l),-(u+d)/(u-d)
            if depth>.05:
                cx-=pad.f32(base,92)*mx/depth
                cy-=pad.f32(base,96)*my/depth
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
        if self.thumb.value:
            c.windll.dwmapi.DwmUnregisterThumbnail(self.thumb)
            self.thumb = c.c_void_p()
        if self.overlay:
            if gui.IsWindow(self.overlay):gui.DestroyWindow(self.overlay)
            self.overlay = 0

    def preview(self, hwnd):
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
        if hr or min(size.cx,size.cy)<32:
            self.hide()
            return
        region=crop(size.cx,size.cy,w/h,self.optics)
        layout=(x,y,w,h,size.cx,size.cy,region.left,region.top,region.right,region.bottom)
        if layout==self.layout:return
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
        self.next=now+.06
        try:
            gui.PumpWaitingMessages()
            hwnd=self.pad._game_window()
            # Menu Slate is already drawn once across the whole window.
            if not hwnd or not gui.IsWindowVisible(hwnd) or gui.IsIconic(hwnd) or not (
                    self.pad.u32(base,536)==1 or self.pad.u32(base,552)==1 or os.path.exists(self.hud)):
                self.hide()
                return
            if self.source and (hwnd!=self.source or not gui.IsWindow(self.overlay)):
                self.close()
                self.source=0
                self.layout=None
            self.optics=projection(self.pad,base,self.depth)
            self.preview(hwnd)
        except Exception as exc:
            self.next=now+2
            self.pad.log('desktop preview unavailable '+repr(exc))
