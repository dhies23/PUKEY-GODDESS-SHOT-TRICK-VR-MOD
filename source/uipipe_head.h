// uipipe_head.h -- the v3 part of the pukevr shared-memory contract:
// the game's UI texture, carried across a process boundary as plain pixels.
//
//   producer : uipipe.dll        (inside the game, once per second)
//   consumer : panelrecv.exe     (the OpenXR presenter, when started with --panel=game)
//
// Where it lives
// --------------
// The SAME named section as the v1/v2 head contract, `Local\pukevr_head`, but a
// different region of it:
//
//   byte 0    .. 135      PvrHeadFrame (v2)   -- owned by pukevr_head.h, never touched here
//   byte 136  .. 4095     v2 slack (PVR_HEAD_SHM_SIZE = 4096)
//   byte 4096 .. 4159     PvrUiHeadV3         -- this file
//   byte 4168 .. 8298567  the pixels          -- 1920 x 1080 x 4 B = 8294400 B, BGRA8
//
// pukevr_head.h is a frozen contract (v2 producers create the section at 4096 bytes)
// and is deliberately NOT edited.  A 256 KB payload obviously cannot live inside a
// 4096-byte mapping, so the v3 payload is appended *past* the v2 mapping:
//
//   * the v3 writer (and the presenter, whichever starts first) creates the section at
//     PVR_UI_SECTION_SIZE and maps the whole thing; xr_present's own pvr_head_create()
//     then calls CreateFileMappingA on the same name and its 4096-byte view simply
//     nests inside the big section.  Nothing in v2 changes behaviour.
//   * if a *v2-only* producer created the section first, the section really is 4096
//     bytes and MapViewOfFile(PVR_UI_SECTION_SIZE) fails.  That is not an error: the
//     v3 side reports "no v3 region" and the presenter falls back to its GDI HUD.
//     This is the same "refuse, do not misread" rule pukevr_head.h applies to v1 frames.
//
// Stale / foreign mappings
// ------------------------
// The UI block carries its own magic + version + layout triple, plus the geometry it
// claims (w, h, stride, format) and a seqlock.  A reader accepts a frame only when all
// of magic/version/layout match, the geometry is exactly 512x128 BGRA8, seq is even,
// `valid` is 1, and the producer's clock is not older than PVR_UI_STALE_S.  Anything
// else is refused -- an unrecognised block is never reinterpreted as pixels.
//
// Seqlock (identical discipline to pvr_head_publish/pvr_head_read):
//   writer: seq++ (odd) -> payload -> MemoryBarrier -> seq++ (even)
//   reader: seq even -> copy header + pixels -> seq unchanged => consistent

#pragma once

#include "pukevr_head.h"          // PVR_HEAD_SHM_NAME, PvrHeadFrame, the seqlock idiom
#include <stdio.h>

// ---------------------------------------------------------------------------
// geometry of the UI block (fixed: this is the panel's texture size)
// ---------------------------------------------------------------------------
#define PVR_UI_W 1920u
#define PVR_UI_H 1080u
#define PVR_UI_BPP 4u
#define PVR_UI_STRIDE (PVR_UI_W * PVR_UI_BPP)          /* 7680 */
#define PVR_UI_BYTES  (PVR_UI_STRIDE * PVR_UI_H)       /* 8294400 */

// pixel memory order of the block: B, G, R, A -- i.e. exactly what
// ID3D11Texture2D B8G8R8A8_UNORM wants and what a 32-bpp BI_RGB DIB wants.
#define PVR_UI_FMT_BGRA8 1u

// Where the v3 block starts: the first byte the v2 contract never maps.
#define PVR_UI_OFFSET 4096u

// Section size both sides ask for.  v2's 4096 bytes nest inside it; the UI block
// occupies offset 4096 .. 266495 and the rest is slack, so a later addition cannot
// silently truncate this one.
#define PVR_UI_SECTION_SIZE 16777216u

