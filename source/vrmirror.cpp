// vrmirror.exe - grab SteamVR's composited mirror texture and save it as BMP.
//
// This is the closest thing to a headset screenshot that is available to a
// program: the mirror is produced by the compositor AFTER composition and is the
// same frame that then goes through the encoder and the wireless link to the
// panels. It is not a readback of the panels themselves, but it does prove the
// layer we submitted survived composition (position, eye assignment, colour),
// which "xrEndFrame returned 0" does not.
//
// We load openvr_api.dll dynamically and resolve the flat C exports, so the
// header is used only for types and vtable layout.
//
// USABILITY NOTE - the mirror texture is only *refreshed* while the compositor
// has a consumer; with nothing displaying it happily returns the same stale
// buffer every call. A saved BMP therefore proves nothing on its own.
//
//   vrmirror.exe [--wait ms] [--out prefix]
//       One grab per eye, save <prefix>_eye0.bmp / _eye1.bmp. exit 0 / 2.
//
//   vrmirror.exe --live <seconds> [--out prefix] [--min-change pct] [--poll ms]
//       Poll the mirror (default every 100 ms) and only accept a frame that
//       actually *changed*. Each poll reads a 128x128 downsample of the mirror
//       (GPU pass) so the comparison is O(1) - 16384 pixels - instead of
//       2480x2480. A grab is live when more than <pct> of the sampled pixels
//       changed (default 0.5 %). On the first live grab it saves
//       <prefix>_live.bmp (eye 0) + <prefix>_live_eye1.bmp (eye 1) and exits 0.
//       If nothing ever moves it writes nothing and exits 5, so a harness can
//       tell "no proof" from "crashed" (1) or "no frames" (2).
//
// Every mode prints the mean luminance of the frame it looked at: a flat
// blue-grey backbuffer (~ constant luma, zero change) is the tell that nothing
// was composited.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include <d3d11.h>
#include <dxgi1_6.h>
#include "third_party/openvr.h"

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

typedef uint32_t (*PFN_InitInternal2)(vr::EVRInitError*, vr::EVRApplicationType, const char*);
typedef uint32_t (*PFN_InitInternal)(vr::EVRInitError*, vr::EVRApplicationType);
typedef void* (*PFN_GetGenericInterface)(const char*, vr::EVRInitError*);
typedef void (*PFN_ShutdownInternal)();

// d3dcompiler is loaded by hand so the tool keeps linking without an SDK lib.
typedef HRESULT(WINAPI* PFN_D3DCompile)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*,
                                        LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);

static const int DS = 128;   // downsample edge for the liveness comparison
static const int DS_BYTES = 128 * 128 * 4;

struct GrabInfo
{
    int ok = 0;
    UINT w = 0;
    UINT h = 0;
    UINT fmt = 0;
    double luma = 0.0;
};

// ---------------------------------------------------------------------------
// luminance helpers (BGRA8 byte order from the mirror; R/B depend on format)
// ---------------------------------------------------------------------------
static inline double px_luma(const BYTE* p, int bgra)
{
    double c0 = p[0], c1 = p[1], c2 = p[2];
    return bgra ? (0.114 * c0 + 0.587 * c1 + 0.299 * c2) : (0.299 * c0 + 0.587 * c1 + 0.114 * c2);
}

static double luma_of_sample(const BYTE* px, int bgra)
{
    double acc = 0.0;
    for (int i = 0; i < DS * DS; i++)
        acc += px_luma(px + i * 4, bgra);
    return acc / (double)(DS * DS);
}

// percentage of the 128x128 samples that moved by more than 2/255 in any channel
static double diff_pct(const BYTE* a, const BYTE* b)
{
    int changed = 0;
    for (int i = 0; i < DS * DS; i++)
    {
        int d0 = (int)a[i * 4 + 0] - (int)b[i * 4 + 0];
        int d1 = (int)a[i * 4 + 1] - (int)b[i * 4 + 1];
        int d2 = (int)a[i * 4 + 2] - (int)b[i * 4 + 2];
        if (d0 > 2 || d0 < -2 || d1 > 2 || d1 < -2 || d2 > 2 || d2 < -2)
            changed++;
    }
    return 100.0 * (double)changed / (double)(DS * DS);
}

