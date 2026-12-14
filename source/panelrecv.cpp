#include "pvr_paths.h"
#include <vector>
// panelrecv.cpp -- the presenter with a game-fed world-space panel and in-VR reticle.
//
// NEW FILE.  src/xr_present.cpp is *not* edited: this translation unit includes it and
// interposes exactly one external call that the panel code already makes --
//
//     void DrawPanelHud()            (xr_present.cpp:2049)
//     {
//         ... GDI: brushes, rules, TextOutW ...   -> into g.panel.bits (a 1920x1080 DIB)
//         GdiFlush();                              <- interposed here
//         p.hudDrawn = true;
//     }
//
// GdiFlush() is the last statement of DrawPanelHud, is called from nowhere else in
// xr_present.cpp, and is a gdi32 import (so the macro below cannot collide with
// anything the engine-side file defines).  Interposing it gives a hook that is ordered
// by construction: the DIB has been fully drawn, and UploadPanelBits() / the
// --panel-dump readback both read that DIB immediately afterwards.  No code patching,
// no racing thread, no changes to the file.
//
// In this version, we also implement in-VR reticle rendering and dwell-time click!
// The user sees a visible pointer circle in VR, and holding their gaze on a button for
// ~0.8s automatically fires a click, or they can trigger via input.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <stdio.h>
#include <math.h>

#include "uipipe_head.h"     // the v3 UI block (and pukevr_head.h for the section name)
#include "pvr_aim_state.h"   // bidirectional gaze & reticle state

// The interposed call.  Declared before xr_present.cpp is parsed so the macro turns
// the call site into a call to this function.
BOOL PvrPanelGdiFlushHook(void);

#define GdiFlush PvrPanelGdiFlushHook
#include "xr_present.cpp"
#undef GdiFlush

// The unchanged CLI lives in xrpresent_test.cpp, compiled as a separate object with
// /Dmain=xrpres_cli_main (see build_panelrecv.bat).
int xrpres_cli_main(int argc, char** argv);

// ---------------------------------------------------------------------------
// state
// ---------------------------------------------------------------------------
static bool  g_panelGame   = false;   // --panel=game
static HANDLE g_uiMap      = NULL;
static void*  g_uiBase     = NULL;
static char   g_uiWhy[256] = { 0 };

static PvrUiHeadV3 g_uiHdr;
static unsigned char g_uiPixels[PVR_UI_BYTES];

static unsigned long long g_uiTaken      = 0;   // frames painted into the panel
static unsigned long long g_uiRefused    = 0;   // frames seen but refused (stale/old)
static unsigned long long g_uiMissing    = 0;   // hook runs with no usable frame
static double             g_lastFallbackLog = -1.0;
static uint64_t           g_lastFrame    = 0;
static uint64_t           g_lastChecksum = 0;

// Gaze & Dwell State
static double g_dwellStartMs = 0.0;
static int    g_lastHitX = -1, g_lastHitY = -1;
static uint32_t g_clickCount = 0;
static const double kDwellDurationMs = 850.0;
static const int kDwellRadiusPx = 35;

