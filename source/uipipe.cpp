#include "pvr_paths.h"
// uipipe.dll -- carry the game's UI texture out of the render graph, to the CPU, and
// into the shared-memory block the VR presenter reads (see uipipe_head.h).
//
// NEW FILE.  Nothing existing is rebuilt or edited.  The hook is the same one
// src/uicopy.cpp proved: AddSlateDrawElementsPass @ RVA 0x31BB800, whose 5-byte
// prologue is replaced by an absolute FF/25 jump through a page allocated near the
// image (src/pukevr.cpp's alloc_near mechanism).  The game's own rendering is not
// touched: we only *add* a texture + a copy + an extraction to the frame's RDG graph,
// once per second, and read the extraction slot one invocation later.
//
// Per round (1 Hz), inside the hook:
//   1. desc = memcpy(src + 0x60, 80); patch ONLY Extent -> 512x128; Flags |= 0x8
//   2. dst  = CreateTexture(gb, &desc, L"UIPipe", 0)                      0x2D33150
//   3. AddCopyTexturePass(gb, src, dst, &info{Size=512x128, SrcPos=(x,y)}) 0x30B4C90
//   4. QueueTextureExtraction(gb, dst, &slot, 0)                           0x3223CB0
//   5. NEXT invocation: slot holds a stable IPooledRenderTarget*.  Its RHI texture is
//      reached through the object (found by content, not by a hard-coded offset) and
//      handed, AddRef'd, to a worker thread.
//
// The worker does the readback on its own D3D12 queue -- CopyTextureRegion into a
// READBACK-heap buffer -- converts the texels to BGRA8 and publishes 512x128x4 bytes
// into the shared section.  Nothing of that happens on the render thread, so a slow
// readback can never stall a frame.
//
// Why "our own queue" and not the game's: the game's queue is not reachable from a
// plugin, and FRDGBuilder readback callbacks need engine TFunction plumbing.  A tiny
// COPY of a 512x128 texture once per second costs nothing; the only thing given up is
// a formal cross-queue fence, which is acceptable for a UI snapshot that is compared
// against a 1 Hz clock anyway (and is logged so it cannot be mistaken for exactness).

#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <stddef.h>
#include <dxgi.h>
#include <d3d11.h>
#include <d3d11_4.h>   // ID3D11Multithread
#include <d3d12.h>

#include "uipipe_head.h"       // v3 UI block: layout, seqlock, mapping helpers

// ---- anchors (game exe RVAs) -------------------------------------------------
static const DWORD RVA_SLATE_PASS     = 0x31BC900; // AddSlateDrawElementsPass
static const DWORD RVA_CREATE_TEXTURE = 0x2D341F0; // FRDGBuilder::CreateTexture
static const DWORD RVA_QUEUE_EXTRACT  = 0x3224DB0; // FRDGBuilder::QueueTextureExtraction
static const DWORD RVA_COPY_TEXTURE   = 0x30B5D90; // FRDGBuilder::AddCopyTexturePass

static const BYTE EXPECTED_PROLOGUE_SLATE[5] = {0x4C, 0x8B, 0xDC, 0x55, 0x56};

// FSlateDrawElementsPassInputs
#define SPI_ELEMENTS      8
#define SPI_LOADACTION    24   // ERenderTargetLoadAction of the element target
#define SPI_SCENE         16

// FRDGTexture / FRDGTextureDesc
#define TEX_DESC          0x60
#define DESC_SIZE         0x50
#define D_FLAGS           0x00   // u64 ETextureCreateFlags
#define D_EXTENT_X        0x24   // i32
#define D_EXTENT_Y        0x28   // i32
#define D_DEPTH           0x2C   // u16
#define D_ARRAYSIZE       0x2E   // u16
#define D_NUMMIPS         0x30   // u8
#define D_NUMSAMPLES      0x31   // u8
#define D_DIMENSION       0x32   // u8
#define D_FORMAT          0x33   // u8  EPixelFormat
#define D_UAVFORMAT       0x34   // u8

#define TEXCREATE_SHADER_RESOURCE 0x8ULL

// ---- FRHICopyTextureInfo (60 bytes) ------------------------------------------
struct FIntVector3 { int X, Y, Z; };
struct FRHICopyTextureInfo
{
    FIntVector3  Size;              // +0x00
    FIntVector3  SourcePosition;    // +0x0C
    FIntVector3  DestPosition;      // +0x18
    unsigned int SourceSliceIndex;  // +0x24
    unsigned int DestSliceIndex;    // +0x28
    unsigned int NumSlices;         // +0x2C
    unsigned int SourceMipIndex;    // +0x30
    unsigned int DestMipIndex;      // +0x34
    unsigned int NumMips;           // +0x38
};
typedef char assert_copyinfo_60[(sizeof(FRHICopyTextureInfo) == 60) ? 1 : -1];

// ---- logging -----------------------------------------------------------------
static HANDLE g_log = INVALID_HANDLE_VALUE;
static CRITICAL_SECTION g_logCs;

static void log_init(void)
{
    InitializeCriticalSection(&g_logCs);
    PvrCreateDirectory(pvr_path("log"), NULL);
    PvrCreateDirectory(pvr_path("out"), NULL);
    PvrCreateDirectory(pvr_path("out/uipipe"), NULL);
    g_log = PvrCreateFile(pvr_path("log/uipipe.log"), GENERIC_WRITE, FILE_SHARE_READ,
                        NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
}

static void logf(const char* fmt, ...)
{
    if (g_log == INVALID_HANDLE_VALUE)
        return;
    char buf[1600];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf) - 3, fmt, ap);
    va_end(ap);
    if (n < 0)
        return;
    buf[n++] = '\r';
    buf[n++] = '\n';
    EnterCriticalSection(&g_logCs);
    DWORD wrote = 0;
    WriteFile(g_log, buf, (DWORD)n, &wrote, NULL);
    LeaveCriticalSection(&g_logCs);
}

// read a pointer-sized value only if the page is committed and readable
static int safe_read_ptr(const void* p, void** out)
{
    *out = NULL;
    if (!p)
        return 0;
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery(p, &mbi, sizeof(mbi)))
        return 0;
    if (mbi.State != MEM_COMMIT)
        return 0;
    DWORD prot = mbi.Protect & 0xFF;
    if (prot == PAGE_NOACCESS || (mbi.Protect & PAGE_GUARD))
        return 0;
    if (!(prot == PAGE_READONLY || prot == PAGE_READWRITE || prot == PAGE_WRITECOPY ||
          prot == PAGE_EXECUTE_READ || prot == PAGE_EXECUTE_READWRITE ||
          prot == PAGE_EXECUTE_WRITECOPY))
        return 0;
    *out = *(void* const*)p;
    return 1;
}

// whole range readable?
static int safe_range(const void* p, size_t n)
{
    const BYTE* b = (const BYTE*)p;
    size_t done = 0;
    while (done < n)
    {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery(b + done, &mbi, sizeof(mbi)))
            return 0;
        if (mbi.State != MEM_COMMIT)
            return 0;
        DWORD prot = mbi.Protect & 0xFF;
        if (prot == PAGE_NOACCESS || (mbi.Protect & PAGE_GUARD))
            return 0;
        if (!(prot == PAGE_READONLY || prot == PAGE_READWRITE || prot == PAGE_WRITECOPY ||
              prot == PAGE_EXECUTE_READ || prot == PAGE_EXECUTE_READWRITE ||
              prot == PAGE_EXECUTE_WRITECOPY))
            return 0;
        size_t span = (size_t)(((ULONG_PTR)mbi.BaseAddress + mbi.RegionSize) - (ULONG_PTR)(b + done));
        if (span > n - done)
            span = n - done;
        done += span;
    }
    return 1;
}

// which module owns this address?  Used to sanity-check a "native resource" pointer
// before any COM call is made on it.
static void module_of(const void* p, char* out, size_t outN)
{
    out[0] = 0;
    HMODULE m = NULL;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCSTR)p, &m) || !m)
        return;
    GetModuleFileNameA(m, out, (DWORD)outN);
}

static int str_contains_ci(const char* hay, const char* needle)
{
    for (const char* p = hay; *p; ++p)
    {
        int i = 0;
        for (; needle[i]; ++i)
        {
            char a = p[i], b = needle[i];
            if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
            if (a != b)
                break;
        }
        if (!needle[i])
            return 1;
    }
    return 0;
}

// ---- near allocation & absolute jumps (same mechanism as pukevr.cpp / rdgcall.cpp)
#define ABS_JMP_LEN 14

static void emit_abs_jmp(BYTE* at, void* target)
{
    at[0] = 0xFF;               // jmp qword ptr [rip+0]
    at[1] = 0x25;
    *(DWORD*)(at + 2) = 0;
    *(void**)(at + 6) = target;
}

static BYTE* alloc_near(void* target, SIZE_T size)
{
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    ULONG_PTR gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    ULONG_PTR t = (ULONG_PTR)target;
    const ULONG_PTR WIN = 0x70000000ULL;

    if (size < gran)
        size = gran;

    for (int pass = 0; pass < 2; ++pass)
    {
        ULONG_PTR lo = (t > WIN) ? (t - WIN + gran - 1) & ~(gran - 1) : gran;
        ULONG_PTR hi = t + WIN;
        ULONG_PTR p = (pass == 0) ? ((t + gran - 1) & ~(gran - 1)) : t - gran;

        while (p >= lo && p <= hi)
        {
            MEMORY_BASIC_INFORMATION mbi;
            if (!VirtualQuery((LPCVOID)p, &mbi, sizeof(mbi)))
                break;
            ULONG_PTR base = (ULONG_PTR)mbi.BaseAddress;
            if (mbi.State == MEM_FREE && mbi.RegionSize >= size)
            {
                void* r = VirtualAlloc((LPVOID)base, size, MEM_COMMIT | MEM_RESERVE,
                                       PAGE_EXECUTE_READWRITE);
                if (r)
                {
                    long long d = (long long)((ULONG_PTR)r - t);
                    if (d > 0x7F000000LL || d < -0x7F000000LL)
                    {
                        VirtualFree(r, 0, MEM_RELEASE);
                    }
                    else
                    {
                        logf("[near] allocated %p (%+lld from %p)", r, d, target);
                        return (BYTE*)r;
                    }
                }
            }
            if (pass == 0)
            {
                p += gran;
                if (p < gran)
                    break;
            }
            else
            {
                if (p < gran * 2)
                    break;
                p -= gran;
            }
        }
    }
    logf("[near] walk failed for %p", target);
    return NULL;
}

// ---- engine calls ------------------------------------------------------------
typedef void*  (*PFN_CreateTexture)(void* builder, const void* desc, const void* name, unsigned char flags);
typedef void   (*PFN_QueueExtraction)(void* builder, void* tex, void** out, unsigned char flags);
typedef void   (*PFN_CopyTexture)(void* builder, void* src, void* dst, const FRHICopyTextureInfo* info);
struct IntervalI32 { int Min, Max; };
typedef void   (*PFN_SlatePass)(void* gb, const void* policy, const void* inputs,
                                const void* batchView, int firstBatch, IntervalI32 layerRange);

static PFN_CreateTexture   g_create  = NULL;
static PFN_QueueExtraction g_extract = NULL;
static PFN_CopyTexture     g_copy    = NULL;
static PFN_SlatePass       g_orig    = NULL;
static void*               g_slateTramp = NULL;
static void*               g_base = NULL;

// the extraction out-slot: zero-initialised once, reused for ever
static void* volatile g_pooled = NULL;

// one-frame-later check state
static void* volatile g_pendingTex = NULL;
static volatile LONG  g_pendingRound = 0;
static volatile LONG  g_pending = 0;
static UINT           g_pendW = PVR_UI_W;   // geometry of the round in flight
static UINT           g_pendH = PVR_UI_H;

