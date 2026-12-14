#include "pvr_paths.h"
// xrpresent_test.cpp -- harness for xr_present.
//
// Two modes:
//
//   default          Init() the presenter, run the loop for --seconds, print the
//                    frame counts.  With no OpenXR runtime reachable this exits
//                    with code 3 and the reason from xrp::LastError() - it never
//                    crashes and never hangs.
//
//   --nosession      Do not create an XR instance at all.  Capture one frame with
//                    wgc, run the presenter's own shader / UV-transform code into
//                    two offscreen 1280x1280 eye targets, write both as BMP and
//                    print the source size, the crop rectangle each eye used and a
//                    checksum of each eye image.  This is the proof of the SBS
//                    split and of the blit path that does not need a headset.
//
// Additional check in --nosession --mode sbs: the whole source is also rendered
// into one 2560x1280 target, and each eye is compared against the matching half
// of that reference image.  Because the 2:1 reference has exactly the same
// sample spacing as the two 1:1 eye targets, the comparison should differ only
// in the seam column.

#include "xr_present.h"
#include "wgc_capture.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d11.h>

#include <cstdio>
#include <cstring>
#include <cstdlib>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3dcompiler.lib")

namespace {

const int kEyeSize = 1280;   // fixed per-eye target size for the offscreen proof

struct Options {
    const wchar_t* title      = nullptr;
    HWND           hwnd       = nullptr;
    xrp::Mode      mode       = xrp::Mode::Mono;   // --mode mono (default) / sbs / cyl
    int            seconds    = 5;
    bool           noSession  = false;
    bool           d3d12      = false;
    bool           panel      = false;     // --panel: second (HUD) composition layer
    const wchar_t* panelDump  = nullptr;   // --panel-dump <path>: write the texture as BMP
    int            resizeW    = 0;       // --resize WxH: harness convenience
    int            resizeH    = 0;
    // Booting into VR: the session must be up *before* the game's first frame, but the
    // window the capture hangs on does not exist yet.  --hwnd-file + --hwnd-wait let the
    // launcher tell us the handle as soon as there is one, so this process can start
    // first and simply wait for it.
    const char*    hwndFile   = nullptr;   // file containing "0x<hwnd>"
    int            hwndWaitMs = 0;         // how long to wait for it (0 = no waiting)
};

// Poll a small text file for a window handle written by the launcher ("0x1A2B3C" or
// decimal).  Returns the handle, or nullptr when the budget runs out.
HWND WaitForHwndFile(const char* path, int waitMs)
{
    const DWORD t0 = GetTickCount();
    const DWORD budget = (waitMs > 0) ? static_cast<DWORD>(waitMs) : 60000u;
    int announced = 0;

    for (;;) {
        FILE* f = PvrFopen(path, "rb");
        if (f) {
            char buf[64] = { 0 };
            const size_t n = fread(buf, 1, sizeof(buf) - 1, f);
            fclose(f);
            buf[n] = 0;
            char* end = nullptr;
            unsigned long long v = strtoull(buf, &end, 0);
            if (v != 0 && v <= 0xFFFFFFFFu) {
                HWND h = reinterpret_cast<HWND>(static_cast<ULONG_PTR>(v));
                if (IsWindow(h)) {
                    printf("window from %s: hwnd=0x%08lX (after %lu ms)\n", path,
                           static_cast<unsigned long>(v), static_cast<unsigned long>(GetTickCount() - t0));
                    return h;
                }
                if (!announced) {
                    announced = 1;
                    printf("window file %s holds 0x%llX but that window is gone - still waiting\n",
                           path, v);
                }
            }
        }
        if (GetTickCount() - t0 >= budget) {
            printf("no window handle in %s after %lu ms\n", path,
                   static_cast<unsigned long>(budget));
            return nullptr;
        }
        Sleep(50);
    }
}

// One spelling of each mode for stdout.
const char* ModeArgName(xrp::Mode m)
{
    switch (m) {
    case xrp::Mode::Mono:         return "mono";
    case xrp::Mode::Stereo_SBS:   return "sbs";
    case xrp::Mode::MonoCylinder: return "cyl";
    }
    return "?";
}

// True when the XRPANEL environment variable deliberately switched the panel off:
// that is a working configuration, not a missing panel.
bool PanelEnvSwitchedOff()
{
    char buf[16] = { 0 };
    const DWORD n = GetEnvironmentVariableA("XRPANEL", buf, sizeof(buf) - 1);
    if (n == 0 || n >= sizeof(buf)) return false;
    return buf[0] == '0' || _stricmp(buf, "off") == 0 || _stricmp(buf, "no") == 0 ||
           _stricmp(buf, "false") == 0;
}

bool ModeIsWholeSource(xrp::Mode m)   // Mono and MonoCylinder sample the whole image
{
    return m == xrp::Mode::Mono || m == xrp::Mode::MonoCylinder;
}

void Usage()
{
    printf("usage: xrpresent_test.exe (--title <substring> | --hwnd <hex|dec>)\n");
    printf("                          [--mode mono|sbs|cyl] [--seconds <n>] [--nosession]\n");
    printf("                          [--d3d12] [--resize WxH] [--panel] [--panel-dump <path>]\n");
    printf("                          [--hwnd-file <path>] [--hwnd-wait <ms>]\n");
    printf("  --hwnd-file   read the target handle from a file the launcher maintains,\n");
    printf("                polling for up to --hwnd-wait ms (booting into VR before the\n");
    printf("                game window exists)\n");
    printf("  --resize WxH  resize the target window first (harness convenience only)\n");
    printf("  --mode cyl    cylindrical screen (needs XR_KHR_composition_layer_cylinder;\n");
    printf("                falls back to the mono quad layer when the runtime lacks it)\n");
    printf("  --panel       add a second composition layer: a 1024x256 world-space HUD\n");
    printf("                panel drawn with GDI, 0.40x0.10 m at 1.20 m, on top of the\n");
    printf("                active mode (XRPANEL=0 in the environment turns it off)\n");
    printf("  --panel-dump  <path>  write the panel texture to that BMP after drawing\n");
}

// ---------------------------------------------------------------------------
// Window lookup (same approach as wgctest.cpp)
// ---------------------------------------------------------------------------

bool ContainsNoCase(const wchar_t* hay, const wchar_t* needle)
{
    if (!needle || !needle[0]) return true;
    const size_t hl = wcslen(hay);
    const size_t nl = wcslen(needle);
    if (nl > hl) return false;
    for (size_t i = 0; i + nl <= hl; ++i) {
        size_t j = 0;
        for (; j < nl; ++j) {
            wchar_t a = hay[i + j];
            wchar_t b = needle[j];
            if (a >= L'A' && a <= L'Z') a = static_cast<wchar_t>(a - L'A' + L'a');
            if (b >= L'A' && b <= L'Z') b = static_cast<wchar_t>(b - L'A' + L'a');
            if (a != b) break;
        }
        if (j == nl) return true;
    }
    return false;
}

struct FindCtx {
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

bool ParseHwnd(const char* s, HWND* out)
{
    char* end = nullptr;
    const unsigned long long v = strtoull(s, &end, 0);
    if (end == s || (end && *end != '\0')) return false;
    *out = reinterpret_cast<HWND>(static_cast<ULONG_PTR>(v));
    return true;
}

// ---------------------------------------------------------------------------
// Image readback / BMP / checksum
// ---------------------------------------------------------------------------

struct Image {
    int            w = 0;
    int            h = 0;
    unsigned char* px = nullptr;   // w*h*4, BGRA, top-down
    unsigned long long hash = 0;
};

unsigned long long Fnv1a(const unsigned char* p, size_t n)
{
    unsigned long long h = 1469598103934665603ull;
    for (size_t i = 0; i < n; ++i) {
        h ^= static_cast<unsigned long long>(p[i]);
        h *= 1099511628211ull;
    }
    return h;
}

void FreeImage(Image* img)
{
    if (img->px) {
        free(img->px);
        img->px = nullptr;
    }
    img->w = img->h = 0;
    img->hash = 0;
}

bool ReadTexture(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11Texture2D* tex, Image* out)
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
        printf("CreateTexture2D(staging) failed hr=0x%08lX\n", static_cast<unsigned long>(hr));
        return false;
    }
    ctx->CopyResource(staging, tex);

