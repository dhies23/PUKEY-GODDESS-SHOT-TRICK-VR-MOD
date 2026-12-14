// ht_feed.cpp -- synthetic head-pose writer for the PvrHeadFrame contract.
//
// Stands in for the OpenXR producer so head tracking can be exercised with no
// headset and no OpenXR runtime at all: it creates "Local\\pukevr_head" itself and
// writes poses with the same seqlock the real producer uses.
//
//   ht_feed.exe --hold 25 --seconds 10
//   ht_feed.exe --sweep 0:40:3 --seconds 8            yaw 0 -> +40 deg over 3 s, then hold
//   ht_feed.exe --seq "0@2,10@2.5,25@2,40@2.5"        step list: yaw@holdSeconds
//               [--pitch <deg>] [--roll <deg>] [--pos x,y,z] [--rate <hz>]
//               [--seconds <s>] [--loop]
//
// yaw/pitch/roll are OpenXR angles: yaw about +Y, pitch about +X, roll about the
// forward axis (-Z), composed q = qYaw*qPitch*qRoll.  The UE rotator the consumer
// should come back with is printed next to every sample, so the game log can be
// checked against it line by line.
//
// Exiting normally publishes valid=0 first (the "producer disappeared" path);
// killing the process does not, which leaves a stale pose the consumer must age out.

#include "pukevr_head.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const double kPi = 3.14159265358979323846;

struct Step { double yaw; double hold; };

static void quat_axis(double ax, double ay, double az, double deg, float q[4])
{
    const double h = 0.5 * deg * kPi / 180.0;
    const double s = sin(h);
    q[0] = (float)(ax * s);
    q[1] = (float)(ay * s);
    q[2] = (float)(az * s);
    q[3] = (float)cos(h);
}

static void quat_mul(const float a[4], const float b[4], float out[4])
{
    const double ax = a[0], ay = a[1], az = a[2], aw = a[3];
    const double bx = b[0], by = b[1], bz = b[2], bw = b[3];
    out[0] = (float)(aw * bx + ax * bw + ay * bz - az * by);
    out[1] = (float)(aw * by - ax * bz + ay * bw + az * bx);
    out[2] = (float)(aw * bz + ax * by - ay * bx + az * bw);
    out[3] = (float)(aw * bw - ax * bx - ay * by - az * bz);
}

// yaw about +Y, then pitch about +X, then roll about the forward axis (-Z)
static void compose(float q[4], double yawDeg, double pitchDeg, double rollDeg)
{
    float qy[4], qp[4], qr[4], t[4];
    quat_axis(0, 1, 0, yawDeg, qy);
    quat_axis(1, 0, 0, pitchDeg, qp);
    quat_axis(0, 0, -1, rollDeg, qr);
    quat_mul(qy, qp, t);
    quat_mul(t, qr, q);
}

static double now_s(void)
{
    return (double)GetTickCount64() / 1000.0;
}

static int parse_triple(const char* s, double v[3])
{
    return sscanf(s, "%lf,%lf,%lf", &v[0], &v[1], &v[2]) == 3;
}

static int parse_quad(const char* s, float v[4])
{
    double a, b, c, d;
    if (sscanf(s, "%lf,%lf,%lf,%lf", &a, &b, &c, &d) != 4)
        return 0;
    v[0] = (float)a; v[1] = (float)b; v[2] = (float)c; v[3] = (float)d;
    return 1;
}