// A second, much cheaper round: a small centre crop of the *scene* (not of our UI
// texture) whose mean luma answers "is the engine drawing a world on this screen?".
// 480x270 BGRA is 0.5 MB -- once every 1.5 s.  The title screen and the opening have no
// world at all, and that is what tells the presenter to put the backdrop behind the menu
// instead of the (black) world layer.
#define PVR_PROBE_W 480u
#define PVR_PROBE_H 270u
static int            g_probeMode = 0;      // the round in flight is a scene probe
static void* volatile g_probePooled = NULL; // its own extraction slot: never races the UI
static volatile LONG  g_probePending = 0;
static void* volatile g_probeTex = NULL;
static UINT           g_probeW = PVR_PROBE_W, g_probeH = PVR_PROBE_H;
static volatile LONG  g_pendingProbe = 0;
static volatile LONG  g_pendingProbeMode = 0;  // 1 = scene luma, 2 = UI ink
static volatile LONG  g_sceneLuma = 0;      // mean luma x1000 of the last probe
static volatile LONG  g_probes = 0;
static volatile LONG  g_uiInk = 0;          // centre-window UI ink permille (mode-2 probe)
static volatile LONG  g_inkProbes = 0;
static ULONGLONG      g_lastInkProbeMs = 0; // cadence of the ink probe
static UINT           g_d11StageW = 0, g_d11StageH = 0;   // size the staging buffer was built for
static ULONGLONG      g_lastProbeMs = 0;

static volatile LONG g_slateCalls = 0;
static volatile LONG g_rounds = 0;
static volatile LONG g_created = 0;
static volatile LONG g_copied = 0;
static volatile LONG g_filled = 0;
static volatile LONG g_fail = 0;
static ULONGLONG     g_lastTry = 0;
static const wchar_t* g_name = L"UIPipe";

// requested source window inside the game's element texture
static const char* g_cfgPath = pvr_path("out/uipipe_cfg.txt");
static int g_srcX = 290;      // window inside the game's element texture (menu column)
static int g_srcY = 1020;
static int g_cycle = 0;      // UIPIPE_CYCLE=1: walk a fixed list of candidate windows
static int g_dumpEvery = 0;
static int g_full = 0;        // full=1: copy the whole element texture (diagnostic) // UIPIPE_DUMP=0 disables the BMP trail
static int g_uiFloat = 0;     // ui_float=1: draw Slate into OUR texture, so the scene keeps no UI
// ui_keep=1: after capturing, also let the engine draw the UI into the frame.  Gives a
// captured copy AND the game's own rendering, for HUD experiments where removing the
// UI from the scene is not required.
static int g_uiKeep = 0;
static void* g_uiTex = NULL;  // this frame's UI-only target (valid during the pass only)
static long  g_floatRounds = 0;
static int g_pubUI = 1;       // ui_float mode also feeds the panel
static int g_pubMs = 33;      // shared GPU UI update cadence (ms); CPU fallback uses >= 250ms
static int g_shareGpu = 1;    // share=1: zero-stall GPU shared textures (UI + scene)
static int g_cpuPub = 0;      // cpu=1: force legacy CPU readback into PvrUiHeadV3
static int g_inkProbe = 0;    // inkprobe=1: measure UI ink (telemetry only, default off)
static int g_suspended = 0;   // gameplay shape: stand down completely (see detour_SlatePass)

// Scene & UI direct-extract GPU sharing state
static void* volatile g_scenePooled  = NULL;
static volatile LONG  g_scenePending = 0;
static UINT           g_scenePendW   = 3840, g_scenePendH = 2160;
static ULONGLONG      g_lastShareUiMs = 0;
static unsigned char* g_panelBuf = NULL;   // PVR_UI_BYTES: the reduced frame that gets published
static volatile long long g_reduceUs = 0;  // how long that reduction takes (cost of the panel)
static uint32_t g_inkPermille  = 0;        // how much of the canvas the UI covers
static uint32_t g_lumaPermille = 0;        // how bright it is
static volatile LONG g_reduced = 0;        // frames reduced full-size -> panel size
static int g_cycleIdx = 0;
static void load_cfg(void);   // key=value file, re-read once per round

// ---- shared memory -----------------------------------------------------------
static HANDLE g_shm = NULL;
static void*  g_shmBase = NULL;
static volatile LONG g_shmTries = 0;
static ULONGLONG     g_shmNextTry = 0;
static uint64_t      g_pubFrame = 0;
static volatile LONG g_pubOk = 0;
static volatile LONG g_pubFail = 0;

// ---------------------------------------------------------------------------
// RHI texture inside the pooled render target
//
// IPooledRenderTarget is { vptr, FSceneRenderTargetItem RenderTargetItem } and
// GetRHI() is *non-virtual* (PooledRenderTarget.h: "FRHITexture* GetRHI() const
// { return RenderTargetItem.TargetableTexture; }"), so the texture pointer sits at a
// fixed offset in the object.  We do not trust that offset blindly: the object is
// scanned for a pointer whose vtable carries a GetDesc() returning the description we
// created (512x128, PF_A2B10G10R10), which is a positive identification of the texture
// we are after.  The offset that worked is logged.
// ---------------------------------------------------------------------------

typedef const void* (*PFN_GetDesc)(void* self);

// does this look like FRHITextureDesc with our geometry?  returns the Extent offset or -1
static int desc_looks_like_ours(const BYTE* d, size_t n, int wantW, int wantH, int* outFmt)
{
    for (size_t o = 0; o + 24 <= n; o += 4)
    {
        if (*(const int*)(d + o) == wantW && *(const int*)(d + o + 4) == wantH)
        {
            for (int k = 8; k <= 16; ++k)
            {
                if (o + (size_t)k < n)
                {
                    BYTE f = d[o + k];
                    if (f >= 1 && f <= 127)
                    {
                        if (outFmt) *outFmt = f;
                        return (int)o;
                    }
                }
            }
        }
    }
    return -1;
}

// returns the vtable index of GetDesc() for this FRHITexture, or -1
static int identify_getdesc(void* rhi, int* outFmt, int* outDescOff)
{
    void* vt = NULL;
    if (!safe_read_ptr(rhi, &vt) || !vt)
        return -1;
    if (!safe_range((const BYTE*)vt, 16 * sizeof(void*)))
        return -1;

    for (int i = 2; i <= 8; ++i)     // 0/1 are the destructor slots: never call those
    {
        void* fn = NULL;
        if (!safe_read_ptr((const BYTE*)vt + i * sizeof(void*), &fn) || !fn)
            continue;
        if (!safe_range(fn, 8))      // must be executable-ish memory
            continue;

        // every candidate is called with three harmless extra arguments, so even the
        // one that takes references (GetWriteMaskProperties) writes into our buffer
        alignas(16) BYTE sink[512];
        memset(sink, 0, sizeof(sink));
        const void* r = NULL;
        typedef const void* (*PFN3)(void*, void*, void*, void*);
        r = ((PFN3)fn)(rhi, sink, sink + 256, sink + 400);
        if (!r)
            continue;
        if (!safe_range(r, 0x60))
            continue;
        // the description lives inside the texture object
        if ((ULONG_PTR)r < (ULONG_PTR)rhi || (ULONG_PTR)r > (ULONG_PTR)rhi + 0x400)
            continue;

        int fmt = 0;
        int off = desc_looks_like_ours((const BYTE*)r, 0x60, (int)g_pendW, (int)g_pendH, &fmt);
        if (off >= 0)
        {
            if (outFmt) *outFmt = fmt;
            if (outDescOff) *outDescOff = off;
            return i;
        }
    }
    return -1;
}

struct RhiInfo
{
    void*  rhi;        // FRHITexture*
    int    objOff;     // offset inside the pooled object that held it
    int    descIdx;    // vtable index of GetDesc()
    int    nativeIdx;  // vtable index of GetNativeResource()
    int    pf;         // EPixelFormat from the description
};

static int g_descIdx = -1;     // learned once, then reused
static int g_objOff = -1;

static int resolve_rhi(void* pooled, RhiInfo* out)
{
    if (!pooled || !out)
        return 0;

    // fast path: the offset that worked before
    int offs[2] = { g_objOff, 8 };
    for (int k = 0; k < 2; ++k)
    {
        int off = offs[k];
        if (off < 0)
            continue;
        void* cand = NULL;
        if (!safe_read_ptr((const BYTE*)pooled + off, &cand) || !cand)
            continue;
        int fmt = 0, doff = 0;
        int idx = (g_descIdx >= 0 && off == g_objOff) ? g_descIdx : identify_getdesc(cand, &fmt, &doff);
        if (idx < 0)
            continue;
        out->rhi = cand;
        out->objOff = off;
        out->descIdx = idx;
        out->nativeIdx = idx + 3;      // GetDesc, GetTextureReference, GetDefaultBindlessHandle, GetNativeResource
        out->pf = fmt;
        g_descIdx = idx;
        g_objOff = off;
        return 1;
    }

    // slow path: scan the object for a pointer that identifies itself as our texture
    for (int off = 8; off <= 0x80; off += 8)
    {
        void* cand = NULL;
        if (!safe_read_ptr((const BYTE*)pooled + off, &cand) || !cand)
            continue;
        int fmt = 0, doff = 0;
        int idx = identify_getdesc(cand, &fmt, &doff);
        if (idx < 0)
            continue;
        out->rhi = cand;
        out->objOff = off;
        out->descIdx = idx;
        out->nativeIdx = idx + 3;
        out->pf = fmt;
        g_descIdx = idx;
        g_objOff = off;
        logf("[rhi] texture found at pooled+0x%X (GetDesc at vtable[%d], GetNativeResource at [%d], "
             "fmt=%d) - offset learned", off, idx, idx + 3, fmt);
        return 1;
    }
    return 0;
}

// ---------------------------------------------------------------------------
// readback worker
//
// The game's RHI is D3D11: GetNativeResource() hands back an object whose vtable lives
// in d3d11.dll, so the working path is
//
//     ID3D11Texture2D* tex = native;
//     tex->GetDevice(&dev); dev->GetImmediateContext(&ctx);
//     staging = CreateTexture2D(USAGE_STAGING, CPU_ACCESS_READ, same desc)
//     ctx->CopyResource(staging, tex);            // queued by the engine's own context
//     ctx->Map(staging, 0, D3D11_MAP_READ, 0, &m) // returns once the copy has landed
//     ... convert ...  ctx->Unmap(staging, 0)
//
// The D3D12 variant is kept for a game that runs D3D12 (the presenter has a --d3d12
// mode too): a readback-heap buffer and CopyTextureRegion on a queue of our own.
//
// Both run on the worker thread, never on the render thread, so a slow readback can
// never stall a frame.  D3D11's immediate context is not documented as thread-safe,
// so this is called out in the log: one CopyResource + one Map per second, which is
// the smallest possible transfer, and every call's HRESULT is recorded.
// ---------------------------------------------------------------------------
struct WorkItem
{
    void*    native;       // ID3D11Texture2D* or ID3D12Resource* (UI or legacy crop)
    void*    sceneNative;  // ID3D11Texture2D* (full scene for GPU sharing)
    int      kind;         // RBK_D3D11 / RBK_D3D12
    UINT     w, h;
    UINT     sw, sh;
    uint64_t round;
    int      probe;
    int      gpuShareOnly; // 1 = GPU CopyResource + Flush only (zero Map() stall)
};
#define RBK_NONE  0
#define RBK_D3D11 1
#define RBK_D3D12 2

static CRITICAL_SECTION g_workCs;
static WorkItem         g_work;
static int              g_workPending = 0;
static HANDLE           g_workEvent = NULL;
static volatile LONG    g_rbOk = 0;
static volatile LONG    g_rbFail = 0;
static int64_t          g_rbMicros = 0;

// ---- D3D11 objects -----------------------------------------------------------
static ID3D11Device*        g_d11Dev   = NULL;
static ID3D11DeviceContext* g_d11Ctx   = NULL;
static ID3D11Texture2D*     g_d11Stage = NULL;
static UINT                 g_d11StagePitch = PVR_UI_STRIDE;
static DXGI_FORMAT          g_d11StageFmt = DXGI_FORMAT_UNKNOWN;

// ---- D3D11 shared textures (GPU-to-GPU, zero CPU readback) -------------------
static ID3D11Device*        g_shDev          = NULL;
static ID3D11Texture2D*     g_shUi[2]        = { NULL, NULL };
static UINT64               g_shUiHandles[2] = { 0, 0 };
static UINT                 g_shUiW = 0, g_shUiH = 0;
static DXGI_FORMAT          g_shUiFmt        = DXGI_FORMAT_UNKNOWN;
static UINT                 g_shUiPing       = 0;
static uint64_t             g_shUiFrame      = 0;

