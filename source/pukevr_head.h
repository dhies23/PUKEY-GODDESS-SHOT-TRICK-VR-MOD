// pukevr_head.h -- the head-tracking contract shared by two separate processes.
//
//   producer : xrpresent_test.exe   (xrp::RunLoop, talks to the OpenXR runtime)
//   consumer : pukevr.dll           (injected into the game, slot 11 of IStereoRendering)
//
// One named shared-memory section, one fixed-layout struct, seqlock (never a mutex):
//
//   producer: seq = odd  ->  write payload  ->  seq = even   (release store on seq)
//   consumer: read seq, copy payload, read seq again; equal and even => consistent
//
// The consumer never blocks, never allocates, never calls an engine export and works
// fine when the mapping does not exist (producer not running) or stops updating.
//
// Time base: `time_s` is seconds from GetTickCount64()/1000 -- the machine's own
// monotonic boot clock.  Both processes run on this machine, so the consumer can
// compare it directly against its own GetTickCount64() to age a pose.  A pose older
// than PVR_HEAD_STALE_S is not applied.
//
// Axis convention (this is the part that has to be got right once):
//   OpenXR : right-handed, +X right, +Y up, -Z forward
//   UE     : left-handed,  +X forward, +Y right, +Z up
//   therefore for any OpenXR direction v:   v_ue = (-v.z, v.x, v.y)
//     forward (0,0,-1) -> ( 1, 0, 0)  +X forward   OK
//     right   (1,0,0)  -> ( 0, 1, 0)  +Y right     OK
//     up      (0,1,0)  -> ( 0, 0, 1)  +Z up        OK
//   The mapping is a proper rotation (det +1), so handedness is preserved and a
//   turn to the left in XR stays a turn to the left in UE (a *negative* UE yaw).
//
// UE rotator -> matrix, taken from the engine's own header
//   Core/Public/Math/InverseRotationMatrix.h  (rows are the inverse rotation, so the
//   forward rotation is its transpose = Rroll * Rpitch * Ryaw, row-vector convention):
//       M[0] = forward = ( cp*cy,                     cp*sy,                     sp      )
//       M[1] = right   = ( sr*sp*cy - cr*sy,          sr*sp*sy + cr*cy,         -sr*cp   )
//       M[2] = up      = (-cr*sp*cy - sr*sy,         -cr*sp*sy + sr*cy,          cr*cp   )
//   Inverting that (all of it is done below, no engine call involved):
//       pitch = asin(F.z)          yaw = atan2(F.y, F.x)      roll = atan2(-R.z, U.z)
//
// Nothing in this header needs a UE build; pukevr.dll must not import engine code.

#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <stdint.h>
#include <string.h>
#include <stddef.h>
#include <math.h>

// ---------------------------------------------------------------------------
// the contract
// ---------------------------------------------------------------------------

#ifndef PVR_HEAD_SHM_NAME
#define PVR_HEAD_SHM_NAME "Local\\pukevr_head"
#endif

// Fixed size handed to CreateFileMappingA.  Only the first sizeof(PvrHeadFrame)
// bytes are ever used; the rest is slack so a wrong size can never truncate it.
#define PVR_HEAD_SHM_SIZE 4096u

// A pose older than this is treated as "no tracking" by the consumer.
#define PVR_HEAD_STALE_S 0.250

// Contract version.  v1 (64 B) carried the pose only.  v2 appends the headset's
// per-eye frustum and eye offsets, which is what lets the consumer build a projection
// matrix that matches the panel instead of guessing a symmetric one.  A reader must
// refuse a frame it does not recognise (see pvr_head_frame_v2) rather than
// reinterpret the bytes: that is exactly what the magic/version/layout triple is for.
#define PVR_HEAD_MAGIC   0x324B5650u   /* 'P','V','K','2' */
#define PVR_HEAD_VERSION 2u
#define PVR_HEAD_LAYOUT  136u          /* sizeof(PvrHeadFrame) as built here */