// ---------------------------------------------------------------------------
// full-resolution BMP writer (unchanged layout, plus a mean-luminance number)
// ---------------------------------------------------------------------------
static GrabInfo write_bmp(const char* path, ID3D11Texture2D* tex, ID3D11Device* dev,
                          ID3D11DeviceContext* ctx)
{
    GrabInfo gi;
    D3D11_TEXTURE2D_DESC d;
    tex->GetDesc(&d);
    gi.w = d.Width;
    gi.h = d.Height;
    gi.fmt = (UINT)d.Format;

    D3D11_TEXTURE2D_DESC sd = d;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.BindFlags = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    sd.MiscFlags = 0;
    sd.ArraySize = 1;
    sd.MipLevels = 1;

    ID3D11Texture2D* staging = NULL;
    if (FAILED(dev->CreateTexture2D(&sd, NULL, &staging)))
    {
        printf("  staging creation failed (%ux%u fmt %u)\n", d.Width, d.Height, d.Format);
        return gi;
    }
    D3D11_BOX box = {0, 0, 0, d.Width, d.Height, 1};
    ctx->CopySubresourceRegion(staging, 0, 0, 0, 0, tex, 0, &box);

    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(ctx->Map(staging, 0, D3D11_MAP_READ, 0, &m)))
    {
        printf("  map failed\n");
        staging->Release();
        return gi;
    }

    // mirror textures are typically B8G8R8A8; accept that and R8G8B8A8 by swapping
    int bgra = (d.Format == DXGI_FORMAT_B8G8R8A8_UNORM || d.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB);
    DWORD rowBytes = d.Width * 4;
    DWORD imgBytes = rowBytes * d.Height;

    BITMAPFILEHEADER fh = {};
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    fh.bfSize = fh.bfOffBits + imgBytes;
    BITMAPINFOHEADER ih = {};
    ih.biSize = sizeof(BITMAPINFOHEADER);
    ih.biWidth = (LONG)d.Width;
    ih.biHeight = -(LONG)d.Height;
    ih.biPlanes = 1;
    ih.biBitCount = 32;
    ih.biCompression = BI_RGB;

    FILE* f = fopen(path, "wb");
    if (!f)
    {
        printf("  cannot open %s for write\n", path);
        ctx->Unmap(staging, 0);
        staging->Release();
        return gi;
    }
    fwrite(&fh, sizeof(fh), 1, f);
    fwrite(&ih, sizeof(ih), 1, f);

    // sample every pixel for luma while the rows are already in cache
    double lacc = 0.0;
    for (UINT y = 0; y < d.Height; y++)
    {
        const BYTE* src = (const BYTE*)m.pData + (size_t)y * m.RowPitch;
        if (bgra)
        {
            fwrite(src, rowBytes, 1, f);
        }
        else
        {
            for (UINT x = 0; x < d.Width; x++)
            {
                BYTE px[4] = {src[x * 4 + 2], src[x * 4 + 1], src[x * 4 + 0], 255};
                fwrite(px, 4, 1, f);
            }
        }
        for (UINT x = 0; x < d.Width; x++)
            lacc += px_luma(src + (size_t)x * 4, bgra);
    }
    fclose(f);
    gi.luma = lacc / ((double)d.Width * (double)d.Height);
    gi.ok = 1;
    printf("  wrote %s  %ux%u  fmt=%u  %s  mean luma %.1f\n", path, d.Width, d.Height, d.Format,
           bgra ? "BGRX" : "RGBA->BGRX", gi.luma);

    ctx->Unmap(staging, 0);
    staging->Release();
    return gi;
}

// ---------------------------------------------------------------------------
// 128x128 liveness downsampler
//   shader path : one 3-vertex draw, 16 bilinear taps per output pixel, then a
//                 64 KB readback. Independent of mirror resolution.
//   cpu fallback: if d3dcompiler is unavailable, staging-copy the full texture
//                 and point-sample it down to 128x128 (only used as a fallback).
// ---------------------------------------------------------------------------
struct Down
{
    ID3D11Texture2D* rt = NULL;
    ID3D11RenderTargetView* rtv = NULL;
    ID3D11Texture2D* st = NULL;
    ID3D11VertexShader* vs = NULL;
    ID3D11PixelShader* ps = NULL;
    ID3D11SamplerState* smp = NULL;
    ID3D11RasterizerState* rs = NULL;
    int shader_ok = 0;
    ID3D11Texture2D* big_stage = NULL;   // fallback readback target
    UINT big_w = 0, big_h = 0;
    DXGI_FORMAT big_fmt = DXGI_FORMAT_UNKNOWN;
};