static ID3D11Texture2D*     g_shSc[2]        = { NULL, NULL };
static UINT64               g_shScHandles[2] = { 0, 0 };
static UINT                 g_shScW = 0, g_shScH = 0;
static DXGI_FORMAT          g_shScFmt        = DXGI_FORMAT_UNKNOWN;
static UINT                 g_shScPing       = 0;
static uint64_t             g_shScFrame      = 0;
static PvrPipeState         g_pipeState;
static int                  g_shMtDone       = 0;
static volatile LONG        g_shPubCount     = 0;

// ---- D3D12 objects -----------------------------------------------------------
static ID3D12Device*              g_dev = NULL;
static ID3D12CommandQueue*        g_queue = NULL;
static ID3D12CommandAllocator*    g_alloc = NULL;
static ID3D12GraphicsCommandList* g_list = NULL;
static ID3D12Fence*               g_fence = NULL;
static HANDLE                     g_fenceEvent = NULL;
static UINT64                     g_fenceValue = 0;
static ID3D12Resource*            g_stage = NULL;
static UINT                       g_stagePitch = PVR_UI_STRIDE;
static DXGI_FORMAT                g_stageFmt = DXGI_FORMAT_UNKNOWN;

static BYTE*  g_conv    = NULL;          // converted frame, BGRA8 top-down
static size_t g_convCap = 0;

static BYTE* conv_buffer(size_t n)
{
    if (n > g_convCap)
    {
        if (g_conv) { free(g_conv); g_conv = NULL; g_convCap = 0; }
        g_conv = (BYTE*)malloc(n);
        g_convCap = g_conv ? n : 0;
    }
    return g_conv;
}

static void d11_release(void)
{
    if (g_d11Stage) { g_d11Stage->Release(); g_d11Stage = NULL; }
    if (g_d11Ctx)   { g_d11Ctx->Release();   g_d11Ctx = NULL; }
    if (g_d11Dev)   { g_d11Dev->Release();   g_d11Dev = NULL; }
    g_d11StageFmt = DXGI_FORMAT_UNKNOWN;
}

static const char* dxgi_name(DXGI_FORMAT f);

static void d11_shared_release_pair(ID3D11Texture2D* tex[2], UINT64 handles[2], UINT* w, UINT* h, DXGI_FORMAT* fmt)
{
    for (int i = 0; i < 2; ++i) {
        if (tex[i]) { tex[i]->Release(); tex[i] = NULL; }
        handles[i] = 0;
    }
    *w = 0; *h = 0; *fmt = DXGI_FORMAT_UNKNOWN;
}

static int ensure_shared_pair(ID3D11Device* dev, const D3D11_TEXTURE2D_DESC& srcDesc,
                              ID3D11Texture2D* tex[2], UINT64 handles[2],
                              UINT* curW, UINT* curH, DXGI_FORMAT* curFmt, const char* tag)
{
    if (g_shDev != dev) {
        d11_shared_release_pair(g_shUi, g_shUiHandles, &g_shUiW, &g_shUiH, &g_shUiFmt);
        d11_shared_release_pair(g_shSc, g_shScHandles, &g_shScW, &g_shScH, &g_shScFmt);
        if (g_shDev) { g_shDev->Release(); g_shDev = NULL; }
        g_shDev = dev;
        dev->AddRef();
        g_shMtDone = 0;
    }
    if (tex[0] && tex[1] && *curW == srcDesc.Width && *curH == srcDesc.Height && *curFmt == srcDesc.Format)
        return 1;

    d11_shared_release_pair(tex, handles, curW, curH, curFmt);

    D3D11_TEXTURE2D_DESC sd = {};
    sd.Width            = srcDesc.Width;
    sd.Height           = srcDesc.Height;
    sd.MipLevels        = 1;
    sd.ArraySize        = 1;
    sd.Format           = srcDesc.Format;
    sd.SampleDesc.Count = 1;
    sd.Usage            = D3D11_USAGE_DEFAULT;
    sd.BindFlags        = D3D11_BIND_SHADER_RESOURCE;
    sd.MiscFlags        = D3D11_RESOURCE_MISC_SHARED;

    for (int i = 0; i < 2; ++i) {
        HRESULT hr = dev->CreateTexture2D(&sd, NULL, &tex[i]);
        if (FAILED(hr) || !tex[i]) {
            logf("[share] CreateTexture2D(%s[%d] %ux%u fmt=%d) failed hr=0x%08lX",
                 tag, i, sd.Width, sd.Height, (int)sd.Format, (unsigned long)hr);
            d11_shared_release_pair(tex, handles, curW, curH, curFmt);
            return 0;
        }
        IDXGIResource* dxgiRes = NULL;
        hr = tex[i]->QueryInterface(__uuidof(IDXGIResource), (void**)&dxgiRes);
        HANDLE sh = NULL;
        if (SUCCEEDED(hr) && dxgiRes) {
            hr = dxgiRes->GetSharedHandle(&sh);
            dxgiRes->Release();
        }
        if (FAILED(hr) || !sh) {
            logf("[share] GetSharedHandle(%s[%d]) failed hr=0x%08lX", tag, i, (unsigned long)hr);
            d11_shared_release_pair(tex, handles, curW, curH, curFmt);
            return 0;
        }
        handles[i] = (UINT64)(uintptr_t)sh;
    }
    *curW = srcDesc.Width;
    *curH = srcDesc.Height;
    *curFmt = srcDesc.Format;
    logf("[share] %s shared pair ready: %ux%u fmt=%d (%s) handles=(0x%llX, 0x%llX)",
         tag, *curW, *curH, (int)*curFmt, dxgi_name(*curFmt),
         (unsigned long long)handles[0], (unsigned long long)handles[1]);
    return 1;
}

static void run_gpu_share_impl(const WorkItem& it)
{
    LARGE_INTEGER t0, t1, freq;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);

    ID3D11Texture2D* uiTex = (ID3D11Texture2D*)it.native;
    ID3D11Texture2D* scTex = (ID3D11Texture2D*)it.sceneNative;
    ID3D11Texture2D* refTex = scTex ? scTex : uiTex;
    if (!refTex) return;

    ID3D11Device* dev = NULL;
    refTex->GetDevice(&dev);
    if (!dev) {
        if (uiTex) uiTex->Release();
        if (scTex) scTex->Release();
        return;
    }
    ID3D11DeviceContext* ctx = NULL;
    dev->GetImmediateContext(&ctx);
    if (!ctx) {
        dev->Release();
        if (uiTex) uiTex->Release();
        if (scTex) scTex->Release();
        return;
    }

    if (!g_shMtDone || g_shDev != dev) {
        ID3D11Multithread* mt = NULL;
        if (SUCCEEDED(ctx->QueryInterface(__uuidof(ID3D11Multithread), (void**)&mt)) && mt) {
            const BOOL before = mt->GetMultithreadProtected();
            if (!before) mt->SetMultithreadProtected(TRUE);
            logf("[share] immediate-context multithread protection: %s -> %s",
                 before ? "already ON" : "was OFF", mt->GetMultithreadProtected() ? "ON" : "still OFF");
            mt->Release();
        }
        g_shMtDone = 1;
    }

    if (!g_shmBase) {
        const ULONGLONG now = GetTickCount64();
        if (now >= g_shmNextTry) {
            char why[256] = { 0 };
            if (!pvr_ui_map_create(&g_shm, &g_shmBase, why, sizeof(why)))
                g_shmNextTry = now + 2000;
        }
    }

    const double nowS = (double)GetTickCount64() / 1000.0;
    int didCopy = 0;

    if (uiTex) {
        D3D11_TEXTURE2D_DESC td;
        memset(&td, 0, sizeof(td));
        uiTex->GetDesc(&td);
        if (td.SampleDesc.Count == 1 &&
            ensure_shared_pair(dev, td, g_shUi, g_shUiHandles, &g_shUiW, &g_shUiH, &g_shUiFmt, "ui")) {
            const UINT idx = g_shUiPing & 1u;
            g_shUiPing++;
            ctx->CopyResource(g_shUi[idx], uiTex);
            g_pipeState.uiValid      = 1;
            g_pipeState.uiIdx        = idx;
            g_pipeState.uiW          = td.Width;
            g_pipeState.uiH          = td.Height;
            g_pipeState.uiFmt        = (uint32_t)td.Format;
            g_pipeState.uiFrame      = ++g_shUiFrame;
            g_pipeState.uiHandles[0] = g_shUiHandles[0];
            g_pipeState.uiHandles[1] = g_shUiHandles[1];
            g_pipeState.uiTimeS      = nowS;
            didCopy = 1;
        }
        uiTex->Release();
    }

    if (scTex) {
        D3D11_TEXTURE2D_DESC td;
        memset(&td, 0, sizeof(td));
        scTex->GetDesc(&td);
        if (td.Width >= 1920 && td.Height >= 1080 && td.SampleDesc.Count == 1 &&
            ensure_shared_pair(dev, td, g_shSc, g_shScHandles, &g_shScW, &g_shScH, &g_shScFmt, "scene")) {
            const UINT idx = g_shScPing & 1u;
            g_shScPing++;
            ctx->CopyResource(g_shSc[idx], scTex);
            g_pipeState.sceneValid      = 1;
            g_pipeState.sceneIdx        = idx;
            g_pipeState.sceneW          = td.Width;
            g_pipeState.sceneH          = td.Height;
            g_pipeState.sceneFmt        = (uint32_t)td.Format;
            g_pipeState.sceneFrame      = ++g_shScFrame;
            g_pipeState.sceneHandles[0] = g_shScHandles[0];
            g_pipeState.sceneHandles[1] = g_shScHandles[1];
            g_pipeState.sceneTimeS      = nowS;
            didCopy = 1;
        }
        scTex->Release();
    }

    if (didCopy) {
        ctx->Flush();
        // Publish the shape signal.  g_uiInk comes from the dedicated centre-crop ink
        // probe (the only one that actually runs in share mode); g_inkPermille is the
        // legacy whole-canvas figure from the CPU path and is used only as a fallback.
        g_pipeState.ink = (g_inkProbes > 0) ? (uint32_t)InterlockedCompareExchange(&g_uiInk, 0, 0)
                                            : g_inkPermille;
        if (g_shmBase) pvr_pipe_publish(g_shmBase, &g_pipeState);
        const LONG cnt = InterlockedIncrement(&g_shPubCount);
        QueryPerformanceCounter(&t1);
        g_rbMicros = (int64_t)(double)((t1.QuadPart - t0.QuadPart) * 1000000.0 / (double)freq.QuadPart);
        InterlockedIncrement(&g_rbOk);
        InterlockedIncrement(&g_pubOk);
        if (cnt <= 3 || (cnt % 300) == 0) {
            logf("[share] frame#%ld ui=%llu(%ux%u) scene=%llu(%ux%u) gpu-copy=%lldus (0 Map stall)",
                 cnt,
                 (unsigned long long)g_shUiFrame, g_shUiW, g_shUiH,
                 (unsigned long long)g_shScFrame, g_shScW, g_shScH,
                 (long long)g_rbMicros);
        }
    }

    ctx->Release();
    dev->Release();
}

static void run_gpu_share(const WorkItem& it)
{
    __try {
        run_gpu_share_impl(it);
    }
    __except(EXCEPTION_EXECUTE_HANDLER) {
        logf("[share] exception caught in run_gpu_share (transition safe-guard)");
    }
}

static void d12_release(void)
{
    if (g_stage)      { g_stage->Release();      g_stage = NULL; }
    if (g_list)       { g_list->Release();       g_list = NULL; }
    if (g_alloc)      { g_alloc->Release();      g_alloc = NULL; }
    if (g_fence)      { g_fence->Release();      g_fence = NULL; }
    if (g_queue)      { g_queue->Release();      g_queue = NULL; }
    if (g_dev)        { g_dev->Release();        g_dev = NULL; }
    g_stageFmt = DXGI_FORMAT_UNKNOWN;
}