struct PvrHeadFrame
{
    // ---- v1 fields, byte offsets unchanged ----------------------------------
    uint32_t seq;        //  0  producer increments after each write (odd = write in progress)
    uint32_t valid;      //  4  1 when the pose below is usable
    double   time_s;     //  8  producer clock, seconds (GetTickCount64()/1000)
    float    q[4];       // 16  orientation, OpenXR convention: x,y,z,w in the reference space
    float    p[3];       // 32  position in metres, OpenXR convention, same space

    // ---- v2: the four v1 `reserved` words live here, so no v1 field moves -----
    uint32_t magic;      // 44  PVR_HEAD_MAGIC   (v1 never wrote this: 0 => stale mapping)
    uint32_t version;    // 48  PVR_HEAD_VERSION
    uint32_t layout;     // 52  sizeof(PvrHeadFrame) of the *writer*: a differently packed
                         //     struct is refused instead of misread
    uint32_t fov_valid;  // 56  1 when fov[] and headToEye[] are usable

    // per-eye frustum, exactly the four angles of XrFovf, radians, in the eye's view
    // space (+X right, +Y up, -Z forward): angleLeft < 0 < angleRight, angleDown < 0 < angleUp
    float    fov[2][4];  // 60  [eye][0..3] = angleLeft, angleRight, angleUp, angleDown
    // eye position relative to the head, metres, OpenXR axes (translation only)
    float    headToEye[2][3]; // 92 [eye][0..2] = (x right, y up, z back)

    uint32_t pad0;       // 116 keeps the double below 8-aligned
    double   fov_time_s; // 120 producer time of the last publish that carried a frustum;
                         //     the consumer ages the frustum with it (a dead producer must
                         //     not leave a projection matrix behind)
    uint32_t reserved[2];// 128
};

// offsetof/size are part of the contract; a layout change must be a conscious edit.
typedef char pvr_head_size_check[(sizeof(PvrHeadFrame) == PVR_HEAD_LAYOUT) ? 1 : -1];
typedef char pvr_head_off_seq[(offsetof(PvrHeadFrame, seq)    == 0)   ? 1 : -1];
typedef char pvr_head_off_val[(offsetof(PvrHeadFrame, valid)  == 4)   ? 1 : -1];
typedef char pvr_head_off_tim[(offsetof(PvrHeadFrame, time_s) == 8)   ? 1 : -1];
typedef char pvr_head_off_q  [(offsetof(PvrHeadFrame, q)      == 16)  ? 1 : -1];
typedef char pvr_head_off_p  [(offsetof(PvrHeadFrame, p)      == 32)  ? 1 : -1];
typedef char pvr_head_off_mag[(offsetof(PvrHeadFrame, magic)  == 44)  ? 1 : -1];
typedef char pvr_head_off_fov[(offsetof(PvrHeadFrame, fov)    == 60)  ? 1 : -1];
typedef char pvr_head_off_hte[(offsetof(PvrHeadFrame, headToEye) == 92) ? 1 : -1];

// ---------------------------------------------------------------------------
// seqlock: producer side
// ---------------------------------------------------------------------------

// Pose only.  The frustum block, if the producer published one, is left untouched:
// this is the call a pose-only producer (ht_feed.exe) can use all day without
// destroying the frustum a previous publish put there.  Every publish also (re)stamps
// the identity triple, so a v2 reader can tell this section apart from a v1 one.
static __inline void pvr_head_publish(PvrHeadFrame* f,
                                      uint32_t valid,
                                      double   time_s,
                                      const float q[4],
                                      const float p[3])
{
    if (!f)
        return;

    const uint32_t s = f->seq;
    f->seq = s + 1;                 // odd: payload is being rewritten
    MemoryBarrier();

    f->magic      = PVR_HEAD_MAGIC;
    f->version    = PVR_HEAD_VERSION;
    f->layout     = (uint32_t)sizeof(PvrHeadFrame);
    f->valid      = valid;
    f->time_s     = time_s;
    f->fov_time_s = time_s;         // "the frustum below is still serviced"
    f->q[0] = q[0]; f->q[1] = q[1]; f->q[2] = q[2]; f->q[3] = q[3];
    f->p[0] = p[0]; f->p[1] = p[1]; f->p[2] = p[2];

    MemoryBarrier();
    f->seq = s + 2;                 // even: payload complete (release store)
}

