"""PUKEY -- a headless "player" so an agent can drive the game without a human.

It does two things the agent cannot do through the launcher alone:

  1. send real input to the game window (scan-code level SendInput + PostMessage, so it
     works whether or not the game uses raw input), and
  2. capture the game window after every step, so each step can be *looked at* instead of
     assumed.

The game is a plain Win32 window, so no engine hooks are involved: this is the same path a
player's keyboard and mouse take.

Usage (steps are a semicolon-separated script):

    python play.py "WAIT:3;ENTER;WAIT:2;SHOT;DOWN;WAIT:1;SHOT"
    python play.py "CLICK:1900,1050;WAIT:1;SHOT" --pid 1234
    python play.py "HOLD:W,1200;SHOT" --keep

Step grammar
    WAIT:<sec>              sleep
    <KEYNAME>               tap a key (ENTER, ESC, SPACE, UP, DOWN, LEFT, RIGHT, W, A, S, D,
                            E, F, R, TAB, 1..9, ..., or VK:0x41)
    HOLD:<KEY>,<ms>         press and hold
    LDOWN / LUP / CLICK:x,y left button (client coordinates)
    RDOWN / RUP             right button
    SHOT[:name]             write out/play/<n>_<name>.png
    MOUSEMOVE:x,y           move without clicking
    TYPE:<text>             type an ASCII string

Everything is bounded: no infinite loops, every wait is a plain sleep.
"""
import ctypes
import ctypes.wintypes as wt
import os
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.abspath(__file__)) if "__file__" in globals() else r"B:\vr demon"
OUT = os.path.join(ROOT, "out", "play")
EXE_NAME = "PUKEY_GODDESS_SHOT_TRICK-Win64-Shipping.exe"

user32 = ctypes.windll.user32
k32 = ctypes.windll.kernel32
gdi32 = ctypes.windll.gdi32
user32.SendInput.restype = ctypes.c_uint

KEYMAP = {
    "ENTER": 0x0D, "RETURN": 0x0D, "ESC": 0x1B, "SPACE": 0x20, "TAB": 0x09,
    "UP": 0x26, "DOWN": 0x28, "LEFT": 0x25, "RIGHT": 0x27,
    "SHIFT": 0x10, "CTRL": 0x11, "ALT": 0x12, "BACKSPACE": 0x08,
    "W": ord('W'), "A": ord('A'), "S": ord('S'), "D": ord('D'), "E": ord('E'),
    "F": ord('F'), "R": ord('R'), "Q": ord('Q'), "C": ord('C'), "X": ord('X'),
    "Z": ord('Z'), "G": ord('G'), "V": ord('V'), "B": ord('B'),
}
for _d in range(10):
    KEYMAP[str(_d)] = 0x30 + _d


def find_pids():
    pids, buf = [], (ctypes.c_ulong * 4096)()
    got = ctypes.c_ulong()
    ctypes.windll.psapi.EnumProcesses(buf, ctypes.sizeof(buf), ctypes.byref(got))
    for i in range(got.value // ctypes.sizeof(ctypes.c_ulong)):
        pid = buf[i]
        if not pid:
            continue
        h = k32.OpenProcess(0x0400 | 0x1000, False, pid)
        if not h:
            continue
        name = ctypes.create_unicode_buffer(512)
        ln = ctypes.c_ulong(512)
        if k32.QueryFullProcessImageNameW(h, 0, name, ctypes.byref(ln)):
            if name.value.lower().endswith(EXE_NAME.lower()):
                pids.append(pid)
        k32.CloseHandle(ctypes.c_void_p(h))
    return pids


def find_window(pids):
    best = [None]
    CB = ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)

    def cb(hwnd, _):
        if not user32.IsWindowVisible(hwnd):
            return True
        pid = wt.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
        if pid.value not in pids:
            return True
        r = wt.RECT()
        user32.GetClientRect(hwnd, ctypes.byref(r))
        w, h = r.right - r.left, r.bottom - r.top
        if w > 800 and h > 400:
            if best[0] is None or w * h > best[0][2] * best[0][3]:
                best[0] = (hwnd, pid.value, w, h)
        return True

    user32.EnumWindows(CB(cb), 0)
    return best[0]