#define PVR_UI_MAGIC   0x34564B50u   /* 'P','V','K','4' */
#define PVR_UI_VERSION 5u
#define PVR_UI_HEADER_SIZE 72u

// A frame older than this is "the game is not producing UI any more": the panel goes
// back to its GDI HUD rather than showing a frozen screenshot for ever.
#define PVR_UI_STALE_S 2.0

struct PvrUiHeadV3
{
    uint32_t magic;      //  0  PVR_UI_MAGIC
    uint32_t version;    //  4  PVR_UI_VERSION
    uint32_t layout;     //  8  sizeof(PvrUiHeadV3) as built by the writer
    uint32_t w;          // 12  PVR_UI_W
    uint32_t h;          // 16  PVR_UI_H
    uint32_t stride;     // 20  bytes per row, PVR_UI_STRIDE
    uint32_t fmt;        // 24  PVR_UI_FMT_BGRA8
    uint32_t valid;      // 28  1 when the pixels below may be believed
    volatile uint32_t seq;  // 32 seqlock, odd while a writer is mid-update
    uint32_t pad0;       // 36
    double   time_s;     // 40 producer clock, seconds (GetTickCount64()/1000)
    uint64_t checksum;   // 48 FNV-1a over the 262144 pixel bytes
    uint64_t frame;      // 56 producer's own frame counter (monotonic, diagnostic)

    // How much of the canvas the UI actually covers, and how bright it is, both in
    // permille.  This is what tells a menu (a full screen of UI) from an in-game HUD
    // (a few corner elements), which is how the presenter decides whether the world
    // layer is meaningful on this screen.
    uint32_t ink;        // 64 pixels of the UI canvas whose brightest channel is > 40, per mille
    uint32_t luma;       // 68 mean luma x1000 of the *scene* (the world layer): 0 means
                         //    "there is no world on this screen" (title / opening / pure UI)
};
typedef char pvr_ui_size_check[(sizeof(PvrUiHeadV3) == PVR_UI_HEADER_SIZE) ? 1 : -1];
typedef char pvr_ui_off_seq[(offsetof(PvrUiHeadV3, seq) == 32) ? 1 : -1];
typedef char pvr_ui_off_tim[(offsetof(PvrUiHeadV3, time_s) == 40) ? 1 : -1];

// The pixel block, at the end of the section.
static __inline unsigned char* pvr_ui_pixels(void* sectionBase)
{
    return (unsigned char*)sectionBase + PVR_UI_OFFSET + PVR_UI_HEADER_SIZE;
}
static __inline PvrUiHeadV3* pvr_ui_head(void* sectionBase)
{
    return (PvrUiHeadV3*)((unsigned char*)sectionBase + PVR_UI_OFFSET);
}