    D3D11_MAPPED_SUBRESOURCE mapped = {};
    hr = ctx->Map(staging, 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(hr)) {
        printf("Map(staging) failed hr=0x%08lX\n", static_cast<unsigned long>(hr));
        staging->Release();
        return false;
    }

    const int w = static_cast<int>(desc.Width);
    const int h = static_cast<int>(desc.Height);
    const size_t rowBytes = static_cast<size_t>(w) * 4u;

    out->px = static_cast<unsigned char*>(malloc(rowBytes * static_cast<size_t>(h)));
    if (!out->px) {
        ctx->Unmap(staging, 0);
        staging->Release();
        return false;
    }
    for (int y = 0; y < h; ++y) {
        const unsigned char* src = static_cast<const unsigned char*>(mapped.pData)
                                   + static_cast<size_t>(y) * mapped.RowPitch;
        memcpy(out->px + static_cast<size_t>(y) * rowBytes, src, rowBytes);
    }
    ctx->Unmap(staging, 0);
    staging->Release();

    out->w = w;
    out->h = h;
    out->hash = Fnv1a(out->px, rowBytes * static_cast<size_t>(h));
    return true;
}

bool WriteBmp(const char* path, const Image& img)
{
    BITMAPFILEHEADER fh = {};
    fh.bfType    = 0x4D42;
    fh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);

    const size_t rowBytes = static_cast<size_t>(img.w) * 4u;
    const size_t imageBytes = rowBytes * static_cast<size_t>(img.h);

    BITMAPINFOHEADER ih = {};
    ih.biSize        = sizeof(BITMAPINFOHEADER);
    ih.biWidth       = img.w;
    ih.biHeight      = -img.h;   // top-down
    ih.biPlanes      = 1;
    ih.biBitCount    = 32;
    ih.biCompression = BI_RGB;
    ih.biSizeImage   = static_cast<DWORD>(imageBytes);
    fh.bfSize        = static_cast<DWORD>(fh.bfOffBits + imageBytes);

    FILE* f = PvrFopen(path, "wb");
    if (!f) {
        printf("cannot open '%s' for writing\n", path);
        return false;
    }
    const bool ok = fwrite(&fh, sizeof(fh), 1, f) == 1
                 && fwrite(&ih, sizeof(ih), 1, f) == 1
                 && fwrite(img.px, 1, imageBytes, f) == imageBytes;
    fclose(f);
    if (!ok) printf("write to '%s' failed\n", path);
    return ok;
}

