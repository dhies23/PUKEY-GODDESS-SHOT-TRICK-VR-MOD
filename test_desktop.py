"""Desktop mirror checks. --live uses a small temporary Win32 test window."""
import ctypes as c
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import time
from unittest.mock import patch
import win32gui as gui
import win32con as wc
import desktop_view as view
import pukevr_pad as pad


def run():
    buf=c.create_string_buffer(4096)
    base=c.addressof(buf)
    for marker,screen,mode,expected in [(0,0,0,1),(0,7,0,2),(0,5,0,2),(1,7,1,1),(3,0,1,3),(2,0,0,2)]:
        for off,value in [(3840,marker),(1024,screen),(536,mode)]:
            struct.pack_into('<I',buf,off,value)
        assert view.monitor_mode(pad,base,'')==expected
    for width,height in [(3840,2160),(2561,1440),(1600,900)]:
        for x in [-.73,-.12,.15,.91]:
            region=view.crop(width,height,width/height,(.7,.8,x,.15))
            assert 0<=region.left<region.right<=width//2 and 0<=region.top<region.bottom<=height
    print('PASS menu, early match, movie, odd widths and asymmetric optics')


def live(wgc=None):
    buf=c.create_string_buffer(4096)
    base=c.addressof(buf)
    dpi=c.windll.user32.SetThreadDpiAwarenessContext
    dpi.restype=c.c_void_p
    previous=dpi(c.c_void_p(-4))
    left,right=0x0022ee,0xdd1100
    hwnd=gui.CreateWindowEx(wc.WS_EX_APPWINDOW,'Static','PVR mirror test',wc.WS_POPUP,40,60,480,240,0,0,0,None)
    monitor=view.Desktop(pad)
    def paint(mode):
        struct.pack_into('<I',buf,3840,mode)
        for _ in range(5):
            gui.PumpWaitingMessages()
            dc=gui.GetDC(hwnd)
            for i,col in enumerate((left,right)):
                brush=gui.CreateSolidBrush(col)
                gui.FillRect(dc,(240*i,0,240*i+240,240),brush)
                gui.DeleteObject(brush)
            gui.ReleaseDC(hwnd,dc)
            monitor.poll(base)
            time.sleep(.035)
        dc=gui.GetDC(0)
        pixels=[gui.GetPixel(dc,x,180) for x in (90,250,350,460)]
        gui.ReleaseDC(0,dc)
        assert pixels==([left,left,right,right] if mode==1 else [left]*4),(mode,pixels)
    try:
        gui.SetWindowPos(hwnd,-1,40,60,480,240,0x50)
        with patch.object(pad,'_game_window',return_value=hwnd),patch.object(pad,'log',print):
            paint(1)
            paint(2)
            gui.ShowWindow(monitor.overlay,0)
            paint(2)
            gui.DestroyWindow(monitor.overlay)
            paint(2)
            paint(3)
            assert monitor.layout[-4:]==(0,0,240,240)
            if wgc:
                with tempfile.TemporaryDirectory() as d:
                    proc=subprocess.Popen([str(Path(wgc).resolve()),'--hwnd',hex(hwnd),'--out','eyes.bmp','--wait','400'],
                                          cwd=d,creationflags=subprocess.CREATE_NO_WINDOW,stdout=subprocess.DEVNULL)
                    for _ in range(20):
                        paint(2)
                        if proc.poll() is not None:break
                    assert proc.wait(timeout=5)==0
                    bmp=Path(d,'eyes.bmp').read_bytes()
                    start=struct.unpack_from('<I',bmp,10)[0]
                    w,h=struct.unpack_from('<ii',bmp,18)
                    colors=[struct.unpack_from('<I',bmp,start+4*(abs(h)//2*w+x))[0]&0xffffff for x in (w//4,3*w//4)]
                    assert colors[0]>>16>200 and colors[1]&255>180,colors
                    print('PASS WGC retains both eyes while desktop shows one')
            paint(1)
            print('PASS Win32 desktop pixels, hidden and destroyed overlay recovery and full movie')
    finally:
        monitor.close()
        gui.DestroyWindow(hwnd)
        dpi(c.c_void_p(previous))


if __name__=='__main__':
    run()
    if '--live' in sys.argv:live(sys.argv[2] if len(sys.argv)>2 else None)