// FNV-1a, 64 bit: cheap, no tables, good enough to prove "these are the game's pixels
// and they change when the game's UI changes".
static __inline uint64_t pvr_ui_checksum(const unsigned char* p, size_t n)
{
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < n; ++i) {
        h ^= (uint64_t)p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

// ---------------------------------------------------------------------------
// producer: publish one frame.  Header and pixels are written under one seqlock, in
// that order, so a reader can never pair a new header with half-old pixels.
//   pixels == NULL publishes the header only (retire / "no frame this second")
// ---------------------------------------------------------------------------
static __inline void pvr_ui_publish(void* sectionBase, uint32_t valid, double time_s,
                                    uint64_t checksum, uint64_t frame,
                                    const unsigned char* pixels,
                                    uint32_t inkPermille, uint32_t lumaPermille)
{
    if (!sectionBase)
        return;
    PvrUiHeadV3* h = pvr_ui_head(sectionBase);
    unsigned char* dst = pvr_ui_pixels(sectionBase);

    const uint32_t s = h->seq;
    h->seq = s + 1;                     // odd: payload is being rewritten
    MemoryBarrier();

    if (pixels)
        memcpy(dst, pixels, PVR_UI_BYTES);   // pixels first, header last

    h->magic    = PVR_UI_MAGIC;
    h->version  = PVR_UI_VERSION;
    h->layout   = (uint32_t)sizeof(PvrUiHeadV3);
    h->w        = PVR_UI_W;
    h->h        = PVR_UI_H;
    h->stride   = PVR_UI_STRIDE;
    h->fmt      = PVR_UI_FMT_BGRA8;
    h->valid    = valid;
    h->time_s   = time_s;
    h->checksum = checksum;
    h->frame    = frame;
    h->ink      = inkPermille;
    h->luma     = lumaPermille;
    h->pad0     = 0;

    MemoryBarrier();
    h->seq = s + 2;                     // even: payload complete
}

// Producer-side convenience: mark the block as carrying nothing (used on unload / on a
// run where the readback never worked), so the presenter does not show a frozen frame.
static __inline void pvr_ui_retire(void* sectionBase)
{
    if (!sectionBase)
        return;
    PvrUiHeadV3* h = pvr_ui_head(sectionBase);
    const uint32_t s = h->seq;
    h->seq = s + 1;
    MemoryBarrier();
    h->valid = 0;
    h->magic = PVR_UI_MAGIC;
    h->version = PVR_UI_VERSION;
    h->layout = (uint32_t)sizeof(PvrUiHeadV3);
    MemoryBarrier();
    h->seq = s + 2;
}

// ---------------------------------------------------------------------------
// reader: does this block say "v3, and the geometry I know"?
// ---------------------------------------------------------------------------
static __inline int pvr_ui_v3(const PvrUiHeadV3* h)
{
    if (!h)
        return 0;
    return h->magic       == PVR_UI_MAGIC
        && h->version     == PVR_UI_VERSION
        && h->layout      == (uint32_t)sizeof(PvrUiHeadV3)
        && h->w           == PVR_UI_W
        && h->h           == PVR_UI_H
        && h->stride      == PVR_UI_STRIDE
        && h->fmt         == PVR_UI_FMT_BGRA8;
}

// Read one consistent frame.  Returns 1 only when the header checks out, the seqlock
// did not move under us and `valid` was set.  `outPixels` receives PVR_UI_BYTES bytes
// (or may be NULL to copy the header only).  onV3 (optional, may be NULL) receives 1
// when the block identified itself as v3 at all, 0 when it did not -- that distinction
// is what tells a stale mapping apart from a producer that simply has no frame yet.
static __inline int pvr_ui_read(const void* sectionBase, PvrUiHeadV3* out,
                                unsigned char* outPixels, int* onV3)
{
    if (onV3) *onV3 = 0;
    if (!sectionBase || !out)
        return 0;

    const volatile PvrUiHeadV3* h = (const volatile PvrUiHeadV3*)pvr_ui_head((void*)sectionBase);
    const unsigned char* px = pvr_ui_pixels((void*)sectionBase);

    for (int attempt = 0; attempt < 8; ++attempt) {
        const uint32_t s1 = h->seq;
        if (s1 & 1u)
            continue;                          // writer mid-update
        MemoryBarrier();

        out->magic    = h->magic;
        out->version  = h->version;
        out->layout   = h->layout;
        out->w        = h->w;
        out->h        = h->h;
        out->stride   = h->stride;
        out->fmt      = h->fmt;
        out->valid    = h->valid;
        out->seq      = s1;
        out->pad0     = 0;
        out->time_s   = h->time_s;
        out->checksum = h->checksum;
        out->frame    = h->frame;
        out->ink      = h->ink;
        out->luma     = h->luma;

        const int isV3 = pvr_ui_v3(out);
        if (onV3) *onV3 = isV3;

        if (isV3 && outPixels)
            memcpy(outPixels, px, PVR_UI_BYTES);

        MemoryBarrier();
        if (h->seq != s1)
            continue;                          // torn: try again

        if (!isV3)
            return 0;                          // stale/foreign mapping: refuse
        return out->valid ? 1 : 0;
    }
    return 0;
}

// ---------------------------------------------------------------------------
// mapping helpers.  Both sides ask for the whole PVR_UI_SECTION_SIZE, which is what
// turns "a v2 producer made a 4096-byte section" into a clean, visible refusal.
// ---------------------------------------------------------------------------

// Create-if-absent (this is also fine when the section already exists at this size).
static __inline int pvr_ui_map_create(HANDLE* outMap, void** outBase, char* why, size_t whyN)
{
    *outMap = NULL;
    *outBase = NULL;

    HANDLE h = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0,
                                  PVR_UI_SECTION_SIZE, PVR_HEAD_SHM_NAME);
    if (!h) {
        if (why && whyN) _snprintf_s(why, whyN, _TRUNCATE,
                                     "CreateFileMapping -> %lu", GetLastError());
        return 0;
    }

    void* v = MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, PVR_UI_SECTION_SIZE);
    if (!v) {
        const DWORD e = GetLastError();
        if (why && whyN) _snprintf_s(why, whyN, _TRUNCATE,
            "MapViewOfFile(%u) -> %lu: the section exists but is smaller than the v3 "
            "layout (a v2-only producer owns it: 4096 B)", PVR_UI_SECTION_SIZE, e);
        CloseHandle(h);
        return 0;
    }

    *outMap = h;
    *outBase = v;
    return 1;
}

