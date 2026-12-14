#include "pvr_paths.h"
// wgc_capture.cpp -- raw-COM Windows Graphics Capture window grabber.
//
// Design notes (see also the report):
//   * Frame pool is CreateFreeThreaded + TryGetNextFrame polling. No delegate,
//     no FrameArrived event, no dispatcher queue.
//   * The dequeued frame's texture is GPU-copied into a module-owned texture and
//     the frame is released immediately.  Holding a pool buffer would starve a
//     2-buffer pool at 60-72 fps; the copy gives the same "keep it alive"
//     lifetime guarantee without stalling capture.
//   * HDR / wide-gamut surfaces are converted to BGRA by a full-screen triangle
//     with an HLSL shader built at runtime via D3DCompile.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include "wgc_capture.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi.h>

#include <roapi.h>
#include <inspectable.h>
#include <hstring.h>

#include <windows.foundation.h>
#include <windows.graphics.directx.h>
#include <windows.graphics.directx.direct3d11.h>
#include <windows.graphics.capture.h>

#include <cstdio>
#include <cstdarg>
#include <cstring>

// ---------------------------------------------------------------------------
// Hand-declared interop interfaces.
//
// winrt\windows.graphics.capture.interop.h and
// winrt\windows.graphics.directx.direct3d11.interop.h are NOT installed in this
// SDK, so the two interfaces they would have provided are declared here.
// Both derive from IUnknown (not IInspectable).
// ---------------------------------------------------------------------------

// {3628E81B-3CAC-4C60-B7F4-23CE0E0C3356}
MIDL_INTERFACE("3628E81B-3CAC-4C60-B7F4-23CE0E0C3356")
IGraphicsCaptureItemInterop : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE CreateForWindow(
        HWND window, REFIID riid, void** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateForMonitor(
        HMONITOR monitor, REFIID riid, void** result) = 0;
};

// {A9B3D012-3DF2-4EE3-B8D1-8695F457D3C1}
MIDL_INTERFACE("A9B3D012-3DF2-4EE3-B8D1-8695F457D3C1")
IDirect3DDxgiInterfaceAccess : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE GetInterface(REFIID riid, void** result) = 0;
};

namespace {

namespace ACap = ABI::Windows::Graphics::Capture;
namespace ADX  = ABI::Windows::Graphics::DirectX;
namespace AD3D = ABI::Windows::Graphics::DirectX::Direct3D11;

typedef HRESULT (WINAPI *PFN_CreateDirect3D11DeviceFromDXGIDevice)(
    IDXGIDevice* dxgiDevice, IInspectable** graphicsDevice);

// ---------------------------------------------------------------------------
// Logging
// ---------------------------------------------------------------------------

FILE*       g_log      = nullptr;
const wchar_t* g_logPath = pvr_path_w(L"log/wgc.log");

void LogLine(const char* fmt, ...)
{
    if (!g_log) {
        g_log = _wfopen(g_logPath, L"a");
        if (!g_log) return;
    }
    SYSTEMTIME st;
    GetLocalTime(&st);
    fprintf(g_log, "[%02d:%02d:%02d.%03d] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);

    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);

    fputc('\n', g_log);
    fflush(g_log);
}

void LogHr(const char* step, HRESULT hr)
{
    LogLine("%s failed hr=0x%08lX", step, static_cast<unsigned long>(hr));
}

char g_lastError[512] = { 0 };

void SetLastError_(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsprintf_s(g_lastError, sizeof(g_lastError), fmt, ap);
    va_end(ap);
    LogLine("ERROR: %s", g_lastError);
}

// ---------------------------------------------------------------------------
// Module state
// ---------------------------------------------------------------------------

struct State
{
    bool                        roInit      = false;
    HWND                        hwnd        = nullptr;

    ID3D11Device*               device      = nullptr;
    ID3D11DeviceContext*        context     = nullptr;
    AD3D::IDirect3DDevice*      rtDevice    = nullptr;

    ACap::IGraphicsCaptureItem* item        = nullptr;
    ACap::IDirect3D11CaptureFramePool* pool = nullptr;
    ACap::IGraphicsCaptureSession*      session = nullptr;