struct Diff {
    size_t differingBytes = 0;
    size_t totalBytes     = 0;
    double meanAbs         = 0.0;
    int    maxAbs          = 0;
};

Diff CompareImages(const Image& a, const Image& b)
{
    Diff d;
    if (a.w != b.w || a.h != b.h || !a.px || !b.px) return d;
    const size_t n = static_cast<size_t>(a.w) * static_cast<size_t>(a.h) * 4u;
    d.totalBytes = n;
    unsigned long long sum = 0;
    for (size_t i = 0; i < n; ++i) {
        const int delta = static_cast<int>(a.px[i]) - static_cast<int>(b.px[i]);
        const int a2 = delta < 0 ? -delta : delta;
        if (a2) d.differingBytes++;
        if (a2 > d.maxAbs) d.maxAbs = a2;
        sum += static_cast<unsigned long long>(a2);
    }
    d.meanAbs = static_cast<double>(sum) / static_cast<double>(n ? n : 1);
    return d;
}

// Compares one eye image against a column range of a wider reference image.
Diff CompareHalf(const Image& eye, const Image& ref, int refColumnOffset)
{
    Diff d;
    if (!eye.px || !ref.px || eye.h != ref.h) return d;
    if (refColumnOffset + eye.w > ref.w) return d;

    const size_t eyeRowBytes = static_cast<size_t>(eye.w) * 4u;
    const size_t refRowBytes = static_cast<size_t>(ref.w) * 4u;
    const size_t offBytes    = static_cast<size_t>(refColumnOffset) * 4u;

    d.totalBytes = eyeRowBytes * static_cast<size_t>(eye.h);
    unsigned long long sum = 0;
    for (int y = 0; y < eye.h; ++y) {
        const unsigned char* ra = eye.px + static_cast<size_t>(y) * eyeRowBytes;
        const unsigned char* rb = ref.px + static_cast<size_t>(y) * refRowBytes + offBytes;
        for (size_t i = 0; i < eyeRowBytes; ++i) {
            const int delta = static_cast<int>(ra[i]) - static_cast<int>(rb[i]);
            const int a2 = delta < 0 ? -delta : delta;
            if (a2) d.differingBytes++;
            if (a2 > d.maxAbs) d.maxAbs = a2;
            sum += static_cast<unsigned long long>(a2);
        }
    }
    d.meanAbs = static_cast<double>(sum) / static_cast<double>(d.totalBytes ? d.totalBytes : 1);
    return d;
}