// Attach to an existing section.  Read-only is enough for the consumer, but the v3
// region must still be mappable at full size; if it is not, the v2 contract is intact
// and only the UI block is missing.
static __inline int pvr_ui_map_open(HANDLE* outMap, void** outBase, char* why, size_t whyN)
{
    *outMap = NULL;
    *outBase = NULL;

    HANDLE h = OpenFileMappingA(FILE_MAP_READ, FALSE, PVR_HEAD_SHM_NAME);
    if (!h) {
        if (why && whyN) _snprintf_s(why, whyN, _TRUNCATE,
                                     "OpenFileMapping -> %lu (no producer yet)", GetLastError());
        return 0;
    }

    void* v = MapViewOfFile(h, FILE_MAP_READ, 0, 0, PVR_UI_SECTION_SIZE);
    if (!v) {
        const DWORD e = GetLastError();
        if (why && whyN) _snprintf_s(why, whyN, _TRUNCATE,
            "MapViewOfFile(%u) -> %lu: section is too small for the v3 UI block", PVR_UI_SECTION_SIZE, e);
        CloseHandle(h);
        return 0;
    }

    *outMap = h;
    *outBase = v;
    return 1;
}

// ---------------------------------------------------------------------------
// GPU shared-texture & mode coordination (offsets 384..543 inside the first
// 4096 bytes of Local\pukevr_head so even v2-sized mappings cover them).
//   * PvrPipeState (offset 384, 144 bytes): single-writer uipipe -> presenter
//   * PvrPipeMode  (offset 528,  16 bytes): single-writer presenter -> uipipe + pukevr
// ---------------------------------------------------------------------------
#define PVR_PIPE_OFFSET 384u
#define PVR_PIPE_MAGIC  0x31504950u   /* 'P','I','P','1' */
#define PVR_PIPE_VER    1u

#define PVR_MODE_OFFSET 528u
#define PVR_MODE_MAGIC  0x45444F4Du   /* 'M','O','D','E' */

struct PvrPipeState
{
    uint32_t magic;            //  0  PVR_PIPE_MAGIC
    uint32_t version;          //  4  PVR_PIPE_VER
    uint32_t layout;           //  8  sizeof(PvrPipeState) == 144
    volatile uint32_t seq;     // 12  seqlock (odd while uipipe updates)

    // UI shared texture ping-pong (R10G10B10A2_UNORM or BGRA8)
    uint32_t uiValid;          // 16
    uint32_t uiIdx;            // 20  0 or 1
    uint32_t uiW;              // 24
    uint32_t uiH;              // 28
    uint32_t uiFmt;            // 32  DXGI_FORMAT
    uint32_t uiFlags;          // 36  reserved (0)
    uint64_t uiFrame;          // 40
    uint64_t uiHandles[2];     // 48..63  IDXGIResource shared HANDLEs
    double   uiTimeS;          // 64

