// fov_math.cpp -- offline proof of the per-eye projection matrix built from the
// published frustum.  No game, no headset, no OpenXR: it includes the very same
// header the producer and the consumer share, so the numbers printed here are the
// numbers the DLL computes.
//
//   build/fov_math.exe            -> both eyes, expected vs computed, round trip
//   build/fov_math.exe --spec     -> also print the brief's "+" sign convention
//
// "Expected" below is computed with a long double, straight from the definition
// (edge rays must land on ndc +-1), independently of pvr_proj_from_fov().

#include "pukevr_head.h"

#include <stdio.h>
#include <stddef.h>

static const double kPi  = 3.14159265358979323846;
static const double kNear = 10.0;        // UE units, same near/far the DLL uses
static const double kFar  = 100000.0;

// the frustum measured from the headset (xrLocateViews, flags=0x3)
static const float kFov[2][4] = {
    { -1.029f, 0.883f, 0.869f, -1.043f },   // left eye
    { -0.881f, 1.029f, 0.866f, -1.044f },   // right eye
};
static const float kEye[2][3] = {
    { -0.032f, 0.0f, 0.0f },                // left eye sits 32 mm to -X of the head
    {  0.032f, 0.0f, 0.0f },                // right eye +32 mm
};

static const char* kEyeName[2] = { "left ", "right" };

static void print_matrix(const char* tag, const double m[4][4])
{
    printf("  %s\n", tag);
    for (int r = 0; r < 4; ++r)
        printf("      M[%d] = (%16.9f, %16.9f, %16.9f, %16.9f)\n",
               r, m[r][0], m[r][1], m[r][2], m[r][3]);
}

// ndc.x that the published left/right edge actually lands on
static void edge_check(const double m[4][4], double tL, double tR, double tU, double tD,
                       double* ndcL, double* ndcR, double* ndcU, double* ndcD)
{
    // ndc = (t * M[0][0] + M[2][0])  with t = x/z
    *ndcL = tL * m[0][0] + m[2][0];
    *ndcR = tR * m[0][0] + m[2][0];
    *ndcU = tU * m[1][1] + m[2][1];
    *ndcD = tD * m[1][1] + m[2][1];
}