    int                         width       = 0;
    int                         height      = 0;

    ID3D11Texture2D*            result      = nullptr;   // what Texture() returns
    DXGI_FORMAT                 resultFmt   = DXGI_FORMAT_UNKNOWN;
    DXGI_FORMAT                 nativeFmt   = DXGI_FORMAT_UNKNOWN;
    bool                        converting  = false;
    bool                        convertBroken = false;   // shader could not be built
    bool                        forceConvert = false;    // test hook

    // conversion resources
    ID3D11Texture2D*            nativeCopy  = nullptr;
    ID3D11ShaderResourceView*   nativeSrv   = nullptr;
    ID3D11VertexShader*         vs          = nullptr;
    ID3D11PixelShader*          ps          = nullptr;
    ID3D11Buffer*               cb          = nullptr;
    ID3D11SamplerState*         sampler     = nullptr;

    unsigned long long          frames      = 0;
    unsigned long long          polls       = 0;   // Poll() calls
    unsigned long long          emptyPolls  = 0;   // Poll() calls that found nothing
    LARGE_INTEGER               freq        = { 0, 0 };
    LARGE_INTEGER               startQpc    = { 0, 0 };
    double                      firstFrameMs = -1.0;
};

State g;

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

int RectW(const RECT& r) { return static_cast<int>(r.right - r.left); }
int RectH(const RECT& r) { return static_cast<int>(r.bottom - r.top); }

bool ClientSize(HWND hwnd, int* w, int* h)
{
    RECT rc = { 0, 0, 0, 0 };
    if (!GetClientRect(hwnd, &rc)) return false;
    *w = RectW(rc);
    *h = RectH(rc);
    return (*w > 0 && *h > 0);
}

void ReleaseAll()
{
#define REL(p) do { if (p) { (p)->Release(); (p) = nullptr; } } while (0)
    REL(g.result);
    REL(g.nativeSrv);
    REL(g.nativeCopy);
    REL(g.vs);
    REL(g.ps);
    REL(g.cb);
    REL(g.sampler);
    REL(g.session);
    REL(g.pool);
    REL(g.item);
    REL(g.rtDevice);
    REL(g.context);
    REL(g.device);
#undef REL
}

// ---------------------------------------------------------------------------
// Shader: full-screen triangle, native surface -> 8-bit BGRA
// ---------------------------------------------------------------------------

const char* kShaderSrc = R"HLSL(
cbuffer Params : register(b0)
{
    float g_exposure;      // multiplier applied to linear values
    uint  g_inputIsPQ;     // 1 when the source is PQ (HDR10 / R10G10B10A2)
    uint  g_passthrough;   // 1 => copy the sample unchanged (test hook)
    uint  g_pad0;
};

struct VSOut
{
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

VSOut VSMain(uint id : SV_VertexID)
{
    VSOut o;
    float2 uv = float2((id << 1) & 2, id & 2);
    o.uv  = uv;
    o.pos = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return o;
}

// Inverse SMPTE ST 2084 (PQ) EOTF: 0..1 code value -> 0..1 of 10000 nits.
float3 PQInvEOTF(float3 n)
{
    const float m1 = 0.1593017578125;
    const float m2 = 78.84375;
    const float c1 = 0.8359375;
    const float c2 = 18.8515625;
    const float c3 = 18.6875;
    float3 p = pow(saturate(n), 1.0 / m2);
    float3 num = max(p - c1, 0.0.xxx);
    float3 den = c2 - c3 * p;
    return pow(num / max(den, 1e-6.xxx), 1.0 / m1);
}

float3 LinToSrgb(float3 c)
{
    c = saturate(c);
    float3 lo = c * 12.92;
    float3 hi = 1.055 * pow(c, 1.0 / 2.4) - 0.055;
    return (c <= 0.0031308.xxx) ? lo : hi;
}

Texture2D<float4> Src  : register(t0);
SamplerState      Samp : register(s0);

float4 PSMain(VSOut i) : SV_Target
{
    float4 s = Src.Sample(Samp, i.uv);

    if (g_passthrough)
    {
        // Test hook: identity copy so the conversion pipeline can be compared
        // against a plain CopyResource.
        return float4(s.rgb, s.a);
    }

    float3 linNits;
    if (g_inputIsPQ)
    {
        // PQ code values are absolute: 1.0 == 10000 nits.
        linNits = PQInvEOTF(s.rgb) * 10000.0;
    }
    else
    {
        // scRGB / FP16: 1.0 == 80 nits reference white.
        linNits = max(s.rgb, 0.0.xxx) * 80.0;
    }

    // Map so that 80 nits of HDR lands on SDR white, then clip.
    float3 c = (linNits / 80.0) * g_exposure;
    return float4(LinToSrgb(c), 1.0);
}
)HLSL";

bool CompileShader(const char* entry, const char* target, ID3DBlob** blob)
{
    ID3DBlob* err = nullptr;
    UINT flags = D3DCOMPILE_OPTIMIZATION_LEVEL3;
    HRESULT hr = D3DCompile(kShaderSrc, strlen(kShaderSrc), "wgc_convert",
                            nullptr, nullptr, entry, target, flags, 0, blob, &err);
    if (FAILED(hr)) {
        LogLine("D3DCompile(%s/%s) failed hr=0x%08lX %s", entry, target,
                static_cast<unsigned long>(hr),
                err ? static_cast<const char*>(err->GetBufferPointer()) : "");
        if (err) err->Release();
        return false;
    }
    if (err) err->Release();
    return true;
}

bool BuildConverter()
{
    if (g.vs && g.ps) return true;

    ID3DBlob* vsBlob = nullptr;
    ID3DBlob* psBlob = nullptr;

    if (!CompileShader("VSMain", "vs_5_0", &vsBlob)) return false;
    if (!CompileShader("PSMain", "ps_5_0", &psBlob)) { vsBlob->Release(); return false; }

    HRESULT hr = g.device->CreateVertexShader(vsBlob->GetBufferPointer(),
                                              vsBlob->GetBufferSize(), nullptr, &g.vs);
    if (FAILED(hr)) { LogHr("CreateVertexShader", hr); vsBlob->Release(); psBlob->Release(); return false; }
    vsBlob->Release();

    hr = g.device->CreatePixelShader(psBlob->GetBufferPointer(),
                                     psBlob->GetBufferSize(), nullptr, &g.ps);
    if (FAILED(hr)) { LogHr("CreatePixelShader", hr); psBlob->Release(); return false; }
    psBlob->Release();

    D3D11_BUFFER_DESC bd = {};
    bd.ByteWidth      = 16;
    bd.Usage          = D3D11_USAGE_DYNAMIC;
    bd.BindFlags      = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = g.device->CreateBuffer(&bd, nullptr, &g.cb);
    if (FAILED(hr)) { LogHr("CreateBuffer(constant)", hr); return false; }

    D3D11_SAMPLER_DESC sd = {};
    sd.Filter         = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU       = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.AddressV       = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.AddressW       = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.MaxLOD         = D3D11_FLOAT32_MAX;
    hr = g.device->CreateSamplerState(&sd, &g.sampler);
    if (FAILED(hr)) { LogHr("CreateSamplerState", hr); return false; }

    LogLine("HDR->BGRA converter built (D3DCompile present)");
    return true;
}

void EnsureResultTexture(int w, int h, DXGI_FORMAT fmt, UINT bind)
{
    if (g.result) {
        D3D11_TEXTURE2D_DESC d = {};
        g.result->GetDesc(&d);
        if (static_cast<int>(d.Width) == w && static_cast<int>(d.Height) == h &&
            d.Format == fmt && (d.BindFlags & bind) == bind) {
            return; // reuse
        }
        g.result->Release();
        g.result = nullptr;
    }
    D3D11_TEXTURE2D_DESC d = {};
    d.Width = static_cast<UINT>(w);
    d.Height = static_cast<UINT>(h);
    d.MipLevels = 1;
    d.ArraySize = 1;
    d.Format = fmt;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = bind;
    HRESULT hr = g.device->CreateTexture2D(&d, nullptr, &g.result);
    if (FAILED(hr)) { LogHr("CreateTexture2D(result)", hr); g.result = nullptr; }
}

void EnsureNativeCopy(int w, int h, DXGI_FORMAT fmt)
{
    if (g.nativeCopy) {
        D3D11_TEXTURE2D_DESC d = {};
        g.nativeCopy->GetDesc(&d);
        if (static_cast<int>(d.Width) == w && static_cast<int>(d.Height) == h && d.Format == fmt) {
            return;
        }
        if (g.nativeSrv) { g.nativeSrv->Release(); g.nativeSrv = nullptr; }
        g.nativeCopy->Release();
        g.nativeCopy = nullptr;
    }
    D3D11_TEXTURE2D_DESC d = {};
    d.Width = static_cast<UINT>(w);
    d.Height = static_cast<UINT>(h);
    d.MipLevels = 1;
    d.ArraySize = 1;
    d.Format = fmt;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    HRESULT hr = g.device->CreateTexture2D(&d, nullptr, &g.nativeCopy);
    if (FAILED(hr)) { LogHr("CreateTexture2D(nativeCopy)", hr); g.nativeCopy = nullptr; return; }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvd = {};
    srvd.Format = fmt;
    srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvd.Texture2D.MipLevels = 1;
    hr = g.device->CreateShaderResourceView(g.nativeCopy, &srvd, &g.nativeSrv);
    if (FAILED(hr)) LogHr("CreateShaderResourceView", hr);
}

bool IsBgra8(DXGI_FORMAT f)
{
    return f == DXGI_FORMAT_B8G8R8A8_UNORM || f == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
}

// R10G10B10A2 out of WGC is HDR10, i.e. PQ-encoded, not linear.
bool IsPqLike(DXGI_FORMAT f)
{
    return f == DXGI_FORMAT_R10G10B10A2_UNORM;
}

} // namespace

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