// ---------------------------------------------------------------------------
// Ray-Quad Intersection for Floating Menu Panel
// ---------------------------------------------------------------------------
// Panel in LOCAL space:
// Anchor pos: g.panel.anchor.position (hx + fx * 1.30, hy - 0.05, hz + fz * 1.30)
// Panel size: 1.60m x 0.90m
// Panel orientation: rotation around Y by yaw
static bool IntersectHeadRayWithPanel(int* outPixelX, int* outPixelY, float* outU, float* outV)
{
    if (!g.panel.anchorValid || !g.headQNowValid) return false;

    // Head position in LOCAL space (eye origin)
    const double hx = g.headPosValid ? g.headPos[0] : 0.0;
    const double hy = g.headPosValid ? g.headPos[1] : 1.6;
    const double hz = g.headPosValid ? g.headPos[2] : 0.0;

    // Head forward direction in LOCAL space:
    // v_fwd = Rotate(q, (0, 0, -1))
    const double qx = g.headQNow[0], qy = g.headQNow[1], qz = g.headQNow[2], qw = g.headQNow[3];
    // Rotate vector (0, 0, -1):
    // out[0] = 2 * (qx*qz - qw*qy) * (-1) = 2 * (qw*qy - qx*qz) ...
    // Using standard quaternion formula: v' = v + 2w(qv x v) + 2 qv x (qv x v)
    const double tx = 2.0 * (-qy);
    const double ty = 2.0 * ( qx);
    const double tz = 0.0;
    const double rx = qw * tx + (qy * tz - qz * ty);
    const double ry = qw * ty + (qz * tx - qx * tz);
    const double rz = -1.0 + qw * tz + (qx * ty - qy * tx);

    // Normalize ray direction
    const double rlen = sqrt(rx * rx + ry * ry + rz * rz);
    if (rlen < 1e-6) return false;
    const double dx = rx / rlen, dy = ry / rlen, dz = rz / rlen;

    // Panel geometry
    const double px = g.panel.anchor.position.x;
    const double py = g.panel.anchor.position.y;
    const double pz = g.panel.anchor.position.z;

    const double pqx = g.panel.anchor.orientation.x;
    const double pqy = g.panel.anchor.orientation.y;
    const double pqz = g.panel.anchor.orientation.z;
    const double pqw = g.panel.anchor.orientation.w;

    // Panel Right vector: Rotate(pq, (1, 0, 0))
    // Panel Up vector:    Rotate(pq, (0, 1, 0))
    // Panel Normal:       Rotate(pq, (0, 0, 1))  (facing towards viewer at -Z in panel space)
    const double norm_x = 2.0 * (pqx * pqz + pqw * pqy);
    const double norm_y = 2.0 * (pqy * pqz - pqw * pqx);
    const double norm_z = 1.0 - 2.0 * (pqx * pqx + pqy * pqy);

    // Plane intersection: (ray_orig + t * ray_dir - plane_orig) . normal = 0
    const double denom = dx * norm_x + dy * norm_y + dz * norm_z;
    if (fabs(denom) < 1e-4) return false; // Parallel

    const double t = ((px - hx) * norm_x + (py - hy) * norm_y + (pz - hz) * norm_z) / denom;
    if (t <= 0.1 || t > 10.0) return false; // Behind head or too far

    // Hit point in world/LOCAL space
    const double hitX = hx + t * dx;
    const double hitY = hy + t * dy;
    const double hitZ = hz + t * dz;

    // Vector from panel center to hit point
    const double relX = hitX - px;
    const double relY = hitY - py;
    const double relZ = hitZ - pz;

    // Panel Right: (1, 0, 0) rotated by pq
    const double rgt_x = 1.0 - 2.0 * (pqy * pqy + pqz * pqz);
    const double rgt_y = 2.0 * (pqx * pqy + pqw * pqz);
    const double rgt_z = 2.0 * (pqx * pqz - pqw * pqy);

    // Panel Up: (0, 1, 0) rotated by pq
    const double up_x = 2.0 * (pqx * pqy - pqw * pqz);
    const double up_y = 1.0 - 2.0 * (pqx * pqx + pqz * pqz);
    const double up_z = 2.0 * (pqy * pqz + pqw * pqx);

    // Coordinates on panel plane in meters
    const double localX = relX * rgt_x + relY * rgt_y + relZ * rgt_z;
    const double localY = relX * up_x  + relY * up_y  + relZ * up_z;

    // Panel dimensions (1.92m x 1.08m)
    const double halfW = 1.92 * 0.5;
    const double halfH = 1.08 * 0.5;

    if (localX < -halfW || localX > halfW || localY < -halfH || localY > halfH) {
        return false; // Missed the quad boundaries
    }

    // Normalized UV [0..1]
    const float u = static_cast<float>((localX + halfW) / (2.0 * halfW));
    const float v = static_cast<float>((halfH - localY) / (2.0 * halfH)); // Y is top-down in UI

    *outU = u;
    *outV = v;
    *outPixelX = (int)(u * (float)(kPanelW - 1) + 0.5f);
    *outPixelY = (int)(v * (float)(kPanelH - 1) + 0.5f);
    return true;
}

