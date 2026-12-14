// pvr_applied.h -- "with which head pose was this frame rendered?"
//
// Why this exists
// ---------------
// The presenter submits an XrCompositionLayerProjection.  The OpenXR runtime
// reprojects every projection layer from the pose the *application* declares it
// rendered with onto the pose the display really shows.  That declaration is
// `XrCompositionLayerProjectionView::pose`.
//
// Until now the presenter declared `xrLocateViews(predictedDisplayTime)` -- i.e. the
// pose the frame would be *displayed* at, which is by definition not the pose the
// frame was *rendered* with.  The runtime therefore had nothing to correct and the
// image a head turn produced lagged the head by the whole pipeline: head pose crosses
// a process boundary, the game renders, DWM presents, WGC captures, the presenter
// copies into a swapchain image, the compositor shows it.  Tens of milliseconds.
//
// Only the game knows which pose it actually composed onto its view.  It writes it
// here, twice per frame (once per eye, same rotation), and the presenter reads the
// most recent one and declares that instead.  The runtime then reprojects the
// difference -- which is exactly the head motion that happened after the frame was
// rendered -- and a 60 Hz pipeline with a 30 ms delay stops feeling like jelly.
//
// Where it lives
// --------------
// The v2 section (`Local\pukevr_head`, pukevr_head.h) is 4096 bytes; only bytes
// 0..135 are the frozen v2 frame and offset 4096+ is the v3 UI block (uipipe_head.h).
// Bytes 256..319 are v2 slack, which nothing maps, so this block changes no existing
// contract.  Consequences, on purpose:
//
//   * a v2-only producer (old presenter) leaves magic != PVR_AP_MAGIC here and the
//     reader refuses -- an unrecognised block is never reinterpreted as a pose;
//   * a producer that never applies a rotation never publishes, and the reader's
//     staleness window then expires, so the presenter falls back to its old behaviour
//     instead of submitting a frozen pose for ever;
//   * the presenter's own 4096-byte mapping of the section already covers 256..319,
//     so the reader needs no new mapping at all.
//
// Seqlock: identical discipline to pvr_head_publish/pvr_head_read.
//   writer: seq++ (odd) -> payload -> MemoryBarrier -> seq++ (even)
//   reader: seq even -> copy -> seq unchanged => consistent

#pragma once

#include <windows.h>
#include <stdint.h>
#include <string.h>

#include "pukevr_head.h"   // PVR_HEAD_SHM_NAME

// first byte the v2 frame never uses: 136..255 stay free for a later v2 addition
#define PVR_AP_OFFSET  256u
#define PVR_AP_MAGIC   0x4150564Bu   /* 'K','V','P','A' -- deliberately unlike any other
                                         block magic in this section */
#define PVR_AP_VERSION 1u

// A pose older than this is not "the frame in flight", it is a dead producer.  400 ms
// is ~25 frames at 60 Hz: long enough that a hitch does not drop reprojection, short
// enough that a frozen pose can never be submitted as if it were current.
#define PVR_AP_STALE_S 0.40

struct PvrAppliedPose
{
    uint32_t magic;        //  0  PVR_AP_MAGIC
    uint32_t version;      //  4  PVR_AP_VERSION
    uint32_t layout;       //  8  sizeof(PvrAppliedPose) as built by the writer
    uint32_t valid;        // 12  1 = a head rotation was composed onto the view
    volatile uint32_t seq; // 16  seqlock, odd while a writer is mid-update
    uint32_t headPos;      // 20  1 = p[] below was composed onto the view location too
    uint64_t t_ms;         // 24  game clock (GetTickCount64) -- same clock as the reader
    float    q[4];         // 32  the HMD orientation the game used, OpenXR x,y,z,w,
                           //     in the same LOCAL reference space the presenter submits in
    float    p[3];         // 48  the head position the game used, metres, same space
    uint32_t pad;          // 60
};
typedef char pvr_ap_size_check[(sizeof(PvrAppliedPose) == 64) ? 1 : -1];
typedef char pvr_ap_off_seq[(offsetof(PvrAppliedPose, seq) == 16) ? 1 : -1];
typedef char pvr_ap_off_q  [(offsetof(PvrAppliedPose, q)   == 32) ? 1 : -1];

