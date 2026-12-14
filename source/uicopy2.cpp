// uicopy2.dll -- uicopy.dll plus read-only identity checks on ResourceRHI and the pooled RT.
// Same call sequence as uicopy.dll; nothing else changes.
//
// New file.  Nothing existing is rebuilt; this builds to build\uicopy.dll only.
//
// Once per second, inside a hook on AddSlateDrawElementsPass:
//   1. memcpy the 80-byte FRDGTextureDesc out of the live elements texture (FRDGTexture + 0x60)
//   2. patch ONLY the extent -> 512x128, and OR TexCreate_ShaderResource (0x8) into Flags
//   3. FRDGBuilder::CreateTexture
//   4. FRDGBuilder::AddCopyTexturePass(builder, elements, created, &info)
//        info = { Size={512,128,0}, SourcePosition={0,0,0}, DestPosition={0,0,0},
//                 NumSlices=1, NumMips=1 }   (explicit size: extents differ)
//   5. QueueTextureExtraction into a static zero-initialised 8-byte slot
//   6. on the NEXT invocation, read that slot and ResourceRHI at created+0x10
//
// No second Slate pass, no layer submission, no change to the game's own rendering.
//
// Pinned facts (already proven; not re-derived here):
//   sizeof(FRDGTextureDesc)=0x50, desc at FRDGTexture+0x60, sizeof(FRDGTexture)=0x130,
//   ResourceRHI at FRDGTexture+0x10
//   CreateTexture         (rcx=builder, rdx=desc, r8=name, r9b=flags) -> FRDGTexture*
//   QueueTextureExtraction(rcx=builder, rdx=tex, r8=void** out, r9b=flags)
//   AddCopyTexturePass    (rcx=builder, rdx=src, r8=dst, r9=&FRHICopyTextureInfo)
//   AddSlateDrawElementsPass prologue 4C 8B DC 55 56
//
// Pre-flight disassembly of 0x30B4C90 (this session, capstone) confirms the copy signature:
//   1430B4C90  49 3B D0        cmp rdx, r8        ; src == dst -> plain ret (no-op)
//   1430B4C93  0F 84 ..        je  ret
//   1430B4CAC  49 8B F0        mov rsi, r8        ; r8  = dst
//   1430B4CB3  48 8B EA        mov rbp, rdx       ; rdx = src
//   1430B4CBA  4C 8B F1        mov r14, rcx       ; rcx = builder
//   1430B4CCC  4D 8B F9        mov r15, r9        ; r9  = &info
//   ... reads info as 16B@+0, 16B@+0x10, 16B@+0x20, 8B@+0x30, 4B@+0x38  => exactly 0x3C = 60 B

#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <stddef.h>

// ---- anchors (game exe RVAs) -------------------------------------------------
static const DWORD RVA_SLATE_PASS     = 0x31BB800; // AddSlateDrawElementsPass
static const DWORD RVA_CREATE_TEXTURE = 0x2D33150; // FRDGBuilder::CreateTexture
static const DWORD RVA_QUEUE_EXTRACT  = 0x3223CB0; // FRDGBuilder::QueueTextureExtraction
static const DWORD RVA_COPY_TEXTURE   = 0x30B4C90; // FRDGBuilder::AddCopyTexturePass

static const BYTE EXPECTED_PROLOGUE_SLATE[5] = {0x4C, 0x8B, 0xDC, 0x55, 0x56};

// FSlateDrawElementsPassInputs (sizeof 192)
#define SPI_ELEMENTS      8
#define SPI_SCENE         16
#define SPI_SCENEVIEWRECT 120

// FRDGTexture / FRDGTextureDesc
#define TEX_DESC          0x60
#define TEX_RESOURCE_RHI  0x10
#define DESC_SIZE         0x50
#define D_FLAGS           0x00   // u64 ETextureCreateFlags
#define D_EXTENT_X        0x24   // i32
#define D_EXTENT_Y        0x28   // i32
#define D_DEPTH           0x2C   // u16
#define D_ARRAYSIZE       0x2E   // u16
#define D_NUMMIPS         0x30   // u8
#define D_NUMSAMPLES      0x31   // u8
#define D_DIMENSION       0x32   // u8
#define D_FORMAT          0x33   // u8
#define D_UAVFORMAT       0x34   // u8