namespace wgc {

void SetLogPath(const wchar_t* path)
{
    if (g_log) { fclose(g_log); g_log = nullptr; }
    g_logPath = path;
}

void ForceConversion(bool on) { g.forceConvert = on; }
bool ForceConversionActive()  { return g.forceConvert; }

bool Started()             { return g.session != nullptr; }
bool IsConverting()        { return g.converting; }
DXGI_FORMAT NativeFormat() { return g.nativeFmt; }
unsigned long long FrameCount() { return g.frames; }
double StartToFirstFrameMs()    { return g.firstFrameMs; }
const char* LastError()    { return g_lastError; }

ID3D11Device*        Device()  { return g.device; }
ID3D11DeviceContext* Context() { return g.context; }
ID3D11Texture2D*     Texture() { return g.result; }
int                  Width()   { return g.width; }
int                  Height()  { return g.height; }
DXGI_FORMAT          Format()  { return g.resultFmt; }

bool Start(HWND hwnd)
{
    if (!hwnd) { SetLastError_("Start: null HWND"); return false; }
    if (g.session && g.hwnd == hwnd) {
        LogLine("Start: already capturing this HWND, idempotent no-op");
        return true;
    }
    if (g.session) { LogLine("Start: different HWND, stopping previous session"); Stop(); }

    LogLine("=== Start hwnd=%p ===", reinterpret_cast<void*>(hwnd));
    g_lastError[0] = 0;
    g.hwnd = hwnd;
    QueryPerformanceFrequency(&g.freq);
    g.firstFrameMs = -1.0;

    if (!g.roInit) {
        HRESULT hr = RoInitialize(RO_INIT_MULTITHREADED);
        if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) {
            LogHr("RoInitialize", hr);
            SetLastError_("RoInitialize failed hr=0x%08lX", static_cast<unsigned long>(hr));
            return false;
        }
        if (hr == RPC_E_CHANGED_MODE) LogLine("RoInitialize: RPC_E_CHANGED_MODE (apartment already set)");
        g.roInit = true;
    }