// The headset's per-eye frustum and eye offsets.  Published once when they are first
// known and again whenever they change; the same seqlock guards it, so a consumer
// never sees half a frustum.
//
//   fov[eye][0..3]       = angleLeft, angleRight, angleUp, angleDown   (radians, XrFovf)
//   headToEye[eye][0..2] = eye position in head space                  (metres)
//   fovValid             = 0 retires the frustum without destroying the pose
static __inline void pvr_head_publish_fov(PvrHeadFrame* f,
                                          double time_s,
                                          const float fov[2][4],
                                          const float headToEye[2][3],
                                          uint32_t fovValid)
{
    if (!f)
        return;

    const uint32_t s = f->seq;
    f->seq = s + 1;                 // odd
    MemoryBarrier();

    f->magic      = PVR_HEAD_MAGIC;
    f->version    = PVR_HEAD_VERSION;
    f->layout     = (uint32_t)sizeof(PvrHeadFrame);
    f->fov_time_s = time_s;
    f->fov_valid  = fovValid;

    for (int e = 0; e < 2; ++e)
    {
        for (int i = 0; i < 4; ++i)
            f->fov[e][i] = fov ? fov[e][i] : 0.0f;
        for (int i = 0; i < 3; ++i)
            f->headToEye[e][i] = headToEye ? headToEye[e][i] : 0.0f;
    }

    MemoryBarrier();
    f->seq = s + 2;                 // even
}

// Producer: create the section (first creator wins; a stale leftover section is
// reused, which is what we want after a crashed run) and map it.
static __inline int pvr_head_create(HANDLE* outMap, PvrHeadFrame** outView)
{
    *outMap  = NULL;
    *outView = NULL;

    HANDLE h = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0,
                                  PVR_HEAD_SHM_SIZE, PVR_HEAD_SHM_NAME);
    if (!h)
        return 0;

    void* v = MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, PVR_HEAD_SHM_SIZE);
    if (!v)
    {
        CloseHandle(h);
        return 0;
    }

    *outMap  = h;
    *outView = (PvrHeadFrame*)v;
    return 1;
}

static __inline void pvr_head_close(HANDLE hMap, PvrHeadFrame* view)
{
    // Mark the section unusable for anyone still reading it, then let go.
    if (view)
    {
        view->seq   = view->seq + 1;
        view->valid = 0;
        MemoryBarrier();
        view->seq   = view->seq + 1;
        UnmapViewOfFile(view);
    }
    if (hMap && hMap != INVALID_HANDLE_VALUE)
        CloseHandle(hMap);
}

// ---------------------------------------------------------------------------
// seqlock: consumer side (bounded retries, no allocation, no blocking call)
// ---------------------------------------------------------------------------

static __inline int pvr_head_read(const PvrHeadFrame* cf, PvrHeadFrame* out)
{
    const volatile PvrHeadFrame* f = (const volatile PvrHeadFrame*)cf;

    for (int attempt = 0; attempt < 8; ++attempt)
    {
        const uint32_t s1 = f->seq;
        if (s1 & 1u)
            continue;                       // writer is mid-update
        MemoryBarrier();

        out->seq    = s1;
        out->valid  = f->valid;
        out->time_s = f->time_s;
        out->q[0] = f->q[0]; out->q[1] = f->q[1];
        out->q[2] = f->q[2]; out->q[3] = f->q[3];
        out->p[0] = f->p[0]; out->p[1] = f->p[1]; out->p[2] = f->p[2];

        // v2 identity + frustum.  A v1 producer leaves these zero, which
        // pvr_head_frame_v2 rejects: an old mapping is refused, never misread.
        out->magic     = f->magic;
        out->version   = f->version;
        out->layout    = f->layout;
        out->fov_valid = f->fov_valid;
        for (int e = 0; e < 2; ++e)
        {
            for (int i = 0; i < 4; ++i) out->fov[e][i] = f->fov[e][i];
            for (int i = 0; i < 3; ++i) out->headToEye[e][i] = f->headToEye[e][i];
        }
        out->fov_time_s = f->fov_time_s;
        out->pad0 = 0;
        out->reserved[0] = out->reserved[1] = 0;

        MemoryBarrier();
        if (f->seq == s1)
            return 1;                       // consistent snapshot
    }
    return 0;
}

