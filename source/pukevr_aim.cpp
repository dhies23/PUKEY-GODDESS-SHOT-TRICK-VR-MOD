#include "pvr_paths.h"
// pukevr_aim.cpp -- gaze cursor + click injection for PUKEY GODDESS SHOT TRICK (UE 5.8.4).
//
// Injected into the SAME process as pukevr.dll, but a completely separate module, so
// the (already working) stereo DLL never has to be rebuilt for interaction work.  The
// head pose arrives through the existing named section Local\pukevr_head (pukevr_head.h),
// which any process may map; nothing here touches the engine.
//
// ---------------------------------------------------------------------------
// 1. GAZE -> LOGICAL PIXEL, and why the mapping is what it is
// ---------------------------------------------------------------------------
// The game's Slate/UMG UI is drawn in SCREEN SPACE, once, for the full logical
// 3840x2160 frame.  With hud_dup the *picture* is squeezed per eye but the Slate
// hit-test layout stays the logical full-width one -- so the number this module
// produces must be a full-width logical pixel, not a pixel of one eye's half.
//
// The angular extent of that logical screen comes straight out of the projection
// pukevr.dll hands to the engine (GetStereoProjectionMatrix):
//
//     per eye (half-width viewport 1920x2160):
//         M00 = 1/tanX = 2.0        =>  tanX_eye = 0.5   =>  half-FOV = atan(0.5) = 26.5650 deg
//         tanY       = tanX * H/W   = 0.5 * 2160/1920 = 0.5625  (29.3576 deg)
//     logical full-width screen (what Slate laid the UI out for):
//         tanX_full  = tanX_eye * 2 = 1.0                (45 deg half-FOV, aspect 3840/2160)
//         tanY_full  = 0.5625
//     check: tanX_full / tanY_full = 1.7778 = 3840/2160, i.e. the two agree on aspect.
//
// A gaze direction with angular offsets (dyaw to the right, dpitch up) therefore hits
//
//     px = W/2 * (1 + tan(dyaw)   / tanX_full)
//     py = H/2 * (1 - tan(dpitch) / tanY_full)
//
// i.e. exactly the pinhole projection of the ray onto a plane at fixed depth -- the
// depth cancels out, which is why a screen-space UI needs no distance constant.
//
// THE HONEST CAVEAT (measured, not assumed): this game's UI is *head locked* -- Slate
// draws it at fixed screen coordinates and the camera rotation does not move it.  A
// literal "gaze ray through a pixel" is therefore degenerate here: every head
// orientation shows the same UI at the same pixels.  What is implemented instead is
// the only thing that can work on a head-locked canvas: a POINTER driven by head
// rotation *relative to a reference pose* (reference = first pose after the aim flag
// appears, or explicit "yaw pitch" in B:\vr demon\aim_ref, which the harness uses to
// get a deterministic absolute mapping).  Turning the head sweeps the cursor across
// the (visually stationary) UI; the world moves too, as it must, because the camera
// follows the head.
//
// ---------------------------------------------------------------------------
// 2. CLICK INJECTION
// ---------------------------------------------------------------------------
// File switches, all under B:\vr demon\ :
//     aim_on        enable the gaze->pixel computation (absent => inert)
//     aim_ref       "yaw pitch" in degrees: fixed reference instead of first-pose
//     aim_gain      float, default 1.0; scales head angle before projection
//     click         fire ONE click at the pixel the gaze currently maps to
//     click_px      "x y" logical pixels: fire ONE click exactly there (bypasses aim)
//     aim_cursor    show the desktop marker window
//     hud_dup       (owned by pukevr.dll) only read, to place the marker over the
//                   duplicated UI copies as well
// A flag fires when its write time changes, so re-create (or rewrite) the file to
// click again; nothing is deleted, so the harness can always see its own files.
//
// The click itself: find this process' own 3840-wide window, force it foreground,
// ClientToScreen (borderless at 0,0 so client == screen -- verified and logged), then
// SetCursorPos + SendInput(MOUSEEVENTF_MOVE|MOUSEEVENTF_ABSOLUTE) normalised to the
// primary monitor + LEFTDOWN/LEFTUP.  No real mouse, no messages posted: real input.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <math.h>

#include "pukevr_head.h"
#include "pvr_aim_state.h"
#include "spatial_ui.h"
#include "pvr_key_pulse.h"
#include "uipipe_head.h"   // PvrNavState: button-navigation pulses from the presenter

#define AIM_LOG pvr_path("log/pukevr_aim.log")

#define F_AIM_ON    pvr_path("aim_on")
#define F_AIM_REF   pvr_path("aim_ref")
#define F_AIM_GAIN  pvr_path("aim_gain")
#define F_CLICK     pvr_path("click")
#define F_CLICK_PX  pvr_path("click_px")
#define F_CURSOR    pvr_path("aim_cursor")
#define F_HUD_DUP   pvr_path("hud_dup")
#define F_BUTTONS_ONLY pvr_path("buttons_only")   // no aim, no clicks: keys only

// logical frame the UI was laid out for
static const double kLogicalW = 3840.0;
static const double kLogicalH = 2160.0;
// angular extent of that logical frame (derivation at the top of this file)
static const double kTanXFull  = 1.0;      // 1/M00_eye * 2 = 1/2.0 * 2 -> 45 deg half
static const double kTanYFull  = 0.5625;   // tanX_full / (3840/2160)

// ---------------------------------------------------------------------------
// logging
// ---------------------------------------------------------------------------
static HANDLE g_log = INVALID_HANDLE_VALUE;
static CRITICAL_SECTION g_cs;

static void log_init(void)
{
    InitializeCriticalSection(&g_cs);
    PvrCreateDirectory(pvr_path("log"), NULL);
    g_log = PvrCreateFile(AIM_LOG, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                        CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
}

static void logf(const char* fmt, ...)
{
    if (g_log == INVALID_HANDLE_VALUE) return;
    char buf[1024];
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf) - 3, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    buf[n++] = '\r'; buf[n++] = '\n';
    EnterCriticalSection(&g_cs);
    DWORD w = 0; WriteFile(g_log, buf, (DWORD)n, &w, NULL);
    LeaveCriticalSection(&g_cs);
}

