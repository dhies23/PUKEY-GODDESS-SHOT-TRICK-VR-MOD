// wgctest.cpp -- exercises the wgc:: module and writes a 32-bit BMP.
//
// usage: wgctest.exe (--hwnd <hex|dec> | --title <substring>)
//                    [--out <path.bmp>] [--wait <ms>] [--loops <n>]
//
// Prints window rect, client rect, captured size, format, whether a GPU
// conversion happened, frame count in the wait window and the frame intervals.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <d3d11.h>
#include <mmsystem.h>   // timeBeginPeriod (WIN32_LEAN_AND_MEAN hides it)

#include "wgc_capture.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>

#pragma comment(lib, "winmm.lib")

namespace {

struct Options
{
    HWND        hwnd    = nullptr;
    bool        haveHwnd = false;
    const wchar_t* title = nullptr;
    const char* out     = "wgc_frame.bmp";
    int         waitMs  = 3000;
    int         jiggleMs = 0;    // nudge the window to force composition updates
    bool        bottom   = false; // send to HWND_BOTTOM: guaranteed occlusion
    bool        selfAnimate = false; // create our own repainting window as the target
    bool        cover       = false; // put an opaque topmost window over the target
    bool        twice       = false; // call Start() a second time to prove idempotency
    bool        tight       = false; // no Sleep between polls (finer interval measurement)
    bool        forceConv   = false; // exercise the GPU conversion path via passthrough
    int         animW       = 800;
    int         animH       = 600;
};

// ---------------------------------------------------------------------------
// Occlusion probe (is the window covered by something else?)
// ---------------------------------------------------------------------------

struct Occlusion { int covered; int samples; };

Occlusion ProbeOcclusion(HWND hwnd)
{
    Occlusion o; o.covered = 0; o.samples = 0;
    RECT rc = { 0, 0, 0, 0 };
    if (!GetClientRect(hwnd, &rc)) return o;

    POINT pts[3];
    pts[0].x = (rc.left + rc.right) / 2;   pts[0].y = (rc.top + rc.bottom) / 2;
    pts[1].x = (rc.left + rc.right) / 4;   pts[1].y = (rc.top + rc.bottom) / 4;
    pts[2].x = (rc.left + rc.right) * 3 / 4; pts[2].y = (rc.top + rc.bottom) * 3 / 4;

    for (int i = 0; i < 3; ++i) {
        ClientToScreen(hwnd, &pts[i]);
        HWND h = WindowFromPoint(pts[i]);
        HWND root = h ? GetAncestor(h, GA_ROOT) : nullptr;
        if (root != hwnd) o.covered++;
        o.samples++;
    }
    return o;
}

// ---------------------------------------------------------------------------
// DPI
// ---------------------------------------------------------------------------

void EnableDpiAwareness()
{
    typedef BOOL (WINAPI *PFN_SetProcessDpiAwarenessContext)(DPI_AWARENESS_CONTEXT);
    HMODULE user32 = GetModuleHandleA("user32.dll");
    if (user32) {
        PFN_SetProcessDpiAwarenessContext p =
            reinterpret_cast<PFN_SetProcessDpiAwarenessContext>(
                GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
        if (p) {
            if (p(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) return;
            if (p(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE)) return;
        }
    }
    SetProcessDPIAware();
}

// ---------------------------------------------------------------------------
// Window lookup
// ---------------------------------------------------------------------------

bool ContainsNoCase(const wchar_t* hay, const wchar_t* needle)
{
    if (!hay || !needle || !*needle) return false;
    size_t hl = wcslen(hay), nl = wcslen(needle);
    if (nl > hl) return false;
    for (size_t i = 0; i + nl <= hl; ++i) {
        size_t j = 0;
        for (; j < nl; ++j) {
            wchar_t a = hay[i + j], b = needle[j];
            if (a >= L'A' && a <= L'Z') a = static_cast<wchar_t>(a - L'A' + L'a');
            if (b >= L'A' && b <= L'Z') b = static_cast<wchar_t>(b - L'A' + L'a');
            if (a != b) break;
        }
        if (j == nl) return true;
    }
    return false;
}

struct FindCtx
{
    const wchar_t* needle = nullptr;
    HWND           found  = nullptr;
    int            listed = 0;
};

BOOL CALLBACK EnumProc(HWND hwnd, LPARAM lp)
{
    FindCtx* ctx = reinterpret_cast<FindCtx*>(lp);
    if (!IsWindowVisible(hwnd)) return TRUE;

    wchar_t title[512] = { 0 };
    GetWindowTextW(hwnd, title, 512);
    if (!title[0]) return TRUE;

    RECT rc;
    if (!GetClientRect(hwnd, &rc)) return TRUE;
    if (rc.right - rc.left <= 0 || rc.bottom - rc.top <= 0) return TRUE;

    if (ContainsNoCase(title, ctx->needle)) {
        if (!ctx->found) ctx->found = hwnd;
        if (ctx->listed < 20) {
            printf("  candidate: hwnd=0x%08lX client=%ldx%ld \"%ls\"\n",
                   static_cast<unsigned long>(reinterpret_cast<ULONG_PTR>(hwnd)),
                   static_cast<long>(rc.right - rc.left),
                   static_cast<long>(rc.bottom - rc.top), title);
            ctx->listed++;
        }
    }
    return TRUE;
}

HWND FindByTitle(const wchar_t* needle, bool* ambiguous)
{
    FindCtx ctx;
    ctx.needle = needle;
    EnumWindows(EnumProc, reinterpret_cast<LPARAM>(&ctx));
    *ambiguous = (ctx.listed > 1);
    return ctx.found;
}

// ---------------------------------------------------------------------------
// BMP
// ---------------------------------------------------------------------------

const char* FormatName(DXGI_FORMAT f)
{
    switch (f) {
    case DXGI_FORMAT_B8G8R8A8_UNORM:      return "B8G8R8A8_UNORM";
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: return "B8G8R8A8_UNORM_SRGB";
    case DXGI_FORMAT_R8G8B8A8_UNORM:      return "R8G8B8A8_UNORM";
    case DXGI_FORMAT_R16G16B16A16_FLOAT:  return "R16G16B16A16_FLOAT";
    case DXGI_FORMAT_R10G10B10A2_UNORM:   return "R10G10B10A2_UNORM";
    case DXGI_FORMAT_UNKNOWN:             return "UNKNOWN";
    default:                              return "other";
    }
}

bool WriteBmp32(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11Texture2D* tex,
                const char* path, int* outW, int* outH)
{
    D3D11_TEXTURE2D_DESC desc = {};
    tex->GetDesc(&desc);

    D3D11_TEXTURE2D_DESC sd = desc;
    sd.Usage          = D3D11_USAGE_STAGING;
    sd.BindFlags      = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    sd.MiscFlags      = 0;

    ID3D11Texture2D* staging = nullptr;
    HRESULT hr = dev->CreateTexture2D(&sd, nullptr, &staging);
    if (FAILED(hr)) {
        fprintf(stderr, "CreateTexture2D(staging) failed hr=0x%08lX\n",
                static_cast<unsigned long>(hr));
        return false;
    }

    ctx->CopyResource(staging, tex);

    D3D11_MAPPED_SUBRESOURCE mapped = {};
    hr = ctx->Map(staging, 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(hr)) {
        fprintf(stderr, "Map(staging) failed hr=0x%08lX\n", static_cast<unsigned long>(hr));
        staging->Release();
        return false;
    }

    const int w = static_cast<int>(desc.Width);
    const int h = static_cast<int>(desc.Height);
    const unsigned long long rowBytes = static_cast<unsigned long long>(w) * 4ull;
    const unsigned long long imageBytes = rowBytes * static_cast<unsigned long long>(h);

    BITMAPFILEHEADER fh = {};
    fh.bfType    = 0x4D42; // 'BM'
    fh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    fh.bfSize    = fh.bfOffBits + static_cast<DWORD>(imageBytes);

    BITMAPINFOHEADER ih = {};
    ih.biSize        = sizeof(BITMAPINFOHEADER);
    ih.biWidth       = w;
    ih.biHeight      = -h;            // negative => top-down
    ih.biPlanes      = 1;
    ih.biBitCount    = 32;
    ih.biCompression = BI_RGB;
    ih.biSizeImage   = static_cast<DWORD>(imageBytes);

    FILE* f = fopen(path, "wb");
    if (!f) {
        fprintf(stderr, "cannot open output file '%s'\n", path);
        ctx->Unmap(staging, 0);
        staging->Release();
        return false;
    }

    bool ok = fwrite(&fh, sizeof(fh), 1, f) == 1
           && fwrite(&ih, sizeof(ih), 1, f) == 1;

    if (ok) {
        const unsigned char* base = static_cast<const unsigned char*>(mapped.pData);
        for (int y = 0; y < h && ok; ++y) {
            const unsigned char* row = base + static_cast<size_t>(y) * mapped.RowPitch;
            if (fwrite(row, 1, static_cast<size_t>(rowBytes), f) != static_cast<size_t>(rowBytes)) {
                ok = false;
            }
        }
    }
    fclose(f);

    ctx->Unmap(staging, 0);
    staging->Release();

    if (!ok) {
        fprintf(stderr, "write to '%s' failed\n", path);
        return false;
    }
    *outW = w;
    *outH = h;
    return true;
}

// ---------------------------------------------------------------------------
// Self-contained animating target: a GDI window in this process that repaints
// every loop iteration.  Gives a reproducible frame-interval measurement that
// does not depend on whatever else happens to be on the desktop.
// ---------------------------------------------------------------------------

struct AnimState { int frame = 0; };
AnimState g_anim;

LRESULT CALLBACK AnimWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc = { 0, 0, 0, 0 };
        GetClientRect(hwnd, &rc);

        const int t = g_anim.frame;
        HBRUSH bg = CreateSolidBrush(RGB((t * 7) & 0xFF, (t * 13) & 0xFF, (t * 23) & 0xFF));
        FillRect(dc, &rc, bg);
        DeleteObject(bg);

        const int span = (rc.right - 120) > 1 ? (rc.right - 120) : 1;
        RECT bar = { (t * 9) % span, 40, ((t * 9) % span) + 120, rc.bottom - 40 };
        HBRUSH bb = CreateSolidBrush(RGB(255 - ((t * 3) & 0xFF), (t * 29) & 0xFF, 200));
        FillRect(dc, &bar, bb);
        DeleteObject(bb);

        char buf[64];
        sprintf_s(buf, "frame %d", t);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(0, 0, 0));
        TextOutA(dc, 12, 12, buf, static_cast<int>(strlen(buf)));
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    default:
        break;
    }
    return DefWindowProc(hwnd, msg, wp, lp);
}