    int cw = 0, ch = 0;
    if (!ClientSize(hwnd, &cw, &ch)) {
        SetLastError_("window has an empty client rect");
        return false;
    }
    LogLine("client size %dx%d", cw, ch);

    // ---- D3D11 device -----------------------------------------------------
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
                                   nullptr, 0, D3D11_SDK_VERSION,
                                   &g.device, nullptr, &g.context);
    if (FAILED(hr)) {
        LogHr("D3D11CreateDevice(hardware)", hr);
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags,
                               nullptr, 0, D3D11_SDK_VERSION,
                               &g.device, nullptr, &g.context);
        if (FAILED(hr)) {
            LogHr("D3D11CreateDevice(WARP)", hr);
            SetLastError_("D3D11CreateDevice failed hr=0x%08lX", static_cast<unsigned long>(hr));
            return false;
        }
        LogLine("using WARP device");
    }

    // ---- WinRT wrapper around the IDXGIDevice ------------------------------
    {
        IDXGIDevice* dxgiDevice = nullptr;
        hr = g.device->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgiDevice));
        if (FAILED(hr)) { LogHr("QI IDXGIDevice", hr); SetLastError_("no IDXGIDevice"); return false; }

        HMODULE d3d11 = PvrLoadLibrary("d3d11.dll");
        if (!d3d11) { dxgiDevice->Release(); SetLastError_("LoadLibrary d3d11.dll failed"); return false; }

        PFN_CreateDirect3D11DeviceFromDXGIDevice pfn =
            reinterpret_cast<PFN_CreateDirect3D11DeviceFromDXGIDevice>(
                GetProcAddress(d3d11, "CreateDirect3D11DeviceFromDXGIDevice"));
        if (!pfn) {
            dxgiDevice->Release();
            SetLastError_("CreateDirect3D11DeviceFromDXGIDevice not exported by d3d11.dll");
            return false;
        }

        IInspectable* insp = nullptr;
        hr = pfn(dxgiDevice, &insp);
        dxgiDevice->Release();
        if (FAILED(hr) || !insp) {
            LogHr("CreateDirect3D11DeviceFromDXGIDevice", hr);
            SetLastError_("CreateDirect3D11DeviceFromDXGIDevice hr=0x%08lX", static_cast<unsigned long>(hr));
            return false;
        }
        hr = insp->QueryInterface(__uuidof(AD3D::IDirect3DDevice), reinterpret_cast<void**>(&g.rtDevice));
        insp->Release();
        if (FAILED(hr)) {
            LogHr("QI IDirect3DDevice", hr);
            SetLastError_("QI IDirect3DDevice hr=0x%08lX", static_cast<unsigned long>(hr));
            return false;
        }
    }

    // ---- capture item -----------------------------------------------------
    {
        HSTRING cls = nullptr;
        hr = WindowsCreateString(L"Windows.Graphics.Capture.GraphicsCaptureItem",
                                 static_cast<UINT32>(wcslen(L"Windows.Graphics.Capture.GraphicsCaptureItem")), &cls);
        if (FAILED(hr)) { LogHr("WindowsCreateString(GraphicsCaptureItem)", hr); return false; }

        IGraphicsCaptureItemInterop* interop = nullptr;
        hr = RoGetActivationFactory(cls, __uuidof(IGraphicsCaptureItemInterop),
                                    reinterpret_cast<void**>(&interop));
        WindowsDeleteString(cls);
        if (FAILED(hr)) {
            LogHr("RoGetActivationFactory(IGraphicsCaptureItemInterop)", hr);
            SetLastError_("no GraphicsCaptureItem interop hr=0x%08lX", static_cast<unsigned long>(hr));
            return false;
        }

        hr = interop->CreateForWindow(hwnd, __uuidof(ACap::IGraphicsCaptureItem),
                                      reinterpret_cast<void**>(&g.item));
        interop->Release();
        if (FAILED(hr) || !g.item) {
            LogHr("CreateForWindow", hr);
            SetLastError_("CreateForWindow hr=0x%08lX", static_cast<unsigned long>(hr));
            return false;
        }
    }

    // ---- frame pool -------------------------------------------------------
    {
        HSTRING cls = nullptr;
        hr = WindowsCreateString(L"Windows.Graphics.Capture.Direct3D11CaptureFramePool",
                                 static_cast<UINT32>(wcslen(L"Windows.Graphics.Capture.Direct3D11CaptureFramePool")), &cls);
        if (FAILED(hr)) { LogHr("WindowsCreateString(FramePool)", hr); return false; }

        ACap::IDirect3D11CaptureFramePoolStatics2* statics2 = nullptr;
        hr = RoGetActivationFactory(cls, __uuidof(ACap::IDirect3D11CaptureFramePoolStatics2),
                                    reinterpret_cast<void**>(&statics2));
        WindowsDeleteString(cls);
        if (FAILED(hr)) {
            LogHr("RoGetActivationFactory(IDirect3D11CaptureFramePoolStatics2)", hr);
            SetLastError_("no FramePoolStatics2 hr=0x%08lX", static_cast<unsigned long>(hr));
            return false;
        }

        // The item size is the surface WGC actually produces, which is NOT the
        // client rect (it includes the extended DWM frame).  Creating the pool
        // with the wrong size forces a Recreate on the very first frame.
        ABI::Windows::Graphics::SizeInt32 size;
        size.Width  = cw;
        size.Height = ch;
        ABI::Windows::Graphics::SizeInt32 itemSize;
        itemSize.Width = 0;
        itemSize.Height = 0;
        if (SUCCEEDED(g.item->get_Size(&itemSize)) && itemSize.Width > 0 && itemSize.Height > 0) {
            LogLine("item size %dx%d (client was %dx%d)", itemSize.Width, itemSize.Height, cw, ch);
            size = itemSize;
        } else {
            LogLine("get_Size failed; falling back to client size %dx%d", cw, ch);
        }

        hr = statics2->CreateFreeThreaded(g.rtDevice,
                                          ADX::DirectXPixelFormat_B8G8R8A8UIntNormalized,
                                          2, size, &g.pool);
        statics2->Release();
        if (FAILED(hr) || !g.pool) {
            LogHr("CreateFreeThreaded", hr);
            SetLastError_("CreateFreeThreaded hr=0x%08lX", static_cast<unsigned long>(hr));
            return false;
        }
        g.width  = size.Width;
        g.height = size.Height;
    }

    // ---- session ----------------------------------------------------------
    {
        hr = g.pool->CreateCaptureSession(g.item, &g.session);
        if (FAILED(hr) || !g.session) {
            LogHr("CreateCaptureSession", hr);
            SetLastError_("CreateCaptureSession hr=0x%08lX", static_cast<unsigned long>(hr));
            return false;
        }

        // Best-effort: no cursor, no yellow capture border (Win11 22H2+).
        ACap::IGraphicsCaptureSession2* s2 = nullptr;
        if (SUCCEEDED(g.session->QueryInterface(__uuidof(ACap::IGraphicsCaptureSession2),
                                                reinterpret_cast<void**>(&s2)))) {
            hr = s2->put_IsCursorCaptureEnabled(FALSE);
            if (FAILED(hr)) LogHr("put_IsCursorCaptureEnabled", hr);
            s2->Release();
        }
        ACap::IGraphicsCaptureSession3* s3 = nullptr;
        if (SUCCEEDED(g.session->QueryInterface(__uuidof(ACap::IGraphicsCaptureSession3),
                                                reinterpret_cast<void**>(&s3)))) {
            hr = s3->put_IsBorderRequired(FALSE);
            if (FAILED(hr)) LogHr("put_IsBorderRequired", hr);
            else LogLine("yellow capture border suppressed");
            s3->Release();
        }

        hr = g.session->StartCapture();
        if (FAILED(hr)) {
            LogHr("StartCapture", hr);
            SetLastError_("StartCapture hr=0x%08lX", static_cast<unsigned long>(hr));
            return false;
        }
    }

    QueryPerformanceCounter(&g.startQpc);
    g.frames = 0;
    LogLine("Start OK %dx%d", g.width, g.height);
    return true;
}

