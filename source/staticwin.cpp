// staticwin.cpp -- a deliberately static window, so two capture runs see the
// exact same pixels.  Verification helper for xrpresent_test (not part of the
// presenter): a normal top-level GDI window painted once with a fixed pattern.
//
// usage: staticwin.exe [seconds]      (default 300, 0 = until closed)
// prints its own hwnd in hex on stdout, then pumps messages.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <cstdio>
#include <cstdlib>

namespace {

const int kW = 1024;
const int kH = 640;

void Paint(HDC dc)
{
    // Fixed checker/gradient: every run paints identical pixels.
    for (int y = 0; y < kH; y += 32) {
        for (int x = 0; x < kW; x += 32) {
            const int t = ((x / 32) + (y / 32)) & 1;
            const COLORREF c = RGB(t ? 210 : 30, (x * 255) / (kW - 1), (y * 255) / (kH - 1));
            HBRUSH b = CreateSolidBrush(c);
            RECT r;
            r.left = x; r.top = y; r.right = x + 32; r.bottom = y + 32;
            FillRect(dc, &r, b);
            DeleteObject(b);
        }
    }
    RECT bar;
    bar.left = 32; bar.top = 32; bar.right = kW - 32; bar.bottom = 96;
    HBRUSH w = CreateSolidBrush(RGB(255, 255, 255));
    FillRect(dc, &bar, w);
    DeleteObject(w);

    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(0, 0, 0));
    RECT tr;
    tr.left = 40; tr.top = 40; tr.right = kW - 40; tr.bottom = 90;
    DrawTextA(dc, "static capture target - xrpresent_test verification", -1, &tr,
              DT_LEFT | DT_SINGLELINE | DT_VCENTER);
}

LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        Paint(dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;   // the paint handler covers every pixel
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(h, m, w, l);
}

} // namespace

int main(int, char**)
{
    SetProcessDPIAware();
    HINSTANCE inst = GetModuleHandleW(nullptr);

    WNDCLASSEXW wc = {};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = inst;
    wc.hCursor       = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
    wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    wc.lpszClassName = L"XRPresentStaticWin";
    if (!RegisterClassExW(&wc)) {
        printf("RegisterClassExW failed %lu\n", GetLastError());
        return 1;
    }

    RECT r = { 0, 0, kW, kH };
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    HWND h = CreateWindowExW(0, L"XRPresentStaticWin", L"XRPresentStaticWin",
                             WS_OVERLAPPEDWINDOW, 80, 80,
                             r.right - r.left, r.bottom - r.top,
                             nullptr, nullptr, inst, nullptr);
    if (!h) {
        printf("CreateWindowExW failed %lu\n", GetLastError());
        return 1;
    }
    ShowWindow(h, SW_SHOWNOACTIVATE);
    UpdateWindow(h);

    printf("hwnd=0x%08lX  client=%dx%d\n",
           static_cast<unsigned long>(reinterpret_cast<ULONG_PTR>(h)), kW, kH);
    fflush(stdout);

    UINT quitAfterMs = 300 * 1000;
    {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argv && argc > 1) {
            const int s = _wtoi(argv[1]);
            if (s >= 0) quitAfterMs = static_cast<UINT>(s) * 1000u;
        }
        if (argv) LocalFree(argv);
    }
    if (quitAfterMs > 0) SetTimer(h, 1, quitAfterMs, nullptr);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_TIMER && msg.hwnd == h) {
            DestroyWindow(h);
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    printf("staticwin exit\n");
    return 0;
}
