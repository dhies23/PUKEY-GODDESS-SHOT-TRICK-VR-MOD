// slatefix2.cpp -- LIVE validation shim for the fix that is now in pukevr.cpp.
//
// Same geometry as pukevr's sf_build_eye(): scale the Slate matrix into one eye
// AND move every scissor/stencil clip zone with the same affine.  The only reason
// this file exists is that pukevr.dll is already mapped by the running game and
// cannot be replaced in place; injecting this chained module proves the production
// allocator (fixed 8-slot ring, no growth) and the clip transform on the live
// choice screen.  It is NOT shipped: the launcher injects pukevr.dll only.
//
// Refuses to install unless B:\vr demon\hud_dup_once exists, so the old pukevr
// keeps issuing exactly one untransformed pass and this module owns the two draws.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>

static const DWORD RVA_SLATE_PASS = 0x31BB800;

// ---- Slate ABI (validated against the live process: 8 batches, 3 clips) -------
#define SPI_MATRIX     48
#define SPI_LOADACTION 24
#define SPI_SIZE       192

struct SF_V2   { float x, y; };
struct SF_Zone { SF_V2 tl, tr, bl, br; unsigned char bits, pad[3]; };
struct SF_Zones{ SF_Zone* data; int num, max; };
struct SF_Opt  { SF_Zone value; unsigned char set, pad[3]; };
struct SF_Clip { SF_Zones stencil; SF_Opt scissor; unsigned char flags, pad[7]; };
struct SF_Batch {
    float shader[12];
    SF_V2 dyn;
    const SF_Clip* clip;
    const void* resource;
    void* instance; void* vertices; void* indices; void* custom;
    int layer, vo, io, nv, ni, next, instCount, instOffset;
    unsigned short flags;
    unsigned char shaderType, primitive, effects, post;
    signed char scene;
    unsigned char bits;
};
struct SF_View { const SF_Batch* data; int num, pad; };
typedef char sf_size_check[(sizeof(SF_Clip) == 64 && sizeof(SF_Zone) == 36 &&
                            sizeof(SF_View) == 16 && sizeof(SF_Batch) == 144) ? 1 : -1];

#define SF_MAX_BATCH  256
#define SF_MAX_CLIPS  16
#define SF_MAX_ZONES  64
#define SF_SLOTS      8
#define SF_SLOT_BYTES (192 * 1024)

struct RangeI { int min, max; };
typedef void (*Pass)(void*, const void*, const void*, const void*, int, RangeI);

static void* g_prev = nullptr;
static unsigned char* g_arena = nullptr;
static volatile LONG g_slot = 0;
static volatile LONG g_fallbacks = 0;
static HANDLE g_log = INVALID_HANDLE_VALUE;
static char g_ini[MAX_PATH] = "B:\\vr demon\\out\\slatefix.ini";