const char* FormatName(DXGI_FORMAT f)
{
    switch (f) {
    case DXGI_FORMAT_B8G8R8A8_UNORM:      return "B8G8R8A8_UNORM";
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: return "B8G8R8A8_UNORM_SRGB";
    case DXGI_FORMAT_R8G8B8A8_UNORM:      return "R8G8B8A8_UNORM";
    case DXGI_FORMAT_R16G16B16A16_FLOAT:  return "R16G16B16A16_FLOAT";
    case DXGI_FORMAT_R10G10B10A2_UNORM:   return "R10G10B10A2_UNORM";
    default:                              return "other";
    }
}

// ---------------------------------------------------------------------------
// Offscreen render targets
// ---------------------------------------------------------------------------

struct Target {
    ID3D11Texture2D*          tex = nullptr;
    ID3D11RenderTargetView*   rtv = nullptr;

    bool Create(ID3D11Device* dev, int w, int h,
                DXGI_FORMAT format = DXGI_FORMAT_B8G8R8A8_UNORM)
    {
        D3D11_TEXTURE2D_DESC d = {};
        d.Width            = static_cast<UINT>(w);
        d.Height           = static_cast<UINT>(h);
        d.MipLevels        = 1;
        d.ArraySize        = 1;
        d.Format           = format;
        d.SampleDesc.Count = 1;
        d.Usage            = D3D11_USAGE_DEFAULT;
        d.BindFlags        = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

        HRESULT hr = dev->CreateTexture2D(&d, nullptr, &tex);
        if (FAILED(hr)) {
            printf("CreateTexture2D(%dx%d fmt 0x%X) hr=0x%08lX\n", w, h,
                   static_cast<unsigned>(format), static_cast<unsigned long>(hr));
            return false;
        }
        hr = dev->CreateRenderTargetView(tex, nullptr, &rtv);
        if (FAILED(hr)) {
            printf("CreateRenderTargetView hr=0x%08lX\n", static_cast<unsigned long>(hr));
            return false;
        }
        return true;
    }

    void Destroy()
    {
        if (rtv) { rtv->Release(); rtv = nullptr; }
        if (tex) { tex->Release(); tex = nullptr; }
    }
};

// ---------------------------------------------------------------------------
// --nosession: prove the eye split and the blit path without a headset
// ---------------------------------------------------------------------------