static const char* kHLSL =
    "Texture2D g_tex : register(t0);\n"
    "SamplerState g_smp : register(s0);\n"
    "struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };\n"
    "VSOut VSMain(uint id : SV_VertexID) {\n"
    "    float2 p;\n"
    "    p.x = (id == 1) ? 3.0 : -1.0;\n"
    "    p.y = (id == 2) ? 3.0 : -1.0;\n"
    "    VSOut o;\n"
    "    o.pos = float4(p, 0.0, 1.0);\n"
    "    o.uv  = p * 0.5 + 0.5;\n"
    "    return o;\n"
    "}\n"
    "float4 PSMain(VSOut i) : SV_Target {\n"
    "    float2 stp = 1.0 / 128.0;\n"
    "    float4 acc = 0;\n"
    "    [unroll] for (int y = 0; y < 4; ++y)\n"
    "    [unroll] for (int x = 0; x < 4; ++x) {\n"
    "        float2 off = (float2(x, y) + 0.5) / 4.0 - 0.5;\n"
    "        acc += g_tex.Sample(g_smp, i.uv + off * stp);\n"
    "    }\n"
    "    return acc * (1.0 / 16.0);\n"
    "}\n";

static int down_init(Down& dn, ID3D11Device* dev)
{
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = DS;
    td.Height = DS;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET;
    if (FAILED(dev->CreateTexture2D(&td, NULL, &dn.rt)))
    {
        printf("downsample: render target creation failed\n");
        return 0;
    }
    if (FAILED(dev->CreateRenderTargetView(dn.rt, NULL, &dn.rtv)))
    {
        printf("downsample: rtv creation failed\n");
        return 0;
    }
    D3D11_TEXTURE2D_DESC sd = td;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.BindFlags = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(dev->CreateTexture2D(&sd, NULL, &dn.st)))
    {
        printf("downsample: staging creation failed\n");
        return 0;
    }

    HMODULE dc = LoadLibraryA("d3dcompiler_47.dll");
    if (!dc)
    {
        printf("downsample: d3dcompiler_47.dll missing - using full-readback fallback\n");
        return 1;
    }
    PFN_D3DCompile compile = (PFN_D3DCompile)GetProcAddress(dc, "D3DCompile");
    if (!compile)
    {
        printf("downsample: D3DCompile missing - using full-readback fallback\n");
        return 1;
    }

    ID3DBlob* vsb = NULL;
    ID3DBlob* psb = NULL;
    ID3DBlob* err = NULL;
    HRESULT hr = compile(kHLSL, strlen(kHLSL), "mirlive.hlsl", NULL, NULL, "VSMain", "vs_5_0", 0, 0, &vsb, &err);
    if (FAILED(hr) || !vsb)
    {
        printf("downsample: VS compile failed 0x%08lx %s\n", (unsigned long)hr, err ? (char*)err->GetBufferPointer() : "");
        if (err) err->Release();
        return 1;
    }
    if (err) { err->Release(); err = NULL; }
    hr = compile(kHLSL, strlen(kHLSL), "mirlive.hlsl", NULL, NULL, "PSMain", "ps_5_0", 0, 0, &psb, &err);
    if (FAILED(hr) || !psb)
    {
        printf("downsample: PS compile failed 0x%08lx %s\n", (unsigned long)hr, err ? (char*)err->GetBufferPointer() : "");
        vsb->Release();
        if (err) err->Release();
        return 1;
    }
    if (err) err->Release();

    hr = dev->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), NULL, &dn.vs);
    vsb->Release();
    if (FAILED(hr)) { printf("downsample: CreateVertexShader 0x%08lx\n", (unsigned long)hr); psb->Release(); return 1; }
    hr = dev->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), NULL, &dn.ps);
    psb->Release();
    if (FAILED(hr)) { printf("downsample: CreatePixelShader 0x%08lx\n", (unsigned long)hr); return 1; }

    D3D11_SAMPLER_DESC smd = {};
    smd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    smd.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    smd.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    smd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    smd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    smd.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(dev->CreateSamplerState(&smd, &dn.smp)))
    {
        printf("downsample: sampler creation failed\n");
        return 1;
    }

    // the fullscreen triangle is wound counter-clockwise in clip space, which the
    // default rasterizer culls; the whole pass then writes nothing
    D3D11_RASTERIZER_DESC rd = {};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    if (FAILED(dev->CreateRasterizerState(&rd, &dn.rs)))
    {
        printf("downsample: rasterizer state creation failed\n");
        return 1;
    }
    dn.shader_ok = 1;
    return 1;
}