// ---------------------------------------------------------------------------
// file switches
// ---------------------------------------------------------------------------
static int file_present(const char* p)
{
    DWORD a = PvrGetFileAttributes(p);
    return (a != INVALID_FILE_ATTRIBUTES) && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static int file_text(const char* p, char* out, int cap)
{
    out[0] = 0;
    HANDLE h = PvrCreateFile(p, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    DWORD n = 0;
    if (!ReadFile(h, out, cap - 1, &n, NULL)) n = 0;
    out[n] = 0;
    CloseHandle(h);
    return n > 0;
}

// write time, to fire exactly once per rewrite
static unsigned long long file_stamp(const char* p)
{
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExA(p, GetFileExInfoStandard, &d)) return 0ull;
    return ((unsigned long long)d.ftLastWriteTime.dwHighDateTime << 32) |
            (unsigned long long)d.ftLastWriteTime.dwLowDateTime;
}

static double file_double(const char* p, double dflt)
{
    char b[64];
    if (!file_text(p, b, sizeof(b))) return dflt;
    double v = atof(b);
    if (!(v == v) || v <= 0.0 || v > 100.0) return dflt;
    return v;
}

// ---------------------------------------------------------------------------
// head pose -> logical pixel
// ---------------------------------------------------------------------------
static HANDLE        g_headMap = NULL;
static PvrHeadFrame* g_headView = NULL;
static DWORD         g_attachAt = 0;

static void head_attach(void)
{
    HANDLE h = NULL; PvrHeadFrame* v = NULL;
    if (!pvr_head_attach(&h, &v)) return;
    g_headMap = h; g_headView = v;
    logf("[aim] attached to %s view=%p", PVR_HEAD_SHM_NAME, (void*)v);
}

struct AimState
{
    int    have;         // a usable pose was read this tick
    double headYaw, headPitch;
    double refYaw, refPitch;
    double dYaw, dPitch;
    int    px, py;       // logical pixels
};

static int aim_tick(AimState* s, double gain, int haveRef, double refY, double refP, int logIt)
{
    s->have = 0;
    if (!g_headView) return 0;

    PvrHeadFrame f;
    if (!pvr_head_read(g_headView, &f)) return 0;
    if (!f.valid) return 0;

    const double ageMs = ((double)GetTickCount64() / 1000.0 - f.time_s) * 1000.0;
    if (!(ageMs <= PVR_HEAD_STALE_S * 1000.0) || !(ageMs >= -250.0)) return 0;

    PvrUeRotator r;
    if (!pvr_quat_to_ue_rotator(f.q, &r)) return 0;

    s->headYaw = r.yaw; s->headPitch = r.pitch;
    s->refYaw = refY; s->refPitch = refP;

    double dy = r.yaw - refY;
    while (dy >  180.0) dy -= 360.0;
    while (dy < -180.0) dy += 360.0;
    double dp = r.pitch - refP;
    if (dp >   89.0) dp =  89.0;
    if (dp <  -89.0) dp = -89.0;

    s->dYaw = dy; s->dPitch = dp;

    const double D2R = 3.14159265358979323846 / 180.0;
    const double ty = tan(dy * gain * D2R);
    const double tp = tan(dp * gain * D2R);

    double px = 0.5 * kLogicalW * (1.0 + ty / kTanXFull);
    double py = 0.5 * kLogicalH * (1.0 - tp / kTanYFull);
    if (!(px == px) || !(py == py)) return 0;

    // clamp to the frame: a head angle past the screen edge is still that edge
    if (px < 0.0) px = 0.0;
    if (px > kLogicalW - 1.0) px = kLogicalW - 1.0;
    if (py < 0.0) py = 0.0;
    if (py > kLogicalH - 1.0) py = kLogicalH - 1.0;

    s->px = (int)(px + 0.5);
    s->py = (int)(py + 0.5);
    s->have = 1;
    (void)logIt;
    return 1;
}

// ---------------------------------------------------------------------------
// the game window owned by THIS process
// ---------------------------------------------------------------------------
struct WinFind { DWORD pid; HWND best; long long area; };

static BOOL CALLBACK win_cb(HWND h, LPARAM lp)
{
    WinFind* w = (WinFind*)lp;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != w->pid || !IsWindowVisible(h)) return TRUE;
    RECT rc;
    if (!GetClientRect(h, &rc)) return TRUE;
    long long a = (long long)(rc.right - rc.left) * (long long)(rc.bottom - rc.top);
    if ((rc.right - rc.left) >= 2000 && a > w->area) { w->best = h; w->area = a; }
    return TRUE;
}

static HWND own_window(void)
{
    WinFind w; w.pid = GetCurrentProcessId(); w.best = NULL; w.area = 0;
    EnumWindows(win_cb, (LPARAM)&w);
    return w.best;
}


// ---------------------------------------------------------------------------
// 0. MOUSE BLACKOUT
// ---------------------------------------------------------------------------
// The game binds IA_Look to Mouse2D (UINavigation.ini, IMC_MainGame), so EVERY mouse
// movement over its window rotates the camera.  With a headset on, every stray or
// injected mouse event therefore turned into violent view shake and, twice, a crash
// inside the NVIDIA D3D12 driver.  Controller interaction needs keys and sticks only,
// so mouse input is swallowed while the game window is the target.
//
// B:\vr demon\mouse_on brings it back (for any UI screen that must be clicked).
#define F_MOUSE_BLOCK pvr_path("no_mouse")

static volatile LONG g_mouseBlock = 1;   // 1 = swallow, 0 = let it through
static HWND          g_gameHwnd  = NULL;
static HHOOK         g_mouseHook = NULL;