    // Scene shared texture ping-pong (bypasses WGC/DWM latency & 52fps cap)
    uint32_t sceneValid;       // 72
    uint32_t sceneIdx;         // 76  0 or 1
    uint32_t sceneW;           // 80
    uint32_t sceneH;           // 84
    uint32_t sceneFmt;         // 88  DXGI_FORMAT
    uint32_t sceneFlags;       // 92  reserved (0)
    uint64_t sceneFrame;       // 96
    uint64_t sceneHandles[2];  // 104..119 IDXGIResource shared HANDLEs
    double   sceneTimeS;       // 120

    uint32_t ink;              // 128 optional ink permille
    uint32_t pad[3];           // 132..143
};
typedef char pvr_pipe_size_check[(sizeof(PvrPipeState) == 144) ? 1 : -1];

struct PvrPipeMode
{
    uint32_t magic;            // 0 PVR_MODE_MAGIC
    volatile uint32_t seq;     // 4
    uint32_t gameplayMode;     // 8  0 = menu/float panel, 1 = gameplay (ui_float=0, hud_dup=1)
    uint32_t pad;              // 12
};
typedef char pvr_mode_size_check[(sizeof(PvrPipeMode) == 16) ? 1 : -1];

static __inline PvrPipeState* pvr_pipe_at(void* sectionBase)
{
    return (PvrPipeState*)((unsigned char*)sectionBase + PVR_PIPE_OFFSET);
}

static __inline PvrPipeMode* pvr_mode_at(void* sectionBase)
{
    return (PvrPipeMode*)((unsigned char*)sectionBase + PVR_MODE_OFFSET);
}

static __inline void pvr_mode_write(void* sectionBase, uint32_t gameplayMode)
{
    if (!sectionBase) return;
    PvrPipeMode* m = pvr_mode_at(sectionBase);
    const uint32_t s = m->seq;
    m->seq = s + 1;
    MemoryBarrier();
    m->magic = PVR_MODE_MAGIC;
    m->gameplayMode = gameplayMode;
    MemoryBarrier();
    m->seq = s + 2;
}

static __inline int pvr_mode_read(const void* sectionBase, uint32_t* outGameplayMode)
{    if (!sectionBase || !outGameplayMode) return 0;
    const volatile PvrPipeMode* m = (const volatile PvrPipeMode*)((const unsigned char*)sectionBase + PVR_MODE_OFFSET);
    for (int i = 0; i < 4; ++i) {
        const uint32_t s1 = m->seq;
        if (s1 & 1u) continue;
        MemoryBarrier();
        const uint32_t mg = m->magic;
        const uint32_t gm = m->gameplayMode;
        MemoryBarrier();
        if (m->seq != s1) continue;
        if (mg != PVR_MODE_MAGIC) return 0;
        *outGameplayMode = gm;
        return 1;
    }
    return 0;
}

// ---------------------------------------------------------------------------
// v4.5: the world state, written by the GAME and read by the presenter.
//
// This is the shape machine's input.  Unlike UI ink -- which swings 0..1000 within
// half a second on this game's canvas and therefore cannot decide anything -- the
// engine's own view location is a hard fact: while the title screen is up the camera
// is pinned to the boot pose (0, 0, 64) with zero rotation, and it only leaves that
// pose once the player is actually in the world.  Measured over 100 s on the menu
// (and 260 s in an earlier UE4SS dump) the pose never moved by a single unit.
//
//   producer: pukevr.dll  (slot 11, CalculateStereoViewOffset)
//   consumer: the presenter's shape machine
// ---------------------------------------------------------------------------
#define PVR_WORLD_OFFSET 544u
#define PVR_WORLD_MAGIC  0x444C5257u   /* 'W','R','L','D' */
#define PVR_WORLD_AWAY_UU 40.0         /* 0.4 m: well beyond menu jitter */
#define PVR_WORLD_AWAY_MS 2000ULL      /* must stay away this long before it counts */