static int down_grab_shader(Down& dn, ID3D11DeviceContext* ctx, ID3D11ShaderResourceView* srv,
                            BYTE* out)
{
    ctx->OMSetRenderTargets(1, &dn.rtv, NULL);
    D3D11_VIEWPORT vp = {0.0f, 0.0f, (float)DS, (float)DS, 0.0f, 1.0f};
    ctx->RSSetViewports(1, &vp);
    ctx->RSSetState(dn.rs);
    ctx->IASetInputLayout(NULL);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(dn.vs, NULL, 0);
    ctx->PSSetShader(dn.ps, NULL, 0);
    ctx->PSSetShaderResources(0, 1, &srv);
    ctx->PSSetSamplers(0, 1, &dn.smp);
    ctx->Draw(3, 0);
    ID3D11ShaderResourceView* none = NULL;
    ctx->PSSetShaderResources(0, 1, &none);

    ctx->CopyResource(dn.st, dn.rt);
    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(ctx->Map(dn.st, 0, D3D11_MAP_READ, 0, &m)))
    {
        printf("downsample: map failed\n");
        return 0;
    }
    for (int y = 0; y < DS; y++)
        memcpy(out + (size_t)y * DS * 4, (const BYTE*)m.pData + (size_t)y * m.RowPitch, (size_t)DS * 4);
    ctx->Unmap(dn.st, 0);
    return 1;
}

static int down_grab_cpu(Down& dn, ID3D11Device* dev, ID3D11DeviceContext* ctx,
                         ID3D11Texture2D* tex, BYTE* out)
{
    D3D11_TEXTURE2D_DESC d;
    tex->GetDesc(&d);
    if (!dn.big_stage || dn.big_w != d.Width || dn.big_h != d.Height || dn.big_fmt != d.Format)
    {
        if (dn.big_stage) { dn.big_stage->Release(); dn.big_stage = NULL; }
        D3D11_TEXTURE2D_DESC sd = d;
        sd.Usage = D3D11_USAGE_STAGING;
        sd.BindFlags = 0;
        sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        sd.MiscFlags = 0;
        sd.ArraySize = 1;
        sd.MipLevels = 1;
        if (FAILED(dev->CreateTexture2D(&sd, NULL, &dn.big_stage)))
        {
            printf("fallback: staging creation failed\n");
            return 0;
        }
        dn.big_w = d.Width;
        dn.big_h = d.Height;
        dn.big_fmt = d.Format;
    }
    ctx->CopyResource(dn.big_stage, tex);
    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(ctx->Map(dn.big_stage, 0, D3D11_MAP_READ, 0, &m)))
    {
        printf("fallback: map failed\n");
        return 0;
    }
    for (int y = 0; y < DS; y++)
    {
        UINT sy = (UINT)((size_t)y * d.Height / DS);
        const BYTE* row = (const BYTE*)m.pData + (size_t)sy * m.RowPitch;
        for (int x = 0; x < DS; x++)
        {
            UINT sx = (UINT)((size_t)x * d.Width / DS);
            memcpy(out + ((size_t)y * DS + x) * 4, row + (size_t)sx * 4, 4);
        }
    }
    ctx->Unmap(dn.big_stage, 0);
    return 1;
}