// R10G10B10A2_UNORM -> BGRA8
static void convert_r10g10b10a2(const BYTE* src, BYTE* dst, UINT w, UINT h, UINT pitch)
{
    for (UINT y = 0; y < h; ++y)
    {
        const UINT* s = (const UINT*)(src + (size_t)y * pitch);
        BYTE* d = dst + (size_t)y * w * 4u;
        for (UINT x = 0; x < w; ++x)
        {
            const UINT v = s[x];
            const UINT r = (v      ) & 0x3FFu;
            const UINT g = (v >> 10) & 0x3FFu;
            const UINT b = (v >> 20) & 0x3FFu;
            const UINT a = (v >> 30) & 0x3u;
            d[0] = (BYTE)((b * 255u + 511u) / 1023u);
            d[1] = (BYTE)((g * 255u + 511u) / 1023u);
            d[2] = (BYTE)((r * 255u + 511u) / 1023u);
            d[3] = (BYTE)(a * 85u);
            d += 4;
        }
    }
}

// any supported 4-byte format -> BGRA8 into g_bgra.  returns 0 if unsupported.
static int convert_texels(DXGI_FORMAT fmt, const BYTE* src, UINT pitch, UINT w, UINT h, BYTE* dst)
{
    switch (fmt)
    {
    case DXGI_FORMAT_R10G10B10A2_UNORM:
        convert_r10g10b10a2(src, dst, w, h, pitch);
        return 1;
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_B8G8R8X8_UNORM:
        for (UINT y = 0; y < h; ++y)
            memcpy(dst + (size_t)y * w * 4u, src + (size_t)y * pitch, (size_t)w * 4u);
        return 1;
    case DXGI_FORMAT_R8G8B8A8_UNORM:
        for (UINT y = 0; y < h; ++y)
        {
            const BYTE* s = src + (size_t)y * pitch;
            BYTE* d = dst + (size_t)y * w * 4u;
            for (UINT x = 0; x < w; ++x)
            {
                d[0] = s[2]; d[1] = s[1]; d[2] = s[0]; d[3] = s[3];
                s += 4; d += 4;
            }
        }
        return 1;
    default:
        return 0;
    }
}

static const char* dxgi_name(DXGI_FORMAT f)
{
    switch (f)
    {
    case DXGI_FORMAT_R10G10B10A2_UNORM: return "R10G10B10A2_UNORM";
    case DXGI_FORMAT_B8G8R8A8_UNORM:    return "B8G8R8A8_UNORM";
    case DXGI_FORMAT_R8G8B8A8_UNORM:    return "R8G8B8A8_UNORM";
    case DXGI_FORMAT_B8G8R8X8_UNORM:    return "B8G8R8X8_UNORM";
    default:                            return "other";
    }
}