void Stop()
{
    if (g.session || g.pool || g.item)
        LogLine("Stop (frames=%llu polls=%llu empty=%llu)", g.frames, g.polls, g.emptyPolls);
    ReleaseAll();
    g.converting    = false;
    g.convertBroken = false;
    g.nativeFmt     = DXGI_FORMAT_UNKNOWN;
    g.resultFmt     = DXGI_FORMAT_UNKNOWN;
    g.width = g.height = 0;
    g.hwnd = nullptr;
    g.frames = 0;
    g.polls = 0;
    g.emptyPolls = 0;
    g.firstFrameMs = -1.0;
}

bool Poll()
{
    if (!g.pool || !g.session) return false;

    ACap::IDirect3D11CaptureFrame* frame = nullptr;
    HRESULT hr = g.pool->TryGetNextFrame(&frame);
    if (FAILED(hr)) { LogHr("TryGetNextFrame", hr); return false; }
    g.polls++;
    if (!frame) { g.emptyPolls++; return false; } // nothing waiting

    bool received = false;

    // ---- content size ------------------------------------------------
    ABI::Windows::Graphics::SizeInt32 cs;
    cs.Width = g.width;
    cs.Height = g.height;
    HRESULT hrSize = frame->get_ContentSize(&cs);
    if (FAILED(hrSize)) {
        LogHr("get_ContentSize", hrSize);
    } else if (cs.Width != g.width || cs.Height != g.height) {
        LogLine("ContentSize %dx%d -> %dx%d, recreating frame pool",
                g.width, g.height, cs.Width, cs.Height);
        hr = g.pool->Recreate(g.rtDevice,
                              ADX::DirectXPixelFormat_B8G8R8A8UIntNormalized,
                              2, cs);
        if (FAILED(hr)) {
            LogHr("Recreate", hr);
        } else {
            g.width  = cs.Width;
            g.height = cs.Height;
            // the dequeued frame belongs to the old pool -> drop it
            frame->Release();
            return false;
        }
    }

    // ---- surface -> ID3D11Texture2D ---------------------------------
    AD3D::IDirect3DSurface* surface = nullptr;
    hr = frame->get_Surface(&surface);
    if (FAILED(hr) || !surface) {
        LogHr("get_Surface", hr);
        frame->Release();
        return false;
    }

    IDirect3DDxgiInterfaceAccess* access = nullptr;
    hr = surface->QueryInterface(__uuidof(IDirect3DDxgiInterfaceAccess),
                                 reinterpret_cast<void**>(&access));
    if (FAILED(hr) || !access) {
        LogHr("QI IDirect3DDxgiInterfaceAccess", hr);
        surface->Release();
        frame->Release();
        return false;
    }

    ID3D11Texture2D* src = nullptr;
    hr = access->GetInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&src));
    access->Release();
    surface->Release();
    if (FAILED(hr) || !src) {
        LogHr("GetInterface(ID3D11Texture2D)", hr);
        frame->Release();
        return false;
    }

    D3D11_TEXTURE2D_DESC desc = {};
    src->GetDesc(&desc);
    const int w = static_cast<int>(desc.Width);
    const int h = static_cast<int>(desc.Height);

    if (w != g.width || h != g.height) {
        g.width = w;
        g.height = h;
        LogLine("frame size %dx%d", w, h);
    }

    // ---- copy / convert ---------------------------------------------
    if (IsBgra8(desc.Format) && !g.forceConvert) {
        EnsureResultTexture(w, h, DXGI_FORMAT_B8G8R8A8_UNORM,
                            D3D11_BIND_SHADER_RESOURCE);
        if (g.result) {
            g.context->CopyResource(g.result, src);
            g.resultFmt   = DXGI_FORMAT_B8G8R8A8_UNORM;
            g.nativeFmt   = desc.Format;
            g.converting  = false;
            received = true;
        }
    } else {
        g.nativeFmt = desc.Format;
        bool ok = false;
        if (!g.convertBroken && BuildConverter()) {
            EnsureNativeCopy(w, h, desc.Format);
            EnsureResultTexture(w, h, DXGI_FORMAT_B8G8R8A8_UNORM,
                                D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE);
            if (g.nativeCopy && g.nativeSrv && g.result) {
                g.context->CopyResource(g.nativeCopy, src);

                D3D11_MAPPED_SUBRESOURCE mapped = {};
                if (SUCCEEDED(g.context->Map(g.cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
                    struct { float exposure; unsigned int isPQ; unsigned int passthrough; unsigned int p0; } params;
                    params.exposure = 1.0f;
                    params.isPQ = IsPqLike(desc.Format) ? 1u : 0u;
                    params.passthrough = (g.forceConvert && IsBgra8(desc.Format)) ? 1u : 0u;
                    params.p0 = 0;
                    memcpy(mapped.pData, &params, sizeof(params));
                    g.context->Unmap(g.cb, 0);
                }

                ID3D11RenderTargetView* rtv = nullptr;
                if (SUCCEEDED(g.device->CreateRenderTargetView(g.result, nullptr, &rtv))) {
                    ID3D11ShaderResourceView* srv = g.nativeSrv;
                    ID3D11Buffer* cb = g.cb;
                    ID3D11SamplerState* smp = g.sampler;
                    D3D11_VIEWPORT vp = { 0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f };

                    g.context->IASetInputLayout(nullptr);
                    g.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                    g.context->VSSetShader(g.vs, nullptr, 0);
                    g.context->PSSetShader(g.ps, nullptr, 0);
                    g.context->PSSetShaderResources(0, 1, &srv);
                    g.context->PSSetSamplers(0, 1, &smp);
                    g.context->PSSetConstantBuffers(0, 1, &cb);
                    g.context->OMSetRenderTargets(1, &rtv, nullptr);
                    g.context->RSSetViewports(1, &vp);
                    g.context->Draw(3, 0);

                    ID3D11ShaderResourceView* nullSrv = nullptr;
                    g.context->PSSetShaderResources(0, 1, &nullSrv);
                    ID3D11RenderTargetView* nullRtv = nullptr;
                    g.context->OMSetRenderTargets(1, &nullRtv, nullptr);

                    rtv->Release();
                    ok = true;
                } else {
                    LogLine("CreateRenderTargetView failed");
                }
            }
            if (ok) {
                g.resultFmt  = DXGI_FORMAT_B8G8R8A8_UNORM;
                g.converting = true;
                received = true;
            }
        }

        if (!ok) {
            // No shader: hand back the native texture so the caller can deal with it.
            if (!g.convertBroken) {
                g.convertBroken = true;
                LogLine("CONVERSION UNAVAILABLE: reporting native format 0x%08X instead of BGRA",
                        static_cast<unsigned>(desc.Format));
            }
            EnsureResultTexture(w, h, desc.Format, D3D11_BIND_SHADER_RESOURCE);
            if (g.result) {
                g.context->CopyResource(g.result, src);
                g.resultFmt  = desc.Format;
                g.converting = false;
                received = true;
            }
        }
    }

    // ---- release the pool buffer ASAP --------------------------------
    // The copy/draw is queued on the immediate context; flush so the command
    // reaches the GPU before the pool is allowed to recycle this buffer.
    if (received) g.context->Flush();
    frame->Release();
    src->Release();

    if (received) {
        if (g.frames == 0) {
            LARGE_INTEGER now;
            QueryPerformanceCounter(&now);
            g.firstFrameMs = 1000.0 * static_cast<double>(now.QuadPart - g.startQpc.QuadPart)
                                        / static_cast<double>(g.freq.QuadPart);
            LogLine("first frame: %.2f ms, %dx%d, native=0x%08X result=0x%08X converting=%d",
                    g.firstFrameMs, g.width, g.height,
                    static_cast<unsigned>(g.nativeFmt), static_cast<unsigned>(g.resultFmt),
                    g.converting ? 1 : 0);
        }
        g.frames++;
    }
    return received;
}

} // namespace wgc