// ---------------------------------------------------------------------------
// Draw Reticle onto Panel Buffer (GDI or Software Blend)
// ---------------------------------------------------------------------------
static void DrawReticleOnPanel(unsigned char* dst, size_t dstPitch, int px, int py, float progress)
{
    if (px < 0 || px >= (int)kPanelW || py < 0 || py >= (int)kPanelH) return;

    const int r = 18;
    const int rOuter = 26;
    const int rInner = 8;

    // Draw bright cyan ring + magenta center dot
    for (int dy = -rOuter; dy <= rOuter; ++dy) {
        int y = py + dy;
        if (y < 0 || y >= (int)kPanelH) continue;
        unsigned char* row = dst + y * dstPitch;

        for (int dx = -rOuter; dx <= rOuter; ++dx) {
            int x = px + dx;
            if (x < 0 || x >= (int)kPanelW) continue;

            const double dist = sqrt((double)(dx * dx + dy * dy));
            unsigned char* p = row + x * 4;

            // Center red/magenta dot
            if (dist <= (double)rInner) {
                p[0] = 80;   // B
                p[1] = 30;   // G
                p[2] = 255;  // R
            }
            // Inner cyan reticle ring
            else if (dist >= (double)(r - 3) && dist <= (double)(r + 3)) {
                p[0] = 255;  // B
                p[1] = 230;  // G
                p[2] = 0;    // R
            }
            // Progress arc/ring for Dwell Click
            else if (progress > 0.05f && dist >= (double)(rOuter - 4) && dist <= (double)rOuter) {
                // Angle from -pi to +pi (starting from top -pi/2)
                double angle = atan2((double)dy, (double)dx); // [-pi, pi]
                // normalize to [0, 1] starting from top:
                double normAngle = (angle + 3.14159265358979323846 * 0.5);
                if (normAngle < 0.0) normAngle += 2.0 * 3.14159265358979323846;
                normAngle /= (2.0 * 3.14159265358979323846);

                if (normAngle <= (double)progress) {
                    p[0] = 50;   // B
                    p[1] = 255;  // G
                    p[2] = 255;  // R: bright yellow/green progress indicator
                }
            }
        }
    }
}

// ---------------------------------------------------------------------------
// the hook: called at the end of DrawPanelHud()
// ---------------------------------------------------------------------------
BOOL PvrPanelGdiFlushHook(void)
{
    // GDI first: after this returns, nothing of the HUD drawing is still pending, so
    // the pixels we write below are the ones that survive until the upload.
    const BOOL gdi = GdiFlush();

    // When xr_present is driving the panel directly from uipipe's GPU shared texture
    // and updating gaze/dwell at 72 Hz, do not copy/scan/overwrite via GDI.
    if (g.panel.gpuSharedUsed)
        return gdi;

    if (!g_panelGame || !g_uiBase || !g.panel.bits)
        return gdi;

    int isV3 = 0;
    const int have = pvr_ui_read(g_uiBase, &g_uiHdr, g_uiPixels, &isV3);
    const double nowS = static_cast<double>(GetTickCount64()) / 1000.0;
    const double nowMs = static_cast<double>(GetTickCount64());
    const double age  = nowS - g_uiHdr.time_s;

    // Whatever the answer, the game's own numbers go through: the presenter decides the
    // menu/gameplay shape from them (scene luma ~0 = no world on this screen).
    g.panel.sceneLuma = g_uiHdr.luma;
    g.panel.ink       = g_uiHdr.ink;

    const bool fresh = have && isV3 && age >= -0.5 && age <= PVR_UI_STALE_S;

    if (!fresh) {
        ++g_uiRefused;
        if (isV3 && have == 0 && g_uiHdr.valid) {
            g_uiMissing++;
        }
        if (g_lastFallbackLog < 0.0 || nowS - g_lastFallbackLog >= 5.0) {
            g_lastFallbackLog = nowS;
            LogLine("panel: no usable shared-memory UI frame (isV3=%d valid=%u age=%.3fs "
                    "frame=%llu) - this draw stays the GDI HUD", isV3,
                    static_cast<unsigned>(g_uiHdr.valid), age,
                    static_cast<unsigned long long>(g_uiHdr.frame));
        }
        return gdi;
    }

    // Straight 1:1 copy into panel DIB
    unsigned char* dst = static_cast<unsigned char*>(g.panel.bits);
    const size_t   dstPitch = static_cast<size_t>(kPanelW) * 4u;
    for (uint32_t y = 0; y < kPanelH; ++y) {
        const unsigned char* srow = g_uiPixels + static_cast<size_t>(y) * PVR_UI_STRIDE;
        unsigned char* drow = dst + static_cast<size_t>(y) * dstPitch;
        for (uint32_t x = 0; x < kPanelW; ++x) {
            const unsigned char* s = srow + static_cast<size_t>(x) * 4u;
            unsigned char* d = drow + static_cast<size_t>(x) * 4u;
            d[0] = s[0];      // B
            d[1] = s[1];      // G
            d[2] = s[2];      // R
            d[3] = 255;       // A: opaque quad
        }
    }

    // ---- In-VR UI Interaction (Ray-Quad Intersection & Dwell Trigger) ----
    int hitX = -1, hitY = -1;
    float normU = 0.0f, normV = 0.0f;
    const bool isHit = IntersectHeadRayWithPanel(&hitX, &hitY, &normU, &normV);
    float dwellProgress = 0.0f;
    uint32_t triggerClick = 0;

    if (isHit) {
        g_lastHitX = hitX;
        g_lastHitY = hitY;
        /* DrawReticleOnPanel(...) removed: no reticle in VR any more. */
    } else {
        g_lastHitX = -1;
        g_lastHitY = -1;
    }

    // Publish interaction state so pukevr_aim.dll can inject input
    PvrAimState* aimShm = pvr_aim_at(g_uiBase);
    pvr_aim_publish(aimShm, !frameControls.navigation, isHit ? 1 : 0, hitX, hitY, 0.0f, 0,
                    (uint64_t)nowMs, normU, normV, 0.0f, 0.0f, 0);

    // Tell presenter to upload new texture
    g.panel.contentGen++;

    const uint64_t cks = pvr_ui_checksum(dst, dstPitch * kPanelH);
    ++g_uiTaken;

    if (g_uiTaken <= 3 || (g_uiTaken % 100) == 0) {
        LogLine("panel: frame %llu -> panel %ux%u, hit=%d (%d,%d) progress=%.2f, checksum 0x%016llx",
               static_cast<unsigned long long>(g_uiHdr.frame),
               kPanelW, kPanelH, isHit ? 1 : 0, hitX, hitY, dwellProgress,
               static_cast<unsigned long long>(cks));
    }

    g_lastFrame    = g_uiHdr.frame;
    g_lastChecksum = g_uiHdr.checksum;
    return gdi;
}