HWND CreateAnimWindow(int w, int h)
{
    WNDCLASSEXA wc = {};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = AnimWndProc;
    wc.hInstance     = GetModuleHandleA(nullptr);
    wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = "wgctest_anim";
    RegisterClassExA(&wc);

    HWND hw = CreateWindowExA(0, "wgctest_anim", "wgctest self-animated target",
                              WS_OVERLAPPEDWINDOW, 60, 60, w, h,
                              nullptr, nullptr, GetModuleHandleA(nullptr), nullptr);
    if (hw) ShowWindow(hw, SW_SHOWNOACTIVATE);
    return hw;
}

// ---------------------------------------------------------------------------
// argv helpers
// ---------------------------------------------------------------------------

bool ParseHwnd(const char* s, HWND* out)
{
    char* end = nullptr;
    unsigned long long v = strtoull(s, &end, 0); // 0 => auto base (0x.. or decimal)
    if (end == s || (end && *end != '\0')) return false;
    *out = reinterpret_cast<HWND>(static_cast<ULONG_PTR>(v));
    return true;
}

void Usage()
{
    printf("usage: wgctest.exe (--hwnd <hex|dec> | --title <substring>) [--out <path.bmp>] [--wait <ms>]\n");
}

double NowMs()
{
    static LARGE_INTEGER freq = { 0, 0 };
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return 1000.0 * static_cast<double>(t.QuadPart) / static_cast<double>(freq.QuadPart);
}

} // namespace