#define TEXCREATE_SHADER_RESOURCE 0x8ULL

// what this step asks for
#define TEST_W 512
#define TEST_H 128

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
    CreateDirectoryA("B:\\vr demon\\log", NULL);
    g_log = CreateFileA("B:\\vr demon\\log\\uicopy2.log", GENERIC_WRITE, FILE_SHARE_READ,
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

// copy n bytes only if the whole source range is committed and readable
static int safe_copy(void* dst, const void* src, size_t n)
{
    const BYTE* p = (const BYTE*)src;
    size_t done = 0;
    while (done < n)
    {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery(p + done, &mbi, sizeof(mbi)))
            return 0;
        if (mbi.State != MEM_COMMIT)
            return 0;
        DWORD prot = mbi.Protect & 0xFF;
        if (prot == PAGE_NOACCESS || (mbi.Protect & PAGE_GUARD))
            return 0;
        size_t span = (size_t)(((ULONG_PTR)mbi.BaseAddress + mbi.RegionSize) - (ULONG_PTR)(p + done));
        if (span > n - done)
            span = n - done;
        done += span;
    }
    memcpy(dst, src, n);
    return 1;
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
static int                 g_hooked = 0;
static void*               g_base = NULL;

// the extraction out-slot: zero-initialised once, reused for ever
static void* volatile g_pooled = NULL;

// one-frame-later check state
static void* volatile g_pendingTex = NULL;
static volatile LONG  g_pendingRound = 0;
static volatile LONG  g_pending = 0;

static volatile LONG g_slateCalls = 0;
static volatile LONG g_rounds = 0;     // rounds attempted
static volatile LONG g_created = 0;    // CreateTexture returned non-NULL
static volatile LONG g_copied = 0;     // AddCopyTexturePass returned
static volatile LONG g_filled = 0;     // slot was non-NULL at the next invocation
static volatile LONG g_fail = 0;
static void* volatile g_lastRhi = NULL;
static volatile LONG g_dumpedPooled = 0;
static ULONGLONG     g_lastTry = 0;
static const wchar_t* g_name = L"UICopyProbe2";

static void hexdump(const char* tag, const BYTE* d, int bytes)
{
    char line[400];
    for (int r = 0; r < bytes; r += 16)
    {
        int n = snprintf(line, sizeof(line), "[%s] +%02X:", tag, r);
        for (int c = 0; c < 16 && r + c < bytes; ++c)
            n += snprintf(line + n, sizeof(line) - n, " %02X", d[r + c]);
        logf("%s", line);
    }
}

static void one_round(void* gb, const void* inputs)
{
    BYTE* tex   = *(BYTE**)((const BYTE*)inputs + SPI_ELEMENTS);
    BYTE* scene = *(BYTE**)((const BYTE*)inputs + SPI_SCENE);

    long n = InterlockedIncrement(&g_rounds);

    if (!tex)
    {
        logf("[round %ld] elements texture NULL (gb=%p scene=%p) - skip | rounds=%ld created=%ld "
             "copied=%ld filled=%ld fail=%ld",
             n, gb, scene, (long)g_rounds, (long)g_created, (long)g_copied, (long)g_filled, (long)g_fail);
        InterlockedIncrement(&g_fail);
        return;
    }

    // ---- 1. the desc, straight out of the live source texture -----------------
    const BYTE* srcDesc = tex + TEX_DESC;
    alignas(16) BYTE desc[DESC_SIZE];
    memcpy(desc, srcDesc, DESC_SIZE);

    int  sx      = *(const int*)(desc + D_EXTENT_X);
    int  sy      = *(const int*)(desc + D_EXTENT_Y);
    int  fmt     = *(const unsigned char*)(desc + D_FORMAT);
    int  uavfmt  = *(const unsigned char*)(desc + D_UAVFORMAT);
    int  dim     = *(const unsigned char*)(desc + D_DIMENSION);
    int  mips    = *(const unsigned char*)(desc + D_NUMMIPS);
    int  samples = *(const unsigned char*)(desc + D_NUMSAMPLES);
    int  depth   = *(const unsigned short*)(desc + D_DEPTH);
    int  arr     = *(const unsigned short*)(desc + D_ARRAYSIZE);
    unsigned long long flagsBefore = *(const unsigned long long*)(desc + D_FLAGS);

    logf("[round %ld] BEFORE extent=%dx%d depth=%d array=%d mips=%d samples=%d dim=%d "
         "format=%d uavfmt=%d flags=0x%llx",
         n, sx, sy, depth, arr, mips, samples, dim, fmt, uavfmt, flagsBefore);
    if (n <= 1)
        hexdump("desc-src", desc, DESC_SIZE);

    // ---- 2. sanity gate -------------------------------------------------------
    if (sx <= 0 || sy <= 0 || sx > 16384 || sy > 16384 || fmt == 0 || fmt > 0x7F ||
        mips < 1 || samples < 1 || arr < 1 || depth < 1)
    {
        logf("[round %ld] desc implausible - NOT calling CreateTexture | rounds=%ld created=%ld "
             "copied=%ld filled=%ld fail=%ld",
             n, (long)g_rounds, (long)g_created, (long)g_copied, (long)g_filled, (long)g_fail);
        InterlockedIncrement(&g_fail);
        return;
    }

    // ---- 3. patch ONLY extent, then OR in TexCreate_ShaderResource ------------
    *(int*)(desc + D_EXTENT_X) = TEST_W;
    *(int*)(desc + D_EXTENT_Y) = TEST_H;
    *(unsigned long long*)(desc + D_FLAGS) = flagsBefore | TEXCREATE_SHADER_RESOURCE;

    unsigned long long flagsAfter = *(const unsigned long long*)(desc + D_FLAGS);
    logf("[round %ld] AFTER  extent=%dx%d format=%d flags=0x%llx (was 0x%llx, |0x8 ShaderResource)",
         n, TEST_W, TEST_H, fmt, flagsAfter, flagsBefore);
    if (n <= 1)
        hexdump("desc-patched", desc, DESC_SIZE);

    // ---- 4. CreateTexture -----------------------------------------------------
    void* created = g_create(gb, desc, (const void*)g_name, 0);
    logf("[round %ld] CreateTexture(builder=%p, desc=%p, name=%p) -> dst=%p",
         n, gb, desc, (void*)g_name, created);
    if (!created)
    {
        logf("[round %ld] CreateTexture NULL - nothing to copy | rounds=%ld created=%ld copied=%ld "
             "filled=%ld fail=%ld",
             n, (long)g_rounds, (long)g_created, (long)g_copied, (long)g_filled, (long)g_fail);
        InterlockedIncrement(&g_fail);
        return;
    }
    InterlockedIncrement(&g_created);

    // ---- 5. AddCopyTexturePass: region copy src(elements) -> dst(512x128) ------
    FRHICopyTextureInfo info;
    memset(&info, 0, sizeof(info));
    info.Size.X        = TEST_W;
    info.Size.Y        = TEST_H;
    info.Size.Z        = 0;
    info.SourcePosition.X = 0;
    info.SourcePosition.Y = 0;
    info.SourcePosition.Z = 0;
    info.DestPosition.X   = 0;
    info.DestPosition.Y   = 0;
    info.DestPosition.Z   = 0;
    info.SourceSliceIndex = 0;
    info.DestSliceIndex   = 0;
    info.NumSlices        = 1;
    info.SourceMipIndex   = 0;
    info.DestMipIndex     = 0;
    info.NumMips          = 1;

    logf("[round %ld] copy info: Size={%d,%d,%d} SrcPos={%d,%d,%d} DstPos={%d,%d,%d} "
         "slices=%u/%u/%u mips=%u/%u/%u (60 B)",
         n, info.Size.X, info.Size.Y, info.Size.Z,
         info.SourcePosition.X, info.SourcePosition.Y, info.SourcePosition.Z,
         info.DestPosition.X, info.DestPosition.Y, info.DestPosition.Z,
         info.SourceSliceIndex, info.DestSliceIndex, info.NumSlices,
         info.SourceMipIndex, info.DestMipIndex, info.NumMips);

    g_copy(gb, tex, created, &info);
    InterlockedIncrement(&g_copied);
    logf("[round %ld] AddCopyTexturePass(builder=%p, src=%p, dst=%p, info=%p) returned",
         n, gb, tex, created, &info);

    // ---- 6. QueueTextureExtraction into the reused static slot ---------------
    void* prev = *(void* volatile*)&g_pooled;
    g_extract(gb, created, (void**)&g_pooled, 0);
    void* pooledNow = *(void* volatile*)&g_pooled;
    logf("[round %ld] QueueTextureExtraction(out=%p was=%p) -> pooled=%p%s",
         n, (void*)&g_pooled, prev, pooledNow,
         pooledNow ? "  <-- filled synchronously" : "  (NULL at queue time - expected)");

    // arm the next-invocation check
    g_pendingTex = created;
    g_pendingRound = n;
    InterlockedExchange(&g_pending, 1);

    logf("[round %ld] summary rounds=%ld created=%ld copied=%ld filled=%ld fail=%ld",
         n, (long)g_rounds, (long)g_created, (long)g_copied, (long)g_filled, (long)g_fail);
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

    // one frame later: did the graph fill the extraction slot?
    if (InterlockedExchange(&g_pending, 0) == 1)
    {
        void* tex   = g_pendingTex;
        void* got   = *(void* volatile*)&g_pooled;
        void* rhi   = NULL;
        int   rhiOk = safe_read_ptr((BYTE*)tex + TEX_RESOURCE_RHI, &rhi);
        int   dOk   = 0, dW = 0, dH = 0, dFmt = 0;
        unsigned long long dFlags = 0;
        if (tex)
        {
            int ex = 0, ey = 0;
            int okx = 1;
            (void)okx;
            MEMORY_BASIC_INFORMATION mbi;
            if (VirtualQuery((BYTE*)tex + TEX_DESC, &mbi, sizeof(mbi)) && mbi.State == MEM_COMMIT)
            {
                const BYTE* d = (const BYTE*)tex + TEX_DESC;
                ex = *(const int*)(d + D_EXTENT_X);
                ey = *(const int*)(d + D_EXTENT_Y);
                dFmt = *(const unsigned char*)(d + D_FORMAT);
                dFlags = *(const unsigned long long*)(d + D_FLAGS);
                dOk = 1;
            }
            dW = ex;
            dH = ey;
        }
        if (got)
            InterlockedIncrement(&g_filled);

        logf("[check] round %ld one frame later (slate call #%ld): pooled slot = %p %s",
             (long)g_pendingRound, n, got, got ? "<-- EXTRACTION FILLED" : "(still NULL)");
        logf("[check]   created=%p ResourceRHI[+0x10] = %p%s%s", tex, rhi,
             rhiOk ? "" : " (unreadable page)",
             (rhiOk && !rhi) ? "  (NULL: RDG did not materialise / already released)" : "");
        logf("[check]   created desc now: extent=%dx%d format=%d flags=0x%llx%s",
             dW, dH, dFmt, dFlags, dOk ? "" : "  (page unreadable)");

        // --- extra (uicopy2 only): is ResourceRHI / the pooled RT a real C++ object? ---
        {
            ULONG_PTR imgBase = (ULONG_PTR)g_base;
            ULONG_PTR imgEnd  = imgBase + 0x6900000ULL;   // .text .. .rdata span of the image
            if (rhiOk && rhi)
            {
                void* vt = NULL;
                int vtOk = safe_read_ptr(rhi, &vt);
                int inImg = vtOk && (ULONG_PTR)vt >= imgBase && (ULONG_PTR)vt < imgEnd;
                logf("[check]   RHI obj %p vtable=%p%s%s", rhi, vt,
                     vtOk ? "" : " (unreadable)",
                     inImg ? "  <-- vtable inside game image: real C++ RHI object"
                           : "  (vtable NOT inside game image)");
                if (inImg)
                {
                    logf("[check]   RHI vtable RVA=0x%llX  same RHI object as previous round: %s",
                         (unsigned long long)((ULONG_PTR)vt - imgBase),
                         (rhi == (void*)g_lastRhi) ? "yes" : "no");
                    alignas(8) BYTE rb[0x20];
                    if (safe_copy(rb, rhi, sizeof(rb)))
                        hexdump("rhi-obj", rb, sizeof(rb));
                }
                g_lastRhi = rhi;
            }
            if (got)
            {
                void* pvt = NULL;
                int pvtOk = safe_read_ptr(got, &pvt);
                int pIn = pvtOk && (ULONG_PTR)pvt >= imgBase && (ULONG_PTR)pvt < imgEnd;
                logf("[check]   pooled RT %p vtable=%p%s%s", got, pvt,
                     pvtOk ? "" : " (unreadable)",
                     pIn ? "  <-- vtable inside game image: real C++ pooled render target" : "");
                if (pIn && InterlockedExchange(&g_dumpedPooled, 1) == 0)
                {
                    logf("[check]   pooled vtable RVA=0x%llX", (unsigned long long)((ULONG_PTR)pvt - imgBase));
                    alignas(8) BYTE pb[0x60];
                    if (safe_copy(pb, got, sizeof(pb)))
                        hexdump("pooled-obj", pb, sizeof(pb));
                }
            }
        }

        logf("[check] summary rounds=%ld created=%ld copied=%ld filled=%ld fail=%ld",
             (long)g_rounds, (long)g_created, (long)g_copied, (long)g_filled, (long)g_fail);
        g_pendingTex = NULL;
    }

    // once per second, never more
    if (inputs && g_create && g_extract && g_copy)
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
    logf("=== uicopy2: same as uicopy + RHI/pooled-object identity checks (UE 5.8.4) ===");
    logf("pid=%lu", GetCurrentProcessId());

    HMODULE mod = GetModuleHandleA(NULL);
    g_base = (void*)mod;
    logf("main module base = %p", g_base);
    logf("targets: slate=0x%X create=0x%X extract=0x%X copy=0x%X",
         RVA_SLATE_PASS, RVA_CREATE_TEXTURE, RVA_QUEUE_EXTRACT, RVA_COPY_TEXTURE);

    g_create  = (PFN_CreateTexture)((BYTE*)g_base + RVA_CREATE_TEXTURE);
    g_extract = (PFN_QueueExtraction)((BYTE*)g_base + RVA_QUEUE_EXTRACT);
    g_copy    = (PFN_CopyTexture)((BYTE*)g_base + RVA_COPY_TEXTURE);
    g_pooled  = NULL;
    logf("CreateTexture=%p QueueTextureExtraction=%p AddCopyTexturePass=%p extraction slot=%p (zeroed)",
         g_create, g_extract, g_copy, (void*)&g_pooled);
    {
        const BYTE* cp = (const BYTE*)g_copy;
        logf("AddCopyTexturePass first bytes: %02X %02X %02X %02X %02X %02X %02X %02X "
             "(expect 49 3B D0 0F 84 = cmp rdx,r8 / je)",
             cp[0], cp[1], cp[2], cp[3], cp[4], cp[5], cp[6], cp[7]);
    }
    logf("request: extent %dx%d, flags |= 0x%llx, Size={%d,%d}, NumSlices=1, NumMips=1",
         TEST_W, TEST_H, (unsigned long long)TEXCREATE_SHADER_RESOURCE, TEST_W, TEST_H);

    if (!install_slate_hook())
    {
        logf("[hook] failed - nothing installed, game untouched");
        return 0;
    }

    for (;;)
    {
        Sleep(2000);
        logf("[t] slateCalls=%ld rounds=%ld created=%ld copied=%ld filled=%ld fail=%ld pooled=%p",
             (long)g_slateCalls, (long)g_rounds, (long)g_created, (long)g_copied,
             (long)g_filled, (long)g_fail, *(void* volatile*)&g_pooled);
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