int main(int argc, char** argv)
{
    double  holdYaw   = 0.0;
    int     haveHold  = 0;
    double  sw0 = 0.0, sw1 = 0.0, swDur = 0.0;
    int     haveSweep = 0;
    Step    steps[32];
    int     nSteps = 0;
    int     loopSteps = 0;
    double  pitchDeg = 0.0, rollDeg = 0.0;
    double  pos[3] = { 0.0, 0.0, 0.0 };
    double  rate = 90.0;
    double  seconds = 0.0;          // 0 = run until Ctrl-C

    // ---- v2 of the contract: an optional synthetic frustum -------------------
    //   --fov "L,R,U,D"   same frustum for both eyes (radians, XrFovf order)
    //   --fovL / --fovR   per eye, overrides --fov for that eye
    //   --ipd <metres>    eye offsets +-ipd/2 along X (default 0.064)
    //   --eyeL/--eyeR     explicit headToEye, metres, OpenXR axes
    //   --fovtog <s>      every s seconds nudge the right edge by 0.02 rad, so the
    //                     consumer's "the frustum changed" path is exercised too
    float   fovPub[2][4] = { { 0.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 0.0f } };
    int     haveFovPub[2] = { 0, 0 };
    float   eyePub[2][3] = { { -0.032f, 0.0f, 0.0f }, { 0.032f, 0.0f, 0.0f } };
    double  fovTogS = 0.0;
    int     fovToggle = 0;

    for (int i = 1; i < argc; ++i)
    {
        const char* a = argv[i];
        if (!strcmp(a, "--hold") && i + 1 < argc)          { holdYaw = atof(argv[++i]); haveHold = 1; }
        else if (!strcmp(a, "--fov") && i + 1 < argc) {
            float v[4];
            if (!parse_quad(argv[++i], v)) { printf("bad --fov\n"); return 2; }
            for (int e = 0; e < 2; ++e) { for (int k = 0; k < 4; ++k) fovPub[e][k] = v[k]; haveFovPub[e] = 1; }
        }
        else if (!strcmp(a, "--fovL") && i + 1 < argc) {
            if (!parse_quad(argv[++i], fovPub[0])) { printf("bad --fovL\n"); return 2; }
            haveFovPub[0] = 1;
        }
        else if (!strcmp(a, "--fovR") && i + 1 < argc) {
            if (!parse_quad(argv[++i], fovPub[1])) { printf("bad --fovR\n"); return 2; }
            haveFovPub[1] = 1;
        }
        else if (!strcmp(a, "--ipd") && i + 1 < argc) {
            const double ipd = atof(argv[++i]);
            eyePub[0][0] = (float)(-0.5 * ipd);
            eyePub[1][0] = (float)( 0.5 * ipd);
        }
        else if (!strcmp(a, "--eyeL") && i + 1 < argc) {
            double v[3];
            if (!parse_triple(argv[++i], v)) { printf("bad --eyeL\n"); return 2; }
            for (int k = 0; k < 3; ++k) eyePub[0][k] = (float)v[k];
        }
        else if (!strcmp(a, "--eyeR") && i + 1 < argc) {
            double v[3];
            if (!parse_triple(argv[++i], v)) { printf("bad --eyeR\n"); return 2; }
            for (int k = 0; k < 3; ++k) eyePub[1][k] = (float)v[k];
        }
        else if (!strcmp(a, "--fovtog") && i + 1 < argc)   { fovTogS = atof(argv[++i]); }
        else if (!strcmp(a, "--sweep") && i + 1 < argc)    { haveSweep = sscanf(argv[++i], "%lf:%lf:%lf", &sw0, &sw1, &swDur) == 3; }
        else if (!strcmp(a, "--seq") && i + 1 < argc) {
            const char* p = argv[++i];
            while (*p && nSteps < 32) {
                char* end = NULL;
                double y = strtod(p, &end);
                if (end == p) break;
                p = end;
                while (*p == ' ') p++;
                double h = 1.0;
                if (*p == '@') { p++; h = strtod(p, &end); if (end != p) p = end; }
                steps[nSteps].yaw = y;
                steps[nSteps].hold = (h > 0.0) ? h : 1.0;
                nSteps++;
                while (*p == ',' || *p == ' ') p++;
            }
        }
        else if (!strcmp(a, "--pitch") && i + 1 < argc)    pitchDeg = atof(argv[++i]);
        else if (!strcmp(a, "--roll") && i + 1 < argc)     rollDeg = atof(argv[++i]);
        else if (!strcmp(a, "--pos") && i + 1 < argc)      { if (!parse_triple(argv[++i], pos)) { printf("bad --pos\n"); return 2; } }
        else if (!strcmp(a, "--rate") && i + 1 < argc)     rate = atof(argv[++i]);
        else if (!strcmp(a, "--seconds") && i + 1 < argc)  seconds = atof(argv[++i]);
        else if (!strcmp(a, "--loop"))                     loopSteps = 1;
        else { printf("unknown argument: %s\n", a); return 2; }
    }

    if (rate < 1.0)  rate = 1.0;
    if (rate > 500.0) rate = 500.0;

    if (!haveHold && !haveSweep && nSteps == 0)
        haveHold = 1;    // default: hold 0 deg (identity)

    HANDLE hMap = NULL;
    PvrHeadFrame* view = NULL;
    if (!pvr_head_create(&hMap, &view))
    {
        printf("CreateFileMappingA(%s) failed: %lu\n", PVR_HEAD_SHM_NAME, GetLastError());
        return 1;
    }
    printf("mapping %s ready (view=%p, %u bytes)\n", PVR_HEAD_SHM_NAME, (void*)view, PVR_HEAD_SHM_SIZE);

    // ---- put a frustum in it, if one was asked for --------------------------
    float fovBase[2][4];
    for (int e = 0; e < 2; ++e)
        for (int k = 0; k < 4; ++k)
            fovBase[e][k] = fovPub[e][k];

    if (haveFovPub[0] || haveFovPub[1])
    {
        if (!haveFovPub[0]) for (int k = 0; k < 4; ++k) fovPub[0][k] = fovPub[1][k];
        if (!haveFovPub[1]) for (int k = 0; k < 4; ++k) fovPub[1][k] = fovPub[0][k];
        for (int e = 0; e < 2; ++e)
            for (int k = 0; k < 4; ++k)
                fovBase[e][k] = fovPub[e][k];

        pvr_head_publish_fov(view, now_s(), fovPub, eyePub, 1u);
        printf("frustum: L=(%.6f, %.6f, %.6f, %.6f) R=(%.6f, %.6f, %.6f, %.6f) rad  "
               "eye L=(%+.4f, %+.4f, %+.4f) R=(%+.4f, %+.4f, %+.4f) m\n",
               (double)fovPub[0][0], (double)fovPub[0][1], (double)fovPub[0][2], (double)fovPub[0][3],
               (double)fovPub[1][0], (double)fovPub[1][1], (double)fovPub[1][2], (double)fovPub[1][3],
               (double)eyePub[0][0], (double)eyePub[0][1], (double)eyePub[0][2],
               (double)eyePub[1][0], (double)eyePub[1][1], (double)eyePub[1][2]);
        fflush(stdout);
    }
    else
    {
        printf("frustum: not published (pose only, contract v1 behaviour)\n");
    }

    FILE* flog = fopen("B:\\vr demon\\log\\ht_feed.log", "a");
    if (flog)
        fprintf(flog, "\n=== ht_feed start (pid=%lu) ===\n", GetCurrentProcessId());

    const double t0 = now_s();
    const double dt = 1.0 / rate;
    double nextReport = 0.0;
    unsigned long long frames = 0;

    double totalStepTime = 0.0;
    for (int i = 0; i < nSteps; ++i) totalStepTime += steps[i].hold;

    for (;;)
    {
        const double t = now_s() - t0;
        if (seconds > 0.0 && t >= seconds)
            break;

        // ---- pick the pose for this instant ------------------------------------
        double yaw = holdYaw;
        if (haveSweep)
        {
            if (swDur > 1e-9 && t < swDur)
                yaw = sw0 + (sw1 - sw0) * (t / swDur);
            else
                yaw = sw1;
        }
        else if (nSteps > 0)
        {
            double tt = t;
            if (loopSteps && totalStepTime > 1e-9)
                tt = fmod(t, totalStepTime);
            double acc = 0.0;
            yaw = steps[nSteps - 1].yaw;
            for (int i = 0; i < nSteps; ++i)
            {
                if (tt < acc + steps[i].hold) { yaw = steps[i].yaw; break; }
                acc += steps[i].hold;
            }
        }

        float q[4];
        compose(q, yaw, pitchDeg, rollDeg);
        const float p[3] = { (float)pos[0], (float)pos[1], (float)pos[2] };

        pvr_head_publish(view, 1u, now_s(), q, p);
        frames++;

        // optional: move the frustum so the consumer's change-detection path runs
        if (fovTogS > 0.0)
        {
            const int want = ((int)(t / fovTogS)) & 1;
            if (want != fovToggle)
            {
                fovToggle = want;
                for (int e = 0; e < 2; ++e)
                    fovPub[e][1] = fovBase[e][1] + (want ? 0.02f : 0.0f);
                pvr_head_publish_fov(view, now_s(), fovPub, eyePub, 1u);
                printf("fov toggle t=%7.3f -> R right edge = %.6f rad\n", t, (double)fovPub[1][1]);
                fflush(stdout);
            }
        }

        if (t >= nextReport)
        {
            PvrUeRotator r;
            char exp[96];
            if (pvr_quat_to_ue_rotator(q, &r))
                snprintf(exp, sizeof(exp), "yaw=%+8.3f pitch=%+7.3f roll=%+7.3f", r.yaw, r.pitch, r.roll);
            else
                snprintf(exp, sizeof(exp), "<no rotator>");

            char line[384];
            snprintf(line, sizeof(line),
                     "t=%7.3f seq=%llu  xr(yaw=%+8.3f pitch=%+7.3f roll=%+7.3f) -> expect UE %s | "
                     "contract v%u magic=0x%08X size=%u fov_valid=%u fovL=(%.6f %.6f %.6f %.6f)",
                     t, (unsigned long long)view->seq, yaw, pitchDeg, rollDeg, exp,
                     (unsigned)view->version, (unsigned)view->magic,
                     (unsigned)view->layout, (unsigned)view->fov_valid,
                     (double)view->fov[0][0], (double)view->fov[0][1],
                     (double)view->fov[0][2], (double)view->fov[0][3]);
            printf("%s\n", line);
            fflush(stdout);
            if (flog) { fprintf(flog, "%s\n", line); fflush(flog); }
            nextReport = t + 0.5;
        }

        const double targetNext = t0 + (double)frames * dt;
        double sleepS = targetNext - now_s();
        if (sleepS > 0.0)
        {
            const DWORD ms = (DWORD)(sleepS * 1000.0);
            if (ms > 0) Sleep(ms);
        }
    }

    // graceful disappearance: the section still exists (we created it) but says
    // "not valid", so the consumer must stop applying without seeing garbage.
    pvr_head_close(hMap, view);
    printf("mapping closed after %llu frames (valid=0 published)\n", frames);
    if (flog)
    {
        fprintf(flog, "=== ht_feed stop after %llu frames ===\n", frames);
        fclose(flog);
    }
    return 0;
}