def focus(hwnd):
    """Bring the game forward without stealing focus forever; the game must be foreground
    for SendInput to reach it, and it is the only window this script touches."""
    fg = user32.GetForegroundWindow()
    if fg != hwnd:
        user32.SetForegroundWindow(hwnd)
        time.sleep(0.15)


class KEYBDINPUT(ctypes.Structure):
    _fields_ = [("wVk", wt.WORD), ("wScan", wt.WORD), ("dwFlags", wt.DWORD),
                ("time", wt.DWORD), ("dwExtraInfo", ctypes.c_void_p)]


class MOUSEINPUT(ctypes.Structure):
    _fields_ = [("dx", ctypes.c_long), ("dy", ctypes.c_long), ("mouseData", wt.DWORD),
                ("dwFlags", wt.DWORD), ("time", wt.DWORD), ("dwExtraInfo", ctypes.c_void_p)]


class _U(ctypes.Union):
    _fields_ = [("ki", KEYBDINPUT), ("mi", MOUSEINPUT)]


class INPUT(ctypes.Structure):
    _anonymous_ = ("u",)
    _fields_ = [("type", wt.DWORD), ("u", _U)]


def key_event(vk, down, hwnd=None):
    sc = user32.MapVirtualKeyW(vk, 0) & 0xFF
    flags = 0 if down else 0x0002          # KEYEVENTF_KEYUP
    inp = INPUT()
    inp.type = 1                            # INPUT_KEYBOARD
    inp.ki = KEYBDINPUT(0, sc, flags, 0, None)
    user32.SendInput(1, ctypes.byref(inp), ctypes.sizeof(INPUT))
    if hwnd:
        lp = 1 | (sc << 16) | (0 if down else ((1 << 30) | (1 << 31)))
        user32.PostMessageW(hwnd, 0x100 if down else 0x101, vk, lp)


def tap(vk, hwnd, hold_ms=60):
    key_event(vk, True, hwnd)
    time.sleep(hold_ms / 1000.0)
    key_event(vk, False, hwnd)


def mouse_move(hwnd, x, y):
    pt = wt.POINT(x, y)
    user32.ClientToScreen(hwnd, ctypes.byref(pt))
    sw, sh = user32.GetSystemMetrics(0), user32.GetSystemMetrics(1)
    inp = INPUT()
    inp.type = 0
    inp.mi = MOUSEINPUT(int(pt.x * 65535 / max(1, sw - 1)), int(pt.y * 65535 / max(1, sh - 1)),
                        0, 0x0001 | 0x8000, 0, None)   # MOVE|ABSOLUTE
    user32.SendInput(1, ctypes.byref(inp), ctypes.sizeof(INPUT))
    user32.PostMessageW(hwnd, 0x0200, 0, (y << 16) | (x & 0xFFFF))


def mouse_button(hwnd, down, right=False, x=None, y=None):
    if x is not None and y is not None:
        mouse_move(hwnd, x, y)
        time.sleep(0.03)
    flag = (0x0008 if right else 0x0002) if down else (0x0010 if right else 0x0004)
    inp = INPUT()
    inp.type = 0
    inp.mi = MOUSEINPUT(0, 0, 0, flag, 0, None)
    user32.SendInput(1, ctypes.byref(inp), ctypes.sizeof(INPUT))
    msg = (0x0204 if right else 0x0201) if down else (0x0205 if right else 0x0202)
    lp = 0
    if x is not None and y is not None:
        lp = (y << 16) | (x & 0xFFFF)
    user32.PostMessageW(hwnd, msg, (0x2 if right else 0x1) if down else 0, lp)