static int mouse_targets_game(void)
{
    if (!g_gameHwnd || !IsWindow(g_gameHwnd)) return 0;
    if (GetForegroundWindow() == g_gameHwnd) return 1;
    POINT pt;
    if (!GetCursorPos(&pt)) return 0;
    RECT rc;
    if (!GetWindowRect(g_gameHwnd, &rc)) return 0;
    return (pt.x >= rc.left && pt.x < rc.right && pt.y >= rc.top && pt.y < rc.bottom);
}

static LRESULT CALLBACK mouse_ll(int code, WPARAM wp, LPARAM lp)
{
    if (code == HC_ACTION && g_mouseBlock && mouse_targets_game())
        return 1;                      // swallowed: the game never sees a mouse event
    return CallNextHookEx(g_mouseHook, code, wp, lp);
}


// A low-level mouse hook only sees CURSOR-level events.  UE 5's EnhancedInput Mouse2D
// reads WM_INPUT raw deltas instead, which never pass through WH_MOUSE_LL -- measured:
// with the hook installed the controller aim still moved over the UI.  So raw mouse input
// is removed for this process (RIDEV_REMOVE) and any WM_INPUT that still arrives is
// swallowed by a subclassed window proc, leaving the game with keys and the pad only.
static WNDPROC g_gameProc   = NULL;
static HWND    g_subclassed = NULL;
static DWORD   g_lastRawKill = 0;

static void kill_raw_mouse(const char* why)
{
    RAWINPUTDEVICE rid;
    rid.usUsagePage = 0x01;   // generic desktop
    rid.usUsage     = 0x02;   // mouse
    rid.dwFlags     = RIDEV_REMOVE;
    rid.hwndTarget  = NULL;
    const BOOL ok = RegisterRawInputDevices(&rid, 1, sizeof(rid));
    logf("[mouse] RIDEV_REMOVE %s (%s, err %lu)",
         ok ? "ok" : "FAILED", why, GetLastError());
}

static LRESULT CALLBACK game_wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (g_mouseBlock)
    {
        if (m == WM_INPUT)
        {
            // only mouse packets; keyboard raw input must keep working
            UINT sz = sizeof(RAWINPUT);
            RAWINPUT ri;
            const UINT got = GetRawInputData((HRAWINPUT)lp, RID_INPUT, &ri, &sz,
                                             sizeof(RAWINPUTHEADER));
            if (got == sz && ri.header.dwType == RIM_TYPEMOUSE)
                return 0;
        }
        if (m == WM_MOUSEMOVE || m == WM_LBUTTONDOWN || m == WM_LBUTTONUP ||
            m == WM_LBUTTONDBLCLK || m == WM_RBUTTONDOWN || m == WM_RBUTTONUP ||
            m == WM_MBUTTONDOWN || m == WM_MBUTTONUP || m == WM_MOUSEWHEEL ||
            m == WM_MOUSEHWHEEL || m == WM_SETCURSOR)
            return 0;
    }
    return g_gameProc ? CallWindowProcW(g_gameProc, h, m, wp, lp) : DefWindowProcW(h, m, wp, lp);
}

static void subclass_game(HWND h)
{
    if (!h || h == g_subclassed) return;
    g_gameProc   = (WNDPROC)SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)game_wndproc);
    g_subclassed = h;
    logf("[mouse] game window %p subclassed (old proc %p)", h, g_gameProc);
}

static DWORD WINAPI mouse_hook_thread(LPVOID)
{
    // WH_MOUSE_LL needs a thread that pumps messages; the aim loop only sleeps.
    g_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, mouse_ll, GetModuleHandleW(NULL), 0);
    if (g_mouseBlock) kill_raw_mouse("hook thread up");
    logf("[mouse] WH_MOUSE_LL %s (%p)", g_mouseHook ? "installed" : "FAILED", g_mouseHook);
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

static void force_foreground(HWND h)
{
    if (!h) return;
    if (GetForegroundWindow() == h) return;

    ShowWindow(h, SW_RESTORE);
    const DWORD fgThread = GetWindowThreadProcessId(GetForegroundWindow(), NULL);
    const DWORD myThread = GetCurrentThreadId();
    int attached = 0;
    if (fgThread && fgThread != myThread)
        attached = AttachThreadInput(myThread, fgThread, TRUE) ? 1 : 0;

    SetForegroundWindow(h);
    BringWindowToTop(h);
    SetFocus(h);

    if (attached) AttachThreadInput(myThread, fgThread, FALSE);
}

// ---------------------------------------------------------------------------
// mouse move & click injection (instant, low latency)
// ---------------------------------------------------------------------------
static void move_logical(HWND h, int px, int py, int cw, int ch)
{
    if (file_present(F_BUTTONS_ONLY) || !h || px < 0 || py < 0 || px >= cw || py >= ch) return;

    POINT pt = { px, py };
    ClientToScreen(h, &pt);

    const int sw = GetSystemMetrics(SM_CXSCREEN);
    const int sh = GetSystemMetrics(SM_CYSCREEN);
    const double fx = (sw > 1) ? 65535.0 / (double)(sw - 1) : 1.0;
    const double fy = (sh > 1) ? 65535.0 / (double)(sh - 1) : 1.0;

    SetCursorPos(pt.x, pt.y);

    INPUT in;
    memset(&in, 0, sizeof(in));
    in.type = INPUT_MOUSE;
    in.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE;
    in.mi.dx = (LONG)(pt.x * fx + 0.5);
    in.mi.dy = (LONG)(pt.y * fy + 0.5);
    SendInput(1, &in, sizeof(INPUT));
}

