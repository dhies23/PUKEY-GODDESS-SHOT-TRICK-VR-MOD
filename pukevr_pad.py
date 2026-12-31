"""Universal VR keyboard, interaction and desktop preview helper."""
import struct
import ctypes
import ctypes.wintypes as wt
import math
import os
import sys
import time
from pad_confirm import ConfirmButton

ROOT = os.path.dirname(os.path.abspath(sys.executable if getattr(sys, "frozen", False) else __file__))
LOG = os.path.join(ROOT, "log", "pukevr_pad.log")
OFF_WORLD = 544
OFF_PAD = 736
MAGIC_WORLD = 0x444C5257          # 'WRLD'
MAGIC_PAD = 0x44415050            # 'PPAD'
R2D = 180.0 / math.pi

k32 = ctypes.windll.kernel32
k32.OpenFileMappingA.restype = ctypes.c_void_p
k32.OpenFileMappingA.argtypes = [ctypes.c_uint32, ctypes.c_int, ctypes.c_char_p]
k32.MapViewOfFile.restype = ctypes.c_void_p
k32.MapViewOfFile.argtypes = [ctypes.c_void_p, ctypes.c_uint32,
                              ctypes.c_uint32, ctypes.c_uint32, ctypes.c_size_t]

_log = None


def log(msg):
    global _log
    if _log is None:
        try:
            os.makedirs(os.path.dirname(LOG), exist_ok=True)
            _log = open(LOG, "a", encoding="utf-8")
        except OSError:
            _log = False
    if _log:
        _log.write("[%s] %s\n" % (time.strftime("%H:%M:%S"), msg))
        _log.flush()


def u32(base, off):
    return ctypes.c_uint32.from_address(base + off).value


def f32(base, off):
    return ctypes.c_float.from_address(base + off).value


def head_yaw_deg(base):
    """OpenXR quaternion -> UE yaw in degrees, same maths as pvr_quat_to_ue_rotator()."""
    q = [f32(base, 16 + 4 * i) for i in range(4)]
    n2 = sum(v * v for v in q)
    if not (n2 > 1e-12):
        return None
    n = math.sqrt(n2)
    x, y, z, w = (v / n for v in q)

    # rotate OpenXR forward (0,0,-1) by q
    vx, vy, vz = 0.0, 0.0, -1.0
    tx = 2.0 * (y * vz - z * vy)
    ty = 2.0 * (z * vx - x * vz)
    tz = 2.0 * (x * vy - y * vx)
    fx = vx + w * tx + (y * tz - z * ty)
    fy = vy + w * ty + (z * tx - x * tz)
    fz = vz + w * tz + (x * ty - y * tx)

    # OpenXR -> UE: v_ue = (-v.z, v.x, v.y);  yaw = atan2(F.y, F.x)
    ue_fx, ue_fy = -fz, fx
    return math.atan2(ue_fy, ue_fx) * R2D


# ---------------------------------------------------------------------------
# Movement through the KEYBOARD, with the game forced to the foreground.
#
# Measured: this game's pad left stick is a look axis on BOTH axes (pushing X turned the
# view to the ceiling), so a pad cannot walk at all.  Its keyboard W/A/S/D does walk and
# strafe -- but only while the window is foreground (verified: with the game focused, W
# moved the view; unfocused it did nothing).  So the helper borrows the foreground for the
# duration of a stick push and hands it back afterwards.
# ---------------------------------------------------------------------------
_user32 = ctypes.windll.user32
_user32.SendInput.restype = ctypes.c_uint


def _force_foreground(hwnd):
    """Return the window that had the focus before, or None when it already had it."""
    fg = _user32.GetForegroundWindow()
    if fg == hwnd:
        return None
    tid_fg = _user32.GetWindowThreadProcessId(fg, None)
    tid_me = ctypes.windll.kernel32.GetCurrentThreadId()
    _user32.AttachThreadInput(tid_me, tid_fg, True)
    _user32.SetForegroundWindow(hwnd)
    _user32.BringWindowToTop(hwnd)
    _user32.AttachThreadInput(tid_me, tid_fg, False)
    return fg


class _KEYBD(ctypes.Structure):
    _fields_ = [("wVk", ctypes.c_ushort), ("wScan", ctypes.c_ushort), ("dwFlags", ctypes.c_ulong),
                ("time", ctypes.c_ulong), ("dwExtraInfo", ctypes.c_void_p)]