static __inline int pvr_head_attach(HANDLE* outMap, PvrHeadFrame** outView)
{
    *outMap  = NULL;
    *outView = NULL;

    HANDLE h = OpenFileMappingA(FILE_MAP_READ, FALSE, PVR_HEAD_SHM_NAME);
    if (!h)
        return 0;

    void* v = MapViewOfFile(h, FILE_MAP_READ, 0, 0, 0);
    if (!v)
    {
        CloseHandle(h);
        return 0;
    }

    *outMap  = h;
    *outView = (PvrHeadFrame*)v;
    return 1;
}

// ---------------------------------------------------------------------------
// maths: OpenXR quaternion -> UE rotator.  No engine symbols anywhere.
// ---------------------------------------------------------------------------

struct PvrUeRotator
{
    double pitch;   // degrees, +up      (UE TRotator::Pitch)
    double yaw;     // degrees, +right   (UE TRotator::Yaw)
    double roll;    // degrees           (UE TRotator::Roll)
};

// v_ue = (-v.z, v.x, v.y)
static __inline void pvr_dir_xr_to_ue(const double xr[3], double ue[3])
{
    ue[0] = -xr[2];
    ue[1] =  xr[0];
    ue[2] =  xr[1];
}

// v_ue -> v_xr  (inverse of the above: x = ue.y, y = ue.z, z = -ue.x)
static __inline void pvr_dir_ue_to_xr(const double ue[3], double xr[3])
{
    xr[0] =  ue[1];
    xr[1] =  ue[2];
    xr[2] = -ue[0];
}

static __inline int pvr_finite(double v)
{
    return (v == v) && (v > -1.0e300) && (v < 1.0e300);
}

// Normalise a (x,y,z,w) quaternion.  Returns 0 for NaN / near-zero length.
static __inline int pvr_quat_normalize(const float qin[4], double q[4])
{
    if (!qin)
        return 0;

    const double x = (double)qin[0], y = (double)qin[1];
    const double z = (double)qin[2], w = (double)qin[3];

    if (!pvr_finite(x) || !pvr_finite(y) || !pvr_finite(z) || !pvr_finite(w))
        return 0;

    const double n2 = x * x + y * y + z * z + w * w;
    if (!(n2 > 1.0e-12))
        return 0;

    const double inv = 1.0 / sqrt(n2);
    q[0] = x * inv; q[1] = y * inv; q[2] = z * inv; q[3] = w * inv;
    return 1;
}

// Rotate v by the (already normalised) quaternion q:  v' = v + 2w(qv x v) + 2 qv x (qv x v)
static __inline void pvr_quat_rotate(const double q[4], const double v[3], double out[3])
{
    const double qx = q[0], qy = q[1], qz = q[2], qw = q[3];

    // t = 2 * (qv x v)
    const double tx = 2.0 * (qy * v[2] - qz * v[1]);
    const double ty = 2.0 * (qz * v[0] - qx * v[2]);
    const double tz = 2.0 * (qx * v[1] - qy * v[0]);

    out[0] = v[0] + qw * tx + (qy * tz - qz * ty);
    out[1] = v[1] + qw * ty + (qz * tx - qx * tz);
    out[2] = v[2] + qw * tz + (qx * ty - qy * tx);
}

// Head basis in UE space: F = forward (+X), R = right (+Y), U = up (+Z).
// Returns 0 on NaN / degenerate quaternion.
static __inline int pvr_head_basis_ue(const float qin[4], double F[3], double R[3], double U[3])
{
    double q[4];
    if (!pvr_quat_normalize(qin, q))
        return 0;

    const double fwd[3] = { 0.0, 0.0, -1.0 };   // OpenXR forward
    const double rgt[3] = { 1.0, 0.0,  0.0 };   // OpenXR right
    const double upv[3] = { 0.0, 1.0,  0.0 };   // OpenXR up

    double a[3], b[3], c[3];
    pvr_quat_rotate(q, fwd, a);
    pvr_quat_rotate(q, rgt, b);
    pvr_quat_rotate(q, upv, c);

    pvr_dir_xr_to_ue(a, F);
    pvr_dir_xr_to_ue(b, R);
    pvr_dir_xr_to_ue(c, U);

    for (int i = 0; i < 3; ++i)
        if (!pvr_finite(F[i]) || !pvr_finite(R[i]) || !pvr_finite(U[i]))
            return 0;

    return 1;
}