static int click_logical(const char* why, int px, int py, int* outX, int* outY, const PvrAimState* tap=nullptr)
{
    if (file_present(F_BUTTONS_ONLY)) return 0;
    HWND h = own_window();
    if (!h) { logf("[click] %s: no own 3840-wide window, click ABORTED", why); return 0; }

    RECT rc; GetClientRect(h, &rc);
    const int cw = rc.right - rc.left, ch = rc.bottom - rc.top;
    if (px < 0 || py < 0 || px >= cw || py >= ch)
    {
        logf("[click] %s: (%d,%d) outside client %dx%d, click ABORTED", why, px, py, cw, ch);
        return 0;
    }

    if (GetForegroundWindow() != h) {
        force_foreground(h);
    }

    POINT pt = { px, py };
    ClientToScreen(h, &pt);

    if(tap){
        auto room=spatialControl(g_headView);
        UiLayout ui={};
        auto now=GetTickCount64();
        if(!tap->panelHit || now-tap->t_ms>110 || room->screen || room->status ||
           GetForegroundWindow()!=h || !gameUI(room)->get(ui,now))return 0;
        auto button=ui.hit(tap->normU,tap->normV);
        if(!button || button->id!=tap->touchId)return 0;
        LPARAM pos=MAKELPARAM(px,py);
        SetCursorPos(pt.x,pt.y);
        PostMessageW(h,WM_MOUSEMOVE,0,pos);
        if(!PostMessageW(h,WM_LBUTTONDOWN,MK_LBUTTON,pos))return 0;
        Sleep(32);
        PostMessageW(h,WM_LBUTTONUP,0,pos);
        *outX=px;*outY=py;
        return 1;
    }

    const int sw = GetSystemMetrics(SM_CXSCREEN);
    const int sh = GetSystemMetrics(SM_CYSCREEN);
    const double fx = (sw > 1) ? 65535.0 / (double)(sw - 1) : 1.0;
    const double fy = (sh > 1) ? 65535.0 / (double)(sh - 1) : 1.0;

    // SendInput follows the OS focus, and with a headset on the foreground window is
    // frequently NOT the game (compositor/dashboard/launcher).  Post the same messages
    // straight to the game window as well -- this is the same fix that made WASD work.
    const LPARAM lparam = MAKELPARAM(px, py);
    PostMessageA(h, WM_MOUSEMOVE,   0,          lparam);
    PostMessageA(h, WM_LBUTTONDOWN, MK_LBUTTON, lparam);
    PostMessageA(h, WM_LBUTTONUP,   0,          lparam);

    SetCursorPos(pt.x, pt.y);

    INPUT in[3];
    ZeroMemory(in, sizeof(in));
    in[0].type = INPUT_MOUSE;
    in[0].mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE;
    in[0].mi.dx = (LONG)(pt.x * fx + 0.5);
    in[0].mi.dy = (LONG)(pt.y * fy + 0.5);

    in[1].type = INPUT_MOUSE;
    in[1].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;

    in[2].type = INPUT_MOUSE;
    in[2].mi.dwFlags = MOUSEEVENTF_LEFTUP;

    // Send Move + Down immediately in one packet, hold 8ms for engine message pump, then Up
    SendInput(2, in, sizeof(INPUT));
    Sleep(8);
    SendInput(1, &in[2], sizeof(INPUT));

    *outX = px; *outY = py;
    return 1;
}

// ---------------------------------------------------------------------------
// desktop marker (honest limitation: NOT composited into the game swapchain)
// ---------------------------------------------------------------------------
static HWND g_mark  = NULL;
static HWND g_mark2 = NULL;
static int  g_markOn = 0;

#define MARK_CLASS "PukeVrAimMarker"
#define MARK_SIZE 46