static void write_bmp(const char* path, const BYTE* bgra, int w, int h)
{
    HANDLE f = PvrCreateFile(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return;
    const DWORD rowBytes = (DWORD)w * 4u;
    const DWORD imgBytes = rowBytes * (DWORD)h;
    BITMAPFILEHEADER fh;
    memset(&fh, 0, sizeof(fh));
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof(fh) + sizeof(BITMAPINFOHEADER);
    fh.bfSize = fh.bfOffBits + imgBytes;
    BITMAPINFOHEADER ih;
    memset(&ih, 0, sizeof(ih));
    ih.biSize = sizeof(ih);
    ih.biWidth = w;
    ih.biHeight = -h;              // top-down
    ih.biPlanes = 1;
    ih.biBitCount = 32;
    ih.biCompression = BI_RGB;
    ih.biSizeImage = imgBytes;
    DWORD wrote = 0;
    WriteFile(f, &fh, sizeof(fh), &wrote, NULL);
    WriteFile(f, &ih, sizeof(ih), &wrote, NULL);
    WriteFile(f, bgra, imgBytes, &wrote, NULL);
    CloseHandle(f);
}

// Area-average reduction of the whole slot into the panel's own size.
//
// The slot is whatever the game viewport is (3840x2160 borderless, 2560x1440 windowed,
// anything else after a resize), so the ratio is not assumed to be 2: every destination
// pixel takes the source rectangle it covers, weighted by the fraction of that rectangle
// it actually overlaps.  That is a box filter over a fractional footprint and it is what
// makes small text legible instead of aliased.
//
// Runs on the readback thread, once every `pubms`, over the whole frame.  Reducing it on
// the GPU would need our own shader and render target inside the engine's frame; this is
// the version that cannot disturb the game.
static void reduce_to_panel(const unsigned char* src, int sw, int sh)
{
    unsigned char* dst = g_panelBuf;
    if (!dst || sw < 1 || sh < 1)
        return;

    const int dw = (int)PVR_UI_W, dh = (int)PVR_UI_H;

    // The common case is a 3840x2160 borderless game viewport, i.e. exactly 2x1 in both
    // axes: a plain integer 2x2 box, no weights, no doubles.  Same picture, ~6x faster.
    if (sw == dw * 2 && sh == dh * 2)
    {
        unsigned long long inkCount = 0, lumaSum = 0;
        for (int dy = 0; dy < dh; ++dy)
        {
            const unsigned char* r0 = src + (size_t)(dy * 2) * (size_t)sw * 4u;
            const unsigned char* r1 = r0 + (size_t)sw * 4u;
            unsigned char* drow = dst + (size_t)dy * (size_t)dw * 4u;
            for (int dx = 0; dx < dw; ++dx, drow += 4)
            {
                const unsigned char* a = r0 + (size_t)(dx * 2) * 4u;
                const unsigned char* b = r1 + (size_t)(dx * 2) * 4u;
                const unsigned b0 = (unsigned char)((a[0] + a[4] + b[0] + b[4] + 2) >> 2);
                const unsigned b1 = (unsigned char)((a[1] + a[5] + b[1] + b[5] + 2) >> 2);
                const unsigned b2 = (unsigned char)((a[2] + a[6] + b[2] + b[6] + 2) >> 2);
                drow[0] = (unsigned char)b0;
                drow[1] = (unsigned char)b1;
                drow[2] = (unsigned char)b2;
                drow[3] = 255;
                // cheap classification: "is there UI here" and "how bright is the canvas"
                const unsigned mx = b0 > b1 ? (b0 > b2 ? b0 : b2) : (b1 > b2 ? b1 : b2);
                if (mx > 40u) ++inkCount;
                lumaSum += (b1 * 3u + b0 + b2) >> 2;
            }
        }
        {
            const unsigned long long n = (unsigned long long)dw * (unsigned long long)dh;
            g_inkPermille  = n ? (uint32_t)((inkCount * 1000ull) / n) : 0;
            g_lumaPermille = n ? (uint32_t)((lumaSum  * 1000ull) / n) : 0;
        }
        return;
    }

    const double rx = (double)sw / (double)dw;
    const double ry = (double)sh / (double)dh;

    for (int dy = 0; dy < dh; ++dy)
    {
        const double y0 = dy * ry;
        const double y1 = (dy + 1) * ry;
        int iy0 = (int)y0;
        int iy1 = (int)ceil(y1);
        if (iy0 < 0) iy0 = 0;
        if (iy1 > sh) iy1 = sh;

        unsigned char* drow = dst + (size_t)dy * (size_t)dw * 4u;

        for (int dx = 0; dx < dw; ++dx)
        {
            const double x0 = dx * rx;
            const double x1 = (dx + 1) * rx;
            int ix0 = (int)x0;
            int ix1 = (int)ceil(x1);
            if (ix0 < 0) ix0 = 0;
            if (ix1 > sw) ix1 = sw;

            double accB = 0.0, accG = 0.0, accR = 0.0, wsum = 0.0;

            for (int y = iy0; y < iy1; ++y)
            {
                const double ye = (y1 < (double)y + 1.0) ? y1 : (double)y + 1.0;
                const double ys = (y0 > (double)y) ? y0 : (double)y;
                const double wy = ye - ys;
                if (wy <= 0.0)
                    continue;
                const unsigned char* srow = src + ((size_t)y * (size_t)sw + (size_t)ix0) * 4u;
                for (int x = ix0; x < ix1; ++x, srow += 4)
                {
                    const double xe = (x1 < (double)x + 1.0) ? x1 : (double)x + 1.0;
                    const double xs = (x0 > (double)x) ? x0 : (double)x;
                    const double wx = xe - xs;
                    if (wx <= 0.0)
                        continue;
                    const double w = wx * wy;
                    accB += w * srow[0];
                    accG += w * srow[1];
                    accR += w * srow[2];
                    wsum += w;
                }
            }

            unsigned char* d = drow + (size_t)dx * 4u;
            if (wsum > 0.0)
            {
                const double inv = 1.0 / wsum;
                d[0] = (unsigned char)(accB * inv + 0.5);
                d[1] = (unsigned char)(accG * inv + 0.5);
                d[2] = (unsigned char)(accR * inv + 0.5);
            }
            else
            {
                d[0] = d[1] = d[2] = 0;
            }
            d[3] = 255;      // opaque: the panel never hands the compositor 0 alpha
        }
    }

    {
        unsigned long long inkCount = 0, lumaSum = 0;
        for (int y = 0; y < dh; ++y)
        {
            const unsigned char* d = dst + (size_t)y * (size_t)dw * 4u;
            for (int x = 0; x < dw; ++x, d += 4)
            {
                const unsigned mx = d[0] > d[1] ? (d[0] > d[2] ? d[0] : d[2])
                                                : (d[1] > d[2] ? d[1] : d[2]);
                if (mx > 40u) ++inkCount;
                lumaSum += ((unsigned)d[1] * 3u + d[0] + d[2]) >> 2;
            }
        }
        const unsigned long long n = (unsigned long long)dw * (unsigned long long)dh;
        g_inkPermille  = n ? (uint32_t)((inkCount * 1000ull) / n) : 0;
        g_lumaPermille = n ? (uint32_t)((lumaSum  * 1000ull) / n) : 0;
    }
}

// everything after the pixels are in g_conv: checksum, publish, dump, log, counters
static void finish_probe(const WorkItem& it, DXGI_FORMAT fmt, int64_t us)
{
    const unsigned char* p = g_conv;
    unsigned long long n = (unsigned long long)it.w * (unsigned long long)it.h;

    // mode 2: UI ink.  The crop is the centre of the redirected Slate canvas, which is
    // cleared to transparent black before Slate draws, so *only UI pixels are non-black*
    // -- the world can never be mistaken for UI here.  A menu puts art across the centre,
    // an in-game HUD leaves it empty.  This is the one signal the shape machine trusts.
    if (it.probe == 2)
    {
        unsigned long long ink = 0;
        for (unsigned long long i = 0; i < n; ++i, p += 4)
        {
            const unsigned mx = (p[0] > p[1] ? p[0] : p[1]) > p[2]
                              ? ((p[0] > p[1] ? p[0] : p[1]))
                              : p[2];
            if (mx > 40u) ++ink;
        }
        const uint32_t permille = n ? (uint32_t)((ink * 1000ull) / n) : 0;
        InterlockedExchange(&g_uiInk, (LONG)permille);
        InterlockedIncrement(&g_inkProbes);

        static uint32_t s_lastLogged = 0xFFFFFFFFu;
        if (permille != s_lastLogged)
        {
            s_lastLogged = permille;
            logf("[ink] UI canvas centre %ux%u ink %u/1000 (menu art is dense, HUD is sparse)  "
                 "readback=%lldus", it.w, it.h, permille, (long long)us);
        }
        return;
    }

    unsigned long long sum = 0;
    for (unsigned long long i = 0; i < n; ++i, p += 4)
        sum += ((unsigned)p[1] * 3u + p[0] + p[2]) >> 2;

    const LONG luma = n ? (LONG)((sum * 1000ull) / n) : 0;
    InterlockedExchange(&g_sceneLuma, luma);
    InterlockedIncrement(&g_probes);
    logf("[probe] scene %ux%u luma %ld/1000 (world %s)  readback=%lldus", it.w, it.h,
         (long)luma, luma > 4000 ? "is rendering" : "is BLACK - a UI-only screen",
         (long long)us);
}

static void finish_frame(const WorkItem& it, DXGI_FORMAT fmt, int64_t us)
{
    const double nowS = (double)GetTickCount64() / 1000.0;

    if (!g_shmBase)
    {
        const ULONGLONG now = GetTickCount64();
        if (now >= g_shmNextTry)
        {
            char why[256] = { 0 };
            if (pvr_ui_map_create(&g_shm, &g_shmBase, why, sizeof(why)))
            {
                logf("[shm] mapped %s at %p (%u B requested, v3 block at +%u)",
                     PVR_HEAD_SHM_NAME, g_shmBase, PVR_UI_SECTION_SIZE, PVR_UI_OFFSET);
            }
            else
            {
                g_shmNextTry = now + 2000;
                logf("[shm] mapping unavailable: %s", why);
            }
        }
    }

    // ---- what actually gets published: the panel-sized frame ------------------
    const int panelSized = (it.w == PVR_UI_W && it.h == PVR_UI_H);
    const unsigned char* pub = g_conv;
    int pw = (int)it.w, ph = (int)it.h;
    size_t pbytes = (size_t)it.w * 4u * (size_t)it.h;
    int reduced = 0;

    if (!panelSized && it.w >= PVR_UI_W && it.h >= PVR_UI_H)
    {
        if (!g_panelBuf)
            g_panelBuf = (unsigned char*)malloc(PVR_UI_BYTES);
        if (g_panelBuf)
        {
            LARGE_INTEGER r0, r1, rf;
            QueryPerformanceCounter(&r0);
            QueryPerformanceFrequency(&rf);
            reduce_to_panel(g_conv, (int)it.w, (int)it.h);
            QueryPerformanceCounter(&r1);
            g_reduceUs = (int64_t)(double)((r1.QuadPart - r0.QuadPart) * 1000000.0 / (double)rf.QuadPart);
            pub = g_panelBuf; pw = (int)PVR_UI_W; ph = (int)PVR_UI_H; pbytes = PVR_UI_BYTES;
            reduced = 1;
            InterlockedIncrement(&g_reduced);
        }
    }

    const uint64_t cks = pvr_ui_checksum(pub, pbytes);

    if (!reduced && !panelSized)
    {
        logf("[frame] %ux%u neither the %ux%u panel block nor large enough to reduce - dumped, not published",
             it.w, it.h, (unsigned)PVR_UI_W, (unsigned)PVR_UI_H);
    }
    else if (g_shmBase)
    {
        pvr_ui_publish(g_shmBase, 1, nowS, cks, it.round, pub, g_inkPermille,
                       (uint32_t)(g_sceneLuma < 0 ? 0 : g_sceneLuma));
        InterlockedIncrement(&g_pubOk);
    }
    else
    {
        InterlockedIncrement(&g_pubFail);
    }

    if (g_dumpEvery > 0)
    {
        static volatile LONG dumps = 0;
        const LONG n = InterlockedIncrement(&dumps);
        if (n <= 3 || (g_dumpEvery == 1) || (n % g_dumpEvery) == 0)
        {
            char path[256];
            _snprintf_s(path, sizeof(path), _TRUNCATE, pvr_path("out/uipipe/frame_%04ld.bmp"), n);
            write_bmp(path, pub, pw, ph);
        }
    }

    g_rbMicros = us;
    InterlockedIncrement(&g_rbOk);

    logf("[pub] round %llu: %llux%llu slot %s -> %ux%u BGRA8 published (%u bytes, checksum=0x%016llx, %s)  "
         "readback=%lldus  thread=%lu",
         (unsigned long long)it.round, (unsigned long long)it.w, (unsigned long long)it.h,
         dxgi_name(fmt), pw, ph, (unsigned)pbytes, (unsigned long long)cks,
         reduced ? "area-reduced whole slot" : "already panel size",
         (long long)us, GetCurrentThreadId());
    logf("[pub]   ink %u/1000 of the UI canvas, scene luma %ld/1000 (world %s), probes %ld",
         g_inkPermille, (long)g_sceneLuma,
         g_sceneLuma > 4000 ? "is rendering" : "BLACK", (long)g_probes);
    if (reduced)
        logf("[pub]   reduction took %lld us (readback %lld us, total %lld us of CPU per panel frame)",
             (long long)g_reduceUs, (long long)us, (long long)g_reduceUs + (long long)us);
}

// ---- D3D11: the path this game actually takes --------------------------------
static void rb_run_d3d11(const WorkItem& it, LARGE_INTEGER t0, LARGE_INTEGER freq)
{
    ID3D11Texture2D* tex = (ID3D11Texture2D*)it.native;
    D3D11_TEXTURE2D_DESC td;
    memset(&td, 0, sizeof(td));
    tex->GetDesc(&td);

    if (td.Width < it.w || td.Height < it.h)
    {
        logf("[rb11] unexpected texture size %ux%u (wanted >= %ux%u)", td.Width, td.Height, it.w, it.h);
        InterlockedIncrement(&g_rbFail);
        return;
    }

    ID3D11Device* dev = NULL;
    tex->GetDevice(&dev);
    if (!dev)
    {
        logf("[rb11] GetDevice failed");
        InterlockedIncrement(&g_rbFail);
        return;
    }
    ID3D11DeviceContext* ctx = NULL;
    dev->GetImmediateContext(&ctx);
    if (!ctx)
    {
        dev->Release();
        logf("[rb11] GetImmediateContext failed");
        InterlockedIncrement(&g_rbFail);
        return;
    }

    // The staging texture must match the copy geometry exactly: the probe round asks for
    // 480x270 while the panel round asks for the full slot, and caching on the device and
    // format alone silently kept the first size (CopyResource then failed and the panel
    // stopped receiving frames at all).
    if (g_d11Dev != dev || !g_d11Stage || g_d11StageFmt != td.Format ||
        g_d11StageW != it.w || g_d11StageH != it.h)
    {
        d11_release();
        g_d11Dev = dev;
        dev->AddRef();
        g_d11Ctx = ctx;
        ctx->AddRef();

        D3D11_TEXTURE2D_DESC sd = td;
        sd.Usage          = D3D11_USAGE_STAGING;
        sd.BindFlags      = 0;
        sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        sd.MiscFlags      = 0;
        sd.Width          = it.w;
        sd.Height         = it.h;
        sd.ArraySize      = 1;
        sd.MipLevels      = 1;
        sd.SampleDesc.Count   = 1;
        sd.SampleDesc.Quality = 0;

        const HRESULT hr = dev->CreateTexture2D(&sd, NULL, &g_d11Stage);
        if (FAILED(hr) || !g_d11Stage)
        {
            logf("[rb11] CreateTexture2D(staging %ux%u fmt=%d) hr=0x%08lX", it.w, it.h,
                 (int)td.Format, (unsigned long)hr);
            d11_release();
            dev->Release();
            ctx->Release();
            InterlockedIncrement(&g_rbFail);
            return;
        }
        g_d11StageFmt = td.Format;
        g_d11StageW = it.w;
        g_d11StageH = it.h;
        g_d11StagePitch = it.w * 4u;

        // D3D11's immediate context is NOT thread-safe, and the engine drives it from
        // its own RHI thread.  A CopyResource/Map issued from here while that thread is
        // mid-call corrupts the command stream (observed: the game's render loop stops
        // calling the Slate pass within seconds).  ID3D11Multithread is the documented
        // mechanism: with protection on, the runtime serialises immediate-context calls
        // so both threads can use it.  It is enabled once, and the state is logged.
        ID3D11Multithread* mt = NULL;
        if (SUCCEEDED(ctx->QueryInterface(__uuidof(ID3D11Multithread), (void**)&mt)) && mt)
        {
            const BOOL before = mt->GetMultithreadProtected();
            if (!before)
                mt->SetMultithreadProtected(TRUE);
            logf("[rb11] immediate-context multithread protection: %s -> %s",
                 before ? "already ON" : "was OFF", mt->GetMultithreadProtected() ? "ON" : "still OFF");
            mt->Release();
        }
        else
        {
            logf("[rb11] ID3D11Multithread unavailable - cross-thread calls stay unprotected");
        }
        logf("[rb11] D3D11 readback ready: staging %ux%u fmt=%d (%s) on the game's immediate "
             "context %p (device %p)", it.w, it.h, (int)td.Format, dxgi_name(td.Format),
             ctx, dev);
    }

    ctx->CopyResource(g_d11Stage, tex);

    D3D11_MAPPED_SUBRESOURCE m;
    memset(&m, 0, sizeof(m));
    const HRESULT mhr = ctx->Map(g_d11Stage, 0, D3D11_MAP_READ, 0, &m);
    if (FAILED(mhr) || !m.pData)
    {
        logf("[rb11] Map(staging) hr=0x%08lX pData=%p", (unsigned long)mhr, m.pData);
        InterlockedIncrement(&g_rbFail);
        ctx->Release();
        dev->Release();
        return;
    }

    BYTE* cvt = conv_buffer((size_t)it.w * 4u * it.h);
    const int ok = cvt ? convert_texels(td.Format, (const BYTE*)m.pData, m.RowPitch, it.w, it.h, cvt) : 0;
    ctx->Unmap(g_d11Stage, 0);

    LARGE_INTEGER t1;
    QueryPerformanceCounter(&t1);
    const int64_t us = (int64_t)(double)((t1.QuadPart - t0.QuadPart) * 1000000.0 / (double)freq.QuadPart);

    ctx->Release();
    dev->Release();

    if (!ok)
    {
        logf("[rb11] unsupported format %d (%s): cannot convert to BGRA8", (int)td.Format,
             dxgi_name(td.Format));
        InterlockedIncrement(&g_rbFail);
        return;
    }
    if (it.probe) finish_probe(it, td.Format, us);
    else          finish_frame(it, td.Format, us);
}

// ---- D3D12: kept for a game that runs D3D12 ---------------------------------
static int rb_prepare12(ID3D12Device* dev, DXGI_FORMAT fmt, UINT w, UINT h)
{
    if (g_dev == dev && g_queue && g_alloc && g_list && g_fence && g_stage && g_fenceEvent &&
        g_stageFmt == fmt)
        return 1;

    d12_release();
    g_stageFmt = DXGI_FORMAT_UNKNOWN;
    if (!dev)
        return 0;

    dev->AddRef();
    g_dev = dev;

    D3D12_COMMAND_QUEUE_DESC qd;
    memset(&qd, 0, sizeof(qd));
    qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    qd.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
    if (FAILED(dev->CreateCommandQueue(&qd, __uuidof(ID3D12CommandQueue), (void**)&g_queue)))
    {
        logf("[rb12] CreateCommandQueue failed");
        goto fail;
    }
    if (FAILED(dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                           __uuidof(ID3D12CommandAllocator), (void**)&g_alloc)))
    {
        logf("[rb12] CreateCommandAllocator failed");
        goto fail;
    }
    if (FAILED(dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, g_alloc, NULL,
                                      __uuidof(ID3D12GraphicsCommandList), (void**)&g_list)))
    {
        logf("[rb12] CreateCommandList failed");
        goto fail;
    }
    g_list->Close();
    if (FAILED(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), (void**)&g_fence)))
    {
        logf("[rb12] CreateFence failed");
        goto fail;
    }
    if (!g_fenceEvent)
        g_fenceEvent = CreateEventA(NULL, FALSE, FALSE, NULL);

    g_stagePitch = w * 4u;
    if (g_stagePitch % 256u)
        g_stagePitch = (g_stagePitch + 255u) & ~255u;

    D3D12_HEAP_PROPERTIES hp;
    memset(&hp, 0, sizeof(hp));
    hp.Type = D3D12_HEAP_TYPE_READBACK;
    hp.CreationNodeMask = 1;
    hp.VisibleNodeMask = 1;

    D3D12_RESOURCE_DESC bd;
    memset(&bd, 0, sizeof(bd));
    bd.Dimension        = D3D12_RESOURCE_DIMENSION_BUFFER;
    bd.Width            = (UINT64)g_stagePitch * h;
    bd.Height           = 1;
    bd.DepthOrArraySize = 1;
    bd.MipLevels        = 1;
    bd.Format           = DXGI_FORMAT_UNKNOWN;
    bd.SampleDesc.Count = 1;
    bd.Layout           = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    if (FAILED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &bd,
                                            D3D12_RESOURCE_STATE_COPY_DEST, NULL,
                                            __uuidof(ID3D12Resource), (void**)&g_stage)))
    {
        logf("[rb12] CreateCommittedResource(readback) failed");
        goto fail;
    }

    logf("[rb12] D3D12 readback ready: queue/allocator/list/fence + readback buffer %u B",
         (unsigned)(g_stagePitch * h));
    g_stageFmt = fmt;
    return 1;

fail:
    d12_release();
    return 0;
}