// UE rotator -> UE basis, exactly the formulas printed at the top of this file
// (transposed TInverseRotationMatrix).  Used by the offline test to close the loop.
static __inline void pvr_ue_rotator_to_basis(const PvrUeRotator* r,
                                             double F[3], double R[3], double U[3])
{
    const double D2R = 3.14159265358979323846 / 180.0;
    const double sp = sin(r->pitch * D2R), cp = cos(r->pitch * D2R);
    const double sy = sin(r->yaw   * D2R), cy = cos(r->yaw   * D2R);
    const double sr = sin(r->roll  * D2R), cr = cos(r->roll  * D2R);

    F[0] =  cp * cy;  F[1] =  cp * sy;  F[2] =  sp;
    R[0] =  sr * sp * cy - cr * sy;
    R[1] =  sr * sp * sy + cr * cy;
    R[2] = -sr * cp;
    U[0] = -cr * sp * cy - sr * sy;
    U[1] = -cr * sp * sy + sr * cy;
    U[2] =  cr * cp;
}

// Basis -> UE rotator.  Returns 0 when the basis is not usable (NaN, zero length,
// or gimbal-locked: the head is looking straight up/down and roll is unobservable).
static __inline int pvr_ue_basis_to_rotator(const double F[3], const double R[3], const double U[3],
                                            PvrUeRotator* out)
{
    const double R2D = 180.0 / 3.14159265358979323846;

    const double fl = sqrt(F[0] * F[0] + F[1] * F[1] + F[2] * F[2]);
    if (!(fl > 1.0e-6) || !pvr_finite(fl))
        return 0;

    double f[3] = { F[0] / fl, F[1] / fl, F[2] / fl };

    if (!pvr_finite(f[0]) || !pvr_finite(f[1]) || !pvr_finite(f[2]))
        return 0;

    // pitch = asin(clamp(f.z)) -- clamp only against round-off, the caller clamps to +-89
    double cz = f[2];
    if (cz >  1.0) cz =  1.0;
    if (cz < -1.0) cz = -1.0;

    out->pitch = asin(cz) * R2D;
    out->yaw   = atan2(f[1], f[0]) * R2D;

    // roll: R.z = -sr*cp, U.z = cr*cp  =>  roll = atan2(-R.z, U.z); cp ~ 0 is the
    // gimbal case, where roll is not recoverable from F alone -- report it as 0.
    const double cp = sqrt(1.0 - cz * cz);
    if (cp < 1.0e-4)
        out->roll = 0.0;
    else
        out->roll = atan2(-R[2], U[2]) * R2D;

    if (!pvr_finite(out->pitch) || !pvr_finite(out->yaw) || !pvr_finite(out->roll))
        return 0;

    return 1;
}

// One call: OpenXR quaternion -> UE rotator.  Returns 0 when nothing may be applied.
static __inline int pvr_quat_to_ue_rotator(const float qin[4], PvrUeRotator* out)
{
    double F[3], R[3], U[3];
    if (!pvr_head_basis_ue(qin, F, R, U))
        return 0;
    return pvr_ue_basis_to_rotator(F, R, U, out);
}

// Keep |pitch| inside +-limitDeg so the game's own camera pitch clamp is not fought.
static __inline void pvr_rotator_clamp_pitch(PvrUeRotator* r, double limitDeg)
{
    if (r->pitch >  limitDeg) r->pitch =  limitDeg;
    if (r->pitch < -limitDeg) r->pitch = -limitDeg;
}