static LRESULT CALLBACK mark_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_PAINT || m == WM_ERASEBKGND)
    {
        if (m == WM_ERASEBKGND) return 1;
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        HBRUSH clear = CreateSolidBrush(RGB(0, 0, 0));
        FillRect(dc, &ps.rcPaint, clear);
        DeleteObject(clear);

        HPEN ring = CreatePen(PS_SOLID, 2, RGB(0, 255, 128));
        HPEN old  = (HPEN)SelectObject(dc, ring);
        HBRUSH inner = CreateSolidBrush(RGB(255, 0, 96));
        HBRUSH oldB  = (HBRUSH)SelectObject(dc, inner);
        Ellipse(dc, 6, 6, MARK_SIZE - 6, MARK_SIZE - 6);
        SelectObject(dc, oldB); DeleteObject(inner);

        // crosshair arms so the exact pixel is readable
        MoveToEx(dc, MARK_SIZE / 2, 0, NULL);
        LineTo(dc, MARK_SIZE / 2, 5);
        MoveToEx(dc, MARK_SIZE / 2, MARK_SIZE - 5, NULL);
        LineTo(dc, MARK_SIZE / 2, MARK_SIZE);
        SelectObject(dc, old); DeleteObject(ring);
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

static void mark_create(void)
{
    if (g_mark) return;
    WNDCLASSA wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.lpfnWndProc = mark_proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = MARK_CLASS;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    RegisterClassA(&wc);

    g_mark = CreateWindowExA(WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT |
                             WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                             MARK_CLASS, "", WS_POPUP,
                             0, 0, MARK_SIZE, MARK_SIZE, NULL, NULL, wc.hInstance, NULL);
    if (g_mark)
    {
        SetLayeredWindowAttributes(g_mark, RGB(0, 0, 0), 0, LWA_COLORKEY);
        SetWindowPos(g_mark, HWND_TOPMOST, 0, 0, MARK_SIZE, MARK_SIZE,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);
        logf("[mark] created %p (%dx%d, layered colorkey, click-through)", (void*)g_mark,
             MARK_SIZE, MARK_SIZE);
    }
}
// marker k (0 = the plain copy, 1 = the hud_dup second copy).  Created on demand.
static HWND mark_hwnd(int k)
{
    if (k == 0) return g_mark;
    if (g_mark2) return g_mark2;

    static const char* const kCls2 = MARK_CLASS "2";
    WNDCLASSA wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.lpfnWndProc = mark_proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = kCls2;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    RegisterClassA(&wc);

    g_mark2 = CreateWindowExA(WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT |
                              WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                              kCls2, "", WS_POPUP, 0, 0, MARK_SIZE, MARK_SIZE,
                              NULL, NULL, wc.hInstance, NULL);
    if (g_mark2)
        SetLayeredWindowAttributes(g_mark2, RGB(0, 0, 0), 0, LWA_COLORKEY);
    return g_mark2;
}

static void mark_place(HWND game, int lx, int ly, int hudDup, int* shownN)
{
    int n = 0;
    if (!g_mark || !game) return;

    RECT rc; GetClientRect(game, &rc);
    const int half = (rc.right - rc.left) / 2;           // 1920 in an SBS frame

    // hud_dup squeezes the whole logical UI into each half, so logical x lands on
    // x/2 in the left copy and x/2 + half in the right copy.  (Not x and x + half:
    // that was a 2x error, caught by comparing the marker rect against the aim log.)
    for (int k = 0; k < (hudDup ? 2 : 1); ++k)
    {
        HWND w = mark_hwnd(k);
        if (!w) continue;
        POINT pt = { hudDup ? (lx / 2 + k * half) : lx, ly };
        ClientToScreen(game, &pt);
        const int x = pt.x;
        const int y = pt.y;
        SetWindowPos(w, HWND_TOPMOST, x - MARK_SIZE / 2, y - MARK_SIZE / 2,
                     MARK_SIZE, MARK_SIZE, SWP_NOACTIVATE);
        InvalidateRect(w, NULL, TRUE);
        ShowWindow(w, SW_SHOWNOACTIVATE);
        ++n;
    }
    *shownN = n;
}

static void mark_show(int on)
{
    if (on && !g_mark) mark_create();
    if (g_mark)  ShowWindow(g_mark,  on ? SW_SHOWNOACTIVATE : SW_HIDE);
    if (g_mark2) ShowWindow(g_mark2, on ? SW_SHOWNOACTIVATE : SW_HIDE);
    g_markOn = on;
}

// ---------------------------------------------------------------------------
// worker
// ---------------------------------------------------------------------------
// Current head yaw in UE degrees, straight from the shared head frame.  Deliberately
// independent of the gaze mapping: movement must follow the head even in buttons-only
// mode, where the mapping never runs.
static int head_yaw_now(double* outYaw)
{
    if (!g_headView) return 0;
    PvrHeadFrame f;
    if (!pvr_head_read(g_headView, &f) || !f.valid) return 0;
    const double ageMs = ((double)GetTickCount64() / 1000.0 - f.time_s) * 1000.0;
    if (!(ageMs <= PVR_HEAD_STALE_S * 1000.0) || !(ageMs >= -250.0)) return 0;
    PvrUeRotator r;
    if (!pvr_quat_to_ue_rotator(f.q, &r)) return 0;
    *outYaw = r.yaw;
    return 1;
}

static DWORD WINAPI aim_thread(LPVOID)
{
    // UE sets DPI awareness per thread; a thread created by our DllMain does not
    // inherit it, so Windows virtURLises (here: x2/3 at 144 dpi) every window
    // coordinate we pass to SetWindowPos.  Make this thread per-monitor-v2 aware so
    // marker/window coordinates are physical pixels, like ClientToScreen already is
    // for the game's own DPI-aware window.
    {
        typedef BOOL (WINAPI *PFN_SetThreadDpiAwarenessContext)(void*);
        HMODULE u = GetModuleHandleA("user32.dll");
        if (u)
        {
            PFN_SetThreadDpiAwarenessContext p =
                (PFN_SetThreadDpiAwarenessContext)(void*)GetProcAddress(
                    u, "SetThreadDpiAwarenessContext");
            if (p) p((void*)(LONG_PTR)-4);        // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
        }
    }
    log_init();
    logf("=== pukevr_aim (gaze cursor + click injection) ===");
    logf("pid=%lu", GetCurrentProcessId());
    logf("logical frame %.0fx%.0f  tanX_full=%.4f (half-FOV %.4f deg)  tanY_full=%.4f (%.4f deg)",
         kLogicalW, kLogicalH, kTanXFull, atan(kTanXFull) * 180.0 / 3.14159265358979323846,
         kTanYFull, atan(kTanYFull) * 180.0 / 3.14159265358979323846);
    logf("mapping: px = W/2*(1+tan(dyaw)/tanX_full)   py = H/2*(1-tan(dpitch)/tanY_full)");
    {   HWND h0 = own_window();
        logf("dpi: GetDpiForWindow(own window)=%u (thread forced per-monitor-v2)",
             h0 ? (unsigned)GetDpiForWindow(h0) : 0u);
    }
    logf("switches: %s %s %s %s %s %s", F_AIM_ON, F_AIM_REF, F_AIM_GAIN, F_CLICK, F_CLICK_PX, F_CURSOR);

    // ---- reference pose
    int    haveRef = 0;
    double refY = 0.0, refP = 0.0;
    unsigned long long refStamp = 0;
    // Seed the click stamps with whatever is already on disk.  A click flag left
    // over from an earlier run must NOT fire just because the DLL was injected:
    // that happened once during this session (log shows a click@px at init).  The
    // file must be (re)written after injection to fire.
    unsigned long long clickStamp   = file_stamp(F_CLICK);
    unsigned long long clickPxStamp = file_stamp(F_CLICK_PX);
    uint32_t           lastShmClick = 0;
    if (clickStamp || clickPxStamp)
        logf("[click] stale flags present at init - stamped and ignored "
             "(rewrite the file to fire)");
    int    aimOn = 0, cursorOn = 0, hudDup = 0;
    int    g_gameplay = 0;   // 1 once the presenter reports the gameplay shape
                             //   (no ray, no aim point there)
    int    g_buttonsOnly = file_present(F_BUTTONS_ONLY) ? 1 : 0;
    int    g_uiPointer = 0;  // 1 while the game SHOWS the OS cursor: UI screens.
                             //   Measured discriminator: CURSOR_SHOWING is set on
                             //   dialogue/choice screens and clear in the 3D world.
    int    lastPx = -1, lastPy = -1;
    DWORD  lastLog = 0, lastFlagPoll = 0;
    long   fires = 0;

    int    prevMovePx = -1, prevMovePy = -1;

    // One hook, one pump thread: the mouse blackout above.
    { HANDLE ht = CreateThread(NULL, 0, mouse_hook_thread, NULL, 0, NULL);
      if (ht) CloseHandle(ht); }

    for (;;)
    {
        Sleep(2);
        const DWORD now = GetTickCount();

        if (!g_headView && (DWORD)(now - g_attachAt) >= 1000u) { g_attachAt = now; head_attach(); }

        // ---- flags, 4 times a second
        if ((DWORD)(now - lastFlagPoll) >= 250u)
        {
            lastFlagPoll = now;
            {
                static int prevUiPointer = 0;
                CURSORINFO ci;
                ci.cbSize = sizeof(ci);
                g_uiPointer = (GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING)) ? 1 : 0;
                if (g_uiPointer && !prevUiPointer) {
                    haveRef = 0;   /* new UI screen: take the current head pose as "straight ahead" */
                    lastPx = lastPy = -1;
                }
                prevUiPointer = g_uiPointer;
            }
            g_buttonsOnly = file_present(F_BUTTONS_ONLY) ? 1 : 0;
            // Mouse blackout: see the block at the top of this file.  Blocking is the
            // default because a single mouse event rotates the camera (IA_Look <- Mouse2D).
            // Opt-in only: blocking the mouse also removes it from the game's own
            // menus, which made the session worse.  The laser shake is fixed by not
            // injecting a cursor at all (buttons_only), not by killing the mouse.
            g_mouseBlock = file_present(F_MOUSE_BLOCK) ? 1 : 0;
            { static DWORD lastWin = 0;
              if ((DWORD)(now - lastWin) >= 1000u) { lastWin = now; g_gameHwnd = own_window(); } }
            if (g_mouseBlock) { /* opt-in hard block; injection is off via buttons_only */ }
            if (g_mouseBlock) {
                subclass_game(g_gameHwnd);
                if ((DWORD)(now - g_lastRawKill) >= 2000u) {
                    g_lastRawKill = now;
                    kill_raw_mouse("periodic");
                }
            }
            aimOn    = file_present(F_AIM_ON) ? 1 : 0;
            cursorOn = file_present(F_CURSOR) ? 1 : 0;
            hudDup   = file_present(F_HUD_DUP) ? 1 : 0;

            /* the desktop reticle is gone for good: it also leaked into the WGC capture
               and appeared as a ring inside VR.  cursorOn is forced to 0 below. */
            cursorOn = 0;

            // explicit reference wins; otherwise the first pose after aim_on becomes it
            unsigned long long st = file_stamp(F_AIM_REF);
            if (st && st != refStamp)
            {
                char b[96]; double a = 0.0, c = 0.0;
                if (file_text(F_AIM_REF, b, sizeof(b)) && sscanf(b, "%lf %lf", &a, &c) == 2)
                {
                    refY = a; refP = c; haveRef = 1; refStamp = st;
                    logf("[aim] reference from %s = yaw %+.3f pitch %+.3f", F_AIM_REF, refY, refP);
                }
            }
        }

        static uint32_t shape = 0, moved = 0;
        pvr_mode_read(g_headView, &shape);
        pvr_world_read(g_headView, &moved, nullptr);
        g_gameplay = shape || moved;
        // The world inspection ray owns the pointer while RayInspect is active.
        // Keep the legacy gaze/click path out of the same frame even if a mode
        // transition briefly reports a tall, non-gameplay shape.
        const bool inspecting = g_headView &&
            spatialControl(g_headView)->supported == RayInspect;
        const bool pointerEnabled = !g_buttonsOnly && !g_gameplay && !hudDup && !inspecting;
        PvrPumpKeys();
        const double gain = file_double(F_AIM_GAIN, 1.0);

        AimState st;
        const int got = (pointerEnabled && (aimOn || g_uiPointer))
                            ? aim_tick(&st, gain, haveRef, refY, refP, 0) : 0;
        if (got)
        {
            if (!haveRef) { refY = st.headYaw; refP = st.headPitch;
                            haveRef = 1; logf("[aim] reference captured from first pose yaw %+.3f pitch %+.3f", refY, refP); }
            lastPx = st.px; lastPy = st.py;
            /* reticle disabled: it duplicated the game's own hover highlight */
        }

        // ---- check in-VR panel aim & manual click from shared memory ----
        if (g_headView)
        {
            PvrAimState aim;
            if (pointerEnabled && pvr_aim_read(pvr_aim_at(g_headView), &aim) && aim.valid)
            {
                if (!aim.panelHit && !g_buttonsOnly && g_uiPointer && got)
                {
                    /* UI screen: point with the head, absolutely.  The presenter may still
                       report a panel hit from its menu shape, but that quad is not on
                       screen here, so its coordinates must not drive the cursor. */
                    lastPx = st.px;
                    lastPy = st.py;
                    if (lastPx != prevMovePx || lastPy != prevMovePy) {
                        prevMovePx = lastPx;
                        prevMovePy = lastPy;
                        move_logical(own_window(), lastPx, lastPy,
                                     static_cast<int>(kLogicalW), static_cast<int>(kLogicalH));
                    }
                }
                else if (aim.panelHit && aim.pixelX >= 0 && aim.pixelY >= 0)
                {
                    // Map 1920x1080 panel coordinates to 3840x2160 logical game coordinates
                    lastPx = (int)(aim.normU * (float)kLogicalW + 0.5f);
                    lastPy = (int)(aim.normV * (float)kLogicalH + 0.5f);
                    if (lastPx < 0) lastPx = 0;
                    if (lastPx >= (int)kLogicalW) lastPx = (int)kLogicalW - 1;
                    if (lastPy < 0) lastPy = 0;
                    if (lastPy >= (int)kLogicalH) lastPy = (int)kLogicalH - 1;

                    // Immediately sync mouse position to game window so buttons trigger Hover instantly
                    if (lastPx != prevMovePx || lastPy != prevMovePy) {
                        prevMovePx = lastPx;
                        prevMovePy = lastPy;
                        move_logical(own_window(), lastPx, lastPy, static_cast<int>(kLogicalW), static_cast<int>(kLogicalH));
                    }

                    /* reticle disabled: see the note above the gaze branch */
                }
                else if (!aim.panelHit)
                {
                    // Gameplay shape.  Pointer/ray belongs to UI screens only, and the
                    // game tells us which one it is: it shows the OS cursor on dialogue
                    // and choice screens and hides it in the 3D world.  So the world stays
                    // free of ray and aim point, while choices remain clickable.
                    {
                        // MEASURED: this game is point-and-click.  W moved the camera 0.0 uu
                        // over nine probes, while one click on a door turned the view and
                        // produced its subtitle.  It also HIDES the OS cursor in the 3D
                        // scenes and draws its own, so gating on CURSOR_SHOWING disabled the
                        // pointer exactly where it is needed.  The left stick moves the
                        // game's cursor everywhere now; there is still no head aiming.
                        static DWORD lastCursorMs = 0;
                        const DWORD now2 = GetTickCount();
                        if (lastPx < 0 || lastPy < 0) {
                            POINT cp0;
                            if (GetCursorPos(&cp0) && ScreenToClient(own_window(), &cp0)) {
                                lastPx = cp0.x;
                                lastPy = cp0.y;
                            } else {
                                lastPx = static_cast<int>(kLogicalW * 0.5f);
                                lastPy = static_cast<int>(kLogicalH * 0.5f);
                            }
                        }
                        const float dtC = (lastCursorMs == 0)
                                            ? 0.0f
                                            : static_cast<float>((now2 - lastCursorMs) / 1000.0);
                        lastCursorMs = now2;
                        if (dtC > 0.0f && dtC < 0.25f) {
                            const float speed = 1500.0f;   // logical px per second at full stick
                            const float dzx = 0.18f;
                            float ax = (aim.stickLX > dzx || aim.stickLX < -dzx) ? aim.stickLX : 0.0f;
                            float ay = (aim.stickLY > dzx || aim.stickLY < -dzx) ? aim.stickLY : 0.0f;
                            if (ax != 0.0f || ay != 0.0f) {
                                lastPx += static_cast<int>(ax * speed * dtC);
                                lastPy -= static_cast<int>(ay * speed * dtC);
                                if (lastPx < 0) lastPx = 0;
                                if (lastPy < 0) lastPy = 0;
                                if (lastPx > static_cast<int>(kLogicalW) - 1) lastPx = static_cast<int>(kLogicalW) - 1;
                                if (lastPy > static_cast<int>(kLogicalH) - 1) lastPy = static_cast<int>(kLogicalH) - 1;
                                move_logical(own_window(), lastPx, lastPy,
                                             static_cast<int>(kLogicalW), static_cast<int>(kLogicalH));
                            }
                        }
                    }
                }

                // Manual click trigger from presenter (Controller trigger or button A)
                if (aim.clickPending != 0 && aim.clickPending != lastShmClick)
                {
                    lastShmClick = aim.clickPending;
                    int ox = 0, oy = 0;

                    // Click exactly where the highlight is: in gameplay the pointer is the
                    // real desktop cursor, and the game hit-tests against it.  Trusting a
                    // computed pixel instead is what made "select works, confirm does not"
                    // possible whenever the two disagreed.
                    int cx = lastPx, cy = lastPy;
                    if (!aim.panelHit)
                    {
                        HWND gh2 = own_window();
                        POINT cp;
                        if (gh2 && GetCursorPos(&cp) && ScreenToClient(gh2, &cp))
                        {
                            cx = cp.x;
                            cy = cp.y;
                        }
                    }

                    if (click_logical(aim.panelHit ? "click@panel" : "click@gameplay",
                                      cx, cy, &ox, &oy,aim.touchId?&aim:nullptr))
                    {
                        fires++;
                        logf("[click] Controller click injected instantly at logical (%d, %d)%s",
                             cx, cy, aim.panelHit ? "" : " [cursor position]");
                    }
                }

                // ---- Left stick -> WASD, rotated into the head's frame ----
                // The engine's WASD is relative to its own view yaw, and head tracking
                // only moves the camera, so pushing "forward" walked along the game's old
                // facing.  Rotate the stick vector by (controlYaw - headYaw) first.
                static bool s_keyW = false, s_keyS = false, s_keyA = false, s_keyD = false;
                const float deadzone = 0.25f;
                float mvF = aim.stickLY;      // +1 = the way the player leans the stick forward
                float mvR = aim.stickLX;      // +1 = right
                {
                    double hy = 0.0;
                    float cy = 0.0;
                    uint32_t movedTmp = 0;
                    float camTmp[3] = { 0.0f, 0.0f, 0.0f };
                    if (head_yaw_now(&hy) && pvr_world_read(g_headView, &movedTmp, camTmp, &cy)) {
                        double diff = (double)cy - hy;          // head frame -> game frame
                        while (diff > 180.0) diff -= 360.0;
                        while (diff < -180.0) diff += 360.0;
                        const double th = diff * 3.14159265358979323846 / 180.0;
                        const double ct = cos(th), stn = sin(th);
                        const float f2 = (float)(mvF * ct - mvR * stn);
                        const float r2 = (float)(mvF * stn + mvR * ct);
                        mvF = f2; mvR = r2;
                        static double s_lastLog = 0.0;
                        const double nowS2 = (double)GetTickCount64() / 1000.0;
                        if (nowS2 - s_lastLog > 2.0 && (mvF != 0.0f || mvR != 0.0f)) {
                            s_lastLog = nowS2;
                            logf("[move] head yaw %+.1f  control yaw %+.1f  correction %+.1f deg",
                                 hy, (double)cy, diff);
                        }
                    }
                }
                // 0.42 accepts the diagonals (each axis is 1/sqrt(2) = 0.707 of full
                // stick) while still rejecting a small push.
                const float dz8 = 0.42f;
                const bool wantW = (mvF > dz8);
                const bool wantS = (mvF < -dz8);
                const bool wantA = (mvR < -dz8);
                const bool wantD = (mvR > dz8);

                HWND gh = own_window();
                if (gh)
                {
                    if (wantW || wantS || wantA || wantD) {
                        if (GetForegroundWindow() != gh) force_foreground(gh);
                    }
                    auto send_vk = [&](WORD vk, bool want, bool& cur) {
                        if (want != cur) {
                            cur = want;
                            const UINT sc = MapVirtualKeyA(vk, MAPVK_VK_TO_VSC);
                            LPARAM lp = 1 | ((LPARAM)sc << 16);
                            if (!want) lp |= (1 << 30) | (1 << 31);
                            PostMessageA(gh, want ? WM_KEYDOWN : WM_KEYUP, vk, lp);
                            keybd_event((BYTE)vk, (BYTE)sc, want ? 0 : KEYEVENTF_KEYUP, 0);
                        }
                    };
                    // Movement is the keyboard path: this game's pad layout has no strafe
                    // axis (walk on X, turn on Y), while W/A/S/D walks AND strafes.  The
                    // vector above has already been rotated into the engine's frame, so
                    // eight directions are enough and each diagonal is two keys.
                    send_vk('W', wantW, s_keyW);
                    send_vk('S', wantS, s_keyS);
                    send_vk('A', wantA, s_keyA);
                    send_vk('D', wantD, s_keyD);
                }
            }
        }

            // ---- button navigation (X/Y or the Steam Frame left dpad) ----
            // The user asked for selection by buttons too, not only by the ray.  Each
            // pulse both presses the matching arrow key and nudges our pointer, so it
            // works whether the scene answers to the keyboard or to the cursor.
            {
                static uint32_t s_navSeen = 0;
                uint32_t ndir = 0, ncount = 0;
                if (pvr_nav_read(g_headView, &ndir, &ncount) &&
                    ncount != s_navSeen)
                {
                    s_navSeen = ncount;
                    HWND gn = own_window();
                    if (gn)
                    {
                        const WORD vk = (ndir == 1) ? VK_UP : (ndir == 2) ? VK_DOWN
                                      : (ndir == 3) ? VK_LEFT : VK_RIGHT;
                        PvrQueueKey(vk, gn);

                        if (pointerEnabled && lastPx < 0) {
                            // no gaze pixel yet: start the nudge from wherever the cursor is
                            POINT cp0;
                            if (GetCursorPos(&cp0) && ScreenToClient(gn, &cp0)) {
                                lastPx = cp0.x;
                                lastPy = cp0.y;
                            }
                        }
                        if (pointerEnabled && lastPx >= 0) {
                            if (ndir == 1) lastPy -= (int)PVR_NAV_STEP_PX;
                            else if (ndir == 2) lastPy += (int)PVR_NAV_STEP_PX;
                            else if (ndir == 3) lastPx -= (int)PVR_NAV_STEP_PX;
                            else lastPx += (int)PVR_NAV_STEP_PX;
                            if (lastPx < 0) lastPx = 0;
                            if (lastPy < 0) lastPy = 0;
                            if (lastPx > (int)kLogicalW - 1) lastPx = (int)kLogicalW - 1;
                            if (lastPy > (int)kLogicalH - 1) lastPy = (int)kLogicalH - 1;
                            move_logical(gn, lastPx, lastPy,
                                         static_cast<int>(kLogicalW), static_cast<int>(kLogicalH));
                        }
                        logf("[nav] pulse #%u dir=%u -> arrow key + pointer (%d,%d)",
                             ncount, ndir, lastPx, lastPy);
                    }
                }
            }

        // ---- click: aim pixel
        unsigned long long cs = file_stamp(F_CLICK);
        if (cs && cs != clickStamp)
        {
            clickStamp = cs;
            int x = 0, y = 0;
            if (!pointerEnabled) continue;
            if (got)      click_logical("click@aim", st.px, st.py, &x, &y);
            else if (lastPx >= 0) click_logical("click@aim(last)", lastPx, lastPy, &x, &y);
            else          logf("[click] click flag present but no aim pixel (aim_on=%d, mapping=%p)", aimOn, (void*)g_headView);
            fires++;
        }

        // ---- click: explicit logical pixels
        unsigned long long ps = file_stamp(F_CLICK_PX);
        if (ps && ps != clickPxStamp)
        {
            clickPxStamp = ps;
            if (!pointerEnabled) continue;
            char b[96];
            int x = 0, y = 0;
            if (file_text(F_CLICK_PX, b, sizeof(b)) && sscanf(b, "%d %d", &x, &y) == 2)
            {
                int ox = 0, oy = 0;
                if (click_logical("click@px", x, y, &ox, &oy)) fires++;
            }
            else
            {
                logf("[click] %s present but unparsable: '%s'", F_CLICK_PX, b);
            }
        }

        // ---- 1/s report
        if ((DWORD)(now - lastLog) >= 1000u)
        {
            lastLog = now;
            HWND h = own_window();
            RECT rc = { 0, 0, 0, 0 };
            if (h) GetClientRect(h, &rc);
            if (got)
                logf("[aim] head yaw=%+.2f pitch=%+.2f  ref yaw=%+.2f pitch=%+.2f  d=(%+.2f,%+.2f) "
                     "gain=%.2f -> logical (%d,%d)  win=%p %ldx%ld  hud_dup=%d cursor=%d clicks=%ld",
                     st.headYaw, st.headPitch, refY, refP, st.dYaw, st.dPitch, gain,
                     st.px, st.py, (void*)h, (long)(rc.right - rc.left), (long)(rc.bottom - rc.top),
                     hudDup, g_markOn, fires);
            else
                logf("[aim] no pose (aim_on=%d mapping=%p)  last=(%d,%d)  win=%p %ldx%ld  hud_dup=%d "
                     "cursor=%d clicks=%ld",
                     aimOn, (void*)g_headView, lastPx, lastPy, (void*)h,
                     (long)(rc.right - rc.left), (long)(rc.bottom - rc.top), hudDup, g_markOn, fires);
            logf("[ui] pointer=%d (game shows OS cursor) gameplay_shape=%d", g_uiPointer, g_gameplay);
        }
    }
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(hModule);
        HANDLE t = CreateThread(NULL, 0, aim_thread, NULL, 0, NULL);
        if (t) CloseHandle(t);
    }
    return TRUE;
}
