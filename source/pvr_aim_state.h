// pvr_aim_state.h -- shared state between OpenXR presenter and pukevr_aim.dll
//
// Where it lives:
// The Local\\pukevr_head section has slack at offset 320..511 (v2 is 0..135, applied is 256..319, UI is 4096+).
// Offset 320 holds PvrAimState (64 bytes).

#pragma once

#include <windows.h>
#include <stdint.h>

#define PVR_AIM_OFFSET 320u
#define PVR_AIM_MAGIC  0x4D494150u   /* 'P','A','I','M' */
#define PVR_AIM_VERSION 1u

struct PvrAimState
{
    uint32_t magic;         // 0  PVR_AIM_MAGIC
    uint32_t version;       // 4  PVR_AIM_VERSION
    uint32_t layout;        // 8  sizeof(PvrAimState)
    uint32_t valid;         // 12 1 = gaze is active and hitting something
    volatile uint32_t seq;  // 16 seqlock
    int32_t  panelHit;      // 20 1 = hitting the 3D menu panel, 0 = off panel / in world
    int32_t  pixelX;        // 24 hit pixel X (0..1919 for panel, or logical 0..3839 for game)
    int32_t  pixelY;        // 28 hit pixel Y (0..1079 for panel, or logical 0..2159 for game)
    float    progress;      // 32 dwell click progress (0.0 .. 1.0)
    uint32_t clickPending;  // 36 incremented when a click should be injected
    uint64_t t_ms;          // 40 timestamp in ms
    float    normU;         // 48 normalized U [0..1]
    float    normV;         // 52 normalized V [0..1]
    float    stickLX;       // 56 left stick X (-1.0 .. +1.0 for WASD)
    float    stickLY;       // 60 left stick Y (-1.0 .. +1.0 for WASD)
    uint32_t buttons;       // 64 bitmask
    uint32_t touchId;       // 68 menu button for this click serial, zero for ray
};

typedef char pvr_aim_size_check[(sizeof(PvrAimState) == 72) ? 1 : -1];

static __inline PvrAimState* pvr_aim_at(void* sectionBase)
{
    return (PvrAimState*)((unsigned char*)sectionBase + PVR_AIM_OFFSET);
}

static __inline void pvr_aim_publish(PvrAimState* a, uint32_t valid, int32_t panelHit,
                                     int32_t pixelX, int32_t pixelY, float progress,
                                     uint32_t clickPending, uint64_t t_ms, float normU, float normV,
                                     float stickLX, float stickLY, uint32_t buttons, uint32_t touchId=0)
{
    if (!a) return;
    const uint32_t s = a->seq;
    a->seq = s + 1;
    MemoryBarrier();

    a->magic        = PVR_AIM_MAGIC;
    a->version      = PVR_AIM_VERSION;
    a->layout       = (uint32_t)sizeof(PvrAimState);
    a->valid        = valid;
    a->panelHit     = panelHit;
    a->pixelX       = pixelX;
    a->pixelY       = pixelY;
    a->progress     = progress;
    a->clickPending = clickPending;
    a->t_ms         = t_ms;
    a->normU        = normU;
    a->normV        = normV;
    a->stickLX      = stickLX;
    a->stickLY      = stickLY;
    a->buttons      = buttons;
    a->touchId      = touchId;

    MemoryBarrier();
    a->seq = s + 2;
}

static __inline int pvr_aim_read(const PvrAimState* ca, PvrAimState* out)
{
    const volatile PvrAimState* a = (const volatile PvrAimState*)ca;
    if (!a || !out) return 0;
    for (int attempt = 0; attempt < 8; ++attempt)
    {
        const uint32_t s1 = a->seq;
        if (s1 & 1u) continue;
        MemoryBarrier();
        out->magic        = a->magic;
        out->version      = a->version;
        out->layout       = a->layout;
        out->valid        = a->valid;
        out->panelHit     = a->panelHit;
        out->pixelX       = a->pixelX;
        out->pixelY       = a->pixelY;
        out->progress     = a->progress;
        out->clickPending = a->clickPending;
        out->t_ms         = a->t_ms;
        out->normU        = a->normU;
        out->normV        = a->normV;
        out->stickLX      = a->stickLX;
        out->stickLY      = a->stickLY;
        out->buttons      = a->buttons;
        out->touchId      = a->touchId;
        MemoryBarrier();
        if (a->seq != s1) continue;
        return (out->magic == PVR_AIM_MAGIC && out->version == PVR_AIM_VERSION && out->valid);
    }
    return 0;
}