struct PvrWorldState
{
    uint32_t magic;      // 0  PVR_WORLD_MAGIC
    volatile uint32_t seq;   // 4  seqlock
    uint32_t camMoved;   // 8  1 = the view left the boot pose and stayed away
    float    controlYaw; // 12 the ENGINE's own view yaw (what WASD is relative to)
    float    cam[3];     // 16 engine view location, UE units
    double   time_s;     // 32 producer clock
};
typedef char pvr_world_size_check[(sizeof(PvrWorldState) == 40) ? 1 : -1];

static __inline void pvr_world_write(void* sectionBase, uint32_t moved,
                                     float x, float y, float z, double t, float controlYaw)
{
    if (!sectionBase) return;
    PvrWorldState* w = (PvrWorldState*)((unsigned char*)sectionBase + PVR_WORLD_OFFSET);
    const uint32_t s = w->seq;
    w->seq = s + 1;
    MemoryBarrier();
    w->magic      = PVR_WORLD_MAGIC;
    w->camMoved   = moved;
    w->controlYaw = controlYaw;
    w->cam[0] = x; w->cam[1] = y; w->cam[2] = z;
    w->time_s = t;
    MemoryBarrier();
    w->seq = s + 2;
}

static __inline int pvr_world_read(const void* sectionBase, uint32_t* outMoved, float outCam[3],
                                  float* outControlYaw = nullptr)
{
    if (!sectionBase || !outMoved) return 0;
    const volatile PvrWorldState* w =
        (const volatile PvrWorldState*)((const unsigned char*)sectionBase + PVR_WORLD_OFFSET);
    for (int i = 0; i < 4; ++i)
    {
        const uint32_t s1 = w->seq;
        if (s1 & 1u) continue;
        MemoryBarrier();
        const uint32_t mg = w->magic;
        const uint32_t mv = w->camMoved;
        const float    cy = w->controlYaw;
        float c0 = w->cam[0], c1 = w->cam[1], c2 = w->cam[2];
        MemoryBarrier();
        if (w->seq != s1) continue;
        if (mg != PVR_WORLD_MAGIC) return 0;
        *outMoved = mv;
        if (outCam) { outCam[0] = c0; outCam[1] = c1; outCam[2] = c2; }
        if (outControlYaw) *outControlYaw = cy;
        return 1;
    }
    return 0;
}

// ---------------------------------------------------------------------------
// v4.6: stick turning.  The presenter integrates the right thumbstick into an absolute
// yaw offset; the game adds it to the camera rotation.  Kept separate from the world
// block because it flows the other way (presenter -> game).
// ---------------------------------------------------------------------------
#define PVR_TURN_OFFSET  640u
#define PVR_TURN_MAGIC   0x4E525754u   /* 'T','W','R','N' */
#define PVR_TURN_DEG_PER_S 100.0       /* full deflection turns 100 deg/s */

struct PvrTurnState
{
    uint32_t magic;      // 0
    volatile uint32_t seq;   // 4
    float    yawDeg;     // 8  absolute offset added to the camera yaw
    float pitchDeg;
    double   time_s;     // 16
};
typedef char pvr_turn_size_check[(sizeof(PvrTurnState) == 24) ? 1 : -1];

static __inline void pvr_turn_write(void* sectionBase, float yawDeg, double t, float pitchDeg = 0.0f)
{
    if (!sectionBase) return;
    PvrTurnState* s = (PvrTurnState*)((unsigned char*)sectionBase + PVR_TURN_OFFSET);
    const uint32_t q = s->seq;
    s->seq = q + 1;
    MemoryBarrier();
    s->magic  = PVR_TURN_MAGIC;
    s->yawDeg = yawDeg;
    s->pitchDeg = pitchDeg;
    s->time_s = t;
    MemoryBarrier();
    s->seq = q + 2;
}