def shot(hwnd, tag):
    os.makedirs(OUT, exist_ok=True)
    r = wt.RECT()
    user32.GetClientRect(hwnd, ctypes.byref(r))
    w, h = r.right - r.left, r.bottom - r.top
    hdc = user32.GetDC(hwnd)
    mem = gdi32.CreateCompatibleDC(hdc)
    bmp = gdi32.CreateCompatibleBitmap(hdc, w, h)
    gdi32.SelectObject(mem, bmp)

    class BMI(ctypes.Structure):
        _fields_ = [("biSize", wt.DWORD), ("biWidth", ctypes.c_long), ("biHeight", ctypes.c_long),
                    ("biPlanes", wt.WORD), ("biBitCount", wt.WORD), ("biCompression", wt.DWORD),
                    ("biSizeImage", wt.DWORD), ("biXPelsPerMeter", ctypes.c_long),
                    ("biYPelsPerMeter", ctypes.c_long), ("biClrUsed", wt.DWORD),
                    ("biClrImportant", wt.DWORD)]

    bmi = BMI()
    bmi.biSize = ctypes.sizeof(BMI)
    bmi.biWidth, bmi.biHeight = w, -h
    bmi.biPlanes, bmi.biBitCount = 1, 32
    buf = ctypes.create_string_buffer(w * h * 4)
    user32.PrintWindow(hwnd, mem, 2)        # PW_RENDERFULLCONTENT
    gdi32.GetDIBits(mem, bmp, 0, h, buf, ctypes.byref(bmi), 0)

    try:
        from PIL import Image
        img = Image.frombuffer("RGBA", (w, h), buf, "raw", "BGRA", 0, 1)
        n = len([f for f in os.listdir(OUT) if f.endswith(".png")])
        path = os.path.join(OUT, "%02d_%s.png" % (n, tag.replace(":", "_") or "shot"))
        img.convert("RGB").save(path)
    except Exception as e:
        path = os.path.join(OUT, "shot_failed.txt")
        open(path, "w").write(str(e))
    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(mem)
    user32.ReleaseDC(hwnd, hdc)
    return path


def run_step(step, hwnd, state):
    step = step.strip()
    if not step:
        return
    if step.startswith("WAIT:"):
        time.sleep(float(step[5:]))
        return
    if step.startswith("HOLD:"):
        name, ms = step[5:].split(",")
        vk = KEYMAP.get(name.upper(), int(name[3:], 16) if name.upper().startswith("VK:") else 0)
        if vk:
            key_event(vk, True, hwnd)
            time.sleep(float(ms) / 1000.0)
            key_event(vk, False, hwnd)
        return
    if step.startswith("SHOT"):
        tag = step[5:].lstrip(":") if len(step) > 4 else ""
        print("  shot ->", shot(hwnd, tag), flush=True)
        return
    if step.startswith("MOUSEMOVE:"):
        x, y = step[10:].split(",")
        mouse_move(hwnd, int(x), int(y))
        return
    if step.startswith("CLICK"):
        rest = step.split(":", 1)[1] if ":" in step else ""
        if rest:
            x, y = rest.split(",")
            mouse_button(hwnd, True, False, int(x), int(y))
            time.sleep(0.05)
            mouse_button(hwnd, False, False)
        else:
            mouse_button(hwnd, True, False)
            time.sleep(0.05)
            mouse_button(hwnd, False, False)
        return
    if step in ("LDOWN", "LUP", "RDOWN", "RUP"):
        mouse_button(hwnd, step.endswith("DOWN"), step.startswith("R"))
        return
    if step.startswith("TYPE:"):
        for ch in step[5:]:
            vk = user32.VkKeyScanW(ord(ch)) & 0xFF
            if vk:
                tap(vk, hwnd, 20)
        return
    # bare key name
    name = step.upper()
    vk = KEYMAP.get(name)
    if vk is None and name.startswith("VK:"):
        vk = int(name[3:], 16)
    if vk is None:
        print("  ?? unknown step %r" % step, flush=True)
        return
    tap(vk, hwnd)


def main():
    argv = sys.argv[1:]
    script = ""
    pid = None
    i = 0
    while i < len(argv):
        if argv[i] == "--pid":
            pid = int(argv[i + 1]); i += 2; continue
        if argv[i] == "--exe":
            i += 1; continue
        script = argv[i]; i += 1

    pids = [pid] if pid else find_pids()
    if not pids:
        print("game not running", flush=True)
        return 2
    win = find_window(set(pids))
    if not win:
        print("no game window for pids %s" % pids, flush=True)
        return 2
    hwnd, wpid, w, h = win
    print("window %#x pid=%d %dx%d" % (hwnd, wpid, w, h), flush=True)
    focus(hwnd)

    for step in (script or "SHOT").split(";"):
        print("step: %s" % step.strip(), flush=True)
        run_step(step, hwnd, {})
    return 0


if __name__ == "__main__":
    sys.exit(main())