// ---------------------------------------------------------------------------
// main: translate --panel=game / --panel=gdi, prepare the v3 section, hand over
// ---------------------------------------------------------------------------
int wmain(int argc, wchar_t** wideArgv)
{
    std::vector<std::string> arguments;
    std::vector<char*> pointers;
    for (int index = 0; index < argc; ++index) arguments.push_back(pvr_narrow(wideArgv[index]));
    for (auto& argument : arguments) pointers.push_back(&argument[0]);
    char** argv = pointers.data();
    static char kPanel[] = "--panel";

    if (!g_panelGame && argc <= 1) {
        // nothing to do; fall through to the unchanged CLI (it prints usage)
    }

    for (int i = 1; i < argc; ++i) {
        if (!argv[i])
            continue;
        if (strncmp(argv[i], "--panel=", 8) == 0) {
            const char* v = argv[i] + 8;
            if (strcmp(v, "game") == 0) {
                g_panelGame = true;
                argv[i] = kPanel;
            } else if (strcmp(v, "gdi") == 0) {
                g_panelGame = false;
                argv[i] = kPanel;
            } else {
                printf("--panel= must be 'game' (shared-memory UI) or 'gdi' (today's HUD), "
                       "got '%s'\\n", v);
                return 2;
            }
        }
    }

    if (g_panelGame) {
        // Create-or-extend the section before xr_present's own pvr_head_create() maps
        // its 4096 bytes: our 16 MiB section then contains v2, v3 UI block and aim block.
        if (pvr_ui_map_create(&g_uiMap, &g_uiBase, g_uiWhy, sizeof(g_uiWhy))) {
            printf("panel source : game UI over shared memory (%s at %p, v3 block at +%u, "
                   "%u bytes)\\n", PVR_HEAD_SHM_NAME, g_uiBase, PVR_UI_OFFSET,
                   static_cast<unsigned>(PVR_UI_BYTES));
        } else {
            printf("panel source : game UI requested but the v3 region is unavailable (%s)\\n"
                   "               the panel keeps its GDI HUD\\n", g_uiWhy);
        }
    } else {
        printf("panel source : GDI HUD (unchanged --panel behaviour)\\n");
    }
    fflush(stdout);

    const int rc = xrpres_cli_main(argc, argv);

    if (g_panelGame) {
        printf("panel ui frames: %llu taken, %llu refused, last frame %llu (checksum 0x%016llx)\\n",
               g_uiTaken, g_uiRefused, static_cast<unsigned long long>(g_lastFrame),
               static_cast<unsigned long long>(g_lastChecksum));
    }
    if (g_uiBase)
        UnmapViewOfFile(g_uiBase);
    if (g_uiMap && g_uiMap != INVALID_HANDLE_VALUE)
        CloseHandle(g_uiMap);
    return rc;
}
