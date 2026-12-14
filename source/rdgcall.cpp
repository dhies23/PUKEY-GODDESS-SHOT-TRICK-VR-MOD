// rdgcall.dll -- proof that FRDGBuilder::CreateTexture + QueueTextureExtraction are callable
// from injected code in this UE 5.8.4 monolithic Shipping build, without disturbing rendering.
//
// Does exactly one thing, once per second, inside a hook on AddSlateDrawElementsPass:
//   1. read FSlateDrawElementsPassInputs::ElementsTexture (+8) -> FRDGTexture*
//   2. memcpy the 80-byte FRDGTextureDesc out of FRDGTexture + 0x60   (never synthesised)
//   3. patch Extent to 512x128, call FRDGBuilder::CreateTexture
//   4. QueueTextureExtraction into a static zero-initialised 8-byte slot
// No copy, no second pass, no rendering change.  Nothing in the game directory is touched.
//
// Pinned facts (from src/rdgspike_dis.py / out/rdgspike_report.md, not re-derived here):
//   sizeof(FRDGTextureDesc) = 0x50, FRDGTexture::Desc at FRDGTexture + 0x60
//   desc fields: +0x00 u64 Flags, +0x24 i32 Extent.X, +0x28 i32 Extent.Y,
//                +0x2C u16 Depth, +0x2E u16 ArraySize, +0x30 u8 NumMips,
//                +0x31 u8 NumSamples, +0x32 u8 Dimension, +0x33 u8 Format
//   CreateTexture        (builder=rcx, desc=rdx, name=r8, flags=r9b) -> FRDGTexture*
//   QueueTextureExtraction(builder=rcx, tex=rdx, out=r8, flags=r9b)  -- releases the old slot
//   AddSlateDrawElementsPass entry prologue: 4C 8B DC 55 56 (5 bytes)

#include <windows.h>
#include <stdio.h>
#include <stdarg.h>

#ifndef RDC_LOG_DIR
#define RDC_LOG_DIR "B:\\vr demon\\log\\"
#endif

// ---- anchors (game exe RVAs) -------------------------------------------------
static const DWORD RVA_SLATE_PASS    = 0x31BB800; // AddSlateDrawElementsPass
static const DWORD RVA_CREATE_TEXTURE = 0x2D33150; // FRDGBuilder::CreateTexture
static const DWORD RVA_QUEUE_EXTRACT = 0x3223CB0; // FRDGBuilder::QueueTextureExtraction

static const BYTE EXPECTED_PROLOGUE_SLATE[5] = {0x4C, 0x8B, 0xDC, 0x55, 0x56};

// FSlateDrawElementsPassInputs (sizeof 192, offsets from src/layout_probe.cpp)
#define SPI_ELEMENTS      8
#define SPI_SCENE         16
#define SPI_SCENEVIEWRECT 120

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
#define D_DIMENSION       0x32   // u8 ETextureDimension
#define D_FORMAT          0x33   // u8 EPixelFormat
#define D_UAVFORMAT       0x34   // u8
#define D_FASTVRAM        0x35   // u8
#define D_ALIAS_NUM       0x48   // i32  TArray<EPixelFormat, TInlineAllocator<1>>::Num
#define D_ALIAS_MAX       0x4C   // i32

// what the test asks for
#define TEST_W 512
#define TEST_H 128

// ---- logging -----------------------------------------------------------------
static HANDLE g_log = INVALID_HANDLE_VALUE;
static CRITICAL_SECTION g_logCs;