int RunNoSession(const Options& o, HWND hwnd)
{
    printf("== no-session path: capture one frame, blit into two offscreen eyes ==\n");
    printf("window hwnd=0x%08lX  mode=%s  target=%dx%d per eye\n",
           static_cast<unsigned long>(reinterpret_cast<ULONG_PTR>(hwnd)),
           ModeArgName(o.mode), kEyeSize, kEyeSize);

    if (!wgc::Start(hwnd)) {
        printf("wgc::Start failed: %s\n", wgc::LastError());
        return 4;
    }

    bool got = false;
    for (int i = 0; i < 400; ++i) {
        if (wgc::Poll()) { got = true; break; }
        Sleep(10);
    }
    if (!got) {
        printf("no frame arrived from wgc within 4 s\n");
        wgc::Stop();
        return 4;
    }

    ID3D11Device* dev = wgc::Device();
    ID3D11DeviceContext* ctx = wgc::Context();
    ID3D11Texture2D* src = wgc::Texture();
    const int srcW = wgc::Width();
    const int srcH = wgc::Height();
    if (!dev || !ctx || !src || srcW <= 0 || srcH <= 0) {
        printf("wgc handed back no usable texture (device=%p ctx=%p tex=%p %dx%d)\n",
               reinterpret_cast<void*>(dev), reinterpret_cast<void*>(ctx),
               reinterpret_cast<void*>(src), srcW, srcH);
        wgc::Stop();
        return 4;
    }

    printf("source: %dx%d  format=%s  wgc frames=%llu  converting=%d\n",
           srcW, srcH, FormatName(wgc::Format()),
           static_cast<unsigned long long>(wgc::FrameCount()),
           wgc::IsConverting() ? 1 : 0);

    Target eye[2];
    Target full;
    Target gammaPlain;
    Target gammaSrgb;
    bool ok = eye[0].Create(dev, kEyeSize, kEyeSize) && eye[1].Create(dev, kEyeSize, kEyeSize);

    // 2:1 reference for the split check.  Same sample spacing as the eye targets:
    // 2560 wide over the full image equals 1280 wide over half of it.
    const bool wantFull = !ModeIsWholeSource(o.mode);
    if (ok && wantFull) {
        ok = full.Create(dev, kEyeSize * 2, kEyeSize);
    }

    if (!ok) {
        printf("could not create offscreen targets\n");
        wgc::Stop();
        return 4;
    }

    ID3D11RenderTargetView* rtvs[2] = { eye[0].rtv, eye[1].rtv };
    xrp::EyeCrop crops[2];
    if (!xrp::RenderEyesOffscreen(dev, ctx, src, o.mode,
                                  rtvs, kEyeSize, kEyeSize, crops)) {
        printf("xrp::RenderEyesOffscreen failed\n");
        wgc::Stop();
        return 4;
    }

    if (wantFull) {
        ID3D11RenderTargetView* fullTargets[2] = { full.rtv, nullptr };
        xrp::EyeCrop ignored[2];
        if (!xrp::RenderEyesOffscreen(dev, ctx, src, xrp::Mode::Mono, fullTargets,
                                      kEyeSize * 2, kEyeSize, ignored)) {
            printf("reference render for the split check failed\n");
        }
    }

    // Gamma round-trip: an _SRGB render target applies the sRGB encode on write,
    // so the shader has to undo it.  The same content rendered into a plain
    // target must therefore come out (nearly) byte-identical.  Both targets use
    // B8G8R8A8 so the byte comparison is channel-for-channel.
    bool gammaDone = false;
    if (gammaPlain.Create(dev, kEyeSize, kEyeSize, DXGI_FORMAT_B8G8R8A8_UNORM) &&
        gammaSrgb.Create(dev, kEyeSize, kEyeSize, DXGI_FORMAT_B8G8R8A8_UNORM_SRGB)) {
        ID3D11RenderTargetView* plainTargets[2] = { gammaPlain.rtv, nullptr };
        ID3D11RenderTargetView* srgbTargets[2]  = { gammaSrgb.rtv, nullptr };
        xrp::EyeCrop ignored[2];
        gammaDone = xrp::RenderEyesOffscreen(dev, ctx, src, xrp::Mode::Mono, plainTargets,
                                             kEyeSize, kEyeSize, ignored) &&
                    xrp::RenderEyesOffscreen(dev, ctx, src, xrp::Mode::Mono, srgbTargets,
                                             kEyeSize, kEyeSize, ignored);
    }

    Image img[2];
    Image ref;
    if (!ReadTexture(dev, ctx, eye[0].tex, &img[0]) ||
        !ReadTexture(dev, ctx, eye[1].tex, &img[1])) {
        printf("readback failed\n");
        wgc::Stop();
        return 4;
    }
    if (wantFull) {
        if (!ReadTexture(dev, ctx, full.tex, &ref)) printf("reference readback failed\n");
    }

    printf("\ncrop rectangles (source pixels) and UV rects:\n");
    for (int e = 0; e < 2; ++e) {
        const float u0 = static_cast<float>(crops[e].x) / static_cast<float>(srcW);
        const float u1 = static_cast<float>(crops[e].x + crops[e].width) / static_cast<float>(srcW);
        printf("  eye %d: x=%d y=%d w=%d h=%d   uv=[%.4f..%.4f] x [%.4f..%.4f]\n",
               e, crops[e].x, crops[e].y, crops[e].width, crops[e].height, u0, u1,
               static_cast<float>(crops[e].y) / static_cast<float>(srcH),
               static_cast<float>(crops[e].y + crops[e].height) / static_cast<float>(srcH));
    }

    const char* leftPath  = pvr_path("out/xrpresent_eye_left.bmp");
    const char* rightPath = pvr_path("out/xrpresent_eye_right.bmp");
    const bool wrote = WriteBmp(leftPath, img[0]) && WriteBmp(rightPath, img[1]);
    if (wantFull && ref.px) WriteBmp(pvr_path("out/xrpresent_full.bmp"), ref);

    printf("\neye images (%dx%d each):\n", kEyeSize, kEyeSize);
    printf("  left  %-46s fnv1a64=0x%016llX\n", leftPath, img[0].hash);
    printf("  right %-46s fnv1a64=0x%016llX\n", rightPath, img[1].hash);

    const Diff d = CompareImages(img[0], img[1]);
    printf("\nleft vs right: %zu of %zu bytes differ (%.3f%%), mean |delta| = %.3f, max = %d\n",
           d.differingBytes, d.totalBytes,
           100.0 * static_cast<double>(d.differingBytes) / static_cast<double>(d.totalBytes ? d.totalBytes : 1),
           d.meanAbs, d.maxAbs);
    if (ModeIsWholeSource(o.mode)) {
        printf("  => %s (%s must give two identical eyes)\n",
               d.differingBytes == 0 ? "IDENTICAL" : "DIFFERENT - unexpected",
               ModeArgName(o.mode));
    } else {
        printf("  => %s (Stereo_SBS must give two different eyes)\n",
               d.differingBytes > 0 ? "DIFFERENT - as expected" : "IDENTICAL - unexpected for SBS");
    }

    if (wantFull && ref.px) {
        const Diff dl = CompareHalf(img[0], ref, 0);
        const Diff dr = CompareHalf(img[1], ref, kEyeSize);
        printf("\nsplit check against the 2:1 whole-source reference (%dx%d):\n",
               ref.w, ref.h);
        printf("  left  eye vs reference columns [0..%d):    %zu of %zu bytes differ (%.4f%%), max |delta| %d\n",
               kEyeSize, dl.differingBytes, dl.totalBytes,
               100.0 * static_cast<double>(dl.differingBytes) /
                   static_cast<double>(dl.totalBytes ? dl.totalBytes : 1), dl.maxAbs);
        printf("  right eye vs reference columns [%d..%d):  %zu of %zu bytes differ (%.4f%%), max |delta| %d\n",
               kEyeSize, kEyeSize * 2, dr.differingBytes, dr.totalBytes,
               100.0 * static_cast<double>(dr.differingBytes) /
                   static_cast<double>(dr.totalBytes ? dr.totalBytes : 1), dr.maxAbs);
        printf("  (a 3-decimal place bound of 0.1%% corresponds to the single seam column)\n");
    }

    if (gammaDone) {
        Image gp;
        Image gs;
        if (ReadTexture(dev, ctx, gammaPlain.tex, &gp) && ReadTexture(dev, ctx, gammaSrgb.tex, &gs)) {
            const Diff dg = CompareImages(gp, gs);
            printf("\ngamma round-trip (same content into B8G8R8A8_UNORM vs B8G8R8A8_UNORM_SRGB):\n");
            printf("  %zu of %zu bytes differ (%.3f%%), mean |delta| = %.3f, max |delta| = %d\n",
                   dg.differingBytes, dg.totalBytes,
                   100.0 * static_cast<double>(dg.differingBytes) /
                       static_cast<double>(dg.totalBytes ? dg.totalBytes : 1),
                   dg.meanAbs, dg.maxAbs);
            printf("  => %s\n", dg.maxAbs <= 1
                   ? "sRGB encode/decode is an identity (the eye image is not washed out)"
                   : "unexpected difference - the sRGB decode in the shader is wrong");
            FreeImage(&gp);
            FreeImage(&gs);
        }
    }

    printf("\nbmp written: %s\n", wrote ? "yes" : "NO");

    FreeImage(&img[0]);
    FreeImage(&img[1]);
    FreeImage(&ref);
    eye[0].Destroy();
    eye[1].Destroy();
    full.Destroy();
    gammaPlain.Destroy();
    gammaSrgb.Destroy();
    wgc::Stop();
    return wrote ? 0 : 4;
}