static __inline PvrAppliedPose* pvr_ap_at(void* sectionBase)
{
    return (PvrAppliedPose*)((unsigned char*)sectionBase + PVR_AP_OFFSET);
}

// ---------------------------------------------------------------------------
// producer.  `valid` 0 retires the block ("this run applied nothing"), so a reader
// stops declaring a pose from a dead or idle producer.
// ---------------------------------------------------------------------------
static __inline void pvr_ap_publish(PvrAppliedPose* a, uint32_t valid, uint64_t t_ms,
                                    const float q[4], const float p[3], uint32_t headPos)
{
    if (!a)
        return;

    const uint32_t s = a->seq;
    a->seq = s + 1;                     // odd: payload is being rewritten
    MemoryBarrier();

    a->magic   = PVR_AP_MAGIC;
    a->version = PVR_AP_VERSION;
    a->layout  = (uint32_t)sizeof(PvrAppliedPose);
    a->valid   = valid;
    a->headPos = headPos;
    a->t_ms    = t_ms;
    a->q[0] = q[0]; a->q[1] = q[1]; a->q[2] = q[2]; a->q[3] = q[3];
    a->p[0] = p[0]; a->p[1] = p[1]; a->p[2] = p[2];
    a->pad  = 0;

    MemoryBarrier();
    a->seq = s + 2;                     // even: payload complete
}

// ---------------------------------------------------------------------------
// reader: one consistent snapshot, bounded retries, no allocation, no blocking call.
// Returns 1 when the snapshot is self-consistent; the caller still decides validity.
// ---------------------------------------------------------------------------
static __inline int pvr_ap_read(const PvrAppliedPose* ca, PvrAppliedPose* out)
{
    const volatile PvrAppliedPose* a = (const volatile PvrAppliedPose*)ca;
    if (!a || !out)
        return 0;

    for (int attempt = 0; attempt < 8; ++attempt)
    {
        const uint32_t s1 = a->seq;
        if (s1 & 1u)
            continue;                   // writer mid-update

        MemoryBarrier();
        out->magic   = a->magic;
        out->version = a->version;
        out->layout  = a->layout;
        out->valid   = a->valid;
        out->seq     = s1;
        out->headPos = a->headPos;
        out->t_ms    = a->t_ms;
        out->q[0] = a->q[0]; out->q[1] = a->q[1];
        out->q[2] = a->q[2]; out->q[3] = a->q[3];
        out->p[0] = a->p[0]; out->p[1] = a->p[1]; out->p[2] = a->p[2];
        out->pad  = 0;
        MemoryBarrier();

        if (a->seq != s1)
            continue;                   // torn: try again
        return 1;
    }
    return 0;
}

// does this block say "me, and the layout I know"?  (refuse, never misread)
static __inline int pvr_ap_ok(const PvrAppliedPose* a)
{
    return a
        && a->magic   == PVR_AP_MAGIC
        && a->version == PVR_AP_VERSION
        && a->layout  == (uint32_t)sizeof(PvrAppliedPose)
        && a->valid   == 1u;
}

// ---------------------------------------------------------------------------
// producer-side mapping.  The section is created (by whoever starts first) with
// PAGE_READWRITE, so a full-access open works from the game process even though the
// head pose itself is only read.  Returns the address of the *block*, not of the view.
// ---------------------------------------------------------------------------
static __inline int pvr_ap_map_rw(HANDLE* outMap, PvrAppliedPose** out)
{
    *outMap = NULL;
    *out    = NULL;

    HANDLE h = OpenFileMappingA(FILE_MAP_ALL_ACCESS, FALSE, PVR_HEAD_SHM_NAME);
    if (!h)
        return 0;

    void* v = MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, 0);
    if (!v)
    {
        CloseHandle(h);
        return 0;
    }

    *outMap = h;
    *out    = pvr_ap_at(v);
    return 1;
}