static __inline int pvr_turn_read(const void* sectionBase, float* outYaw, float* outPitch = nullptr)
{
    if (!sectionBase || !outYaw) return 0;
    const volatile PvrTurnState* s =
        (const volatile PvrTurnState*)((const unsigned char*)sectionBase + PVR_TURN_OFFSET);
    for (int i = 0; i < 4; ++i)
    {
        const uint32_t s1 = s->seq;
        if (s1 & 1u) continue;
        MemoryBarrier();
        const uint32_t mg = s->magic;
        const float    y  = s->yawDeg;
        const float pitch = s->pitchDeg;
        MemoryBarrier();
        if (s->seq != s1) continue;
        if (mg != PVR_TURN_MAGIC) return 0;
        *outYaw = y;
        if (outPitch) *outPitch = pitch;
        return 1;
    }
    return 0;
}

// ---------------------------------------------------------------------------
// v4.7: button navigation pulses.  The presenter turns the controller's X/Y (which on a
// Steam Frame controller is also the left dpad, SteamVR mirrors them onto the right
// hand's ABXY) into one-shot direction pulses; the game-side injector moves the pointer
// and sends the arrow key.  Kept as a pulse counter so a press can never be missed or
// applied twice.
// ---------------------------------------------------------------------------
#define PVR_NAV_OFFSET   672u
#define PVR_NAV_MAGIC    0x56414E50u   /* 'P','N','A','V' */
#define PVR_NAV_STEP_PX  120           /* pointer nudge per press, logical pixels */

struct PvrNavState
{
    uint32_t magic;      // 0
    volatile uint32_t seq;   // 4
    uint32_t dir;        // 8  1=up 2=down 3=left 4=right
    uint32_t count;      // 12 pulses so far
};
typedef char pvr_nav_size_check[(sizeof(PvrNavState) == 16) ? 1 : -1];

static __inline void pvr_nav_write(void* sectionBase, uint32_t dir, uint32_t count)
{
    if (!sectionBase) return;
    PvrNavState* s = (PvrNavState*)((unsigned char*)sectionBase + PVR_NAV_OFFSET);
    s->magic = PVR_NAV_MAGIC;
    MemoryBarrier();
    s->dir   = dir;
    s->count = count;
    s->seq  += 1;
}

static __inline int pvr_nav_read(const void* sectionBase, uint32_t* outDir, uint32_t* outCount)
{
    if (!sectionBase || !outDir || !outCount) return 0;
    const volatile PvrNavState* s =
        (const volatile PvrNavState*)((const unsigned char*)sectionBase + PVR_NAV_OFFSET);
    if (s->magic != PVR_NAV_MAGIC) return 0;
    *outDir   = s->dir;
    *outCount = s->count;
    return 1;
}

// ---------------------------------------------------------------------------
// v4.8: the controller state as a GAMEPAD.
//
// The input helper translates movement and interaction to keyboard events.
// ---------------------------------------------------------------------------
#define PVR_PAD_OFFSET  736u
#define PVR_PAD_MAGIC   0x44415050u   /* 'P','P','A','D' */

struct PvrPadState
{
    uint32_t magic;    // 0
    volatile uint32_t seq;  // 4
    float    lx, ly;   // 8, 12   left stick,  -1..1 (ly +1 = forward)
    float    rx, ry;   // 16, 20  right stick, -1..1
    float    lt, rt;   // 24, 28  triggers,  0..1
    uint32_t buttons;  // 32      bit0 A, 1 B, 2 X, 3 Y, 4 LB, 5 RB, 6 back, 7 start
    float    turnYaw;  // 36      the right-stick turn offset the presenter adds to the VIEW.
                       //         Movement must rotate by (head + turnYaw - controlYaw);
                       //         leaving turnYaw out made the stick walk the wrong way as
                       //         soon as the player turned with the right stick.
};
typedef char pvr_pad_size_check[(sizeof(PvrPadState) == 40) ? 1 : -1];