// Position: metres in OpenXR space -> UE units (WorldToMeters units per metre).
static __inline void pvr_pos_m_to_ue(const float p[3], double worldToMeters, double out[3])
{
    const double xr[3] = { (double)p[0], (double)p[1], (double)p[2] };
    double ue[3];
    pvr_dir_xr_to_ue(xr, ue);
    out[0] = ue[0] * worldToMeters;
    out[1] = ue[1] * worldToMeters;
    out[2] = ue[2] * worldToMeters;
}

// Same axis map for one eye's offset from the head: the result is (forward, right, up)
// in UE units, i.e. exactly the eye translation that CalculateStereoViewOffset adds.
static __inline void pvr_eye_offset_ue(const float headToEye[3], double worldToMeters, double out[3])
{
    pvr_pos_m_to_ue(headToEye, worldToMeters, out);
}

// ---------------------------------------------------------------------------
// is this frame a v2 frame, i.e. may its frustum block be believed?
//
// magic + version + the producer's own sizeof must all match.  A v1 producer (or a
// section left behind by one) has zeros there and is refused; a build with a
// different packing reports a different layout and is refused too.  Refusal is not
// an error: the consumer falls back to the symmetric projection it has always used.
// ---------------------------------------------------------------------------
static __inline int pvr_head_frame_v2(const PvrHeadFrame* f)
{
    if (!f)
        return 0;
    return f->magic   == PVR_HEAD_MAGIC
        && f->version == PVR_HEAD_VERSION
        && f->layout  == (uint32_t)sizeof(PvrHeadFrame);
}

// 89 deg: a frustum edge at or beyond +-90 deg has no finite tangent.
#define PVR_FOV_MAX_RAD 1.5533

// One eye's four angles must be finite, inside +-89 deg, and must enclose a
// non-degenerate tangent range.  A mirrored or zero-width frustum is worse than the
// symmetric fallback, so it is refused rather than "repaired".
static __inline int pvr_fov_eye_sane(const float f[4])
{
    for (int i = 0; i < 4; ++i)
    {
        if (!pvr_finite((double)f[i]))
            return 0;
        if (fabs((double)f[i]) > PVR_FOV_MAX_RAD)
            return 0;
    }

    const double tL = tan((double)f[0]), tR = tan((double)f[1]);
    const double tU = tan((double)f[2]), tD = tan((double)f[3]);

    if (!(tR - tL > 1.0e-3))            // left >= right: not a frustum
        return 0;
    if (!(tU - tD > 1.0e-3))
        return 0;
    if (!pvr_finite(tR - tL) || !pvr_finite(tU - tD))
        return 0;
    return 1;
}

// Both eyes at once.  The *frustum* is checked strictly (a mirrored or zero-width
// frustum is worse than the fallback); the eye offset only has to be finite -- an
// implausible offset is the publisher's problem to zero, and refusing the whole
// frustum because of it would throw away the fix this exists for.
static __inline int pvr_fov_sane(const float fov[2][4], const float headToEye[2][3])
{
    for (int e = 0; e < 2; ++e)
    {
        if (!pvr_fov_eye_sane(fov[e]))
            return 0;
        for (int i = 0; i < 3; ++i)
        {
            if (!pvr_finite((double)headToEye[e][i]))
                return 0;
        }
    }
    return 1;
}