// ---------------------------------------------------------------------------
// one shot per eye, used by both modes
// ---------------------------------------------------------------------------
static int save_eye(vr::IVRCompositor* comp, vr::EVREye eye, ID3D11Device* dev,
                    ID3D11DeviceContext* ctx, const char* path, GrabInfo* gi)
{
    void* srv = NULL;
    vr::EVRCompositorError ce = comp->GetMirrorTextureD3D11(eye, (void*)dev, &srv);
    if (ce != vr::VRCompositorError_None || !srv)
    {
        printf("  GetMirrorTextureD3D11(eye %d) -> %d, srv=%p\n", (int)eye, (int)ce, srv);
        return 0;
    }
    ID3D11ShaderResourceView* view = (ID3D11ShaderResourceView*)srv;
    ID3D11Resource* res = NULL;
    view->GetResource(&res);
    int ok = 0;
    if (res)
    {
        ID3D11Texture2D* tex = NULL;
        if (SUCCEEDED(res->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&tex)) && tex)
        {
            *gi = write_bmp(path, tex, dev, ctx);
            ok = gi->ok;
            tex->Release();
        }
        res->Release();
    }
    comp->ReleaseMirrorTextureD3D11(srv);
    return ok;
}

// The downsample render target is BGRA8_UNORM_SRGB, so a mirror byte triple
// (s0,s1,s2) comes back as (s2,s1,s0). Reading it back as "BGRA" therefore
// reproduces exactly the luma the BMP path reports for the same frame.
static const int DS_IS_BGRA = 1;