static void rb_run_d3d12(const WorkItem& it, LARGE_INTEGER t0, LARGE_INTEGER freq)
{
    ID3D12Resource* res = (ID3D12Resource*)it.native;
    const D3D12_RESOURCE_DESC rd = res->GetDesc();
    if (rd.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || rd.Width < it.w || rd.Height < it.h)
    {
        logf("[rb12] unexpected resource desc: dim=%d %llux%u fmt=%d", (int)rd.Dimension,
             (unsigned long long)rd.Width, rd.Height, (int)rd.Format);
        InterlockedIncrement(&g_rbFail);
        return;
    }

    ID3D12Device* dev = NULL;
    if (FAILED(res->GetDevice(__uuidof(ID3D12Device), (void**)&dev)) || !dev)
    {
        logf("[rb12] GetDevice failed");
        InterlockedIncrement(&g_rbFail);
        return;
    }
    if (!rb_prepare12(dev, rd.Format, it.w, it.h))
    {
        dev->Release();
        InterlockedIncrement(&g_rbFail);
        return;
    }

    if (FAILED(g_alloc->Reset()) || FAILED(g_list->Reset(g_alloc, NULL)))
    {
        logf("[rb12] allocator/list Reset failed");
        InterlockedIncrement(&g_rbFail);
        dev->Release();
        return;
    }

    D3D12_RESOURCE_BARRIER b;
    memset(&b, 0, sizeof(b));
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = res;
    b.Transition.Subresource = 0;
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
    b.Transition.StateAfter  = D3D12_RESOURCE_STATE_COPY_SOURCE;
    g_list->ResourceBarrier(1, &b);

    D3D12_TEXTURE_COPY_LOCATION src;
    memset(&src, 0, sizeof(src));
    src.pResource = res;
    src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    src.SubresourceIndex = 0;

    D3D12_TEXTURE_COPY_LOCATION dst;
    memset(&dst, 0, sizeof(dst));
    dst.pResource = g_stage;
    dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint.Offset = 0;
    dst.PlacedFootprint.Footprint.Format   = rd.Format;
    dst.PlacedFootprint.Footprint.Width    = it.w;
    dst.PlacedFootprint.Footprint.Height   = it.h;
    dst.PlacedFootprint.Footprint.Depth    = 1;
    dst.PlacedFootprint.Footprint.RowPitch = g_stagePitch;
    g_list->CopyTextureRegion(&dst, 0, 0, 0, &src, NULL);

    memset(&b, 0, sizeof(b));
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = res;
    b.Transition.Subresource = 0;
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
    b.Transition.StateAfter  = D3D12_RESOURCE_STATE_COMMON;
    g_list->ResourceBarrier(1, &b);

    if (FAILED(g_list->Close()))
    {
        logf("[rb12] list Close failed");
        InterlockedIncrement(&g_rbFail);
        dev->Release();
        return;
    }

    ID3D12CommandList* lists[1] = { g_list };
    g_queue->ExecuteCommandLists(1, lists);
    const UINT64 target = ++g_fenceValue;
    if (FAILED(g_queue->Signal(g_fence, target)))
    {
        logf("[rb12] queue Signal failed");
        InterlockedIncrement(&g_rbFail);
        dev->Release();
        return;
    }
    if (g_fence->GetCompletedValue() < target)
    {
        if (FAILED(g_fence->SetEventOnCompletion(target, g_fenceEvent)))
        {
            logf("[rb12] SetEventOnCompletion failed");
            InterlockedIncrement(&g_rbFail);
            dev->Release();
            return;
        }
        if (WaitForSingleObject(g_fenceEvent, 5000) != WAIT_OBJECT_0)
        {
            logf("[rb12] fence wait timed out: readback dropped");
            InterlockedIncrement(&g_rbFail);
            dev->Release();
            return;
        }
    }

    void* mapped = NULL;
    D3D12_RANGE range = { 0, (SIZE_T)g_stagePitch * it.h };
    if (FAILED(g_stage->Map(0, &range, &mapped)) || !mapped)
    {
        logf("[rb12] staging Map failed");
        InterlockedIncrement(&g_rbFail);
        dev->Release();
        return;
    }

    BYTE* cvt = conv_buffer((size_t)it.w * 4u * it.h);
    const int ok = cvt ? convert_texels(rd.Format, (const BYTE*)mapped, g_stagePitch, it.w, it.h, cvt) : 0;
    const D3D12_RANGE noWrite = { 0, 0 };
    g_stage->Unmap(0, &noWrite);
    dev->Release();

    LARGE_INTEGER t1;
    QueryPerformanceCounter(&t1);
    const int64_t us = (int64_t)(double)((t1.QuadPart - t0.QuadPart) * 1000000.0 / (double)freq.QuadPart);

    if (!ok)
    {
        logf("[rb12] unsupported format %d (%s)", (int)rd.Format, dxgi_name(rd.Format));
        InterlockedIncrement(&g_rbFail);
        return;
    }
    finish_frame(it, rd.Format, us);
}

static void rb_run(const WorkItem& it)
{
    if (it.gpuShareOnly) {
        run_gpu_share(it);
        return;
    }
    LARGE_INTEGER t0, freq;
    QueryPerformanceCounter(&t0);
    QueryPerformanceFrequency(&freq);

    if (it.kind == RBK_D3D11)      rb_run_d3d11(it, t0, freq);
    else if (it.kind == RBK_D3D12) rb_run_d3d12(it, t0, freq);

}

static DWORD WINAPI worker_thread(LPVOID)
{
    for (;;)
    {
        WaitForSingleObject(g_workEvent, 200);
        WorkItem it;
        memset(&it, 0, sizeof(it));
        int have = 0;
        EnterCriticalSection(&g_workCs);
        if (g_workPending)
        {
            it = g_work;
            g_workPending = 0;
            g_work.native = NULL;
            g_work.sceneNative = NULL;
            have = 1;
        }
        LeaveCriticalSection(&g_workCs);
        if (!have)
            continue;

        rb_run(it);
        if (!it.gpuShareOnly && it.native) ((IUnknown*)it.native)->Release();
    }
    return 0;
}

static void post_share_work(void* uiNative, UINT uw, UINT uh, void* sceneNative, UINT sw, UINT sh)
{
    if ((!uiNative && !sceneNative) || !g_workEvent)
        return;

    if (uiNative)    ((IUnknown*)uiNative)->AddRef();
    if (sceneNative) ((IUnknown*)sceneNative)->AddRef();

    EnterCriticalSection(&g_workCs);
    if (g_work.native)      ((IUnknown*)g_work.native)->Release();
    if (g_work.sceneNative) ((IUnknown*)g_work.sceneNative)->Release();
    memset(&g_work, 0, sizeof(g_work));
    g_work.native       = uiNative;
    g_work.sceneNative  = sceneNative;
    g_work.kind         = RBK_D3D11;
    g_work.w            = uw;
    g_work.h            = uh;
    g_work.sw           = sw;
    g_work.sh           = sh;
    g_work.gpuShareOnly = 1;
    g_workPending = 1;
    LeaveCriticalSection(&g_workCs);
    SetEvent(g_workEvent);
}

static void post_readback(void* native, int kind, UINT w, UINT h, uint64_t round)
{
    if (!native || !g_workEvent)
        return;

    // the texture stays alive across the hand-off
    if (kind == RBK_D3D11) ((IUnknown*)native)->AddRef();
    else if (kind == RBK_D3D12) ((IUnknown*)native)->AddRef();

    EnterCriticalSection(&g_workCs);
    if (g_work.native)                       // a previous readback is still queued
        ((IUnknown*)g_work.native)->Release();
    if (g_work.sceneNative)
        ((IUnknown*)g_work.sceneNative)->Release();
    memset(&g_work, 0, sizeof(g_work));
    g_work.native = native;
    g_work.kind = kind;
    g_work.w = w;
    g_work.h = h;
    g_work.probe = g_probeMode;
    g_work.round = round;
    g_work.gpuShareOnly = 0;
    g_workPending = 1;
    LeaveCriticalSection(&g_workCs);
    SetEvent(g_workEvent);
}

// ---------------------------------------------------------------------------
// one round of the RDG trick
// ---------------------------------------------------------------------------
static const int CYCLE_X[] = {    0, 140, 1150, 1560,   0, 1200, 2400, 140, 700, 1150, 2000, 2900 };
static const int CYCLE_Y[] = {    0, 650,    0, 1180, 600,  600, 1200, 730, 1250, 120, 1180, 300 };

static void one_round(void* gb, const void* inputs, void* texOverride)
{
    BYTE* tex = texOverride ? (BYTE*)texOverride
                            : *(BYTE**)((const BYTE*)inputs + SPI_ELEMENTS);

    load_cfg();
    long n = InterlockedIncrement(&g_rounds);

    if (!tex)
    {
        logf("[round %ld] elements texture NULL - skip", n);
        InterlockedIncrement(&g_fail);
        return;
    }

    // ---- 1. the desc, straight out of the live source texture -----------------
    alignas(16) BYTE desc[DESC_SIZE];
    if (!safe_range(tex + TEX_DESC, DESC_SIZE))
    {
        logf("[round %ld] source desc not readable - skip", n);
        InterlockedIncrement(&g_fail);
        return;
    }
    memcpy(desc, tex + TEX_DESC, DESC_SIZE);

    const int sx = *(const int*)(desc + D_EXTENT_X);
    const int sy = *(const int*)(desc + D_EXTENT_Y);
    const int fmt = *(const unsigned char*)(desc + D_FORMAT);
    const int mips = *(const unsigned char*)(desc + D_NUMMIPS);
    const int samples = *(const unsigned char*)(desc + D_NUMSAMPLES);
    const int depth = *(const unsigned short*)(desc + D_DEPTH);
    const int arr = *(const unsigned short*)(desc + D_ARRAYSIZE);
    const unsigned long long flagsBefore = *(const unsigned long long*)(desc + D_FLAGS);

    if (sx <= 0 || sy <= 0 || sx > 16384 || sy > 16384 || fmt == 0 || fmt > 0x7F ||
        mips < 1 || samples < 1 || arr < 1 || depth < 1)
    {
        logf("[round %ld] desc implausible (extent=%dx%d fmt=%d) - not calling CreateTexture",
             n, sx, sy, fmt);
        InterlockedIncrement(&g_fail);
        return;
    }

    // ---- pick the source window ----------------------------------------------
    if (g_cycle)
    {
        g_srcX = CYCLE_X[g_cycleIdx % (int)(sizeof(CYCLE_X) / sizeof(CYCLE_X[0]))];
        g_srcY = CYCLE_Y[g_cycleIdx % (int)(sizeof(CYCLE_Y) / sizeof(CYCLE_Y[0]))];
        ++g_cycleIdx;
    }
    int dstW = (int)PVR_UI_W, dstH = (int)PVR_UI_H;
    int srcX = g_srcX, srcY = g_srcY;
    if (g_probeMode)
    {
        dstW = (int)PVR_PROBE_W;
        dstH = (int)PVR_PROBE_H;
        srcX = (sx - dstW) / 2;                 // centre of the screen: where a world shows
        srcY = (sy - dstH) / 2;
        if (srcX < 0) srcX = 0;
        if (srcY < 0) srcY = 0;
    }
    else if (g_full || texOverride)
    {
        dstW = sx; dstH = sy; srcX = 0; srcY = 0;      // the whole texture: a panel needs
                                                       // all of the UI, not a window of it
    }
    if (srcX + dstW > sx) srcX = sx - dstW;
    if (srcY + dstH > sy) srcY = sy - dstH;
    if (srcX < 0) srcX = 0;
    if (srcY < 0) srcY = 0;
    g_pendW = (UINT)dstW;
    g_pendH = (UINT)dstH;

    // ---- 2/3. patch extent + ShaderResource, create, copy a 512x128 window ----
    *(int*)(desc + D_EXTENT_X) = dstW;
    *(int*)(desc + D_EXTENT_Y) = dstH;
    *(unsigned long long*)(desc + D_FLAGS) = flagsBefore | TEXCREATE_SHADER_RESOURCE;

    void* created = g_create(gb, desc, (const void*)g_name, 0);
    if (!created)
    {
        logf("[round %ld] CreateTexture NULL - skip (src %dx%d fmt=%d flags=0x%llx)",
             n, sx, sy, fmt, flagsBefore);
        InterlockedIncrement(&g_fail);
        return;
    }
    InterlockedIncrement(&g_created);

    FRHICopyTextureInfo info;
    memset(&info, 0, sizeof(info));
    info.Size.X = dstW;
    info.Size.Y = dstH;
    info.Size.Z = 0;
    info.SourcePosition.X = srcX;
    info.SourcePosition.Y = srcY;
    info.SourcePosition.Z = 0;
    info.DestPosition.X = 0;
    info.DestPosition.Y = 0;
    info.DestPosition.Z = 0;
    info.SourceSliceIndex = 0;
    info.DestSliceIndex = 0;
    info.NumSlices = 1;
    info.SourceMipIndex = 0;
    info.DestMipIndex = 0;
    info.NumMips = 1;

    g_copy(gb, tex, created, &info);
    InterlockedIncrement(&g_copied);

    if (g_probeMode) g_extract(gb, created, (void**)&g_probePooled, 0);
    else             g_extract(gb, created, (void**)&g_pooled, 0);

    if (n <= 3 || (n % 15) == 0)
    {
        logf("[round %ld] src %dx%d fmt=%d flags=0x%llx | dst %ux%u | window at (%d,%d) | "
             "CreateTexture=%p copy+extract queued | rounds=%ld created=%ld copied=%ld filled=%ld",
             n, sx, sy, fmt, flagsBefore, dstW, dstH, srcX, srcY, created,
             (long)g_rounds, (long)g_created, (long)g_copied, (long)g_filled);
    }

    g_pendingTex = created;
    g_pendingRound = n;
    InterlockedExchange(&g_pendingProbe, g_probeMode ? 1 : 0);
    if (g_probeMode) InterlockedExchange(&g_pendingProbeMode, g_probeMode);
    InterlockedExchange(&g_pending, 1);
}