static __inline void pvr_pad_write(void* sectionBase, const PvrPadState* src)
{
    if (!sectionBase || !src) return;
    PvrPadState* d = (PvrPadState*)((unsigned char*)sectionBase + PVR_PAD_OFFSET);
    const uint32_t s = d->seq;
    d->seq = s + 1;
    MemoryBarrier();
    d->magic = PVR_PAD_MAGIC;
    d->lx = src->lx; d->ly = src->ly;
    d->rx = src->rx; d->ry = src->ry;
    d->lt = src->lt; d->rt = src->rt;
    d->buttons = src->buttons;
    d->turnYaw = src->turnYaw;
    MemoryBarrier();
    d->seq = s + 2;
}

static __inline void pvr_pipe_publish(void* sectionBase, const PvrPipeState* src)
{
    if (!sectionBase || !src) return;
    PvrPipeState* dst = pvr_pipe_at(sectionBase);
    const uint32_t s = dst->seq;
    dst->seq = s + 1;
    MemoryBarrier();
    dst->magic   = PVR_PIPE_MAGIC;
    dst->version = PVR_PIPE_VER;
    dst->layout  = (uint32_t)sizeof(PvrPipeState);
    dst->uiValid      = src->uiValid;
    dst->uiIdx        = src->uiIdx;
    dst->uiW          = src->uiW;
    dst->uiH          = src->uiH;
    dst->uiFmt        = src->uiFmt;
    dst->uiFlags      = src->uiFlags;
    dst->uiFrame      = src->uiFrame;
    dst->uiHandles[0] = src->uiHandles[0];
    dst->uiHandles[1] = src->uiHandles[1];
    dst->uiTimeS      = src->uiTimeS;
    dst->sceneValid      = src->sceneValid;
    dst->sceneIdx        = src->sceneIdx;
    dst->sceneW          = src->sceneW;
    dst->sceneH          = src->sceneH;
    dst->sceneFmt        = src->sceneFmt;
    dst->sceneFlags      = src->sceneFlags;
    dst->sceneFrame      = src->sceneFrame;
    dst->sceneHandles[0] = src->sceneHandles[0];
    dst->sceneHandles[1] = src->sceneHandles[1];
    dst->sceneTimeS      = src->sceneTimeS;
    dst->ink             = src->ink;
    MemoryBarrier();
    dst->seq = s + 2;
}

static __inline int pvr_pipe_read(const void* sectionBase, PvrPipeState* out)
{
    if (!sectionBase || !out) return 0;
    const volatile PvrPipeState* p = (const volatile PvrPipeState*)((const unsigned char*)sectionBase + PVR_PIPE_OFFSET);
    for (int i = 0; i < 8; ++i) {
        const uint32_t s1 = p->seq;
        if (s1 & 1u) continue;
        MemoryBarrier();
        out->magic   = p->magic;
        out->version = p->version;
        out->layout  = p->layout;
        out->seq     = s1;
        out->uiValid      = p->uiValid;
        out->uiIdx        = p->uiIdx;
        out->uiW          = p->uiW;
        out->uiH          = p->uiH;
        out->uiFmt        = p->uiFmt;
        out->uiFlags      = p->uiFlags;
        out->uiFrame      = p->uiFrame;
        out->uiHandles[0] = p->uiHandles[0];
        out->uiHandles[1] = p->uiHandles[1];
        out->uiTimeS      = p->uiTimeS;
        out->sceneValid      = p->sceneValid;
        out->sceneIdx        = p->sceneIdx;
        out->sceneW          = p->sceneW;
        out->sceneH          = p->sceneH;
        out->sceneFmt        = p->sceneFmt;
        out->sceneFlags      = p->sceneFlags;
        out->sceneFrame      = p->sceneFrame;
        out->sceneHandles[0] = p->sceneHandles[0];
        out->sceneHandles[1] = p->sceneHandles[1];
        out->sceneTimeS      = p->sceneTimeS;
        out->ink             = p->ink;
        MemoryBarrier();
        if (p->seq != s1) continue;
        return (out->magic == PVR_PIPE_MAGIC && out->version == PVR_PIPE_VER &&
                out->layout == (uint32_t)sizeof(PvrPipeState));
    }
    return 0;
}