// ---------------------------------------------------------------------------
// per-eye projection matrix from the published frustum
//
// Derivation, from the engine's own sources (no guessing):
//
//   * Core/Public/Math/Matrix.inl builds TMatrix from four TPlane rows:
//         M[0]=InX, M[1]=InY, M[2]=InZ, M[3]=InW        =>  M[row][col]
//   * Core/Public/Math/PerspectiveMatrix.h TReversedZPerspectiveMatrix puts the z
//     translation in row 3 (-MaxZ*MinZ/(MinZ-MaxZ)) and M[2][3] = 1, which only
//     closes the reversed-Z range (Near -> 1, Far -> 0) under ROW-vector
//     multiplication:   clip = v * M,  clip.w = z.
//   * therefore, for a view-space point (x, y, z, 1) with +X right, +Y up, +Z forward
//     (Shaders/Private/Matrices.ush LookAtMatrix is D3DXMatrixLookAtLH; the engine
//     view matrix is FInverseRotationMatrix * the (0,0,1)(1,0,0)(0,1,0) permutation,
//     which maps the UE camera basis to exactly that):
//
//         ndc.x = (x * M[0][0] + z * M[2][0]) / z
//         ndc.y = (y * M[1][1] + z * M[2][1]) / z
//
//     so the horizontal/vertical off-centre terms live in the COLUMN that
//     multiplies z for that axis, i.e. M[2][0] and M[2][1] -- not in the
//     translation row (that is row 3, and it is already the near/far term).
//
//   * the frustum edges must land exactly on the image edges:
//         x/z = tanL  ->  ndc.x = -1        x/z = tanR  ->  ndc.x = +1
//     two equations, two unknowns:
//         M[0][0] = 2 / (tanR - tanL)
//         M[2][0] = -(tanR + tanL) / (tanR - tanL)
//     and the same with tanU/tanD for M[1][1], M[2][1].
//
//   * AdjustProjectionMatrixForRHI (RHI.h) is InProjectionMatrix * Scale(1, signY,
//     1-GMinClipZ) * Translate(0,0,GMinClipZ): it rescales columns 1 and 2 and adds
//     to column 2's z, so it never touches column 0 and scales the y off-centre term
//     together with M[1][1] -- the frustum stays a frustum, edges included.
//
// PVR_PROJ_OFFCENTRE_EDGE is the convention above.  PVR_PROJ_OFFCENTRE_SPEC is the
// sign printed in the task brief ("M[2][0] = (tanR + tanL)/(tanR - tanL)", the
// classic glFrustum form, which is written for a right-handed clip space with
// clip.w = -z): under it the published edges land at ndc -1.33 / +0.67 instead of
// -1 / +1 and pvr_proj_implied_fov returns the two horizontal angles *swapped*.
// It is kept only so the two can be compared in the log; the shipped default is
// the one that round-trips.
// ---------------------------------------------------------------------------
#define PVR_PROJ_OFFCENTRE_EDGE 0
#define PVR_PROJ_OFFCENTRE_SPEC 1

static __inline int pvr_proj_from_fov(const float fov[4], double nearZ, double farZ,
                                      double m[4][4], int offCentre)
{
    if (!m || !pvr_fov_eye_sane(fov))
        return 0;

    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            m[r][c] = 0.0;

    const double tL = tan((double)fov[0]);
    const double tR = tan((double)fov[1]);
    const double tU = tan((double)fov[2]);
    const double tD = tan((double)fov[3]);

    const double s = (offCentre == PVR_PROJ_OFFCENTRE_SPEC) ? 1.0 : -1.0;

    m[0][0] = 2.0 / (tR - tL);
    m[1][1] = 2.0 / (tU - tD);
    m[2][0] = s * (tR + tL) / (tR - tL);
    m[2][1] = s * (tU + tD) / (tU - tD);
    m[2][2] = (nearZ == farZ) ? 0.0 : nearZ / (nearZ - farZ);
    m[2][3] = 1.0;
    m[3][2] = (nearZ == farZ) ? nearZ : -farZ * nearZ / (nearZ - farZ);
    m[3][3] = 0.0;

    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            if (!pvr_finite(m[r][c]))
                return 0;

    return 1;
}

// Inverse of the above, for verification: the four angles a matrix actually encodes.
//   x/z = tanL -> ndc.x = -1   =>   tanL = (-1 - M[2][0]) / M[0][0]
//   x/z = tanR -> ndc.x = +1   =>   tanR = ( 1 - M[2][0]) / M[0][0]
static __inline int pvr_proj_implied_fov(const double m[4][4], float out[4])
{
    if (!m || !out)
        return 0;
    if (!(m[0][0] > 1.0e-9) || !(m[1][1] > 1.0e-9))
        return 0;

    out[0] = (float)atan((-1.0 - m[2][0]) / m[0][0]);
    out[1] = (float)atan(( 1.0 - m[2][0]) / m[0][0]);
    out[2] = (float)atan(( 1.0 - m[2][1]) / m[1][1]);
    out[3] = (float)atan((-1.0 - m[2][1]) / m[1][1]);
    return 1;
}