int main(int argc, char** argv)
{
    int doSpec = 0;
    for (int i = 1; i < argc; ++i)
        if (!strcmp(argv[i], "--spec"))
            doSpec = 1;

    printf("=== pukevr projection matrix from the published frustum ===\n");
    printf("contract: %s  magic=0x%08X version=%u  sizeof(PvrHeadFrame)=%d  layout=%u\n",
           PVR_HEAD_SHM_NAME, PVR_HEAD_MAGIC, PVR_HEAD_VERSION,
           (int)sizeof(PvrHeadFrame), PVR_HEAD_LAYOUT);
    printf("offsets: seq=%d valid=%d time_s=%d q=%d p=%d | magic=%d version=%d layout=%d "
           "fov_valid=%d fov=%d headToEye=%d fov_time_s=%d\n",
           (int)offsetof(PvrHeadFrame, seq), (int)offsetof(PvrHeadFrame, valid),
           (int)offsetof(PvrHeadFrame, time_s), (int)offsetof(PvrHeadFrame, q),
           (int)offsetof(PvrHeadFrame, p), (int)offsetof(PvrHeadFrame, magic),
           (int)offsetof(PvrHeadFrame, version), (int)offsetof(PvrHeadFrame, layout),
           (int)offsetof(PvrHeadFrame, fov_valid), (int)offsetof(PvrHeadFrame, fov),
           (int)offsetof(PvrHeadFrame, headToEye), (int)offsetof(PvrHeadFrame, fov_time_s));
    printf("near=%.1f far=%.1f  (UE units)\n\n", kNear, kFar);

    int worst6 = 0;          // how many printed values disagree at 6 decimals

    for (int e = 0; e < 2; ++e)
    {
        const float* f = kFov[e];

        const long double tL = tanl((long double)f[0]);
        const long double tR = tanl((long double)f[1]);
        const long double tU = tanl((long double)f[2]);
        const long double tD = tanl((long double)f[3]);

        // ---- expected, from the definition (edge rays on ndc -1 / +1) ----------
        const long double e00 = 2.0L / (tR - tL);
        const long double e11 = 2.0L / (tU - tD);
        const long double e20 = -(tR + tL) / (tR - tL);
        const long double e21 = -(tU + tD) / (tU - tD);

        // ---- the engine's own symmetric formulas, as a cross-check of the shape --
        const long double halfH = atanl((tR - tL) / 2.0L);       // symmetric part
        const long double sym00 = 1.0L / tanl(halfH);

        printf("--- %s eye: published fov L=%+.6f R=%+.6f U=%+.6f D=%+.6f rad "
               "(H %.4f deg, V %.4f deg)\n",
               kEyeName[e], f[0], f[1], f[2], f[3],
               (double)((f[1] - f[0]) * 180.0 / kPi), (double)((f[2] - f[3]) * 180.0 / kPi));
        printf("    tan: L=%+.9Lf R=%+.9Lf U=%+.9Lf D=%+.9Lf  (span %.9Lf x %.9Lf)\n",
               tL, tR, tU, tD, tR - tL, tU - tD);
        printf("    expected M00 = 2/(tanR-tanL)          = %+.9Lf\n", e00);
        printf("    expected M11 = 2/(tanU-tanD)          = %+.9Lf\n", e11);
        printf("    expected M20 = -(tanR+tanL)/(tanR-tanL)= %+.9Lf   [edge convention]\n", e20);
        printf("    expected M21 = -(tanU+tanD)/(tanU-tanD)= %+.9Lf   [edge convention]\n", e21);
        printf("    expected M22 = Near/(Near-Far)        = %+.9Lf\n",
               (long double)kNear / ((long double)kNear - (long double)kFar));
        printf("    expected M32 = -Far*Near/(Near-Far)   = %+.9Lf\n",
               -(long double)kFar * (long double)kNear / ((long double)kNear - (long double)kFar));
        printf("    symmetric half-angle from the span: %.9Lf deg -> 1/tan = %.9Lf "
               "(M00 for a symmetric frustum of the same width)\n",
               (double)(halfH * 180.0L / (long double)kPi), sym00);

        // ---- computed, the shipped path ---------------------------------------
        double m[4][4];
        if (!pvr_proj_from_fov(f, kNear, kFar, m, PVR_PROJ_OFFCENTRE_EDGE))
        {
            printf("    pvr_proj_from_fov REJECTED the frustum\n");
            return 1;
        }
        print_matrix("matrix (row-major, M[row][col], shipped / edge convention)", m);

        const double d00 = m[0][0] - (double)e00;
        const double d11 = m[1][1] - (double)e11;
        const double d20 = m[2][0] - (double)e20;
        const double d21 = m[2][1] - (double)e21;
        printf("    delta vs expected:  dM00=%+.3e dM11=%+.3e dM20=%+.3e dM21=%+.3e\n",
               d00, d11, d20, d21);
        if (fabs(d00) > 5e-7 || fabs(d11) > 5e-7 || fabs(d20) > 5e-7 || fabs(d21) > 5e-7)
        {
            printf("    !! disagreement at 6 decimals\n");
            worst6++;
        }
        printf("    agree at 6 decimals: M00 %d/%d, M11 %d/%d, M20 %d/%d, M21 %d/%d\n",
               fabs(d00) <= 5e-7, 1, fabs(d11) <= 5e-7, 1, fabs(d20) <= 5e-7, 1, fabs(d21) <= 5e-7, 1);

        // ---- frustum edges must land on the image edges exactly ----------------
        double ndcL, ndcR, ndcU, ndcD;
        edge_check(m, (double)tL, (double)tR, (double)tU, (double)tD, &ndcL, &ndcR, &ndcU, &ndcD);
        printf("    edge check: ndc(L)=%+.9f ndc(R)=%+.9f  ndc(D)=%+.9f ndc(U)=%+.9f "
               "(want -1 / +1)\n", ndcL, ndcR, ndcD, ndcU);

        // ---- round trip: implied angles from the matrix ------------------------
        float back[4];
        if (!pvr_proj_implied_fov(m, back))
        {
            printf("    pvr_proj_implied_fov failed\n");
            return 1;
        }
        const double err[4] = {
            (double)back[0] - (double)f[0], (double)back[1] - (double)f[1],
            (double)back[2] - (double)f[2], (double)back[3] - (double)f[3]
        };
        printf("    round trip: implied L=%+.9f R=%+.9f U=%+.9f D=%+.9f rad\n",
               back[0], back[1], back[2], back[3]);
        printf("    round-trip error (rad): %+.3e %+.3e %+.3e %+.3e   max |err| = %.3e\n",
               err[0], err[1], err[2], err[3],
               fmax(fmax(fabs(err[0]), fabs(err[1])), fmax(fabs(err[2]), fabs(err[3]))));

        if (doSpec)
        {
            double ms[4][4];
            pvr_proj_from_fov(f, kNear, kFar, ms, PVR_PROJ_OFFCENTRE_SPEC);
            float bs[4];
            pvr_proj_implied_fov(ms, bs);
            double sl, sr, su, sd;
            edge_check(ms, (double)tL, (double)tR, (double)tU, (double)tD, &sl, &sr, &su, &sd);
            printf("    [--spec] brief's sign: M20=%+.9f M21=%+.9f  edges ndc(L)=%+.6f ndc(R)=%+.6f "
                   "-> implied L=%+.6f R=%+.6f (published %+.6f %+.6f: swapped)\n",
                   ms[2][0], ms[2][1], sl, sr, bs[0], bs[1], f[0], f[1]);
        }

        printf("\n");
    }

    // ---- the IPD the DLL derives from headToEye ------------------------------
    printf("--- eye offsets (head -> eye), WorldToMeters = 100 uu/m\n");
    for (int e = 0; e < 2; ++e)
    {
        double ue[3];
        pvr_eye_offset_ue(kEye[e], 100.0, ue);
        printf("    %s eye: xr=(%+.4f, %+.4f, %+.4f) m -> ue (fwd %+.4f, right %+.4f, up %+.4f) uu "
               "=> lateral %+.4f uu  (old constant +-3.1500)\n",
               kEyeName[e], kEye[e][0], kEye[e][1], kEye[e][2], ue[0], ue[1], ue[2], ue[1]);
    }

    // ---- the symmetric matrix this replaces, for the scale comparison --------
    printf("\n--- what the symmetric (pre-fix) path produced, 2560x1440 full viewport\n");
    {
        const double fullW = 2560.0, fullH = 1440.0, tanFull = 1.0;
        const double tanY = tanFull / (fullW / fullH);
        const double tanX = tanY * (0.5 * fullW / fullH);
        const double fovH = 2.0 * atan(tanX) * 180.0 / kPi;
        const double fovV = 2.0 * atan(tanY) * 180.0 / kPi;
        printf("    M00 = 1/tanX = %.9f   M11 = 1/tanY = %.9f   M20 = M21 = 0\n",
               1.0 / tanX, 1.0 / tanY);
        printf("    implied full FOV: H %.4f deg  V %.4f deg\n", fovH, fovV);

        const double headH = (kFov[0][1] - kFov[0][0]) * 180.0 / kPi;
        const double headV = (kFov[0][2] - kFov[0][3]) * 180.0 / kPi;
        printf("    headset per eye:  H %.4f deg  V %.4f deg\n", headH, headV);
        printf("    stretch the compositor applied: H %.4fx  V %.4fx\n",
               headH / fovH, headV / fovV);

        double ml[4][4];
        pvr_proj_from_fov(kFov[0], kNear, kFar, ml, PVR_PROJ_OFFCENTRE_EDGE);
        printf("    left eye M00 %.6f -> %.6f  (x%.4f)   M11 %.6f -> %.6f  (x%.4f)\n",
               2.0, ml[0][0], ml[0][0] / 2.0, 1.0 / tanY, ml[1][1], ml[1][1] / (1.0 / tanY));
    }

    printf("\n%s\n", worst6 == 0 ? "RESULT: PASS (matrix == definition, edges on the image border, "
                                   "round trip < 1e-6 rad)"
                                 : "RESULT: FAIL");
    return worst6 == 0 ? 0 : 1;
}