static void logf2(const char* fmt, ...)
{
    if (g_log == INVALID_HANDLE_VALUE) return;
    char b[1024];
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(b, sizeof(b) - 3, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    b[n++] = '\r'; b[n++] = '\n';
    DWORD w = 0;
    WriteFile(g_log, b, (DWORD)n, &w, nullptr);
}

static unsigned char* slot_begin(void)
{
    if (!g_arena)
    {
        void* p = VirtualAlloc(NULL, (size_t)SF_SLOTS * SF_SLOT_BYTES,
                               MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!p) return nullptr;
        InterlockedCompareExchangePointer((PVOID volatile*)&g_arena, p, nullptr);
    }
    if (!g_arena) return nullptr;
    const LONG n = InterlockedIncrement(&g_slot);
    return g_arena + (size_t)((n - 1) % SF_SLOTS) * (size_t)SF_SLOT_BYTES;
}

static void* take(unsigned char** p, unsigned char* end, size_t n)
{
    const size_t a = (n + 15) & ~(size_t)15;
    if ((size_t)(end - *p) < a) return nullptr;
    void* r = *p; *p += a; return r;
}

static void zone_affine(SF_Zone* z, float sx, float sy, float dx, float dy)
{
    SF_V2* v[4] = { &z->tl, &z->tr, &z->bl, &z->br };
    for (int i = 0; i < 4; ++i)
    {
        v[i]->x = sx * v[i]->x + dx;
        v[i]->y = sy * v[i]->y + dy;
    }
}

static int build_eye(const void* in, const void* viewPtr, int firstBatch,
                     float sx, float sy, float tx, float ty,
                     int w, int h, int secondEye, void** outIn, void** outView)
{
    if (!in || !viewPtr || !outIn || !outView) return 0;
    SF_View view;
    memcpy(&view, viewPtr, sizeof(view));
    if (view.num < 1 || view.num > SF_MAX_BATCH) return 0;
    if (firstBatch < 0 || firstBatch >= view.num) return 0;

    const float dx = (1.0f - sx + tx) * (float)w * 0.5f;
    const float dy = (1.0f - sy - ty) * (float)h * 0.5f;

    unsigned char* slot = slot_begin();
    if (!slot) return 0;
    unsigned char* p = slot;
    unsigned char* end = slot + SF_SLOT_BYTES;

    SF_Batch* batches = (SF_Batch*)take(&p, end, (size_t)view.num * sizeof(SF_Batch));
    if (!batches) return 0;
    memcpy(batches, view.data, (size_t)view.num * sizeof(SF_Batch));

    const SF_Clip* oldClip[SF_MAX_CLIPS];
    SF_Clip* newClip[SF_MAX_CLIPS];
    int nClip = 0;
    unsigned char seen[SF_MAX_BATCH];
    memset(seen, 0, sizeof(seen));

    int count = 0;
    for (int i = firstBatch; i >= 0;)
    {
        if (i >= view.num || seen[i]) return 0;
        seen[i] = 1;
        SF_Batch& b = batches[i];
        if (b.nv < 0 || b.ni < 0 || b.nv > 1000000 || b.ni > 1000000) return 0;
        if (b.custom || b.instance || b.shaderType > 10) { InterlockedIncrement(&g_fallbacks); return 0; }
        if (b.clip)
        {
            int k = 0;
            for (; k < nClip; ++k) if (oldClip[k] == b.clip) break;
            if (k == nClip)
            {
                if (nClip >= SF_MAX_CLIPS) return 0;
                SF_Clip* c = (SF_Clip*)take(&p, end, sizeof(SF_Clip));
                if (!c) return 0;
                memcpy(c, b.clip, sizeof(SF_Clip));
                if (c->scissor.set > 1 || c->flags > 1) return 0;
                if (c->stencil.num < 0 || c->stencil.num > SF_MAX_ZONES) return 0;
                if (c->stencil.num > 0)
                {
                    SF_Zone* z = (SF_Zone*)take(&p, end, (size_t)c->stencil.num * sizeof(SF_Zone));
                    if (!z) return 0;
                    memcpy(z, b.clip->stencil.data, (size_t)c->stencil.num * sizeof(SF_Zone));
                    c->stencil.data = z;
                }
                if (c->scissor.set) zone_affine(&c->scissor.value, sx, sy, dx, dy);
                for (int j = 0; j < c->stencil.num; ++j)
                    zone_affine(&c->stencil.data[j], sx, sy, dx, dy);
                oldClip[k] = b.clip;
                newClip[k] = c;
                ++nClip;
            }
            b.clip = newClip[k];
        }
        ++count;
        i = b.next;
    }
    if (count == 0) return 0;

    BYTE* sfIn = (BYTE*)take(&p, end, SPI_SIZE);
    SF_View* sfView = (SF_View*)take(&p, end, sizeof(SF_View));
    if (!sfIn || !sfView) return 0;
    memcpy(sfIn, in, SPI_SIZE);
    if (secondEye) sfIn[SPI_LOADACTION] = 1;          // ELoad: shared target, never clear
    sfView->data = batches;
    sfView->num = view.num;
    sfView->pad = 0;
    *outIn = sfIn;
    *outView = sfView;
    return 1;
}

// Apply the eye affine to a copy of the pass inputs (same maths as pukevr).
static void scale_matrix(BYTE* in, float sx, float sy, float tx, float ty)
{
    float* m = (float*)(in + SPI_MATRIX);
    for (int r = 0; r < 4; ++r)
    {
        m[r * 4]     = m[r * 4] * sx + m[r * 4 + 3] * tx;
        m[r * 4 + 1] = m[r * 4 + 1] * sy + m[r * 4 + 3] * ty;
    }
}

static float ini_real(const char* k, float d)
{
    char def[32], out[64];
    snprintf(def, sizeof(def), "%.9g", d);
    GetPrivateProfileStringA("slatefix", k, def, out, sizeof(out), g_ini);
    return (float)atof(out);
}

struct Eye { float sx, sy, tx, ty; };

static void detour(void* gb, const void* policy, const void* inputs,
                   const void* view, int first, RangeI range)
{
    static ULONGLONG lastReport = 0;
    Eye e[2];
    e[0].sx = ini_real("eye0_sx", 0.27787143f); e[0].sy = ini_real("eye0_sy", 0.31063364f);
    e[0].tx = ini_real("eye0_tx", -0.414999f);  e[0].ty = ini_real("eye0_ty", 0.18389148f);
    e[1].sx = ini_real("eye1_sx", 0.27816196f); e[1].sy = ini_real("eye1_sy", 0.31080316f);
    e[1].tx = ini_real("eye1_tx", 0.414234f);   e[1].ty = ini_real("eye1_ty", 0.18819413f);

    const int w = (int)GetPrivateProfileIntA("slatefix", "width", 3840, g_ini);
    const int h = (int)GetPrivateProfileIntA("slatefix", "height", 2160, g_ini);

    void* inOut[2] = { nullptr, nullptr };
    void* viewOut[2] = { nullptr, nullptr };
    BYTE* inCopy[2] = { nullptr, nullptr };
    int ok = 1;

    if (!inputs || !view) ok = 0;

    for (int k = 0; ok && k < 2; ++k)
    {
        // One inputs copy per eye: only the matrix differs.  build_eye() copies the
        // inputs into its own slot, so a stack copy here is synchronous and safe.
        BYTE local[SPI_SIZE];
        memcpy(local, inputs, SPI_SIZE);
        scale_matrix(local, e[k].sx, e[k].sy, e[k].tx, e[k].ty);
        if (!build_eye(local, view, first, e[k].sx, e[k].sy, e[k].tx, e[k].ty,
                       w, h, k == 1, &inOut[k], &viewOut[k]))
            ok = 0;
    }

    Pass fn = (Pass)g_prev;
    if (ok && inOut[0] && inOut[1] && viewOut[0] && viewOut[1])
    {
        fn(gb, policy, inOut[0], viewOut[0], first, range);
        fn(gb, policy, inOut[1], viewOut[1], first, range);
        const ULONGLONG now = GetTickCount64();
        if (now - lastReport > 10000)
        {
            lastReport = now;
            logf2("TWO_EYES calls=%ld fallbacks=%ld slot=%ld (ring, bounded 8x192KB)",
                  (long)g_slot, (long)g_fallbacks, (long)(g_slot % SF_SLOTS));
        }
    }
    else
    {
        logf2("SINGLE fallback (inputs=%p view=%p fallbacks=%ld)", inputs, view, (long)g_fallbacks);
        fn(gb, policy, inputs, view, first, range);
    }
}

static DWORD WINAPI start(void*)
{
    CreateDirectoryA("B:\\vr demon\\log", nullptr);
    g_log = CreateFileA("B:\\vr demon\\log\\slatefix2.log", FILE_APPEND_DATA,
                        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                        FILE_ATTRIBUTE_NORMAL, nullptr);
    logf2("slatefix2: ring allocator + clip transform (mirror of pukevr sf_build_eye)");
    if (GetFileAttributesA("B:\\vr demon\\hud_dup_once") == INVALID_FILE_ATTRIBUTES)
    {
        logf2("REFUSE: hud_dup_once missing (pukevr must be single-drawing)");
        return 1;
    }
    BYTE* fn = (BYTE*)GetModuleHandleW(nullptr) + RVA_SLATE_PASS;
    BYTE head[5];
    SIZE_T got = 0;
    ReadProcessMemory(GetCurrentProcess(), fn, head, 5, &got);
    if (got != 5 || head[0] != 0xE9) { logf2("REFUSE: no existing E9 chain"); return 2; }
    INT32 rel; memcpy(&rel, head + 1, 4);
    BYTE* relay = fn + 5 + rel;
    BYTE stub[14]; got = 0;
    ReadProcessMemory(GetCurrentProcess(), relay, stub, sizeof(stub), &got);
    if (got != sizeof(stub) || stub[0] != 0xFF || stub[1] != 0x25 ||
        stub[2] || stub[3] || stub[4] || stub[5])
    { logf2("REFUSE: relay is not FF25 rip+0"); return 3; }

    void* prev = nullptr;
    memcpy(&prev, stub + 6, 8);
    HMODULE pin = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                       GET_MODULE_HANDLE_EX_FLAG_PIN, (LPCSTR)&detour, &pin);
    g_prev = prev;
    DWORD old = 0;
    if (!VirtualProtect(relay + 6, 8, PAGE_EXECUTE_READWRITE, &old)) return 4;
    void* found = InterlockedCompareExchangePointer((PVOID volatile*)(relay + 6),
                                                    (void*)&detour, prev);
    DWORD ign = 0;
    VirtualProtect(relay + 6, 8, old, &ign);
    FlushInstructionCache(GetCurrentProcess(), relay, 14);
    logf2("chain fn=%p relay=%p prev=%p installed=%d PINNED", fn, relay, prev, found == prev);
    return found == prev ? 0 : 5;
}

BOOL WINAPI DllMain(HINSTANCE mod, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(mod);
        HANDLE t = CreateThread(nullptr, 0, start, nullptr, 0, nullptr);
        if (t) CloseHandle(t);
    }
    return TRUE;
}