int main(int argc, char** argv)
{
    Options opt;

    for (int i = 1; i < argc; ++i) {
        const char* a = argv[i];
        auto next = [&](const char* name) -> const char* {
            if (i + 1 >= argc) {
                fprintf(stderr, "missing value for %s\n", name);
                return nullptr;
            }
            return argv[++i];
        };

        if (!strcmp(a, "--hwnd")) {
            const char* v = next(a);
            if (!v) { Usage(); return 1; }
            if (!ParseHwnd(v, &opt.hwnd)) {
                fprintf(stderr, "bad --hwnd value '%s'\n", v);
                return 1;
            }
            opt.haveHwnd = true;
        } else if (!strcmp(a, "--title")) {
            opt.title = nullptr;
            const char* v = next(a);
            if (!v) { Usage(); return 1; }
            // widen (UTF-8 or ANSI -> UTF-16)
            int n = MultiByteToWideChar(CP_ACP, 0, v, -1, nullptr, 0);
            wchar_t* wide = static_cast<wchar_t*>(calloc(static_cast<size_t>(n) + 1, sizeof(wchar_t)));
            if (!wide) return 1;
            MultiByteToWideChar(CP_ACP, 0, v, -1, wide, n);
            opt.title = wide;
        } else if (!strcmp(a, "--out")) {
            const char* v = next(a);
            if (!v) { Usage(); return 1; }
            opt.out = v;
        } else if (!strcmp(a, "--wait")) {
            const char* v = next(a);
            if (!v) { Usage(); return 1; }
            opt.waitMs = atoi(v);
            if (opt.waitMs <= 0) opt.waitMs = 3000;
        } else if (!strcmp(a, "--jiggle")) {
            const char* v = next(a);
            if (!v) { Usage(); return 1; }
            opt.jiggleMs = atoi(v);
            if (opt.jiggleMs < 0) opt.jiggleMs = 0;
        } else if (!strcmp(a, "--bottom")) {
            opt.bottom = true;
        } else if (!strcmp(a, "--selfanimate")) {
            opt.selfAnimate = true;
        } else if (!strcmp(a, "--cover")) {
            opt.cover = true;
        } else if (!strcmp(a, "--twice")) {
            opt.twice = true;
        } else if (!strcmp(a, "--tight")) {
            opt.tight = true;
        } else if (!strcmp(a, "--selfsize")) {
            const char* v = next(a);
            if (!v) { Usage(); return 1; }
            int w = 0, h = 0;
            if (sscanf(v, "%dx%d", &w, &h) != 2 || w < 64 || h < 64) {
                fprintf(stderr, "bad --selfsize value '%s' (want WxH)\n", v);
                return 1;
            }
            opt.animW = w;
            opt.animH = h;
        } else if (!strcmp(a, "--forceconvert")) {
            opt.forceConv = true;
        } else if (!strcmp(a, "--help") || !strcmp(a, "-h")) {
            Usage();
            return 0;
        } else {
            fprintf(stderr, "unknown argument '%s'\n", a);
            Usage();
            return 1;
        }
    }

    if (!opt.haveHwnd && !opt.title && !opt.selfAnimate) {
        Usage();
        return 1;
    }

    EnableDpiAwareness();
    timeBeginPeriod(1);

    if (opt.forceConv) {
        wgc::ForceConversion(true);
        printf("test hook   : GPU conversion path forced (passthrough shader)\n");
    }

    // ---- resolve the window ------------------------------------------------
    HWND hwnd = opt.hwnd;
    HWND animHwnd = nullptr;
    HWND coverHwnd = nullptr;

    if (opt.selfAnimate) {
        animHwnd = CreateAnimWindow(opt.animW, opt.animH);
        if (!animHwnd) {
            fprintf(stderr, "could not create the self-animated window\n");
            timeEndPeriod(1);
            return 1;
        }
        hwnd = animHwnd;
        printf("target      : self-animated window in this process (%dx%d)\n", opt.animW, opt.animH);
    }
    else if (!opt.haveHwnd) {
        printf("searching for window with title containing \"%ls\"...\n", opt.title);
        bool ambiguous = false;
        hwnd = FindByTitle(opt.title, &ambiguous);
        if (!hwnd) {
            fprintf(stderr, "no visible window with a title containing \"%ls\"\n", opt.title);
            timeEndPeriod(1);
            return 1;
        }
        if (ambiguous) {
            printf("note: more than one window matched; using the first\n");
        }
    }

    if (!IsWindow(hwnd)) {
        fprintf(stderr, "hwnd 0x%08llX is not a valid window\n",
                static_cast<unsigned long long>(reinterpret_cast<ULONG_PTR>(hwnd)));
        timeEndPeriod(1);
        return 1;
    }

    wchar_t titleBuf[512] = { 0 };
    GetWindowTextW(hwnd, titleBuf, 512);

    RECT wr = { 0 }, cr = { 0 };
    GetWindowRect(hwnd, &wr);
    GetClientRect(hwnd, &cr);
    printf("window      : hwnd=0x%08llX \"%ls\"\n",
           static_cast<unsigned long long>(reinterpret_cast<ULONG_PTR>(hwnd)), titleBuf);
    printf("window rect : (%ld,%ld)-(%ld,%ld)  %ldx%ld\n",
           static_cast<long>(wr.left), static_cast<long>(wr.top),
           static_cast<long>(wr.right), static_cast<long>(wr.bottom),
           static_cast<long>(wr.right - wr.left), static_cast<long>(wr.bottom - wr.top));
    printf("client rect : %ldx%ld\n",
           static_cast<long>(cr.right - cr.left), static_cast<long>(cr.bottom - cr.top));

    if (opt.bottom) {
        SetWindowPos(hwnd, HWND_BOTTOM, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        printf("z-order     : sent to HWND_BOTTOM\n");
    }

    // Deterministic occlusion: an opaque topmost window sized to cover the
    // whole target, so we are not at the mercy of whatever else is on screen.
    if (opt.cover) {
        RECT wr = { 0, 0, 0, 0 };
        GetWindowRect(hwnd, &wr);
        coverHwnd = CreateWindowExA(
            WS_EX_TOPMOST, "wgctest_anim", "wgctest cover",
            WS_POPUP | WS_VISIBLE,
            wr.left - 16, wr.top - 16,
            (wr.right - wr.left) + 32, (wr.bottom - wr.top) + 32,
            nullptr, nullptr, GetModuleHandleA(nullptr), nullptr);
        if (coverHwnd) {
            UpdateWindow(coverHwnd);
            printf("z-order     : opaque topmost cover window placed over the target\n");
        }
    }

    {
        Occlusion oc = ProbeOcclusion(hwnd);
        printf("occluded    : %d/%d client sample points covered by another window\n",
               oc.covered, oc.samples);
    }
    {
        HWND fg = GetForegroundWindow();
        printf("focus       : %s\n",
               (fg == hwnd || GetAncestor(fg, GA_ROOT) == hwnd)
                   ? "target currently has foreground focus"
                   : "target is NOT foreground (another window has focus)");
    }

    // ---- start ------------------------------------------------------------
    const double tStartCall = NowMs();
    if (!wgc::Start(hwnd)) {
        fprintf(stderr, "wgc::Start failed: %s\n", wgc::LastError());
        timeEndPeriod(1);
        return 1;
    }
    const double tStarted = NowMs();
    printf("wgc::Start  : ok in %.2f ms (device+item+pool+session)\n", tStarted - tStartCall);

    if (opt.twice) {
        const bool again = wgc::Start(hwnd);
        printf("Start twice : second Start() -> %s (idempotent)\n", again ? "true" : "false");
        if (!again) {
            fprintf(stderr, "Start() is not idempotent\n");
            wgc::Stop();
            if (animHwnd) DestroyWindow(animHwnd);
            if (coverHwnd) DestroyWindow(coverHwnd);
            timeEndPeriod(1);
            return 1;
        }
    }

    // ---- poll loop --------------------------------------------------------
    double tFirstFrame  = -1.0;
    double prevFrameT   = -1.0;
    double minInterval  = -1.0;
    double maxInterval  = -1.0;
    double sumInterval  = 0.0;
    int    intervalN    = 0;
    unsigned long long frames = 0;

    const double deadline = tStarted + static_cast<double>(opt.waitMs);
    double lastJiggle = tStarted;
    int    jigglePhase = 0;

    while (NowMs() < deadline) {
        const double tNow = NowMs();

        // Drive the self-animated target: pump, repaint, repeat.
        if (animHwnd) {
            MSG msg;
            while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageA(&msg);
            }
            g_anim.frame++;
            InvalidateRect(animHwnd, nullptr, FALSE);
            UpdateWindow(animHwnd);
        }

        // Optional: keep nudging the window so DWM recomposes it and WGC
        // actually has new content to hand out.  SWP_NOZORDER keeps its
        // occlusion state unchanged.
        if (opt.jiggleMs > 0 && (tNow - lastJiggle) >= static_cast<double>(opt.jiggleMs)) {
            RECT wr2 = { 0 };
            GetWindowRect(hwnd, &wr2);
            SetWindowPos(hwnd, nullptr,
                         wr2.left + (jigglePhase & 1), wr2.top,
                         0, 0,
                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            jigglePhase++;
            lastJiggle = tNow;
        }

        if (wgc::Poll()) {
            const double now = NowMs();
            if (frames == 0) tFirstFrame = now;
            if (prevFrameT >= 0.0) {
                const double iv = now - prevFrameT;
                if (minInterval < 0.0 || iv < minInterval) minInterval = iv;
                if (maxInterval < 0.0 || iv > maxInterval) maxInterval = iv;
                sumInterval += iv;
                intervalN++;
            }
            prevFrameT = now;
            frames++;
        }
        if (!opt.tight) Sleep(1);
    }

    const double tEnd = NowMs();
    printf("waited      : %.2f ms (requested %d)\n", tEnd - tStarted, opt.waitMs);    printf("frames      : %llu arrived in the wait window\n", frames);

    if (frames == 0 || !wgc::Texture()) {
        fprintf(stderr, "no frame was received in %d ms\n", opt.waitMs);
        wgc::Stop();
        if (animHwnd) DestroyWindow(animHwnd);
        if (coverHwnd) DestroyWindow(coverHwnd);
        timeEndPeriod(1);
        return 1;
    }

    printf("first frame : %.2f ms after Start() returned\n", tFirstFrame - tStarted);
    if (intervalN > 0) {
        printf("frame gap   : min %.2f ms, mean %.2f ms, max %.2f ms over %d intervals (%.1f fps)\n",
               minInterval, sumInterval / intervalN, maxInterval, intervalN,
               1000.0 / (sumInterval / intervalN));
    } else {
        printf("frame gap   : only one frame arrived; no interval measurable\n");
    }

    const int w = wgc::Width();
    const int h = wgc::Height();
    printf("captured    : %dx%d\n", w, h);
    printf("format      : %s (0x%08X)\n",
           FormatName(wgc::Format()), static_cast<unsigned>(wgc::Format()));
    printf("native fmt  : %s (0x%08X)\n",
           FormatName(wgc::NativeFormat()), static_cast<unsigned>(wgc::NativeFormat()));
    if (wgc::IsConverting()) {
        printf("converted   : YES %s\n",
               wgc::ForceConversionActive()
                   ? "[forced passthrough test of the GPU convert path]"
                   : "[HDR/wide-gamut -> BGRA on GPU]");
    } else {
        printf("converted   : no (plain GPU copy)\n");
    }

    // ---- BMP --------------------------------------------------------------
    int bw = 0, bh = 0;
    if (!WriteBmp32(wgc::Device(), wgc::Context(), wgc::Texture(), opt.out, &bw, &bh)) {
        wgc::Stop();
        if (animHwnd) DestroyWindow(animHwnd);
        if (coverHwnd) DestroyWindow(coverHwnd);
        timeEndPeriod(1);
        return 1;
    }
    printf("wrote       : %s (%dx%d, 32bpp top-down BGRX)\n", opt.out, bw, bh);

    wgc::Stop();
    if (animHwnd) DestroyWindow(animHwnd);
    if (coverHwnd) DestroyWindow(coverHwnd);
    timeEndPeriod(1);

    printf("OK\n");
    return 0;
}