// ---------------------------------------------------------------------------
// Default path: real OpenXR lifecycle
// ---------------------------------------------------------------------------

DWORD WINAPI StopThread(LPVOID param)
{
    const DWORD ms = static_cast<DWORD>(reinterpret_cast<ULONG_PTR>(param));
    Sleep(ms);
    xrp::RequestStop();
    return 0;
}

int RunSession(const Options& o, HWND hwnd)
{
    xrp::Config cfg;
    cfg.sourceWindow         = hwnd;
    cfg.mode                 = o.mode;
    cfg.screenWidthMeters    = 2.0f;
    cfg.screenDistanceMeters = 3.0f;
    cfg.enableD3D12          = o.d3d12;
    cfg.panelEnabled         = o.panel;
    cfg.panelDumpPath        = o.panelDump;

    printf("== session path: Init() mode=%s seconds=%d d3d12=%d ==\n",
           ModeArgName(o.mode), o.seconds, o.d3d12 ? 1 : 0);

    if (!xrp::Init(cfg)) {
        printf("\nInit failed (expected when no OpenXR runtime is reachable):\n");
        printf("  LastError: %s\n", xrp::LastError());
        xrp::Shutdown();
        xrp::Shutdown();   // tolerant of a failed Init, and of being called twice
        printf("exit code 3 = no usable OpenXR runtime, not a crash\n");
        return 3;
    }

    if (o.panel) {
        printf("panel layer: %s\n",
               xrp::PanelActive() ? "ACTIVE (appended after the main layer)"
                                  : "NOT ACTIVE");
        if (xrp::PanelSummary()[0]) printf("  %s\n", xrp::PanelSummary());
    }

    const int seconds = (o.seconds > 0) ? o.seconds : 1;
    HANDLE th = CreateThread(nullptr, 0, StopThread,
                             reinterpret_cast<LPVOID>(static_cast<ULONG_PTR>(seconds * 1000)),
                             0, nullptr);

    xrp::RunLoop();

    if (th) {
        WaitForSingleObject(th, 10000);
        CloseHandle(th);
    }

    printf("\nsubmitted frames: %d\n", xrp::SubmittedFrames());
    printf("dropped frames  : %d\n", xrp::DroppedFrames());
    printf("xrEndFrame calls: %d (failures %d, empty %d)\n",
           xrp::EndFrameCalls(), xrp::EndFrameFailures(), xrp::EmptyFrames());

    if (o.panel) {
        printf("panel           : %s, layer submits %d\n",
               xrp::PanelActive() ? "ACTIVE" : "NOT ACTIVE", xrp::PanelSubmits());
        if (xrp::PanelDumpReport()[0]) printf("  %s\n", xrp::PanelDumpReport());
    }

    const bool panelMissing = o.panel && !xrp::PanelActive() && !PanelEnvSwitchedOff();
    if (o.panel && PanelEnvSwitchedOff())
        printf("note: XRPANEL in the environment keeps the panel off\n");

    xrp::Shutdown();
    xrp::Shutdown();   // must be safe twice (and after the session is already gone)
    printf("double Shutdown() survived\n");

    if (panelMissing) {
        printf("exit code 6 = --panel was requested but the panel layer is not active\n");
        return 6;
    }
    return 0;
}

} // anonymous namespace