// the extraction slot, one invocation later
// the probe's own extraction slot -- handled first and independently
static void check_probe_slot(void)
{
    void* volatile* p = &g_probePooled;
    void* got = *p;
    if (!got)
        return;
    const int mode = (int)InterlockedExchange(&g_pendingProbeMode, 0);
    if (!mode) return;

    RhiInfo ri;
    memset(&ri, 0, sizeof(ri));
    if (!resolve_rhi(got, &ri))
        return;

    void* vt = NULL;
    if (!safe_read_ptr(ri.rhi, &vt) || !vt)
        return;
    void* fn = NULL;
    if (!safe_read_ptr((const BYTE*)vt + ri.nativeIdx * sizeof(void*), &fn) || !fn || !safe_range(fn, 8))
        return;

    typedef void* (*PFN_GetNative)(void*);
    void* native = ((PFN_GetNative)fn)(ri.rhi);
    if (!native)
        return;

    char mod[MAX_PATH] = { 0 };
    module_of(*(void**)native, mod, sizeof(mod));
    int kind = RBK_NONE;
    if (str_contains_ci(mod, "d3d12"))      kind = RBK_D3D12;
    else if (str_contains_ci(mod, "d3d11")) kind = RBK_D3D11;
    if (kind == RBK_NONE)
        return;

    g_probeMode = (mode == 2) ? 2 : 1;
    post_readback(native, kind, g_probeW, g_probeH, 0);
    g_probeMode = 0;
}

// A UI-ink round is identical to a scene probe except that the crop comes from OUR
// UI-only canvas instead of the scene, and the finished crop is scored for coverage
// instead of brightness.  It is queued through the same probe slot, so it can never
// race the UI publication (which is pure GPU on this path).

static void check_slot(long slateCall)
{
    void* got = *(void* volatile*)&g_pooled;
    if (!got)
        return;

    InterlockedIncrement(&g_filled);

    RhiInfo ri;
    memset(&ri, 0, sizeof(ri));
    if (!resolve_rhi(got, &ri))
    {
        if (g_filled <= 3)
            logf("[slot] pooled %p: no FRHITexture found in the object", got);
        return;
    }

    // call GetNativeResource() and hand the resource to the worker
    void* vt = NULL;
    int ok = 0;
    if (safe_read_ptr(ri.rhi, &vt) && vt)
    {
        void* fn = NULL;
        if (safe_read_ptr((const BYTE*)vt + ri.nativeIdx * sizeof(void*), &fn) && fn &&
            safe_range(fn, 8))
        {
            typedef void* (*PFN_GetNative)(void*);
            void* native = ((PFN_GetNative)fn)(ri.rhi);
            if (native && safe_range(native, sizeof(void*)))
            {
                char mod[MAX_PATH];
                module_of(*(void**)native, mod, sizeof(mod));
                const char* leaf = strrchr(mod, '\\');
                leaf = leaf ? leaf + 1 : mod;

                int kind = RBK_NONE;
                if (str_contains_ci(mod, "d3d12"))      kind = RBK_D3D12;
                else if (str_contains_ci(mod, "d3d11")) kind = RBK_D3D11;

                if (slateCall <= 3 || (g_filled % 30) == 0)
                {
                    logf("[slot] slate#%ld pooled=%p rhi=%p(+0x%X) GetNativeResource -> %p (%s)%s",
                         slateCall, got, ri.rhi, ri.objOff, native, leaf[0] ? leaf : "?",
                         kind == RBK_NONE ? "  not a known D3D resource - untouched"
                                          : (kind == RBK_D3D11 ? "  D3D11 texture"
                                                               : "  D3D12 resource"));
                }

                if (kind != RBK_NONE)
                {
                    const uint64_t round = (uint64_t)(g_pendingRound > 0 ? g_pendingRound : 0);
                    g_probeMode = (int)InterlockedExchange(&g_pendingProbe, 0);
                    post_readback(native, kind, g_pendW, g_pendH, round);
                    ok = 1;
                }
            }
            else
            {
                logf("[slot] slate#%ld GetNativeResource -> %p (not a readable object)", slateCall, native);
            }
        }
    }
    if (!ok && g_filled <= 3)
        logf("[slot] slate#%ld pooled=%p rhi=%p: readback not posted", slateCall, got, ri.rhi);
}

static void* resolve_d3d11_native(void* got)
{
    if (!got) return NULL;
    RhiInfo ri;
    memset(&ri, 0, sizeof(ri));
    if (!resolve_rhi(got, &ri)) return NULL;
    void* vt = NULL;
    if (!safe_read_ptr(ri.rhi, &vt) || !vt) return NULL;
    void* fn = NULL;
    if (!safe_read_ptr((const BYTE*)vt + ri.nativeIdx * sizeof(void*), &fn) || !fn || !safe_range(fn, 8))
        return NULL;
    typedef void* (*PFN_GetNative)(void*);
    void* native = ((PFN_GetNative)fn)(ri.rhi);
    if (!native || !safe_range(native, sizeof(void*))) return NULL;
    char mod[MAX_PATH] = { 0 };
    module_of(*(void**)native, mod, sizeof(mod));
    if (!str_contains_ci(mod, "d3d11")) return NULL;
    return native;
}

// ---- hook --------------------------------------------------------------------
static void detour_SlatePass(void* gb, const void* policy, const void* inputs,
                             const void* batchView, int firstBatch, IntervalI32 layerRange)
{
    if (!g_orig)
        return;

    const long n = InterlockedIncrement(&g_slateCalls);

    {
        static ULONGLONG lastCfgMs = 0;
        const ULONGLONG nowMs = GetTickCount64();
        if ((nowMs - lastCfgMs) >= 1000ull)
        {
            lastCfgMs = nowMs;
            load_cfg();
        }
        // Instant mode switch via shared memory (zero 1s race with pukevr.dll)
        if (g_shmBase)
        {
            uint32_t gm = 0;
            if (pvr_mode_read(g_shmBase, &gm))
            {
                g_suspended = (gm != 0) ? 1 : 0;
                if (gm != 0)
                {
                    g_uiFloat  = 0;
                    g_shareGpu = 0;
                    g_pubUI    = 0;
                }
            }
        }
    }

    // Gameplay shape: the floating panel is retired and the presenter feeds itself from
    // the game window, so every capture round here is pure cost.  In this state the
    // legacy CPU path measured 430-460 ms per 1920x1080 readback, which pinned the game
    // at 4-5 fps; standing down restores the engine's own frame rate.
    if (g_suspended)
    {
        g_orig(gb, policy, inputs, batchView, firstBatch, layerRange);
        return;
    }

    // The probe slot is consumed on BOTH paths.  In share mode the CPU readback never
    // runs, so leaving this inside check_slot() meant the probe result was produced but
    // never collected -- which is why the ink signal read 0 for the whole session and the
    // automatic shape switch could never fire.
    check_probe_slot();

    const int useShare = (g_shareGpu && g_dumpEvery == 0 && !g_cpuPub);
    if (useShare)
    {
        void* uiNative = NULL;
        void* scNative = NULL;
        if (InterlockedExchange(&g_pending, 0) == 1)
        {
            void* got = *(void* volatile*)&g_pooled;
            // RDG replaces the owning TRefCountPtr on the next extraction.
            if (got) {
                InterlockedIncrement(&g_filled);
                uiNative = resolve_d3d11_native(got);
            }
        }
        if (InterlockedExchange(&g_scenePending, 0) == 1)
        {
            void* got = *(void* volatile*)&g_scenePooled;
            if (got) {
                scNative = resolve_d3d11_native(got);
            }
        }
        if (uiNative || scNative)
            post_share_work(uiNative, g_pendW, g_pendH, scNative, g_scenePendW, g_scenePendH);
    }
    else
    {
        if (InterlockedExchange(&g_pending, 0) == 1)
            check_slot(n);
    }

    if (g_uiFloat && inputs && g_create)
    {
        BYTE* sceneTex = *(BYTE**)((const BYTE*)inputs + SPI_ELEMENTS);
        if (sceneTex && safe_range(sceneTex + TEX_DESC, DESC_SIZE))
        {
            alignas(16) BYTE desc[DESC_SIZE];
            memcpy(desc, sceneTex + TEX_DESC, DESC_SIZE);
            const int sx = *(const int*)(desc + D_EXTENT_X);
            const int sy = *(const int*)(desc + D_EXTENT_Y);
            if (sx >= 1920 && sy >= 1080)
            {
                const unsigned long long flagsBefore = *(const unsigned long long*)(desc + D_FLAGS);
                *(unsigned long long*)(desc + D_FLAGS) = flagsBefore | TEXCREATE_SHADER_RESOURCE;

                void* ours = g_create(gb, desc, NULL, 0);
                if (ours)
                {
                    *(void**)((BYTE*)inputs + SPI_ELEMENTS) = ours;
                    const BYTE savedLoad = *((BYTE*)inputs + SPI_LOADACTION);
                    *((BYTE*)inputs + SPI_LOADACTION) = 2;      // ERenderTargetLoadAction::EClear
                    g_uiTex = ours;
                    g_orig(gb, policy, inputs, batchView, firstBatch, layerRange);
                    *((BYTE*)inputs + SPI_LOADACTION) = savedLoad;
                    *(void**)((BYTE*)inputs + SPI_ELEMENTS) = sceneTex;
                    if (g_uiKeep)
                    {
                        // second draw with the original texture: the engine's own UI stays in
                        // the frame as well as in our capture
                        g_orig(gb, policy, inputs, batchView, firstBatch, layerRange);
                    }
                    if (InterlockedIncrement(&g_floatRounds) <= 3 || (g_floatRounds % 120) == 0)
                        logf("[float] round %ld: Slate drawn into our own texture %p (scene %p kept clean)",
                             g_floatRounds, ours, sceneTex);

                    if (useShare && g_extract)
                    {
                        g_pendW = (UINT)sx; g_pendH = (UINT)sy;
                        g_scenePendW = (UINT)sx; g_scenePendH = (UINT)sy;
                        if (g_pubUI)
                        {
                            const ULONGLONG nowMs = GetTickCount64();
                            if (nowMs - g_lastShareUiMs >= (ULONGLONG)g_pubMs)
                            {
                                g_lastShareUiMs = nowMs;
                                g_extract(gb, ours, (void**)&g_pooled, 0);
                                InterlockedIncrement(&g_rounds);
                                InterlockedIncrement(&g_created);
                                InterlockedExchange(&g_pending, 1);
                            }
                        }
                        // ---- UI ink probe: a 480x270 centre crop of OUR canvas ----------
                        // Cheap by construction: 0.5 MB, 1.6 Hz.  The crop is scored for
                        // coverage (not brightness) and published as PvrPipeState.ink,
                        // which is the only signal the presenter's shape machine uses.
                        {
                            const ULONGLONG nowInk = GetTickCount64();
                            if (g_inkProbe && nowInk - g_lastInkProbeMs >= 600ULL)
                            {
                                g_lastInkProbeMs = nowInk;
                                const UINT savedW = g_pendW, savedH = g_pendH;
                                g_probeMode = 2;
                                one_round(gb, inputs, ours);
                                g_probeMode = 0;
                                g_pendW = savedW;
                                g_pendH = savedH;
                            }
                        }

                        g_extract(gb, sceneTex, (void**)&g_scenePooled, 0);
                        InterlockedExchange(&g_scenePending, 1);
                    }
                    else if (g_pubUI && g_copy && g_extract)
                    {
                        const ULONGLONG nowMs = GetTickCount64();
                        if (nowMs - g_lastTry >= (ULONGLONG)g_pubMs)
                        {
                            g_lastTry = nowMs;
                            one_round(gb, inputs, ours);
                        }
                    }
                    return;
                }
            }
        }
        logf("[float] redirect failed (sceneTex=%p create=%p) - drawing into the scene as usual",
             sceneTex, (void*)g_create);
    }

    g_orig(gb, policy, inputs, batchView, firstBatch, layerRange);

    if (useShare && inputs && g_extract)
    {
        BYTE* sceneTex = *(BYTE**)((const BYTE*)inputs + SPI_ELEMENTS);
        if (sceneTex && safe_range(sceneTex + TEX_DESC, DESC_SIZE))
        {
            const int sx = *(const int*)(sceneTex + TEX_DESC + D_EXTENT_X);
            const int sy = *(const int*)(sceneTex + TEX_DESC + D_EXTENT_Y);
            if (sx >= 1920 && sy >= 1080) {
                g_pendW = (UINT)sx; g_pendH = (UINT)sy;
                g_scenePendW = (UINT)sx; g_scenePendH = (UINT)sy;
                g_extract(gb, sceneTex, (void**)&g_scenePooled, 0);
                InterlockedExchange(&g_scenePending, 1);
            }
        }
    }
    else if (inputs && g_create && g_extract && g_copy)
    {
        const ULONGLONG now = GetTickCount64();
        if (now - g_lastTry >= 1000)
        {
            g_lastTry = now;
            one_round(gb, inputs, NULL);
        }
    }
}