class _INPUT(ctypes.Structure):
    _fields_ = [("type", ctypes.c_ulong), ("ki", _KEYBD), ("pad", ctypes.c_ubyte * 8)]


def _key(vk, sc, down):
    inp = _INPUT()
    inp.type = 1
    # BOTH the virtual key and the scan code.  Scancode-only (wVk = 0) produced a
    # WM_KEYDOWN with wParam 0, which UE maps to no key at all -- the stick looked dead
    # even though the events were delivered.
    inp.ki.wVk = vk
    inp.ki.wScan = sc
    inp.ki.dwFlags = (0 if down else 0x0002) | int(0x25 <= vk <= 0x28)
    return bool(_user32.SendInput(1, ctypes.byref(inp), ctypes.sizeof(_INPUT)))


def _game_window():
    global _hwnd_cache
    if not _hwnd_cache or not _user32.IsWindow(_hwnd_cache):
        try:
            import play
            pids = play.find_pids()
            win = play.find_window(set(pids)) if pids else None
            _hwnd_cache = win[0] if win else 0
        except Exception:
            _hwnd_cache = 0
    return _hwnd_cache


_hwnd_cache = None


def _menu_enter():
    hwnd = _game_window()
    if not hwnd:
        return False
    scan = _user32.MapVirtualKeyW(0x0D, 0)
    lp = 1 | (scan << 16)
    if not _user32.PostMessageW(hwnd, 0x100, 0x0D, lp):
        return False
    try:
        time.sleep(ConfirmButton.HOLD_SECONDS)
    finally:
        released = _user32.PostMessageW(hwnd, 0x101, 0x0D, lp | 0xC0000000)
        log("menu Enter posted hwnd=0x%X release=%d" % (hwnd, released))
    return True


def open_section():
    h = k32.OpenFileMappingA(0x0002 | 0x0004, 0, b"Local\\pukevr_head")   # READ|WRITE
    if not h:
        return None, None
    base = k32.MapViewOfFile(h, 0x0002 | 0x0004, 0, 0, 0)
    if not base:
        k32.CloseHandle(h)
        return None, None
    return h, base


# --- keyboard locomotion ---------------------------------------------------
_key_state = {"W": False, "A": False, "S": False, "D": False, "Space": False, "Esc": False}
_borrowed_fg = [None]
_write = [False]

SCAN = {"W": (0x57, 0x11), "A": (0x41, 0x1E), "S": (0x53, 0x1F), "D": (0x44, 0x20),
        "Space": (0x20, 0x39), "Esc": (0x1B, 0x01)}


ARROWS = ('Up','Down','Left','Right')
SCAN.update(Up=(0x26,0x48), Down=(0x28,0x50), Left=(0x25,0x4b), Right=(0x27,0x4d))
_key_state.update(dict.fromkeys(ARROWS, False))


def _release_all():
    for k, down in list(_key_state.items()):
        if down:
            if _key(SCAN[k][0], SCAN[k][1], False):
                _key_state[k] = False


def _drive_keys(lx, ly, interact=False, back=False, direction=0):
    """Turn the (already head-relative) stick vector into W/A/S/D, borrowing the focus."""
    dz = 0.45
    want = {
        "W": ly > dz,
        "S": ly < -dz,
        "A": lx < -dz,
        "D": lx > dz,
        "Space": interact,
        "Esc": back,
    }
    want.update({key: bool(direction & (1 << i)) for i,key in enumerate(ARROWS)})
    moving = any(want.values())
    if not moving and not _write[0]:
        if any(_key_state.values()):
            _release_all()
        return
    hwnd = _game_window() if moving else None

    if moving and not _write[0]:
        if hwnd:
            _borrowed_fg[0] = _force_foreground(hwnd)
        _write[0] = True
        log("movement start - borrowing the foreground (was %s)" % (_borrowed_fg[0] or "us"))
    elif not moving and _write[0]:
        _release_all()
        _write[0] = False
        if _borrowed_fg[0]:
            _user32.SetForegroundWindow(_borrowed_fg[0])
            _borrowed_fg[0] = None
        log("movement stop - focus handed back")
        return

    if not hwnd:
        _release_all()
        return
    if not moving:
        return
    if _user32.GetForegroundWindow() != hwnd:
        _force_foreground(hwnd)
        if _user32.GetForegroundWindow() != hwnd:
            _release_all()
            return

    for k, down in want.items():
        if down != _key_state[k]:
            if _key(SCAN[k][0], SCAN[k][1], down):
                _key_state[k] = down
                if k in ARROWS:
                    log("Frame UI %s %s" % (k,"down" if down else "up"))
                if down and k in ("Space", "Esc"):
                    log("gameplay key %s down hwnd=0x%X" % (k, hwnd))