// ---------------------------------------------------------------------------
int main(int argc, char** argv)
{
    SetConsoleOutputCP(65001);
    int waitMs = 1500;
    const char* outPrefix = "B:\\vr demon\\out\\vrmirror";
    double liveSecs = 0.0;
    int liveMode = 0;
    double minChange = 0.5;
    int pollMs = 100;
    int requireStreak = 1;   // consecutive polls that must each show motion

    for (int i = 1; i < argc; i++)
    {
        if (!strcmp(argv[i], "--wait") && i + 1 < argc)
            waitMs = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--out") && i + 1 < argc)
            outPrefix = argv[++i];
        else if (!strcmp(argv[i], "--live") && i + 1 < argc)
        {
            liveMode = 1;
            liveSecs = atof(argv[++i]);
        }
        else if (!strcmp(argv[i], "--min-change") && i + 1 < argc)
            minChange = atof(argv[++i]);
        else if (!strcmp(argv[i], "--poll") && i + 1 < argc)
            pollMs = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--require") && i + 1 < argc)
            requireStreak = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h"))
        {
            printf("usage: vrmirror [--wait ms] [--out prefix]\n");
            printf("       vrmirror --live <seconds> [--out prefix] [--min-change pct] [--poll ms]"
                   " [--require n]\n");
            printf("exit: 0 frames/live frame saved, 1 init error, 2 no frames, 5 mirror never updated\n");
            return 0;
        }
    }
    if (liveMode && liveSecs <= 0.0)
        liveSecs = 8.0;
    if (pollMs < 10)
        pollMs = 10;

    HMODULE api = LoadLibraryA("B:\\vr demon\\build\\openvr_api.dll");
    if (!api)
        api = LoadLibraryA("openvr_api.dll");
    if (!api)
    {
        printf("openvr_api.dll not found\n");
        return 1;
    }
    printf("openvr_api.dll at %p\n", (void*)api);

    PFN_InitInternal2 init2 = (PFN_InitInternal2)GetProcAddress(api, "VR_InitInternal2");
    PFN_InitInternal init1 = (PFN_InitInternal)GetProcAddress(api, "VR_InitInternal");
    PFN_GetGenericInterface getIf = (PFN_GetGenericInterface)GetProcAddress(api, "VR_GetGenericInterface");
    PFN_ShutdownInternal shutdown = (PFN_ShutdownInternal)GetProcAddress(api, "VR_ShutdownInternal");
    printf("VR_InitInternal2=%p VR_InitInternal=%p VR_GetGenericInterface=%p\n", (void*)init2, (void*)init1,
           (void*)getIf);
    if (!getIf || (!init2 && !init1))
    {
        printf("required exports missing\n");
        return 1;
    }

    vr::EVRInitError err = vr::VRInitError_None;
    uint32_t token = 0;
    if (init2)
        token = init2(&err, vr::VRApplication_Background, NULL);
    else
        token = init1(&err, vr::VRApplication_Background);
    printf("VR_InitInternal -> token=%u err=%d\n", token, (int)err);
    if (err != vr::VRInitError_None)
    {
        printf("OpenVR init failed: %d\n", (int)err);
        return 1;
    }

    vr::IVRCompositor* comp = NULL;
    const char* versions[] = {vr::IVRCompositor_Version, "IVRCompositor_031", "IVRCompositor_030",
                              "IVRCompositor_029", "IVRCompositor_028", "IVRCompositor_027"};
    for (int i = 0; i < 6 && !comp; i++)
    {
        vr::EVRInitError e2 = vr::VRInitError_None;
        void* p = getIf(versions[i], &e2);
        printf("  get %s -> %p (err %d)\n", versions[i], p, (int)e2);
        if (p)
            comp = (vr::IVRCompositor*)p;
    }
    if (!comp)
    {
        printf("no IVRCompositor\n");
        if (shutdown)
            shutdown();
        return 1;
    }

    // a D3D11 device on the same adapter the runtime uses
    ID3D11Device* dev = NULL;
    ID3D11DeviceContext* ctx = NULL;
    D3D_FEATURE_LEVEL fl[] = {D3D_FEATURE_LEVEL_12_1, D3D_FEATURE_LEVEL_11_0};
    D3D_FEATURE_LEVEL got;
    HRESULT hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, fl, 2, D3D11_SDK_VERSION, &dev,
                                   &got, &ctx);
    if (FAILED(hr))
    {
        printf("D3D11CreateDevice 0x%08lx\n", (unsigned long)hr);
        return 1;
    }
    printf("device ok, feature level 0x%x\n", (unsigned)got);

    Sleep(waitMs);   // let the submitting app render at least a few frames

    // -----------------------------------------------------------------------
    // plain mode: one grab per eye, exactly the old behaviour
    // -----------------------------------------------------------------------
    if (!liveMode)
    {
        int got_frames = 0;
        double luma_sum = 0.0;
        for (int e = 0; e < 2; e++)
        {
            char path[512];
            snprintf(path, sizeof(path), "%s_eye%d.bmp", outPrefix, e);
            GrabInfo gi;
            void* srv = NULL;
            vr::EVRCompositorError ce =
                comp->GetMirrorTextureD3D11((vr::EVREye)e, (void*)dev, &srv);
            printf("GetMirrorTextureD3D11(eye %d) -> %d, srv=%p\n", e, (int)ce, srv);
            if (ce != vr::VRCompositorError_None || !srv)
                continue;

            ID3D11ShaderResourceView* view = (ID3D11ShaderResourceView*)srv;
            ID3D11Resource* res = NULL;
            view->GetResource(&res);
            if (res)
            {
                ID3D11Texture2D* tex = NULL;
                if (SUCCEEDED(res->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&tex)) && tex)
                {
                    gi = write_bmp(path, tex, dev, ctx);
                    if (gi.ok)
                    {
                        got_frames++;
                        luma_sum += gi.luma;
                    }
                    tex->Release();
                }
                res->Release();
            }
            comp->ReleaseMirrorTextureD3D11(srv);
        }

        printf("mirror frames saved: %d\n", got_frames);
        if (got_frames)
            printf("mean luminance: %.1f / 255\n", luma_sum / got_frames);
        if (shutdown)
            shutdown();
        return got_frames ? 0 : 2;
    }

    // -----------------------------------------------------------------------
    // live mode: poll until the mirror actually changes
    // -----------------------------------------------------------------------
    if (requireStreak < 1)
        requireStreak = 1;
    printf("live mode: poll %d ms, timeout %.2f s, min-change %.2f%%, require %d consecutive changing poll(s)\n",
           pollMs, liveSecs, minChange, requireStreak);

    Down dn;
    if (!down_init(dn, dev))
    {
        printf("liveness downsampler unavailable\n");
        if (shutdown)
            shutdown();
        return 1;
    }
    printf("liveness probe: %dx%d %s\n", DS, DS, dn.shader_ok ? "gpu downsample" : "full-readback fallback");

    static BYTE prev[DS_BYTES];
    static BYTE cur[DS_BYTES];
    int have_prev = 0;
    int polls = 0;
    int probe_fail = 0;
    double max_change = 0.0;
    double last_luma = 0.0;
    ULONGLONG t0 = GetTickCount64();
    double elapsed = 0.0;
    double live_change = 0.0;
    int live = 0;
    int streak = 0;
    int max_streak = 0;

    while (1)
    {
        elapsed = (double)(GetTickCount64() - t0) / 1000.0;
        if (elapsed >= liveSecs)
            break;
        polls++;

        void* srv = NULL;
        vr::EVRCompositorError ce = comp->GetMirrorTextureD3D11(vr::Eye_Left, (void*)dev, &srv);
        if (ce != vr::VRCompositorError_None || !srv)
        {
            probe_fail++;
            printf("poll %2d  %.2fs  mirror unavailable (err %d)\n", polls, elapsed, (int)ce);
            Sleep(pollMs);
            continue;
        }

        ID3D11ShaderResourceView* view = (ID3D11ShaderResourceView*)srv;
        ID3D11Resource* res = NULL;
        view->GetResource(&res);
        ID3D11Texture2D* tex = NULL;
        if (res)
            res->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&tex);

        int have_sample = 0;
        if (tex)
        {
            D3D11_TEXTURE2D_DESC d;
            tex->GetDesc(&d);
            if (dn.shader_ok)
                have_sample = down_grab_shader(dn, ctx, view, cur);
            else
                have_sample = down_grab_cpu(dn, dev, ctx, tex, cur);
            if (have_sample)
            {
                last_luma = luma_of_sample(cur, DS_IS_BGRA);
                double change = have_prev ? diff_pct(prev, cur) : 0.0;
                if (change > max_change)
                    max_change = change;
                if (have_prev && change > minChange)
                    streak++;
                else
                    streak = 0;
                if (streak > max_streak)
                    max_streak = streak;
                printf("poll %2d  %.2fs  %ux%u  luma %.1f  change %6.2f%%  streak %d\n", polls, elapsed,
                       d.Width, d.Height, last_luma, change, streak);
                if (have_prev && streak >= requireStreak)
                {
                    live = 1;
                    live_change = change;
                    elapsed = (double)(GetTickCount64() - t0) / 1000.0;
                }
            }
        }

        if (live)
        {
            // save from the very texture that was just proven live
            char p0[512];
            snprintf(p0, sizeof(p0), "%s_live.bmp", outPrefix);
            GrabInfo g0;
            if (tex)
                g0 = write_bmp(p0, tex, dev, ctx);
            if (tex) { tex->Release(); tex = NULL; }
            if (res) { res->Release(); res = NULL; }
            comp->ReleaseMirrorTextureD3D11(srv);
            srv = NULL;

            char p1[512];
            snprintf(p1, sizeof(p1), "%s_live_eye1.bmp", outPrefix);
            GrabInfo g1;
            int got1 = save_eye(comp, vr::Eye_Right, dev, ctx, p1, &g1);

            printf("LIVE FRAME at %.2f s: change %.2f%% sustained over %d poll(s), %d polls total\n",
                   elapsed, live_change, streak, polls);
            if (g0.ok)
                printf("  eye0 -> %s  %ux%u  mean luma %.1f\n", p0, g0.w, g0.h, g0.luma);
            if (got1)
                printf("  eye1 -> %s  %ux%u  mean luma %.1f\n", p1, g1.w, g1.h, g1.luma);
            printf("mean luminance of live frame: %.1f / 255\n", g0.ok ? g0.luma : last_luma);
            if (!g0.ok)
            {
                printf("live frame detected but BMP write failed\n");
                if (shutdown)
                    shutdown();
                return 1;
            }
            if (shutdown)
                shutdown();
            return 0;
        }

        memcpy(prev, cur, DS_BYTES);
        have_prev = have_sample ? 1 : have_prev;
        if (tex) tex->Release();
        if (res) res->Release();
        comp->ReleaseMirrorTextureD3D11(srv);
        Sleep(pollMs);
    }

    printf("NO LIVE FRAME: mirror never updated in %.2f s (%d polls, %d probe failures)\n", liveSecs,
           polls, probe_fail);
    printf("  largest change seen %.2f%% (threshold %.2f%%), longest streak %d (needed %d), last mean luma %.1f / 255\n",
           max_change, minChange, max_streak, requireStreak, last_luma);
    printf("  nothing written\n");
    if (shutdown)
        shutdown();
    return 5;
}