static void log_init(void)
{
    InitializeCriticalSection(&g_logCs);
    CreateDirectoryA("B:\\vr demon\\log", NULL);
    g_log = CreateFileA(RDC_LOG_DIR "rdgcall.log", GENERIC_WRITE, FILE_SHARE_READ,
                        NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
}

static void logf(const char* fmt, ...)
{
    if (g_log == INVALID_HANDLE_VALUE)
        return;
    char buf[1400];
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

// ---- near allocation & absolute jumps (same mechanism as pukevr.cpp) ----------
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
    const ULONG_PTR WIN = 0x70000000ULL;   // stay well inside the +-2 GB rel32 reach

    if (size < gran)
        size = gran;

    // Walk 64 KB at a time instead of hopping over whole regions: the game reserves
    // multi-GB spans above its image, and hopping over them used to jump straight
    // past the window.  Forward first, then backward.
    int probes = 0, freeHits = 0, allocFails = 0, qFails = 0;
    ULONG_PTR lastP = 0;

    for (int pass = 0; pass < 2; ++pass)
    {
        ULONG_PTR lo = (t > WIN) ? (t - WIN + gran - 1) & ~(gran - 1) : gran;
        ULONG_PTR hi = t + WIN;
        ULONG_PTR p = (pass == 0) ? ((t + gran - 1) & ~(gran - 1)) : t - gran;

        while (p >= lo && p <= hi)
        {
            MEMORY_BASIC_INFORMATION mbi;
            probes++;
            lastP = p;
            if (!VirtualQuery((LPCVOID)p, &mbi, sizeof(mbi)))
            {
                qFails++;
                break;
            }
            ULONG_PTR base = (ULONG_PTR)mbi.BaseAddress;
            if (mbi.State == MEM_FREE)
            {
                freeHits++;
                if (mbi.RegionSize >= size)
                {
                    void* r = VirtualAlloc((LPVOID)base, size, MEM_COMMIT | MEM_RESERVE,
                                           PAGE_EXECUTE_READWRITE);
                    if (r)
                    {
                        long long d = (long long)((ULONG_PTR)r - t);
                        if (d > 0x7F000000LL || d < -0x7F000000LL)
                        {
                            // region started outside the rel32 window: refuse it
                            VirtualFree(r, 0, MEM_RELEASE);
                            allocFails++;
                            goto next_step;
                        }
                        logf("[near] allocated %p (%+lld from %p) after %d probes, "
                             "free-region hits=%d allocFail=%d",
                             r, d, target, probes, freeHits, allocFails);
                        return (BYTE*)r;
                    }
                    allocFails++;
                }
            }
        next_step:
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

    logf("[near] walk failed: probes=%d freeHits=%d allocFails=%d qFails=%d lastP=%p target=%p",
         probes, freeHits, allocFails, qFails, (void*)lastP, target);
    return NULL;
}

// ---- the three engine calls --------------------------------------------------
typedef void*  (*PFN_CreateTexture)(void* builder, const void* desc, const void* name, unsigned char flags);
typedef void   (*PFN_QueueExtraction)(void* builder, void* tex, void** out, unsigned char flags);
struct IntervalI32 { int Min, Max; };   // TInterval<int32>
typedef void   (*PFN_SlatePass)(void* gb, const void* policy, const void* inputs,
                                const void* batchView, int firstBatch, IntervalI32 layerRange);

static PFN_CreateTexture   g_create  = NULL;
static PFN_QueueExtraction g_extract = NULL;
static PFN_SlatePass       g_orig    = NULL;
static void*               g_slateTramp = NULL;
static int                 g_hooked = 0;
static void*               g_base = NULL;

// the extraction out-slot: zero-initialised once, reused for ever (the callee releases it)
static void* volatile g_pooled = NULL;

static volatile LONG  g_slateCalls = 0;
static volatile LONG  g_rounds = 0;
static volatile LONG  g_fail = 0;
static volatile LONG  g_queued = 0;      // 1 = a QueueTextureExtraction is awaiting its slot fill
static volatile LONG  g_queuedRound = 0;
static ULONGLONG      g_lastTry = 0;
static const wchar_t* g_name = L"RDGCallProbe";

static void hexdump50(const BYTE* d)
{
    char line[512];
    int n = 0;
    for (int r = 0; r < 5; ++r)
    {
        n += snprintf(line + n, sizeof(line) - n, "[desc] +%02X:", r * 16);
        for (int c = 0; c < 16; ++c)
            n += snprintf(line + n, sizeof(line) - n, " %02X", d[r * 16 + c]);
        logf("%s", line);
        n = 0;
    }
}

static void one_round(void* gb, const void* inputs)
{
    BYTE* tex = *(BYTE**)((const BYTE*)inputs + SPI_ELEMENTS);
    BYTE* scene = *(BYTE**)((const BYTE*)inputs + SPI_SCENE);
    const int* rect = (const int*)((const BYTE*)inputs + SPI_SCENEVIEWRECT);

    long n = InterlockedIncrement(&g_rounds);

    if (!tex)
    {
        logf("[round %ld] elements texture is NULL (gb=%p scene=%p) - skip", n, gb, scene);
        InterlockedIncrement(&g_fail);
        return;
    }

    // ---- 1. the desc, straight out of the live source texture -----------------
    const BYTE* src = tex + TEX_DESC;
    alignas(16) BYTE desc[DESC_SIZE];
    memcpy(desc, src, DESC_SIZE);

    int  sx = *(const int*)(desc + D_EXTENT_X);
    int  sy = *(const int*)(desc + D_EXTENT_Y);
    int  fmt = *(const unsigned char*)(desc + D_FORMAT);
    int  uavfmt = *(const unsigned char*)(desc + D_UAVFORMAT);
    int  dim = *(const unsigned char*)(desc + D_DIMENSION);
    int  mips = *(const unsigned char*)(desc + D_NUMMIPS);
    int  samples = *(const unsigned char*)(desc + D_NUMSAMPLES);
    int  depth = *(const unsigned short*)(desc + D_DEPTH);
    int  arr = *(const unsigned short*)(desc + D_ARRAYSIZE);
    unsigned long long flags = *(const unsigned long long*)(desc + D_FLAGS);
    int  aliasNum = *(const int*)(desc + D_ALIAS_NUM);

    long long tvw = (long long)rect[2] - rect[0];
    long long tvh = (long long)rect[3] - rect[1];

    logf("[round %ld] gb=%p tex=%p scene=%p viewrect=%d,%d,%d,%d (%lldx%lld)",
         n, gb, tex, scene, rect[0], rect[1], rect[2], rect[3], tvw, tvh);
    logf("[round %ld]   src desc: extent=%dx%d depth=%d array=%d mips=%d samples=%d dim=%d "
         "format=%d uavfmt=%d flags=0x%llx aliasNum=%d",
         n, sx, sy, depth, arr, mips, samples, dim, fmt, uavfmt, flags, aliasNum);
    if (n <= 2)
        hexdump50(desc);

    // ---- 2. sanity gate: refuse to call the engine with an implausible desc ---
    if (sx <= 0 || sy <= 0 || sx > 16384 || sy > 16384 || fmt == 0 || fmt > 0x7F ||
        mips < 1 || samples < 1 || arr < 1 || depth < 1)
    {
        logf("[round %ld] desc implausible - NOT calling CreateTexture", n);
        InterlockedIncrement(&g_fail);
        return;
    }

    // ---- 3. patch only the extent (everything else inherited verbatim) ---------
    int* dx = (int*)(desc + D_EXTENT_X);
    int* dy = (int*)(desc + D_EXTENT_Y);
    *dx = TEST_W;
    *dy = TEST_H;
    logf("[round %ld]   patched extent %dx%d -> %dx%d", n, sx, sy, TEST_W, TEST_H);

    // ---- 4. CreateTexture -----------------------------------------------------
    void* created = g_create(gb, desc, (const void*)g_name, 0);
    logf("[round %ld] CreateTexture -> %p%s", n, created, created ? "" : "  (NULL)");
    if (!created)
    {
        InterlockedIncrement(&g_fail);
        return;
    }
    {
        // FRDGTexture::ResourceRHI lives at +0x10; that is the shortcut for GetRHI()
        // (IPooledRenderTarget's vtable is not in the shipped headers).
        void* rhi = *(void**)((BYTE*)created + 0x10);
        logf("[round %ld]   created tex ResourceRHI[+0x10] = %p%s", n, rhi, rhi ? "" : "  (NULL, expected before execute)");
    }

    // ---- 5. QueueTextureExtraction into the reused slot ----------------------
    void* outSlot = (void*)&g_pooled;
    void* prev = *(void* volatile*)&g_pooled;
    g_extract(gb, created, (void**)outSlot, 0);
    void* got = *(void* volatile*)&g_pooled;
    logf("[round %ld] QueueTextureExtraction(out=%p was=%p) -> pooled=%p%s",
         n, outSlot, prev, got, got ? "" : "  (NULL at queue time - expected: filled at execute)");
    if (!got)
        InterlockedIncrement(&g_fail);

    // arm the next-invocation check: the slot must be filled by then if RDG scheduled it
    g_queuedRound = n;
    InterlockedExchange(&g_queued, 1);
}

// ---- hook --------------------------------------------------------------------
static void detour_SlatePass(void* gb, const void* policy, const void* inputs,
                             const void* batchView, int firstBatch, IntervalI32 layerRange)
{
    if (!g_orig)
        return;

    long n = InterlockedIncrement(&g_slateCalls);
    if (n <= 3)
        logf("[slate] call #%ld gb=%p policy=%p inputs=%p batchView=%p firstBatch=%d range=%d..%d",
             n, gb, policy, inputs, batchView, firstBatch, layerRange.Min, layerRange.Max);

    // one frame (or a few) later: did the graph that we queued the extraction on fill the slot?
    if (InterlockedExchange(&g_queued, 0) == 1)
    {
        void* got = *(void* volatile*)&g_pooled;
        logf("[check] round %ld queued an extraction; next Slate call (#%ld, ~1 frame later) slot = %p%s",
             (long)g_queuedRound, n, got, got ? "  <-- extraction FILLED" : "  (still NULL)");
    }

    // once per second, never more
    if (inputs && g_create && g_extract)
    {
        ULONGLONG now = GetTickCount64();
        if (now - g_lastTry >= 1000)
        {
            g_lastTry = now;
            one_round(gb, inputs);
        }
    }

    g_orig(gb, policy, inputs, batchView, firstBatch, layerRange);
}

static int install_slate_hook(void)
{
    BYTE* fn = (BYTE*)g_base + RVA_SLATE_PASS;
    if (memcmp(fn, EXPECTED_PROLOGUE_SLATE, 5) != 0)
    {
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

    g_hooked = 1;
    logf("[hook] hooked AddSlateDrawElementsPass rva 0x%X at %p", RVA_SLATE_PASS, fn);
    logf("[hook]   relay %p  trampoline %p  detour %p", relay, g_slateTramp, &detour_SlatePass);
    return 1;
}

// ---- init --------------------------------------------------------------------
static DWORD WINAPI init_thread(LPVOID)
{
    log_init();
    logf("=== rdgcall: CreateTexture + QueueTextureExtraction probe (UE 5.8.4) ===");
    logf("pid=%lu", GetCurrentProcessId());

    HMODULE mod = GetModuleHandleA(NULL);
    g_base = (void*)mod;
    logf("main module base = %p", g_base);
    logf("targets: AddSlateDrawElementsPass=0x%X CreateTexture=0x%X QueueTextureExtraction=0x%X",
         RVA_SLATE_PASS, RVA_CREATE_TEXTURE, RVA_QUEUE_EXTRACT);

    g_create  = (PFN_CreateTexture)((BYTE*)g_base + RVA_CREATE_TEXTURE);
    g_extract = (PFN_QueueExtraction)((BYTE*)g_base + RVA_QUEUE_EXTRACT);
    g_pooled  = NULL;
    logf("CreateTexture=%p  QueueTextureExtraction=%p  extraction slot=%p (zeroed)",
         g_create, g_extract, (void*)&g_pooled);

    if (!install_slate_hook())
    {
        logf("[hook] failed - nothing installed, game untouched");
        return 0;
    }

    for (;;)
    {
        Sleep(2000);
        logf("[t] slateCalls=%ld rounds=%ld failures=%ld pooled=%p",
             (long)g_slateCalls, (long)g_rounds, (long)g_fail, *(void* volatile*)&g_pooled);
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
    return TRUE;
}