// Hook chaining.  Another module in the same process may already route this function
// through its own near relay: prologue `E9 rel32` -> relay `FF 25 <abs64>` -> its detour.
// In that case the prologue no longer matches the shipped bytes and a plain install is
// impossible.  Instead we re-point the *relay* at ourselves and call the previous detour
// as "the original", so their work still happens and ours runs after it -- which is the
// only ordering that gives us a filled element texture (the draw pass runs inside the
// previous detour).
static int chain_existing_hook(BYTE* fn)
{
    if (fn[0] != 0xE9)
        return 0;
    const INT32 rel = *(INT32*)(fn + 1);
    BYTE* relay = fn + 5 + rel;
    if (relay[0] != 0xFF || relay[1] != 0x25)
    {
        logf("[hook] existing jump at %p (E9 rel32=0x%X -> %p) is not an FF 25 relay "
             "(bytes %02X %02X) - refusing to chain", fn, rel, relay, relay[0], relay[1]);
        return 0;
    }
    void* prev = *(void**)(relay + 6);
    DWORD oldProt = 0;
    if (!VirtualProtect(relay + 6, sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProt))
    {
        logf("[hook] chain: VirtualProtect(%p) failed %lu", relay + 6, GetLastError());
        return 0;
    }
    *(void**)(relay + 6) = (void*)&detour_SlatePass;
    VirtualProtect(relay + 6, sizeof(void*), oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), relay, ABS_JMP_LEN);

    g_orig = (PFN_SlatePass)prev;
    logf("[hook] CHAINED: %p already jumps to relay %p -> prev detour %p; relay re-pointed "
         "at ours, prev called through as the original", fn, relay, prev);
    return 1;
}

static int install_slate_hook(void)
{
    BYTE* fn = (BYTE*)g_base + RVA_SLATE_PASS;
    if (memcmp(fn, EXPECTED_PROLOGUE_SLATE, 5) != 0)
    {
        if (chain_existing_hook(fn))
            return 1;
        logf("[hook] FATAL: prologue mismatch at %p: %02X %02X %02X %02X %02X",
             fn, fn[0], fn[1], fn[2], fn[3], fn[4]);
        return 0;
    }
    BYTE* relay = alloc_near(fn, ABS_JMP_LEN);
    if (!relay)
    {
        logf("[hook] FATAL: no relay page near %p", fn);
        return 0;
    }
    emit_abs_jmp(relay, (void*)&detour_SlatePass);

    g_slateTramp = alloc_near(fn, 5 + ABS_JMP_LEN);
    if (!g_slateTramp)
    {
        logf("[hook] FATAL: no trampoline page near %p", fn);
        return 0;
    }
    memcpy(g_slateTramp, fn, 5);
    emit_abs_jmp((BYTE*)g_slateTramp + 5, (void*)(fn + 5));
    g_orig = (PFN_SlatePass)g_slateTramp;

    LONG_PTR delta = (LONG_PTR)relay - (LONG_PTR)(fn + 5);
    if (delta > 0x7FFF0000LL || delta < -0x7FFF0000LL)
    {
        logf("[hook] FATAL: relay %p out of rel32 range from %p", relay, fn);
        return 0;
    }
    DWORD oldProt = 0;
    if (!VirtualProtect(fn, 16, PAGE_EXECUTE_READWRITE, &oldProt))
    {
        logf("[hook] VirtualProtect failed %lu", GetLastError());
        return 0;
    }
    BYTE patch[5];
    patch[0] = 0xE9;
    *(INT32*)(patch + 1) = (INT32)delta;
    memcpy(fn, patch, 5);
    FlushInstructionCache(GetCurrentProcess(), fn, 5);
    VirtualProtect(fn, 16, oldProt, &oldProt);

    logf("[hook] hooked AddSlateDrawElementsPass rva 0x%X at %p (relay %p tramp %p)",
         RVA_SLATE_PASS, fn, relay, g_slateTramp);
    return 1;
}

static void read_env(void)
{
    char buf[64];
    DWORD n = GetEnvironmentVariableA("UIPIPE_SRCX", buf, sizeof(buf) - 1);
    if (n > 0 && n < sizeof(buf)) { buf[n] = 0; g_srcX = atoi(buf); }
    n = GetEnvironmentVariableA("UIPIPE_SRCY", buf, sizeof(buf) - 1);
    if (n > 0 && n < sizeof(buf)) { buf[n] = 0; g_srcY = atoi(buf); }
    n = GetEnvironmentVariableA("UIPIPE_CYCLE", buf, sizeof(buf) - 1);
    if (n > 0 && n < sizeof(buf)) { buf[n] = 0; g_cycle = atoi(buf) ? 1 : 0; }
    n = GetEnvironmentVariableA("UIPIPE_DUMP", buf, sizeof(buf) - 1);
    if (n > 0 && n < sizeof(buf)) { buf[n] = 0; g_dumpEvery = atoi(buf); }
}

// The game re-launches itself through Steam, which does not carry the launcher's
// environment, so a plain key=value file is the reliable control channel.  It is
// re-read once per round, which lets the window be re-aimed without restarting.
static void load_cfg(void)
{
    HANDLE f = PvrCreateFile(g_cfgPath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return;
    char text[1024];
    DWORD got = 0;
    if (!ReadFile(f, text, sizeof(text) - 1, &got, NULL))
        got = 0;
    CloseHandle(f);
    text[got] = 0;

    for (char* line = text; line && *line; )
    {
        char* nl = strchr(line, '\n');
        if (nl) *nl = 0;
        char* eq = strchr(line, '=');
        if (eq)
        {
            *eq = 0;
            const char* k = line;
            while (*k == ' ' || *k == '\t' || *k == '\r') ++k;
            const int v = atoi(eq + 1);
            if (!strcmp(k, "srcx"))       g_srcX = v;
            else if (!strcmp(k, "srcy"))  g_srcY = v;
            else if (!strcmp(k, "cycle")) g_cycle = v ? 1 : 0;
            else if (!strcmp(k, "dump"))  g_dumpEvery = v;
            else if (!strcmp(k, "full"))  g_full = v ? 1 : 0;
            else if (!strcmp(k, "ui_float")) g_uiFloat = v ? 1 : 0;
            else if (!strcmp(k, "ui_keep"))  g_uiKeep  = v ? 1 : 0;
            else if (!strcmp(k, "panel"))  g_pubUI = v ? 1 : 0;
            else if (!strcmp(k, "inkprobe")) g_inkProbe = v ? 1 : 0;
            else if (!strcmp(k, "pubms"))  { if (v >= 16) g_pubMs = v; }
            else if (!strcmp(k, "share"))  g_shareGpu = v ? 1 : 0;
            else if (!strcmp(k, "cpu"))    g_cpuPub = v ? 1 : 0;
        }
        line = nl ? nl + 1 : NULL;
    }
}

// ---- init --------------------------------------------------------------------
static DWORD WINAPI init_thread(LPVOID)
{
    log_init();
    logf("=== uipipe: UI texture -> CPU -> shared memory (UE 5.8.4) ===");
    logf("pid=%lu", GetCurrentProcessId());

    HMODULE mod = GetModuleHandleA(NULL);
    g_base = (void*)mod;
    logf("main module base = %p", g_base);

    read_env();
    load_cfg();
    logf("config: src window (%d,%d) %ux%u  cycle=%d  dump every %d frames  (cfg=%s)",
         g_srcX, g_srcY, PVR_UI_W, PVR_UI_H, g_cycle, g_dumpEvery, g_cfgPath);

    InitializeCriticalSection(&g_workCs);
    g_workEvent = CreateEventA(NULL, FALSE, FALSE, NULL);
    if (g_workEvent)
    {
        HANDLE t = CreateThread(NULL, 0, worker_thread, NULL, 0, NULL);
        if (t) CloseHandle(t);
    }

    g_create  = (PFN_CreateTexture)((BYTE*)g_base + RVA_CREATE_TEXTURE);
    g_extract = (PFN_QueueExtraction)((BYTE*)g_base + RVA_QUEUE_EXTRACT);
    g_copy    = (PFN_CopyTexture)((BYTE*)g_base + RVA_COPY_TEXTURE);
    g_pooled  = NULL;
    logf("CreateTexture=%p QueueTextureExtraction=%p AddCopyTexturePass=%p slot=%p",
         g_create, g_extract, g_copy, (void*)&g_pooled);

    // map the section early so the presenter can attach at any time
    {
        char why[256] = { 0 };
        if (pvr_ui_map_create(&g_shm, &g_shmBase, why, sizeof(why)))
            logf("[shm] %s mapped at %p (v3 UI block at +%u, %u bytes)", PVR_HEAD_SHM_NAME,
                 g_shmBase, PVR_UI_OFFSET, (unsigned)PVR_UI_BYTES);
        else
            logf("[shm] not mapped yet: %s", why);
    }

    if (!install_slate_hook())
    {
        logf("[hook] failed - nothing installed, game untouched");
        return 0;
    }

    for (;;)
    {
        Sleep(2000);
        logf("[t] slate=%ld rounds=%ld created=%ld copied=%ld filled=%ld fail=%ld | "
             "readback ok=%ld fail=%ld last=%lldus | published=%ld | shm=%p",
             (long)g_slateCalls, (long)g_rounds, (long)g_created, (long)g_copied,
             (long)g_filled, (long)g_fail, (long)g_rbOk, (long)g_rbFail,
             (long long)g_rbMicros, (long)g_pubOk, g_shmBase);
    }
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(hModule);
        HANDLE t = CreateThread(NULL, 0, init_thread, NULL, 0, NULL);
        if (t)
            CloseHandle(t);
    }
    else if (reason == DLL_PROCESS_DETACH)
    {
        // tell the presenter not to show a frozen frame after the game goes away
        if (g_shmBase)
            pvr_ui_retire(g_shmBase);
    }
    return TRUE;
}