int main(int argc, char** argv)
{
    SetConsoleOutputCP(65001);

    Options o;

    for (int i = 1; i < argc; ++i) {
        const char* a = argv[i];
        if (strcmp(a, "--nosession") == 0) {
            o.noSession = true;
        } else if (strcmp(a, "--panel") == 0) {
            o.panel = true;
        } else if (strcmp(a, "--panel-dump") == 0) {
            if (i + 1 >= argc) { printf("missing value for --panel-dump\n"); return 2; }
            const char* v = argv[++i];
            const size_t n = strlen(v);
            wchar_t* w = static_cast<wchar_t*>(malloc((n + 1) * sizeof(wchar_t)));
            if (!w) return 2;
            for (size_t k = 0; k < n; ++k) w[k] = static_cast<wchar_t>(v[k]);
            w[n] = 0;
            o.panelDump = w;
        } else if (strcmp(a, "--d3d12") == 0) {
            o.d3d12 = true;
        } else if (strcmp(a, "--title") == 0) {
            if (i + 1 >= argc) { printf("missing value for --title\n"); return 2; }
            const char* v = argv[++i];
            const size_t n = strlen(v);
            wchar_t* w = static_cast<wchar_t*>(malloc((n + 1) * sizeof(wchar_t)));
            if (!w) return 2;
            for (size_t k = 0; k < n; ++k) w[k] = static_cast<wchar_t>(v[k]);
            w[n] = 0;
            o.title = w;
        } else if (strcmp(a, "--hwnd") == 0) {
            if (i + 1 >= argc) { printf("missing value for --hwnd\n"); return 2; }
            if (!ParseHwnd(argv[++i], &o.hwnd)) { printf("bad --hwnd value\n"); return 2; }
        } else if (strcmp(a, "--hwnd-file") == 0) {
            if (i + 1 >= argc) { printf("missing value for --hwnd-file\n"); return 2; }
            o.hwndFile = argv[++i];
        } else if (strcmp(a, "--hwnd-wait") == 0) {
            if (i + 1 >= argc) { printf("missing value for --hwnd-wait\n"); return 2; }
            o.hwndWaitMs = atoi(argv[++i]);
            if (o.hwndWaitMs < 0) o.hwndWaitMs = 0;
        } else if (strcmp(a, "--mode") == 0) {
            if (i + 1 >= argc) { printf("missing value for --mode\n"); return 2; }
            const char* v = argv[++i];
            if (strcmp(v, "mono") == 0)      o.mode = xrp::Mode::Mono;
            else if (strcmp(v, "sbs") == 0)  o.mode = xrp::Mode::Stereo_SBS;
            else if (strcmp(v, "cyl") == 0)  o.mode = xrp::Mode::MonoCylinder;
            else { printf("--mode must be mono, sbs or cyl\n"); return 2; }
        } else if (strcmp(a, "--seconds") == 0) {
            if (i + 1 >= argc) { printf("missing value for --seconds\n"); return 2; }
            o.seconds = atoi(argv[++i]);
            if (o.seconds <= 0) o.seconds = 1;
        } else if (strcmp(a, "--resize") == 0) {
            if (i + 1 >= argc) { printf("missing value for --resize\n"); return 2; }
            const char* v = argv[++i];
            const char* x = strchr(v, 'x');
            if (!x) { printf("--resize wants WxH, e.g. 1600x1000\n"); return 2; }
            o.resizeW = atoi(v);
            o.resizeH = atoi(x + 1);
            if (o.resizeW < 200 || o.resizeH < 120) {
                printf("--resize values are too small\n");
                return 2;
            }
        } else if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            Usage();
            return 0;
        } else {
            printf("unknown argument: %s\n", a);
            Usage();
            return 2;
        }
    }

    HWND hwnd = o.hwnd;
    if (!hwnd && o.hwndFile) {
        hwnd = WaitForHwndFile(o.hwndFile, o.hwndWaitMs);
        if (!hwnd) return 3;          // 3 = the launcher never produced a window
    }
    if (!hwnd) {
        if (!o.title) {
            Usage();
            return 2;
        }
        bool ambiguous = false;
        hwnd = FindByTitle(o.title, &ambiguous);
        if (!hwnd) {
            printf("no visible window matching \"%ls\"\n", o.title);
            return 2;
        }
        if (ambiguous) printf("note: more than one window matched, using the first\n");
    }

    if (o.resizeW > 0) {
        RECT before = { 0, 0, 0, 0 };
        GetWindowRect(hwnd, &before);
        printf("resizing target window to %dx%d (outer)\n", o.resizeW, o.resizeH);
        SetWindowPos(hwnd, nullptr, before.left, before.top, o.resizeW, o.resizeH,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        Sleep(500);   // let the compositor and the capture item settle
    }

    return o.noSession ? RunNoSession(o, hwnd) : RunSession(o, hwnd);
}