def read_input(base):
    seq = u32(base, OFF_PAD + 4)
    if seq & 1 or u32(base, OFF_PAD) != MAGIC_PAD:
        return None
    values = struct.unpack("<6fIf", ctypes.string_at(base + OFF_PAD + 8, 32))
    if u32(base, OFF_PAD + 4) != seq or not all(map(math.isfinite, values)):
        return None
    return seq, values


def movement(lx, ly, yaw):
    angle = math.radians(yaw)
    c, s = math.cos(angle), math.sin(angle)
    return lx*c + ly*s, ly*c - lx*s


def main():
    from cup_assist import make_assist
    route_direction = make_assist(sys.modules[__name__])
    import atexit
    from desktop_view import Desktop
    desktop = Desktop(sys.modules[__name__])
    atexit.register(desktop.close)
    pidfile = os.path.join(ROOT, "out", "pukevr_pad.pid")
    try:
        os.makedirs(os.path.dirname(pidfile), exist_ok=True)
        with open(pidfile, "w") as f:
            f.write(str(os.getpid()))
    except OSError:
        pass


    atexit.register(_release_all)
    log("Universal VR keyboard helper started")
    base = None
    last_seq = None
    last_sample = 0
    stop_file = os.path.join(ROOT, "out", "pad_stop")
    confirm = ConfirmButton()
    menu_press = False
    while os.path.exists(os.path.join(ROOT, "pad_on")) and not os.path.exists(stop_file):
        if not base:
            handle, base = open_section()
            if not base:
                time.sleep(.2)
                continue
        desktop.poll(base)
        now = time.monotonic()
        sample = read_input(base)
        if sample and sample[0] != last_seq:
            last_seq, last_sample = sample[0], now
        if now - last_sample > .5:
            confirm.reset()
            route_direction(0, base, True)
            _drive_keys(0, 0)
            time.sleep(.02)
            continue
        if not sample:
            time.sleep(.002)
            continue
        lx, ly, rx, ry, lt, rt, buttons, turn = sample[1]
        # A single physical press has one owner. A menu crossing consumes
        # even the short extension of a button that has already been released.
        in_world = u32(base, OFF_WORLD) == MAGIC_WORLD and u32(base, OFF_WORLD + 8)
        gameplay = bool(in_world or os.path.exists(os.path.join(ROOT, "hud_dup")))
        was_down = confirm.was_down
        buttons = confirm.update(buttons, lt, rt, time.monotonic())
        if confirm.was_down and not was_down:
            menu_press = not gameplay
            if menu_press and os.path.exists(os.path.join(ROOT, "buttons_only")):
                _menu_enter()
        elif not gameplay and (buttons & 1):
            menu_press = True

        interact = bool(buttons & 1) and gameplay and not menu_press
        back = bool(buttons & 2) and gameplay
        yaw = head_yaw_deg(base)
        if (gameplay and yaw is not None and math.isfinite(yaw)
                and not os.path.exists(os.path.join(ROOT, "pad_no_rotate"))):
            lx, ly = movement(lx, ly, yaw + (turn if abs(turn) < 360 else 0))
        direction = (buttons >> 8) & 15
        direction, interact = route_direction(direction, base, back or not gameplay or abs(lx)+abs(ly) > .5,
                                              interact, max(lt,rt)>.12 or confirm.trigger)
        _drive_keys(lx, ly, interact, back, direction)

        time.sleep(1 / 120)
    _drive_keys(0, 0)


if __name__ == "__main__":
    if "--test-controls" in sys.argv:
        from frame_runtime import test_controls
        sys.exit(test_controls(ROOT))
    if "--check-runtime" in sys.argv:
        import play, desktop_view, cup_assist
        print("Universal VR keyboard helper OK")
        sys.exit(0)
    try:
        main()
    except Exception:
        import traceback
        log("FATAL: " + traceback.format_exc())
        raise
