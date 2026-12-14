// ht_math.cpp -- offline check of the OpenXR -> UE axis mapping, before any game.
//
//   ht_math.exe                      run the fixed table + self-consistency checks
//   ht_math.exe --quat x y z w       convert one quaternion and print it
//
// It prints the UE yaw/pitch/roll produced by pukevr_head.h for a list of known
// OpenXR quaternions, together with the value each one *must* produce, and closes
// the loop by rebuilding the UE basis from the extracted rotator and comparing it to
// the basis the quaternion defines (that catches any sign/axis error immediately).
//
// Quaternion convention: OpenXR, right-handed, +X right, +Y up, -Z forward.
//   q = (x, y, z, w).  A rotation of angle a about a unit axis n is
//   ( n*sin(a/2), cos(a/2) ).
//
// Composition order used by the "yaw+pitch" case: q = qYaw * qPitch, i.e. pitch is
// applied first, then yaw about the world +Y axis.  That is exactly the order UE's
// own rotator->matrix product defines (Rroll*Rpitch*Ryaw), so the expected result is
// (yaw, pitch, roll) = (-30, +20, 0) with no cross-talk.

#include "pukevr_head.h"

#include <stdio.h>
#include <string.h>

static const double kPi = 3.14159265358979323846;

static void quat_from_axis_angle(double ax, double ay, double az, double deg, float q[4])
{
    double len = sqrt(ax * ax + ay * ay + az * az);
    if (len < 1e-12) { q[0] = q[1] = q[2] = 0.0f; q[3] = 1.0f; return; }
    const double h = 0.5 * deg * kPi / 180.0;
    const double s = sin(h) / len;
    q[0] = (float)(ax * s);
    q[1] = (float)(ay * s);
    q[2] = (float)(az * s);
    q[3] = (float)cos(h);
}

static void quat_mul(const float a[4], const float b[4], float out[4])
{
    // out = a * b   (apply b first, then a)
    const double ax = a[0], ay = a[1], az = a[2], aw = a[3];
    const double bx = b[0], by = b[1], bz = b[2], bw = b[3];
    out[0] = (float)(aw * bx + ax * bw + ay * bz - az * by);
    out[1] = (float)(aw * by - ax * bz + ay * bw + az * bx);
    out[2] = (float)(aw * bz + ax * by - ay * bx + az * bw);
    out[3] = (float)(aw * bw - ax * bx - ay * by - az * bz);
}

static double max_basis_err(const double A[3], const double B[3], const double C[3],
                            const double a[3], const double b[3], const double c[3])
{
    double m = 0.0;
    for (int i = 0; i < 3; ++i)
    {
        double d;
        d = fabs(A[i] - a[i]); if (d > m) m = d;
        d = fabs(B[i] - b[i]); if (d > m) m = d;
        d = fabs(C[i] - c[i]); if (d > m) m = d;
    }
    return m;
}

static int run_case(const char* name, const float q[4],
                    double expYaw, double expPitch, double expRoll,
                    int checkRoll, double* worst)
{
    PvrUeRotator r;
    double F[3], R[3], U[3];
    const int haveBasis = pvr_head_basis_ue(q, F, R, U);

    printf("  %-26s q=(%+.6f %+.6f %+.6f %+.6f)\n", name,
           (double)q[0], (double)q[1], (double)q[2], (double)q[3]);

    if (!haveBasis)
    {
        printf("      basis              : FAILED (NaN or zero-length quaternion)\n");
        return 0;
    }

    printf("      fwd_ue=(%+.4f %+.4f %+.4f)  right_ue=(%+.4f %+.4f %+.4f)  up_ue=(%+.4f %+.4f %+.4f)\n",
           F[0], F[1], F[2], R[0], R[1], R[2], U[0], U[1], U[2]);

    if (!pvr_quat_to_ue_rotator(q, &r))
    {
        printf("      rotator            : FAILED\n");
        return 0;
    }

    // close the loop: rebuild the basis from the extracted rotator with UE's own
    // rotator->matrix formulas and compare against the quaternion's basis
    double F2[3], R2[3], U2[3];
    pvr_ue_rotator_to_basis(&r, F2, R2, U2);
    const double err = max_basis_err(F, R, U, F2, R2, U2);
    if (err > *worst) *worst = err;

    printf("      UE rotator         : yaw=%+9.4f  pitch=%+9.4f  roll=%+9.4f   (deg)\n",
           r.yaw, r.pitch, r.roll);
    printf("      expected           : yaw=%+9.4f  pitch=%+9.4f  roll=%+9.4f\n",
           expYaw, expPitch, expRoll);
    printf("      basis round-trip   : max|dF,dR,dU| = %.3e %s\n",
           err, (err < 1e-9) ? "OK" : "** MISMATCH **");

    const double tol = 1e-3;
    int ok = (fabs(r.yaw - expYaw) < tol) && (fabs(r.pitch - expPitch) < tol);
    if (checkRoll)
        ok = ok && (fabs(fabs(r.roll) - fabs(expRoll)) < tol);
    ok = ok && (err < 1e-9);

    printf("      verdict            : %s\n\n", ok ? "PASS" : "** FAIL **");
    return ok;
}

int main(int argc, char** argv)
{
    if (argc == 6 && strcmp(argv[1], "--quat") == 0)
    {
        float q[4];
        for (int i = 0; i < 4; ++i)
            q[i] = (float)atof(argv[2 + i]);
        PvrUeRotator r;
        if (!pvr_quat_to_ue_rotator(q, &r))
        {
            printf("conversion failed (NaN / zero quaternion)\n");
            return 1;
        }
        printf("q=(%+.6f %+.6f %+.6f %+.6f) -> yaw=%+.4f pitch=%+.4f roll=%+.4f\n",
               (double)q[0], (double)q[1], (double)q[2], (double)q[3],
               r.yaw, r.pitch, r.roll);
        return 0;
    }

    printf("== ht_math: OpenXR quaternion -> UE FRotator ==\n");
    printf("   OpenXR +X right +Y up -Z forward ; UE +X forward +Y right +Z up\n");
    printf("   v_ue = (-v.z, v.x, v.y)   pitch=asin(F.z) yaw=atan2(F.y,F.x) roll=atan2(-R.z,U.z)\n\n");

    float q[4], qa[4], qb[4];
    double worst = 0.0;
    int pass = 0, total = 0;

    // 1. identity
    q[0] = q[1] = q[2] = 0.0f; q[3] = 1.0f;
    total++; pass += run_case("identity", q, 0.0, 0.0, 0.0, 1, &worst);

    // 2. +30 deg yaw about OpenXR +Y  (head turns LEFT in XR, so UE yaw must be -30)
    quat_from_axis_angle(0, 1, 0, 30.0, q);
    total++; pass += run_case("yaw +30 (XR +Y)", q, -30.0, 0.0, 0.0, 1, &worst);

    // 3. -30 deg yaw about OpenXR +Y (turns right; UE yaw must be +30)
    quat_from_axis_angle(0, 1, 0, -30.0, q);
    total++; pass += run_case("yaw -30 (XR +Y)", q, +30.0, 0.0, 0.0, 1, &worst);

    // 4. +20 deg pitch about OpenXR +X (look up; UE pitch keeps the sign)
    quat_from_axis_angle(1, 0, 0, 20.0, q);
    total++; pass += run_case("pitch +20 (XR +X)", q, 0.0, 20.0, 0.0, 1, &worst);

    // 5. yaw +30 then pitch +20 : q = qYaw * qPitch  -> (-30, +20, 0) exactly
    quat_from_axis_angle(0, 1, 0, 30.0, qa);
    quat_from_axis_angle(1, 0, 0, 20.0, qb);
    quat_mul(qa, qb, q);
    total++; pass += run_case("yaw+30 with pitch+20", q, -30.0, 20.0, 0.0, 1, &worst);

    // 6. 180 deg roll about the forward axis (0,0,-1)
    quat_from_axis_angle(0, 0, -1, 180.0, q);
    total++; pass += run_case("roll 180 (fwd axis)", q, 0.0, 0.0, 180.0, 1, &worst);

    // 7. a real-ish head pose: yaw +25, pitch -10, roll +8, composed as UE would
    quat_from_axis_angle(0, 1, 0, 25.0, qa);
    quat_from_axis_angle(1, 0, 0, -10.0, qb);
    quat_mul(qa, qb, q);
    quat_from_axis_angle(0, 0, -1, 8.0, qb);      // roll about the (XR) forward axis
    quat_mul(q, qb, qa);
    total++; pass += run_case("yaw+25 pitch-10 roll+8", qa, -25.0, -10.0, 8.0, 1, &worst);

    // 8. gimbal: pitch +90 exactly.  Roll is unobservable there; we only require that
    //    the conversion does not explode and that pitch is right (the consumer clamps
    //    to +-89 before use).
    quat_from_axis_angle(1, 0, 0, 90.0, q);
    {
        PvrUeRotator r;
        int ok = pvr_quat_to_ue_rotator(q, &r);
        PvrUeRotator c = r;
        pvr_rotator_clamp_pitch(&c, 89.0);
        printf("  %-26s q=(%+.6f %+.6f %+.6f %+.6f)\n", "pitch +90 (gimbal)", 
               (double)q[0], (double)q[1], (double)q[2], (double)q[3]);
        printf("      UE rotator         : yaw=%+9.4f  pitch=%+9.4f  roll=%+9.4f\n", r.yaw, r.pitch, r.roll);
        printf("      after +-89 clamp   : yaw=%+9.4f  pitch=%+9.4f  roll=%+9.4f\n", c.yaw, c.pitch, c.roll);
        const int good = ok && fabs(r.pitch - 90.0) < 1e-3 && fabs(c.pitch - 89.0) < 1e-9;
        printf("      verdict            : %s\n\n", good ? "PASS (no NaN, pitch clamped)" : "** FAIL **");
        total++; pass += good;
    }

    // 9. hostile input must be rejected, not applied
    {
        float bad[4] = { 0, 0, 0, 0 };
        PvrUeRotator r;
        const int zeroRejected = (pvr_quat_to_ue_rotator(bad, &r) == 0);
        volatile double vzero = 0.0;                       // runtime NaN, no folding
        float nanq[4] = { (float)(vzero / vzero), 0.0f, 0.0f, 1.0f };
        const int nanRejected = (pvr_quat_to_ue_rotator(nanq, &r) == 0);
        const int ok = zeroRejected && nanRejected;
        printf("  %-26s zero-quat rejected=%d  NaN-quat rejected=%d  -> %s\n\n",
               "degenerate input", zeroRejected, nanRejected, ok ? "PASS" : "** FAIL **");
        total++; pass += ok;
    }

    printf("worst basis round-trip error over all cases: %.3e\n", worst);
    printf("RESULT: %d/%d cases pass\n", pass, total);
    return (pass == total) ? 0 : 1;
}
