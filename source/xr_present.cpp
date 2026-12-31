#include "pvr_paths.h"
// xr_present.cpp -- OpenXR presenter: a WGC window capture shown in an HMD.
//
// Design notes
//   * The OpenXR loader DLL is loaded with LoadLibraryA and every entry point is
//     resolved through xrGetInstanceProcAddr.  No import library is linked, so
//     the binaries run on a machine with no OpenXR SDK installed at all.
//   * The D3D11 device is the one wgc:: already created.  Captured textures and
//     swapchain images therefore live on the same device and need no copy across
//     devices.  Before a session is created the device's adapter LUID is
//     compared with XrGraphicsRequirementsD3D11KHR::adapterLuid, so a wrong
//     adapter is a clear failure instead of a black headset.
//   * Eye images are filled by one full-screen-triangle draw with an HLSL shader
//     compiled at runtime (D3DCompile).  Mono vs Stereo_SBS is a single float4 UV
//     rectangle in a constant buffer, so both modes share exactly one shader and
//     one draw path.  The same draw path is exposed as RenderEyesOffscreen() so
//     it can be proved without a runtime.
//   * Mono submits one XrCompositionLayerQuad (a flat screen floating in space);
//     Stereo_SBS submits XrCompositionLayerProjection using the runtime's own
//     view poses / fovs.  MonoCylinder submits XrCompositionLayerCylinderKHR
//     (XR_KHR_composition_layer_cylinder) built from the very same swapchain
//     image rect, and degrades to the Mono quad layer when the runtime does not
//     list that extension.
//   * Frame order is strictly xrWaitFrame -> xrBeginFrame -> fill -> xrEndFrame.
//     xrEndFrame is called exactly once per iteration, including the "nothing to
//     show" case (layerCount = 0), which is what the OpenXR spec requires.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_D3D11
#define XR_USE_GRAPHICS_API_D3D12

#include "xr_present.h"
#include "pvr_controller.h"
#include "wgc_capture.h"
#include "eye_mirror.h"
#include "pukevr_head.h"   // head-tracking contract shared with the injected consumer
#include "spatial_ui.h"
#include "fam_touch.h"
#include "cinema_widgets.h"
#include "pvr_applied.h"   // "the pose the game rendered this frame with", read back here
#include "uipipe_head.h"   // GPU shared-texture pipe & mode coordination
#include "pvr_aim_state.h" // gaze reticle & dwell click state

#include <wincodec.h>
#include <wrl/client.h>
#include <vector>
#include <d3d11.h>
#include <d3d12.h>
#include <dxgi.h>
#include <d3dcompiler.h>

#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <cstdlib>

// Right-stick turn offset, published to the gamepad helper: movement must rotate
// by (head + turnYaw - controlYaw).  Without turnYaw the stick walked wrong as soon
// as the player turned with the right stick.
static bool introScreen=false;
static float s_turnYawPublished = 0.0f;
// Only the physical stick drives mouse deltas. Never feed headset motion back
// into the engine. Retain subpixel travel for slow adjustments near a target.
static void GameLook(HWND window, double yaw, double pitch)
{
    static double dx = 0, dy = 0;
    static bool active = false;
    if (!window || !IsWindow(window) || (!yaw && !pitch)) {
        dx = dy = 0;
        active = false;
        return;
    }
    if (!active && GetForegroundWindow() != window) {
        DWORD current = GetCurrentThreadId();
        DWORD front = GetWindowThreadProcessId(GetForegroundWindow(), nullptr);
        BOOL joined = front && front != current && AttachThreadInput(current, front, TRUE);
        SetForegroundWindow(window);
        if (joined) AttachThreadInput(current, front, FALSE);
    }
    active = true;
    CURSORINFO cursor = {sizeof(CURSORINFO)};
    if (GetForegroundWindow() != window || !GetCursorInfo(&cursor) || (cursor.flags & CURSOR_SHOWING)) {
        dx = dy = 0;
        return;
    }
    dx += yaw / 0.2625;
    dy -= pitch / 0.2625;
    INPUT input = {};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = MOUSEEVENTF_MOVE;
    input.mi.dx = (LONG)dx;
    input.mi.dy = (LONG)dy;
    dx -= input.mi.dx;
    dy -= input.mi.dy;
    if ((input.mi.dx || input.mi.dy) && GetForegroundWindow() == window)
        SendInput(1, &input, sizeof(input));
}
// latest predicted display time, for layers that need to locate the head themselves
static XrTime g_frameTime = 0;

// HUD quad placement.  Computed ONCE per frame in the loop, where the frame state and the
// head space are known, and merely copied by SubmitPanelLayer.  Doing the locate inside the
// submit path is what made the quad fly off and the compositor die.
static XrPosef g_hudPose      = {};
static bool    g_hudPoseValid = false;
static float   g_hudW         = 1.92f;
static float   g_hudH         = 1.08f;

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3dcompiler.lib")

// ===========================================================================
// Logging
// ===========================================================================

namespace {

FILE*           g_log     = nullptr;
const wchar_t*  g_logPath = pvr_path_w(L"log/xr_present.log");

void LogLine(const char* fmt, ...)
{
    if (!g_log) {
        g_log = _wfopen(g_logPath, L"a");
        if (!g_log) return;
    }
    SYSTEMTIME st;
    GetLocalTime(&st);
    fprintf(g_log, "[%02d:%02d:%02d.%03d] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);

    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);

    fputc('\n', g_log);
    fflush(g_log);
}

char g_lastError[768] = { 0 };

// ---------------------------------------------------------------------------
// Crash localiser.  A fault inside the presenter takes the whole session down and
// the launcher then stops the game, which reads as "the game will not start", so the
// last phase is recorded and written out if the process faults.
// ---------------------------------------------------------------------------
const char* g_phase = "init";
void SetPhase(const char* p) { g_phase = p; }

LONG WINAPI PresentCrashFilter(EXCEPTION_POINTERS* ep)
{
    const unsigned long code =
        (ep && ep->ExceptionRecord) ? ep->ExceptionRecord->ExceptionCode : 0;
    const void* addr =
        (ep && ep->ExceptionRecord) ? ep->ExceptionRecord->ExceptionAddress : nullptr;
    HMODULE mod = nullptr;
    if (addr) {
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           static_cast<LPCSTR>(addr), &mod);
    }
    LogLine("CRASH: phase=%s code=0x%08lX addr=%p module=%p", g_phase, code, addr, (void*)mod);
    FILE* f = _wfopen(pvr_path_w(L"log/present_crash.txt"), L"a");
    if (f) {
        fprintf(f, "phase=%s code=0x%08lX addr=%p module=%p\n", g_phase, code, addr, (void*)mod);
        fclose(f);
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

void SetErr(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_lastError, sizeof(g_lastError), fmt, ap);
    va_end(ap);
    g_lastError[sizeof(g_lastError) - 1] = 0;
    LogLine("ERROR: %s", g_lastError);
}

// ---------------------------------------------------------------------------
// Human-readable names for the results we can actually run into.
// ---------------------------------------------------------------------------

const char* ResultName(XrResult r)
{
    switch (r) {
    case XR_SUCCESS:                                  return "XR_SUCCESS";
    case XR_TIMEOUT_EXPIRED:                          return "XR_TIMEOUT_EXPIRED";
    case XR_SESSION_LOSS_PENDING:                     return "XR_SESSION_LOSS_PENDING";
    case XR_EVENT_UNAVAILABLE:                        return "XR_EVENT_UNAVAILABLE";
    case XR_FRAME_DISCARDED:                          return "XR_FRAME_DISCARDED";
    case XR_ERROR_VALIDATION_FAILURE:                 return "XR_ERROR_VALIDATION_FAILURE";
    case XR_ERROR_RUNTIME_FAILURE:                    return "XR_ERROR_RUNTIME_FAILURE";
    case XR_ERROR_OUT_OF_MEMORY:                      return "XR_ERROR_OUT_OF_MEMORY";
    case XR_ERROR_API_VERSION_UNSUPPORTED:            return "XR_ERROR_API_VERSION_UNSUPPORTED";
    case XR_ERROR_INITIALIZATION_FAILED:              return "XR_ERROR_INITIALIZATION_FAILED";
    case XR_ERROR_FUNCTION_UNSUPPORTED:               return "XR_ERROR_FUNCTION_UNSUPPORTED";
    case XR_ERROR_EXTENSION_NOT_PRESENT:              return "XR_ERROR_EXTENSION_NOT_PRESENT";
    case XR_ERROR_HANDLE_INVALID:                     return "XR_ERROR_HANDLE_INVALID";
    case XR_ERROR_INSTANCE_LOST:                      return "XR_ERROR_INSTANCE_LOST";
    case XR_ERROR_SESSION_RUNNING:                    return "XR_ERROR_SESSION_RUNNING";
    case XR_ERROR_SESSION_NOT_RUNNING:                return "XR_ERROR_SESSION_NOT_RUNNING";
    case XR_ERROR_SESSION_LOST:                       return "XR_ERROR_SESSION_LOST";
    case XR_ERROR_SESSION_NOT_READY:                  return "XR_ERROR_SESSION_NOT_READY";
    case XR_ERROR_SYSTEM_INVALID:                     return "XR_ERROR_SYSTEM_INVALID";
    case XR_ERROR_CALL_ORDER_INVALID:                 return "XR_ERROR_CALL_ORDER_INVALID";
    case XR_ERROR_SWAPCHAIN_FORMAT_UNSUPPORTED:       return "XR_ERROR_SWAPCHAIN_FORMAT_UNSUPPORTED";
    case XR_ERROR_SWAPCHAIN_RECT_INVALID:             return "XR_ERROR_SWAPCHAIN_RECT_INVALID";
    case XR_ERROR_REFERENCE_SPACE_UNSUPPORTED:        return "XR_ERROR_REFERENCE_SPACE_UNSUPPORTED";
    case XR_ERROR_FORM_FACTOR_UNSUPPORTED:            return "XR_ERROR_FORM_FACTOR_UNSUPPORTED";
    case XR_ERROR_FORM_FACTOR_UNAVAILABLE:            return "XR_ERROR_FORM_FACTOR_UNAVAILABLE";
    case XR_ERROR_GRAPHICS_DEVICE_INVALID:            return "XR_ERROR_GRAPHICS_DEVICE_INVALID";
    case XR_ERROR_VIEW_CONFIGURATION_TYPE_UNSUPPORTED:return "XR_ERROR_VIEW_CONFIGURATION_TYPE_UNSUPPORTED";
    case XR_ERROR_GRAPHICS_REQUIREMENTS_CALL_MISSING: return "XR_ERROR_GRAPHICS_REQUIREMENTS_CALL_MISSING";
    case XR_ERROR_RUNTIME_UNAVAILABLE:                return "XR_ERROR_RUNTIME_UNAVAILABLE";
    case XR_ERROR_EXTENSION_DEPENDENCY_NOT_ENABLED:   return "XR_ERROR_EXTENSION_DEPENDENCY_NOT_ENABLED";
    default:                                          return "unrecognised-result";
    }
}

const char* StateName(XrSessionState s)
{
    switch (s) {
    case XR_SESSION_STATE_UNKNOWN:       return "UNKNOWN";
    case XR_SESSION_STATE_IDLE:          return "IDLE";
    case XR_SESSION_STATE_READY:         return "READY";
    case XR_SESSION_STATE_SYNCHRONIZED:  return "SYNCHRONIZED";
    case XR_SESSION_STATE_VISIBLE:       return "VISIBLE";
    case XR_SESSION_STATE_FOCUSED:       return "FOCUSED";
    case XR_SESSION_STATE_STOPPING:      return "STOPPING";
    case XR_SESSION_STATE_LOSS_PENDING:  return "LOSS_PENDING";
    case XR_SESSION_STATE_EXITING:       return "EXITING";
    default:                             return "?";
    }
}

const char* FormatName(int64_t f)
{
    switch (static_cast<DXGI_FORMAT>(f)) {
    case DXGI_FORMAT_R8G8B8A8_UNORM:              return "R8G8B8A8_UNORM";
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:         return "R8G8B8A8_UNORM_SRGB";
    case DXGI_FORMAT_B8G8R8A8_UNORM:              return "B8G8R8A8_UNORM";
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:         return "B8G8R8A8_UNORM_SRGB";
    case DXGI_FORMAT_R16G16B16A16_FLOAT:          return "R16G16B16A16_FLOAT";
    case DXGI_FORMAT_R10G10B10A2_UNORM:           return "R10G10B10A2_UNORM";
    case DXGI_FORMAT_D16_UNORM:                   return "D16_UNORM";
    case DXGI_FORMAT_D24_UNORM_S8_UINT:           return "D24_UNORM_S8_UINT";
    case DXGI_FORMAT_D32_FLOAT:                   return "D32_FLOAT";
    case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:        return "D32_FLOAT_S8X24_UINT";
    default:                                      return "(other)";
    }
}

bool IsSrgbFormat(DXGI_FORMAT f)
{
    return f == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB ||
           f == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB ||
           f == DXGI_FORMAT_B8G8R8X8_UNORM_SRGB;
}

// The matching _SRGB view of a linear 8-bit format, or DXGI_FORMAT_UNKNOWN when
// the format has no sRGB twin (float / 10-bit formats are already linear).
DXGI_FORMAT SrgbVariant(DXGI_FORMAT f)
{
    switch (f) {
    case DXGI_FORMAT_R8G8B8A8_UNORM:  return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    case DXGI_FORMAT_B8G8R8A8_UNORM:  return DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    case DXGI_FORMAT_B8G8R8X8_UNORM:  return DXGI_FORMAT_B8G8R8X8_UNORM_SRGB;
    default:                          return DXGI_FORMAT_UNKNOWN;
    }
}

// ---------------------------------------------------------------------------
// OpenXR entry points -- everything through xrGetInstanceProcAddr.
// ---------------------------------------------------------------------------

PFN_xrGetInstanceProcAddr                    p_xrGetInstanceProcAddr                    = nullptr;
PFN_xrEnumerateInstanceExtensionProperties   p_xrEnumerateInstanceExtensionProperties   = nullptr;
PFN_xrCreateInstance                         p_xrCreateInstance                         = nullptr;
PFN_xrDestroyInstance                        p_xrDestroyInstance                        = nullptr;
PFN_xrGetInstanceProperties                  p_xrGetInstanceProperties                  = nullptr;
PFN_xrGetSystem                              p_xrGetSystem                              = nullptr;
PFN_xrGetSystemProperties                    p_xrGetSystemProperties                    = nullptr;
PFN_xrEnumerateViewConfigurationViews        p_xrEnumerateViewConfigurationViews        = nullptr;
PFN_xrEnumerateEnvironmentBlendModes         p_xrEnumerateEnvironmentBlendModes         = nullptr;
PFN_xrEnumerateSwapchainFormats              p_xrEnumerateSwapchainFormats              = nullptr;
PFN_xrCreateSession                          p_xrCreateSession                          = nullptr;
PFN_xrDestroySession                         p_xrDestroySession                         = nullptr;
PFN_xrBeginSession                           p_xrBeginSession                           = nullptr;
PFN_xrEndSession                             p_xrEndSession                             = nullptr;
PFN_xrCreateReferenceSpace                   p_xrCreateReferenceSpace                   = nullptr;
PFN_xrDestroySpace                           p_xrDestroySpace                           = nullptr;
PFN_xrCreateSwapchain                        p_xrCreateSwapchain                        = nullptr;
PFN_xrDestroySwapchain                       p_xrDestroySwapchain                       = nullptr;
PFN_xrEnumerateSwapchainImages               p_xrEnumerateSwapchainImages               = nullptr;
PFN_xrAcquireSwapchainImage                  p_xrAcquireSwapchainImage                  = nullptr;
PFN_xrWaitSwapchainImage                     p_xrWaitSwapchainImage                     = nullptr;
PFN_xrReleaseSwapchainImage                  p_xrReleaseSwapchainImage                  = nullptr;
PFN_xrLocateViews                            p_xrLocateViews                            = nullptr;
PFN_xrLocateSpace                            p_xrLocateSpace                            = nullptr;   // head pose source
PFN_xrWaitFrame                              p_xrWaitFrame                              = nullptr;
PFN_xrBeginFrame                             p_xrBeginFrame                             = nullptr;
PFN_xrEndFrame                               p_xrEndFrame                               = nullptr;
PFN_xrPollEvent                              p_xrPollEvent                              = nullptr;
PFN_xrGetD3D11GraphicsRequirementsKHR        p_xrGetD3D11GraphicsRequirementsKHR        = nullptr;
PFN_xrGetD3D12GraphicsRequirementsKHR        p_xrGetD3D12GraphicsRequirementsKHR        = nullptr;

int  g_missingCount = 0;
char g_missingNames[512] = { 0 };

void NoteMissing(const char* name)
{
    if (g_missingCount) {
        strncat(g_missingNames, ", ", sizeof(g_missingNames) - strlen(g_missingNames) - 1);
    }
    strncat(g_missingNames, name, sizeof(g_missingNames) - strlen(g_missingNames) - 1);
    g_missingCount++;
}

// Same trick the reference probe uses (cast the PFN to a common type) but done
// through memcpy so no function-pointer cast warning can ever appear.
template <typename T>
bool LoadFn(XrInstance inst, const char* name, T& out)
{
    PFN_xrVoidFunction fn = nullptr;
    const XrResult r = p_xrGetInstanceProcAddr(inst, name, &fn);
    if (XR_FAILED(r) || fn == nullptr) {
        LogLine("missing entry point %s (result %d %s)", name, static_cast<int>(r), ResultName(r));
        NoteMissing(name);
        out = nullptr;
        return false;
    }
    void* raw = nullptr;
    memcpy(&raw, &fn, sizeof(raw));
    T typed = nullptr;
    memcpy(&typed, &raw, sizeof(typed));
    out = typed;
    return true;
}


} // anonymous namespace

// ===========================================================================
// Module state
// ===========================================================================

namespace {

struct Blitter {
    ID3D11Device*             dev     = nullptr;
    ID3D11DeviceContext*      ctx     = nullptr;
    ID3D11VertexShader*       vs      = nullptr;
    ID3D11PixelShader*        ps      = nullptr;
    ID3D11Buffer*             cb      = nullptr;
    ID3D11SamplerState*       samp    = nullptr;
    ID3D11Texture2D*          srvTex      = nullptr;   // active cached SRV texture
    ID3D11ShaderResourceView* srv         = nullptr;
    DXGI_FORMAT               srvFmt      = DXGI_FORMAT_UNKNOWN;
    bool                      srvIsSrgb   = false;
    bool                      srvWantSrgb = false;
    ID3D11Texture2D*          srvTexAlt      = nullptr; // 2nd ping-pong slot (zero recreation churn)
    ID3D11ShaderResourceView* srvAlt         = nullptr;
    DXGI_FORMAT               srvFmtAlt      = DXGI_FORMAT_UNKNOWN;
    bool                      srvIsSrgbAlt   = false;
    bool                      srvWantSrgbAlt = false;
    bool                      broken      = false;     // shader could not be built
};

struct ColorSwap {
    XrSwapchain               handle     = XR_NULL_HANDLE;
    int64_t                   format     = 0;
    uint32_t                  width      = 0;
    uint32_t                  height     = 0;
    uint32_t                  imageCount = 0;
    ID3D11RenderTargetView**  views      = nullptr;  // imageCount * 2 array slices
};

struct DepthSwap {
    XrSwapchain               handle     = XR_NULL_HANDLE;
    int64_t                   format     = 0;
    uint32_t                  width      = 0;
    uint32_t                  height     = 0;
    uint32_t                  imageCount = 0;
    ID3D11DepthStencilView**  views      = nullptr;  // imageCount * 2 array slices
};

// ---------------------------------------------------------------------------
// World-space HUD panel
// ---------------------------------------------------------------------------
// A second composition layer: its own quad swapped in at a fixed pose, backed by
// its own swapchain (never the eye swapchain) whose texture this module paints
// with GDI.  That is the mechanism a future "game UI as a panel" needs: the
// content is a texture we own, the placement is world-space, and the layer order
// puts it over the main screen.
//
// The panel is inert unless it is switched on, and everything it allocates is
// released by DestroyPanel(), so a run with the panel off touches none of it.

// The GDI HUD below was written for a 1024x256 surface.  Rather than restating its
// coordinates, DrawPanelHud() tells the DC that it draws in this logical space and lets
// GDI scale uniformly into the real DIB (1920x1080 -> 1.875x, text and rules included).
static const int kPanelLogicalW = 1024;
static const int kPanelLogicalH = 576;

const uint32_t kPanelW = 1920;   // 16:9, 1.6 x 0.9 m quad: ~30 px/deg at 1.3 m, i.e.
const uint32_t kPanelH = 1080;   // the headset's own angular resolution across the panel
static bool g_windowPanel = false;
static uint32_t maxSwapW=0,maxSwapH=0;
static uint32_t menuLimitW=0,menuLimitH=0;

struct PanelSwap {
    uint32_t width=kPanelW,height=kPanelH; // GPU output, independent of the fixed GDI fallback
    bool             enabled   = false;  // asked for and switched on by the env override
    bool             prepared  = false;  // swapchain + texture + GDI surface are up

    XrSwapchain      handle    = XR_NULL_HANDLE;
    int64_t          format    = 0;      // swapchain format actually used
    uint32_t         imageCount = 0;
    ID3D11Texture2D** images   = nullptr; // borrowed swapchain textures, not released
    ID3D11RenderTargetView** imageRtvs = nullptr; // RTVs for GPU-direct panel rendering

    // The texture the HUD is drawn into, B8G8R8A8_UNORM as asked for.  It is the
    // source of truth: every submission uploads these very bytes into the
    // acquired swapchain image, and --panel-dump reads this texture back.
    ID3D11Texture2D*        tex       = nullptr;
    ID3D11RenderTargetView* texRtv    = nullptr;

    // GDI drawing surface: an ordinary 32-bit top-down DIB section.
    HDC              dc        = nullptr;
    HBITMAP          dib       = nullptr;
    HGDIOBJ          oldDib    = nullptr;
    void*            bits      = nullptr; // kPanelW*kPanelH*4, BGRA, top-down
    HFONT            fontTitle = nullptr;
    HFONT            fontLine  = nullptr;
    HFONT            fontSmall = nullptr;
    unsigned char*   swz       = nullptr; // RGBA scratch when the swapchain is R8...

    bool             hudDrawn      = false;
    double           nextDrawMs    = 0.0;
    unsigned         hudDraws      = 0;
    int              submits       = 0;
    bool             submitLogged  = false;
    bool             failLogged    = false;
    unsigned         uploads       = 0;   // swapchain images actually filled
    unsigned         uploadSkips   = 0;   // frames where the image already held the content

    // The game's own report about the frame it just published: how much of the UI canvas
    // it covers, and how bright the *scene* (world layer) is.  sceneLuma ~= 0 means the
    // engine is not drawing a world at all -- a title/opening/pure-UI screen -- which is
    // the signal for "put the backdrop behind this menu".
    uint32_t         sceneLuma     = 0;
    uint32_t         ink           = 0;
    bool             disabled      = false;  // retired after switching to gameplay
    bool             modeSwitched  = false;  // ui_float was already switched off
    bool             hudMode       = false;  // panel quad used as a head-relative HUD
    bool             wantPlay      = false;  // out\vr_mode.txt said "play"
    bool             wantMenu      = false;  // out\vr_mode.txt said "menu"
    bool             menuArmed     = false;  // 见过一次"整屏 UI"（菜单/过场）
    int              hudStreak     = 0;      // 连续"稀疏 UI"采样数
    int              liveStreak    = 0;      // consecutive "the scene is rendering" reports

    // frame interval measurement (averaged over the last HUD update period)
    double           frameMs       = 0.0;   // mean interval of the last period
    double           periodMs      = 0.0;   // accumulated intervals since the last draw
    unsigned         periodFrames  = 0;
    double           lastQpcMs     = 0.0;
    long long        lastEndResult = 0;
    unsigned         lastLayerCount = 0;

    // A 1920x1080 upload on every frame would be ~600 MB/s of PCIe traffic for content
    // that changes once a second.  Every image remembers which generation of the panel
    // it holds, and an acquired image is only filled when that is out of date.
    uint64_t         contentGen     = 1;
    uint64_t         imgGen[8]      = { 0, 0, 0, 0, 0, 0, 0, 0 };

    // Where the panel lives in the room.  Captured once (head position + yaw at that
    // moment) and then never recomputed: a panel re-derived from the head every frame is
    // a HUD glued 1.3 m in front of the face, which is exactly what this must not be.
    bool             anchorValid    = false;
    XrPosef          anchor         = {};
    double           anchorAtMs     = 0.0;
    float            anchorYaw      = 0.0f;
    float            anchorOrigin[3] = { 0.0f, 1.6f, 0.0f };

    // GPU shared-texture panel state & 72 Hz gaze/dwell state
    bool             gpuSharedUsed  = false;
    uint64_t         lastUiFrame    = 0;
    double           dwellStartMs   = 0.0;
    int              lastHitX       = -1;
    int              lastHitY       = -1;
    uint32_t         clickCount     = 0;
    double           startWaitMs    = 0.0;

    char             summary[320]  = {};
    char             dumpReport[384] = {};
};

struct SharedTexCache {
    uint64_t                 handles[2] = { 0, 0 };
    ID3D11Texture2D*         tex[2]     = { nullptr, nullptr };
};

struct State {
    xrp::Config cfg;
    bool        initialised = false;
    HMODULE     loader   = nullptr;
    XrInstance  instance = XR_NULL_HANDLE;
    XrSystemId  system   = XR_NULL_SYSTEM_ID;
    XrSession   session  = XR_NULL_HANDLE;
    XrSpace     space    = XR_NULL_HANDLE;
    XrSpace     viewSpace = XR_NULL_HANDLE;   // XR_REFERENCE_SPACE_TYPE_VIEW = the head itself

    XrReferenceSpaceType spaceType        = XR_REFERENCE_SPACE_TYPE_LOCAL;
    XrEnvironmentBlendMode blendMode      = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    XrViewConfigurationType viewConfig    = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    uint32_t             viewCount        = 0;
    bool                 d3d12Requested   = false;
    bool                 depthLayerEnabled = false;
    bool                 cylinderEnabled  = false;  // XR_KHR_composition_layer_cylinder enabled
    bool                 cylinderLogged    = false; // geometry line emitted once
    bool                 sbsQuad           = false; // XRQUAD=1: stereo floating quad pair
    bool                 noReproj          = false; // XRPRESENT_NO_REPROJ=1: declare the
                                                    // predicted display pose, as before
    bool                 forceSubmit       = false; // XRPRESENT_FORCE_SUBMIT=1: run the whole
                                                    // submit path even while shouldRender is
                                                    // false (headset asleep = nobody wearing
                                                    // it).  For evidence runs, not for use.
    long long            forcedFrames      = 0;     // frames submitted while not rendering
    double               reprojLogAt       = 0.0;   // last [reproj] line (1 Hz)
    bool                 reprojLogged      = false; // the "what we declare" line was emitted
    long long            reprojUsed        = 0;     // layers submitted with the render pose
    long long            reprojSkipped     = 0;     // fell back to the display pose
    bool                 modeLogged        = false;  // the "menu or gameplay" line was emitted
    bool                 modeLast          = false;
    float                headQNow[4]       = { 0.0f, 0.0f, 0.0f, 1.0f }; // this frame's VIEW->LOCAL
                                                    // head orientation, as published
    bool                 headQNowValid     = false;
    float                headPos[3]        = { 0.0f, 1.6f, 0.0f }; // last located eye-0 position
    bool                 headPosValid     = false;
    bool                 cylinderSubmitLogged = false; // xrEndFrame result line emitted once

    // device (owned by wgc:: unless g.ownsDevice is true)
    ID3D11Device*        device  = nullptr;
    ID3D11DeviceContext* context = nullptr;
    bool                 captureStartedByUs = false;
    bool                 ownsDevice = false;

    ColorSwap            color;
    DepthSwap            depth;
    PanelSwap            panel;

    // views / poses
    XrView               views[2] = {};
    LUID                 adapterLuid = { 0, 0 };

    Blitter              blit;
    Blitter              panelBlit;
    Blitter              uiBlit;      // composites the captured UI into each eye image
    SharedTexCache       sharedUi;
    SharedTexCache       sharedScene;
    bool                 usingSharedScene = false;
    int                  sharedSceneW = 0;
    int                  sharedSceneH = 0;
    bool                 focused = false;
    bool                 wasFocusedOnce = false;

    // loop control
    LONG  stop           = 0;
    bool  sessionBegun   = false;
    bool  fatal          = false;
    bool  spaceLogged    = false;
    bool  discardLogged  = false;

    // accounting
    int   submitted    = 0;
    int   dropped      = 0;
    int   endFrameCalls = 0;
    int   endFrameFails = 0;
    int   emptyFrames   = 0;
    long  frameIndex    = 0;

    // head tracking out: shared memory contract, see pukevr_head.h
    HANDLE        headMap       = NULL;
    PvrHeadFrame* headView      = NULL;
    bool          headMapTried  = false;
    double        headLogNextAt = 0.0;
    unsigned long long headPublishes = 0;
    unsigned int  headInvalid   = 0;
    unsigned long long headFlags = 0;
    int           headResult    = 0;

    // per-eye frustum + eye offsets (v2 of the contract, see pukevr_head.h).
    // Cached so a value is re-published only when xrLocateViews says it moved.
    float         fov[2][4]     = {};
    float         headToEye[2][3] = {};
    bool          fovKnown      = false;
    unsigned long long fovPublishes = 0;
    unsigned long long fovLocateFail = 0;
    bool          fovRefusedLogged = false;
    double        fovDiagNextAt    = 0.0;
    int           eyeOffsetCase    = 0;   // 0 unknown, 1 = same-space delta, 2 = head-relative
};

State g;

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------

bool LuidEqual(const LUID& a, const LUID& b)
{
    return a.LowPart == b.LowPart && a.HighPart == b.HighPart;
}

void PrintLuid(char* buf, size_t n, const LUID& l)
{
    _snprintf_s(buf, n, _TRUNCATE, "%08lX:%08lX",
                static_cast<unsigned long>(l.HighPart),
                static_cast<unsigned long>(l.LowPart));
}

XrPosef IdentityPose()
{
    XrPosef p;
    p.position.x = 0.0f;
    p.position.y = 0.0f;
    p.position.z = 0.0f;
    p.orientation.x = 0.0f;
    p.orientation.y = 0.0f;
    p.orientation.z = 0.0f;
    p.orientation.w = 1.0f;
    return p;
}

// One spelling of each mode for the log, so MonoCylinder is never reported as
// "Stereo_SBS" by an old two-way conditional.
const char* ModeName(xrp::Mode m)
{
    switch (m) {
    case xrp::Mode::Mono:         return "Mono";
    case xrp::Mode::Stereo_SBS:   return "Stereo_SBS";
    case xrp::Mode::MonoCylinder: return "MonoCylinder";
    }
    return "Unknown";
}

} // anonymous namespace

// ===========================================================================
// HLSL: one shader, one draw, both modes
// ===========================================================================

namespace {

const char* kEyeShaderSrc = R"HLSL(
// g_uvRect = (u0, v0, u1, v1): the sub-rectangle of the source this eye samples.
// Mono passes the whole image for both eyes; Stereo_SBS passes the left half
// for eye 0 and the right half for eye 1.  Nothing else changes.
//
// g_flags.x is the gamma hint.  A swapchain in an _SRGB format applies the
// sRGB transfer function on every write, and the desktop capture is already
// sRGB-encoded, so the shader must undo the encoding first or the image arrives
// double-gamma'd (washed out).  When the source view itself can be an _SRGB
// view the hardware does that decode and this flag stays 0.
cbuffer Params : register(b0)
{
    float4 g_uvRect;
    uint4  g_flags;
    float4 g_reticle;   // (reticleX, reticleY, radius, progress) in normalized eye viewport [0..1]
};

struct VSOut
{
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

// Full-screen triangle: ids 0,1,2 -> uv (0,0) (2,0) (0,2), which covers the
// viewport with a single triangle (no vertex buffer, no index buffer).
VSOut VSMain(uint id : SV_VertexID)
{
    float2 uv = float2((id << 1) & 2, id & 2);
    VSOut o;
    o.uv  = uv;
    o.pos = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return o;
}

Texture2D<float4> Src  : register(t0);
SamplerState      Samp : register(s0);

// Exact inverse of the sRGB encode a *_UNORM_SRGB render target applies on write.
float3 SrgbToLinear(float3 c)
{
    c = saturate(c);
    float3 lo = c / 12.92;
    float3 hi = pow((c + 0.055) / 1.055, 2.4);
    return (c <= 0.04045.xxx) ? lo : hi;
}

// Trace both menu planes from the same eye as the glove vertex shader.
Texture2D<float4> Back : register(t1);
cbuffer Menu : register(b1) {
    float4 eyeLocal, rayCorner, rayAcross, rayDown;
    float4 panel, background, frustum;
};
float4 PSMenu(VSOut i) : SV_Target {
    float3 dir = rayCorner.xyz + rayAcross.xyz*i.uv.x + rayDown.xyz*i.uv.y;
    float depth = max(-dir.z, 0.00001);
    float2 slope = dir.xy/depth;
    float2 uv = .5 + (eyeLocal.xy + slope*eyeLocal.z) / panel.xy;
    float2 dx = ddx(uv)*.25, dy = ddy(uv)*.25;
    if (dir.z >= -.00001) return float4(0,0,0,1);
    if (panel.w>0) {
        // The original common frame is already in the movie. Don't add a rim.
        if (eyeLocal.z<=0 || any(uv<0) || any(uv>=1)) return float4(0,0,0,1);
        uint w,h; Src.GetDimensions(w,h);
        uv.x=clamp(uv.x*.5,.5/w,(floor(w*.5)-.5)/w);
        float3 c=Src.SampleLevel(Samp,uv,0).rgb;
        return float4(panel.z>0 ? SrgbToLinear(c) : c,1);
    }
    if (eyeLocal.z > 0 && all(uv>=0) && all(uv<1)) {
        // Preserve fine lettering when the 4K menu occupies part of the eye.
        float3 c = .25*(Src.SampleLevel(Samp,uv-dx-dy,0).rgb + Src.SampleLevel(Samp,uv+dx-dy,0).rgb
                      + Src.SampleLevel(Samp,uv-dx+dy,0).rgb + Src.SampleLevel(Samp,uv+dx+dy,0).rgb);
        return float4(panel.z>0 ? SrgbToLinear(c) : c,1);
    }
    float2 at = eyeLocal.xy - background.xy + slope*(eyeLocal.z-background.z);
    float2 bg = (at/background.w - frustum.xy)/frustum.zw;
    if (eyeLocal.z <= background.z || any(bg<0) || any(bg>=1)) return float4(0,0,0,1);
    return float4(Back.SampleLevel(Samp,bg,0).rgb,1);
}

float4 PSMain(VSOut i) : SV_Target
{
    float2 uv = lerp(g_uvRect.xy, g_uvRect.zw, i.uv);
    float4 s;
    if (g_flags.z != 0) {
        uint w,h;
        Src.GetDimensions(w,h);
        float2 size=float2(w,h);
        float2 start=round(g_uvRect.xy*size), end=round(g_uvRect.zw*size);
        if (all(end-start==float2(g_flags.zw))) {
            s=Src.Load(int3(int2(start)+int2(i.pos.xy),0));
        } else {
            // Bias magnification toward texel centres without overshoot. The
            // sampler's texture clamp alone does not protect the SBS seam.
            float2 p=uv*size-.5;
            float2 f=frac(p);
            float2 amount=.65*saturate(float2(g_flags.zw)/(end-start)-1)*2;
            p+=min(1,amount)*(smoothstep(0,1,f)-f);
            uv=clamp(p+.5,start+.5,end-.5)/size;
            s=Src.SampleLevel(Samp,uv,0);
        }
    } else {
        s=Src.SampleLevel(Samp,uv,0);
    }
    float alpha = 1.0;
    if (g_flags.y != 0)
    {
        // Panel mode: key out pure-black void so loading/disclaimer screens never
        // float as a solid black rectangle over the tavern backdrop.
        float mx = max(s.r, max(s.g, s.b));
        alpha = max(s.a * smoothstep(0.004, 0.025, mx), smoothstep(0.015, 0.050, mx));
    }
    if (g_flags.x != 0)
        s.rgb = SrgbToLinear(s.rgb);

    // In-VR Reticle & Dwell overlay
    if (g_reticle.z > 0.001)
    {
        float2 d = i.uv - g_reticle.xy;
        if (g_flags.y != 0) d.x *= (16.0 / 9.0);
        float dist = abs(d.x)+abs(d.y)*.74;
        float r = g_reticle.z;
        if (dist <= r) {
            float3 ink = (dist<r*.38?float3(255,245,247):dist<r*.8?float3(255,0,90):float3(35,31,32))/255.;
            s.rgb = g_flags.x!=0 ? SrgbToLinear(ink) : ink;
            alpha = 1.0;
        } else if (g_reticle.w > 0.05 && dist >= r * 1.15 && dist <= r * 1.35) {
            float angle = atan2(d.y, d.x);
            float normAngle = (angle + 1.5707963) / 6.2831853;
            if (normAngle < 0.0) normAngle += 1.0;
            if (normAngle <= g_reticle.w) {
                s.rgb = float3(1.0, 0.0, g_flags.x!=0 ? .102 : .353);
                alpha = 1.0;
            }
        }
    }

    return float4(s.rgb, alpha);
}
)HLSL";

bool CompileStage(const char* entry, const char* target, ID3DBlob** blob)
{
    ID3DBlob* err = nullptr;
    const HRESULT hr = D3DCompile(kEyeShaderSrc, strlen(kEyeShaderSrc), "xr_present_eye",
                                  nullptr, nullptr, entry, target,
                                  D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, blob, &err);
    if (FAILED(hr)) {
        LogLine("D3DCompile(%s/%s) failed hr=0x%08lX %s", entry, target,
                static_cast<unsigned long>(hr),
                err ? static_cast<const char*>(err->GetBufferPointer()) : "");
        if (err) err->Release();
        return false;
    }
    if (err) err->Release();
    return true;
}

void DestroyBlit(Blitter& b)
{
    if (b.srv)       { b.srv->Release();       b.srv = nullptr; }
    if (b.srvTex)    { b.srvTex->Release();    b.srvTex = nullptr; }
    if (b.srvAlt)    { b.srvAlt->Release();    b.srvAlt = nullptr; }
    if (b.srvTexAlt) { b.srvTexAlt->Release(); b.srvTexAlt = nullptr; }
    if (b.samp)      { b.samp->Release();      b.samp = nullptr; }
    if (b.cb)        { b.cb->Release();        b.cb = nullptr; }
    if (b.ps)        { b.ps->Release();        b.ps = nullptr; }
    if (b.vs)        { b.vs->Release();        b.vs = nullptr; }
    b.dev         = nullptr;
    b.ctx         = nullptr;
    b.srvFmt      = DXGI_FORMAT_UNKNOWN;
    b.srvIsSrgb   = false;
    b.srvWantSrgb = false;
    b.srvFmtAlt      = DXGI_FORMAT_UNKNOWN;
    b.srvIsSrgbAlt   = false;
    b.srvWantSrgbAlt = false;
    b.broken      = false;
}

bool EnsureBlitter(Blitter& b, ID3D11Device* dev, ID3D11DeviceContext* ctx)
{
    if (b.dev != dev) {
        DestroyBlit(b);
        b.dev = dev;
    }
    b.ctx = ctx;
    if (b.vs && b.ps && b.cb && b.samp) return true;
    if (b.broken || !dev) return false;

    ID3DBlob* vsBlob = nullptr;
    ID3DBlob* psBlob = nullptr;
    if (!CompileStage("VSMain", "vs_5_0", &vsBlob)) { b.broken = true; return false; }
    if (!CompileStage("PSMain", "ps_5_0", &psBlob)) {
        vsBlob->Release();
        b.broken = true;
        return false;
    }

    HRESULT hr = dev->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(),
                                         nullptr, &b.vs);
    if (FAILED(hr)) {
        LogLine("CreateVertexShader hr=0x%08lX", static_cast<unsigned long>(hr));
        vsBlob->Release();
        psBlob->Release();
        b.broken = true;
        return false;
    }
    vsBlob->Release();

    hr = dev->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &b.ps);
    if (FAILED(hr)) {
        LogLine("CreatePixelShader hr=0x%08lX", static_cast<unsigned long>(hr));
        psBlob->Release();
        b.broken = true;
        return false;
    }
    psBlob->Release();

    D3D11_BUFFER_DESC bd = {};
    bd.ByteWidth      = 48;                       // float4 uvRect + uint4 flags + float4 reticle
    bd.Usage          = D3D11_USAGE_DYNAMIC;
    bd.BindFlags      = D3D11_BIND_CONSTANT_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = dev->CreateBuffer(&bd, nullptr, &b.cb);
    if (FAILED(hr)) {
        LogLine("CreateBuffer(constant) hr=0x%08lX", static_cast<unsigned long>(hr));
        b.broken = true;
        return false;
    }

    D3D11_SAMPLER_DESC sd = {};
    sd.Filter         = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU       = D3D11_TEXTURE_ADDRESS_CLAMP;   // never wrap across the seam
    sd.AddressV       = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.AddressW       = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.MaxLOD         = D3D11_FLOAT32_MAX;
    hr = dev->CreateSamplerState(&sd, &b.samp);
    if (FAILED(hr)) {
        LogLine("CreateSamplerState hr=0x%08lX", static_cast<unsigned long>(hr));
        b.broken = true;
        return false;
    }

    LogLine("eye shader built (D3DCompile present)");
    return true;
}

DXGI_FORMAT ResourceFormatOf(ID3D11RenderTargetView* rtv)
{
    if (!rtv) return DXGI_FORMAT_UNKNOWN;
    ID3D11Resource* res = nullptr;
    rtv->GetResource(&res);
    if (!res) return DXGI_FORMAT_UNKNOWN;
    DXGI_FORMAT f = DXGI_FORMAT_UNKNOWN;
    ID3D11Texture2D* tex = nullptr;
    if (SUCCEEDED(res->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&tex)))) {
        D3D11_TEXTURE2D_DESC d = {};
        tex->GetDesc(&d);
        f = d.Format;
        tex->Release();
    }
    res->Release();
    return f;
}

// Creates (or reuses) the source SRV with a 2-slot ping-pong cache so
// alternating shared textures never recreate COM views or spam the log.
bool EnsureSourceSrv(Blitter& b, ID3D11Texture2D* src, bool wantSrgb)
{
    if (!b.dev || !src) return false;

    if (b.srv && b.srvTex == src && b.srvWantSrgb == wantSrgb) return true;
    if (b.srvAlt && b.srvTexAlt == src && b.srvWantSrgbAlt == wantSrgb) {
        ID3D11ShaderResourceView* ts = b.srv;       b.srv       = b.srvAlt;       b.srvAlt       = ts;
        ID3D11Texture2D*          tt = b.srvTex;    b.srvTex    = b.srvTexAlt;    b.srvTexAlt    = tt;
        const DXGI_FORMAT         tf = b.srvFmt;    b.srvFmt    = b.srvFmtAlt;    b.srvFmtAlt    = tf;
        const bool                ti = b.srvIsSrgb; b.srvIsSrgb = b.srvIsSrgbAlt; b.srvIsSrgbAlt = ti;
        const bool                tw = b.srvWantSrgb; b.srvWantSrgb = b.srvWantSrgbAlt; b.srvWantSrgbAlt = tw;
        return true;
    }

    D3D11_TEXTURE2D_DESC d = {};
    src->GetDesc(&d);

    if (b.srvAlt)    { b.srvAlt->Release();    b.srvAlt = nullptr; }
    if (b.srvTexAlt) { b.srvTexAlt->Release(); b.srvTexAlt = nullptr; }
    b.srvAlt         = b.srv;
    b.srvTexAlt      = b.srvTex;
    b.srvFmtAlt      = b.srvFmt;
    b.srvIsSrgbAlt   = b.srvIsSrgb;
    b.srvWantSrgbAlt = b.srvWantSrgb;
    b.srv    = nullptr;
    b.srvTex = nullptr;

    // An _SRGB view of an 8-bit source makes the hardware linearise on sample, so
    // writing the result into an _SRGB swapchain re-encodes it and the image
    // arrives unchanged instead of double-gamma'd.
    if (wantSrgb) {
        const DXGI_FORMAT sv = SrgbVariant(d.Format);
        if (sv != DXGI_FORMAT_UNKNOWN) {
            D3D11_SHADER_RESOURCE_VIEW_DESC sd = {};
            sd.Format                    = sv;
            sd.ViewDimension             = D3D11_SRV_DIMENSION_TEXTURE2D;
            sd.Texture2D.MostDetailedMip = 0;
            sd.Texture2D.MipLevels       = 1;
            const HRESULT hr = b.dev->CreateShaderResourceView(src, &sd, &b.srv);
            if (FAILED(hr)) {
                LogLine("sRGB SRV view of a %s source refused (hr=0x%08lX) - using the plain view",
                        FormatName(static_cast<int64_t>(d.Format)),
                        static_cast<unsigned long>(hr));
                b.srv = nullptr;
            }
        }
    }

    if (!b.srv) {
        const HRESULT hr = b.dev->CreateShaderResourceView(src, nullptr, &b.srv);
        if (FAILED(hr)) {
            LogLine("CreateShaderResourceView hr=0x%08lX", static_cast<unsigned long>(hr));
            b.srv = nullptr;
            return false;
        }
        b.srvFmt    = d.Format;
        b.srvIsSrgb = false;
    } else {
        b.srvFmt    = SrgbVariant(d.Format);
        b.srvIsSrgb = true;
    }

    b.srvWantSrgb = wantSrgb;
    b.srvTex      = src;
    src->AddRef();
    LogLine("source SRV: %ux%u native=%s view=%s",
            static_cast<unsigned>(d.Width), static_cast<unsigned>(d.Height),
            FormatName(static_cast<int64_t>(d.Format)),
            FormatName(static_cast<int64_t>(b.srvFmt)));
    return true;
}

// One full-screen triangle into one target.  `dsv` may be null.
// `dstIsSrgb` decides whether the shader has to undo the target's write-side
// sRGB encoding (only when the source view could not already be an _SRGB view).
bool DrawQuad(Blitter& b, ID3D11RenderTargetView* rtv, ID3D11DepthStencilView* dsv,
              const float uvRect[4], int w, int h, bool dstIsSrgb,
              const float reticle[4] = nullptr, bool panelAlpha = false)
{
    if (!b.ctx || !b.srv || !rtv || w <= 0 || h <= 0) return false;

    struct Params {
        float    uvRect[4];
        unsigned flags[4];
        float    reticle[4];
    } params;
    memcpy(params.uvRect, uvRect, sizeof(params.uvRect));
    params.flags[0] = (dstIsSrgb && !b.srvIsSrgb) ? 1u : 0u;
    params.flags[1] = panelAlpha ? 1u : 0u;
    const bool eyeCrop=uvRect[0]>0 || uvRect[2]<1;
    params.flags[2] = eyeCrop ? (unsigned)w : 0;
    params.flags[3] = eyeCrop ? (unsigned)h : 0;
    if (reticle) {
        memcpy(params.reticle, reticle, sizeof(params.reticle));
    } else {
        memset(params.reticle, 0, sizeof(params.reticle));
    }

    D3D11_MAPPED_SUBRESOURCE m = {};
    if (FAILED(b.ctx->Map(b.cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        LogLine("Map(constant buffer) failed");
        return false;
    }
    memcpy(m.pData, &params, sizeof(params));
    b.ctx->Unmap(b.cb, 0);

    ID3D11RenderTargetView* rtvs[1] = { rtv };
    b.ctx->OMSetRenderTargets(1, rtvs, dsv);

    const float clear[4] = { 0.0f, 0.0f, 0.0f, panelAlpha ? 0.0f : 1.0f };
    b.ctx->ClearRenderTargetView(rtv, clear);
    if (dsv) b.ctx->ClearDepthStencilView(dsv, D3D11_CLEAR_DEPTH, 1.0f, 0);

    D3D11_VIEWPORT vp = {};
    vp.TopLeftX = 0.0f;
    vp.TopLeftY = 0.0f;
    vp.Width    = static_cast<float>(w);
    vp.Height   = static_cast<float>(h);
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    b.ctx->RSSetViewports(1, &vp);
    b.ctx->RSSetState(nullptr);
    b.ctx->IASetInputLayout(nullptr);
    b.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    b.ctx->VSSetShader(b.vs, nullptr, 0);
    b.ctx->PSSetShader(b.ps, nullptr, 0);
    b.ctx->PSSetShaderResources(0, 1, &b.srv);
    b.ctx->PSSetSamplers(0, 1, &b.samp);
    b.ctx->PSSetConstantBuffers(0, 1, &b.cb);
    b.ctx->Draw(3, 0);

    // Unbind so the next CopyResource / release is not blocked by a bound view.
    ID3D11ShaderResourceView* nullSrv = nullptr;
    b.ctx->PSSetShaderResources(0, 1, &nullSrv);
    ID3D11RenderTargetView* nullRtv = nullptr;
    b.ctx->OMSetRenderTargets(1, &nullRtv, nullptr);
    return true;
}

// ---------------------------------------------------------------------------
// UI composite into the eye image
// ---------------------------------------------------------------------------
// Two AddSlateDrawElementsPass calls in one frame lose every glyph (measured), and a quad
// composition layer on top of the stereo projection layer crashed the NVIDIA driver twice
// (minidump: nvwgf2umx.dll +0x9FF9F0).  So the UI is captured ONCE by uipipe (float mode,
// glyphs intact) and drawn here, straight into each eye's colour image, on top of the world
// crop.  One layer is submitted, exactly as in plain gameplay.
static ID3D11BlendState* g_blendAlpha = nullptr;

bool EnsureAlphaBlend()
{
    if (g_blendAlpha) return true;
    if (!g.device) return false;
    D3D11_BLEND_DESC bd = {};
    bd.RenderTarget[0].BlendEnable           = TRUE;
    bd.RenderTarget[0].SrcBlend              = D3D11_BLEND_SRC_ALPHA;
    bd.RenderTarget[0].DestBlend             = D3D11_BLEND_INV_SRC_ALPHA;
    bd.RenderTarget[0].BlendOp               = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].SrcBlendAlpha         = D3D11_BLEND_ONE;
    bd.RenderTarget[0].DestBlendAlpha        = D3D11_BLEND_INV_SRC_ALPHA;
    bd.RenderTarget[0].BlendOpAlpha          = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    const HRESULT hr = g.device->CreateBlendState(&bd, &g_blendAlpha);
    if (FAILED(hr)) { g_blendAlpha = nullptr; LogLine("CreateBlendState hr=0x%08lX", (unsigned long)hr); return false; }
    return true;
}

// Same full-screen triangle as DrawQuad, but ON TOP of what the target already holds: no
// clear, alpha blending, and the shader's "panel" key-out so the void around the UI stays
// transparent instead of painting an opaque black rectangle.
bool DrawQuadOverlay(Blitter& b, ID3D11RenderTargetView* rtv, int w, int h, bool dstIsSrgb)
{
    if (!b.ctx || !b.srv || !rtv || w <= 0 || h <= 0) return false;
    if (!EnsureAlphaBlend()) return false;

    struct Params { float uvRect[4]; unsigned flags[4]; float reticle[4]; } params;
    static const float kFullUv[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
    memcpy(params.uvRect, kFullUv, sizeof(params.uvRect));
    params.flags[0] = (dstIsSrgb && !b.srvIsSrgb) ? 1u : 0u;
    params.flags[1] = 1u;               // alpha/key-out path
    params.flags[2] = 0u;
    params.flags[3] = 0u;
    memset(params.reticle, 0, sizeof(params.reticle));

    D3D11_MAPPED_SUBRESOURCE m = {};
    if (FAILED(b.ctx->Map(b.cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return false;
    memcpy(m.pData, &params, sizeof(params));
    b.ctx->Unmap(b.cb, 0);

    ID3D11RenderTargetView* rtvs[1] = { rtv };
    b.ctx->OMSetRenderTargets(1, rtvs, nullptr);

    D3D11_VIEWPORT vp = {};
    vp.Width  = static_cast<float>(w);
    vp.Height = static_cast<float>(h);
    vp.MaxDepth = 1.0f;
    b.ctx->RSSetViewports(1, &vp);
    b.ctx->RSSetState(nullptr);
    b.ctx->IASetInputLayout(nullptr);
    b.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    b.ctx->VSSetShader(b.vs, nullptr, 0);
    b.ctx->PSSetShader(b.ps, nullptr, 0);
    b.ctx->PSSetShaderResources(0, 1, &b.srv);
    b.ctx->PSSetSamplers(0, 1, &b.samp);
    b.ctx->PSSetConstantBuffers(0, 1, &b.cb);
    const float bf[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    b.ctx->OMSetBlendState(g_blendAlpha, bf, 0xFFFFFFFFu);
    b.ctx->Draw(3, 0);
    b.ctx->OMSetBlendState(nullptr, bf, 0xFFFFFFFFu);

    ID3D11ShaderResourceView* nullSrv = nullptr;
    b.ctx->PSSetShaderResources(0, 1, &nullSrv);
    ID3D11RenderTargetView* nullRtv = nullptr;
    b.ctx->OMSetRenderTargets(1, &nullRtv, nullptr);
    return true;
}

} // anonymous namespace

// ===========================================================================
// Crop rectangles: the single source of truth for the eye split
// ===========================================================================

namespace xrp {

void ComputeEyeCrops(Mode mode, int srcW, int srcH, EyeCrop crops[2])
{
    if (srcW < 0) srcW = 0;
    if (srcH < 0) srcH = 0;

    // MonoCylinder fills its eyes exactly like Mono (whole source, both eyes):
    // the layer type is the only difference, so it must not change the crop.
    if (mode == Mode::Mono || mode == Mode::MonoCylinder) {
        EyeCrop whole;
        whole.x = 0;
        whole.y = 0;
        whole.width  = srcW;
        whole.height = srcH;
        crops[0] = whole;
        crops[1] = whole;
        return;
    }

    const int half = srcW / 2;
    EyeCrop left;
    left.x = 0;
    left.y = 0;
    left.width  = half;
    left.height = srcH;

    EyeCrop right;
    right.x = half;
    right.y = 0;
    right.width  = srcW - half;   // odd widths stay fully covered
    right.height = srcH;

    crops[0] = left;
    crops[1] = right;
}

} // namespace xrp

namespace {

void UvFromCrop(const xrp::EyeCrop& c, int srcW, int srcH, float out[4])
{
    const float fw = (srcW > 0) ? static_cast<float>(srcW) : 1.0f;
    const float fh = (srcH > 0) ? static_cast<float>(srcH) : 1.0f;
    out[0] = static_cast<float>(c.x) / fw;
    out[1] = static_cast<float>(c.y) / fh;
    out[2] = static_cast<float>(c.x + c.width) / fw;
    out[3] = static_cast<float>(c.y + c.height) / fh;
}

} // anonymous namespace

// ===========================================================================
// Offscreen eye blit (test path, no OpenXR object involved)
// ===========================================================================

namespace {

Blitter g_offBlit;

bool RenderEyesInternal(ID3D11Device* device, ID3D11DeviceContext* context,
                        ID3D11Texture2D* source, xrp::Mode mode,
                        ID3D11RenderTargetView* const targets[2],
                        int targetWidth, int targetHeight,
                        xrp::EyeCrop cropsOut[2])
{
    if (!device || !context || !source) {
        LogLine("RenderEyesInternal: null device/context/source");
        return false;
    }
    if (targetWidth <= 0 || targetHeight <= 0) {
        LogLine("RenderEyesInternal: bad target size %dx%d", targetWidth, targetHeight);
        return false;
    }

    D3D11_TEXTURE2D_DESC sd = {};
    source->GetDesc(&sd);
    const int srcW = static_cast<int>(sd.Width);
    const int srcH = static_cast<int>(sd.Height);
    if (srcW <= 0 || srcH <= 0) {
        LogLine("RenderEyesInternal: source has no size");
        return false;
    }

    xrp::EyeCrop crops[2];
    xrp::ComputeEyeCrops(mode, srcW, srcH, crops);

    if (!EnsureBlitter(g_offBlit, device, context)) return false;

    for (int eye = 0; eye < 2; ++eye) {
        if (!targets[eye]) continue;
        const bool srgbDst = IsSrgbFormat(ResourceFormatOf(targets[eye]));
        if (!EnsureSourceSrv(g_offBlit, source, srgbDst)) return false;

        float uv[4];
        UvFromCrop(crops[eye], srcW, srcH, uv);
        if (!DrawQuad(g_offBlit, targets[eye], nullptr, uv, targetWidth, targetHeight, srgbDst)) {
            LogLine("RenderEyesInternal: draw failed for eye %d", eye);
            return false;
        }
    }

    context->Flush();
    if (cropsOut) {
        cropsOut[0] = crops[0];
        cropsOut[1] = crops[1];
    }
    return true;
}

} // anonymous namespace

namespace xrp {

bool RenderEyesOffscreen(ID3D11Device* device, ID3D11DeviceContext* context,
                         ID3D11Texture2D* source, Mode mode,
                         ID3D11RenderTargetView* const targets[2],
                         int targetWidth, int targetHeight,
                         EyeCrop cropsOut[2])
{
    return RenderEyesInternal(device, context, source, mode, targets,
                              targetWidth, targetHeight, cropsOut);
}

} // namespace xrp

// ===========================================================================
// Loader / instance
// ===========================================================================

namespace {

bool LoadLoader()
{
    const char* candidates[] = {pvr_path("build/openxr_loader.dll")};
    const int n = 1;

    for (int i = 0; i < n; ++i) {
        g.loader = PvrLoadLibrary(candidates[i]);
        LogLine("loader %-78s %s", candidates[i], g.loader ? "ok" : "no");
        if (g.loader) break;
    }
    if (!g.loader) {
        SetErr("Cannot load build/openxr_loader.dll. Win32 error %lu", static_cast<unsigned long>(GetLastError()));
        return false;
    }

    void* raw = reinterpret_cast<void*>(GetProcAddress(g.loader, "xrGetInstanceProcAddr"));
    if (!raw) {
        SetErr("openxr_loader.dll does not export xrGetInstanceProcAddr");
        return false;
    }
    PFN_xrGetInstanceProcAddr typed = nullptr;
    memcpy(&typed, &raw, sizeof(typed));
    p_xrGetInstanceProcAddr = typed;
    return true;
}

bool LoadGlobalFns()
{
    bool ok = true;
    ok = LoadFn(XR_NULL_HANDLE, "xrEnumerateInstanceExtensionProperties",
                p_xrEnumerateInstanceExtensionProperties) && ok;
    ok = LoadFn(XR_NULL_HANDLE, "xrCreateInstance", p_xrCreateInstance) && ok;
    if (!ok) {
        SetErr("the OpenXR loader is missing required global entry points (%s)", g_missingNames);
        return false;
    }
    return true;
}

// The extension list is asked for once and cached; the runtime can expose well
// over a hundred names and re-enumerating per query is pointless.
const int kMaxExtNames = 192;
char     g_extNames[kMaxExtNames][XR_MAX_EXTENSION_NAME_SIZE];
uint32_t g_extNameCount = 0;
bool     g_extNamesValid = false;

bool ListExtensions()
{
    if (g_extNamesValid) return g_extNameCount > 0;

    uint32_t count = 0;
    XrResult r = p_xrEnumerateInstanceExtensionProperties(nullptr, 0, &count, nullptr);
    if (XR_FAILED(r)) {
        LogLine("xrEnumerateInstanceExtensionProperties(count) -> %d %s",
                static_cast<int>(r), ResultName(r));
        g_extNamesValid = true;
        g_extNameCount = 0;
        return false;
    }
    if (count == 0) {
        g_extNamesValid = true;
        g_extNameCount = 0;
        return false;
    }

    XrExtensionProperties* exts =
        static_cast<XrExtensionProperties*>(calloc(count, sizeof(XrExtensionProperties)));
    if (!exts) {
        g_extNamesValid = true;
        g_extNameCount = 0;
        return false;
    }
    for (uint32_t i = 0; i < count; ++i) exts[i].type = XR_TYPE_EXTENSION_PROPERTIES;

    r = p_xrEnumerateInstanceExtensionProperties(nullptr, count, &count, exts);
    if (XR_FAILED(r)) {
        free(exts);
        LogLine("xrEnumerateInstanceExtensionProperties(list) -> %d %s",
                static_cast<int>(r), ResultName(r));
        g_extNamesValid = true;
        g_extNameCount = 0;
        return false;
    }

    for (uint32_t i = 0; i < count && g_extNameCount < kMaxExtNames; ++i) {
        strncpy_s(g_extNames[g_extNameCount], XR_MAX_EXTENSION_NAME_SIZE,
                  exts[i].extensionName, _TRUNCATE);
        g_extNameCount++;
    }
    free(exts);
    g_extNamesValid = true;
    LogLine("runtime lists %u instance extension(s)", g_extNameCount);

    // Diagnostics: the exact neighbourhood of the cylinder name.  "not listed" and
    // "listed but missed by the comparison" must be distinguishable in the log, so
    // print where it sits (and what is next to it) instead of only yes/no.
    int cylIdx = -1;
    for (uint32_t i = 0; i < g_extNameCount; ++i) {
        if (strcmp(g_extNames[i], XR_KHR_COMPOSITION_LAYER_CYLINDER_EXTENSION_NAME) == 0) {
            cylIdx = static_cast<int>(i);
            break;
        }
    }
    if (cylIdx >= 0) {
        char ctx[768];
        ctx[0] = 0;
        const int lo = (cylIdx - 3 < 0) ? 0 : cylIdx - 3;
        const int hi = (cylIdx + 3 >= static_cast<int>(g_extNameCount))
                           ? static_cast<int>(g_extNameCount) - 1 : cylIdx + 3;
        for (int i = lo; i <= hi; ++i) {
            strncat_s(ctx, sizeof(ctx), (i == cylIdx) ? " >" : " ", _TRUNCATE);
            strncat_s(ctx, sizeof(ctx), g_extNames[i], _TRUNCATE);
        }
        LogLine("extension context: %s at index %d of %u%s",
                XR_KHR_COMPOSITION_LAYER_CYLINDER_EXTENSION_NAME, cylIdx, g_extNameCount, ctx);
    } else {
        LogLine("extension context: %s is absent from all %u listed names",
                XR_KHR_COMPOSITION_LAYER_CYLINDER_EXTENSION_NAME, g_extNameCount);
    }
    return g_extNameCount > 0;
}

bool HaveExtension(const char* name)
{
    for (uint32_t i = 0; i < g_extNameCount; ++i) {
        if (strcmp(g_extNames[i], name) == 0) return true;
    }
    return false;
}

bool CreateInstance()
{
    if (!ListExtensions()) {
        SetErr("the OpenXR runtime reported no instance extensions at all - "
               "no runtime is registered or running. Start SteamVR and retry.");
        return false;
    }

    const bool haveD3D11 = HaveExtension(XR_KHR_D3D11_ENABLE_EXTENSION_NAME);
    const bool haveD3D12 = HaveExtension(XR_KHR_D3D12_ENABLE_EXTENSION_NAME);
    const bool haveDepthLayer = HaveExtension(XR_KHR_COMPOSITION_LAYER_DEPTH_EXTENSION_NAME);
    bool haveCylinder  = HaveExtension(XR_KHR_COMPOSITION_LAYER_CYLINDER_EXTENSION_NAME);
    // Test hook: this runtime does list the extension, so the "absent" fallback
    // path cannot otherwise be exercised.  Setting the variable pretends it is
    // missing; nothing else changes.  Unset (the shipped default) = normal.
    const char* forceNoCylinder = getenv("XRPRESENT_FORCE_NO_CYLINDER");
    if (forceNoCylinder && forceNoCylinder[0]) {
        LogLine("XRPRESENT_FORCE_NO_CYLINDER is set - pretending the cylinder extension is absent");
        haveCylinder = false;
    }
    LogLine("capabilities: %s=%d %s=%d %s=%d %s=%d",
            XR_KHR_D3D11_ENABLE_EXTENSION_NAME, haveD3D11 ? 1 : 0,
            XR_KHR_D3D12_ENABLE_EXTENSION_NAME, haveD3D12 ? 1 : 0,
            XR_KHR_COMPOSITION_LAYER_DEPTH_EXTENSION_NAME, haveDepthLayer ? 1 : 0,
            XR_KHR_COMPOSITION_LAYER_CYLINDER_EXTENSION_NAME, haveCylinder ? 1 : 0);

    if (!haveD3D11) {
        SetErr("the OpenXR runtime does not advertise %s, so a D3D11 session is impossible",
               XR_KHR_D3D11_ENABLE_EXTENSION_NAME);
        return false;
    }

    const char* wanted[4];
    uint32_t wantedCount = 0;
    wanted[wantedCount++] = XR_KHR_D3D11_ENABLE_EXTENSION_NAME;
    if (g.cfg.enableD3D12 && haveD3D12) {
        wanted[wantedCount++] = XR_KHR_D3D12_ENABLE_EXTENSION_NAME;
        g.d3d12Requested = true;
        LogLine("XR_KHR_D3D12_enable requested as well (diagnostics only; the session uses D3D11)");
    }
    // Depth swapchain is cleared to flat 1.0f (no scene depth) so creating and clearing a
    // 4044x4044x2 D24S8 buffer every frame wastes ~130 MB/frame of bandwidth.  Keep it
    // opt-in via XRDEPTH=1.
    const char* depthEnv = getenv("XRDEPTH");
    const bool wantDepth = (depthEnv && depthEnv[0] == '1');
    if (haveDepthLayer && wantDepth) {
        wanted[wantedCount++] = XR_KHR_COMPOSITION_LAYER_DEPTH_EXTENSION_NAME;
        g.depthLayerEnabled = true;
    }
    // Optional: only enabled when the runtime lists it, and its absence is never
    // fatal - MonoCylinder then falls back to the Mono quad layer.
    if (haveCylinder) {
        wanted[wantedCount++] = XR_KHR_COMPOSITION_LAYER_CYLINDER_EXTENSION_NAME;
        g.cylinderEnabled = true;
        LogLine("%s listed -> enabled (mode=cyl uses a cylinder layer)",
                XR_KHR_COMPOSITION_LAYER_CYLINDER_EXTENSION_NAME);
    } else {
        g.cylinderEnabled = false;
        LogLine("%s NOT listed -> mode=cyl falls back to the Mono quad layer",
                XR_KHR_COMPOSITION_LAYER_CYLINDER_EXTENSION_NAME);
    }

    XrApplicationInfo app;
    memset(&app, 0, sizeof(app));
    strncpy_s(app.applicationName, sizeof(app.applicationName), "xr_present", _TRUNCATE);
    strncpy_s(app.engineName, sizeof(app.engineName), "xr_present", _TRUNCATE);
    app.applicationVersion = 1;
    app.engineVersion      = 1;
    app.apiVersion         = XR_API_VERSION_1_0;

    XrInstanceCreateInfo ci;
    memset(&ci, 0, sizeof(ci));
    ci.type                   = XR_TYPE_INSTANCE_CREATE_INFO;
    ci.applicationInfo        = app;
    ci.enabledExtensionCount  = wantedCount;
    ci.enabledExtensionNames  = wanted;

    const XrResult r = p_xrCreateInstance(&ci, &g.instance);
    if (XR_FAILED(r) || g.instance == XR_NULL_HANDLE) {
        // -2  XR_ERROR_RUNTIME_FAILURE   (what the SteamVR-less loader returns)
        // -51 XR_ERROR_RUNTIME_UNAVAILABLE
        // -35 XR_ERROR_FORM_FACTOR_UNAVAILABLE
        if (r == XR_ERROR_RUNTIME_UNAVAILABLE || r == XR_ERROR_RUNTIME_FAILURE) {
            SetErr("xrCreateInstance -> %s (%d): no OpenXR runtime is reachable. "
                   "Start SteamVR (or another OpenXR runtime) and retry.",
                   ResultName(r), static_cast<int>(r));
        } else {
            SetErr("xrCreateInstance -> %s (%d)", ResultName(r), static_cast<int>(r));
        }
        g.instance = XR_NULL_HANDLE;
        return false;
    }

    XrInstanceProperties ip;
    memset(&ip, 0, sizeof(ip));
    ip.type = XR_TYPE_INSTANCE_PROPERTIES;
    if (p_xrGetInstanceProperties && XR_SUCCEEDED(p_xrGetInstanceProperties(g.instance, &ip))) {
        LogLine("runtime: %s %u.%u.%u", ip.runtimeName,
                XR_VERSION_MAJOR(ip.runtimeVersion),
                XR_VERSION_MINOR(ip.runtimeVersion),
                XR_VERSION_PATCH(ip.runtimeVersion));
    }
    return true;
}

bool LoadInstanceFns()
{
    bool ok = true;

    ok = LoadFn(g.instance, "xrDestroyInstance",          p_xrDestroyInstance)          && ok;
    ok = LoadFn(g.instance, "xrGetInstanceProperties",    p_xrGetInstanceProperties)    && ok;
    ok = LoadFn(g.instance, "xrGetSystem",                p_xrGetSystem)                && ok;
    ok = LoadFn(g.instance, "xrGetSystemProperties",      p_xrGetSystemProperties)      && ok;
    ok = LoadFn(g.instance, "xrEnumerateViewConfigurationViews",
                p_xrEnumerateViewConfigurationViews) && ok;
    ok = LoadFn(g.instance, "xrEnumerateEnvironmentBlendModes",
                p_xrEnumerateEnvironmentBlendModes) && ok;
    ok = LoadFn(g.instance, "xrEnumerateSwapchainFormats", p_xrEnumerateSwapchainFormats) && ok;
    ok = LoadFn(g.instance, "xrCreateSession",            p_xrCreateSession)            && ok;
    ok = LoadFn(g.instance, "xrDestroySession",           p_xrDestroySession)           && ok;
    ok = LoadFn(g.instance, "xrBeginSession",             p_xrBeginSession)             && ok;
    ok = LoadFn(g.instance, "xrEndSession",               p_xrEndSession)               && ok;
    ok = LoadFn(g.instance, "xrCreateReferenceSpace",     p_xrCreateReferenceSpace)     && ok;
    ok = LoadFn(g.instance, "xrDestroySpace",             p_xrDestroySpace)             && ok;
    ok = LoadFn(g.instance, "xrCreateSwapchain",          p_xrCreateSwapchain)          && ok;
    ok = LoadFn(g.instance, "xrDestroySwapchain",         p_xrDestroySwapchain)         && ok;
    ok = LoadFn(g.instance, "xrEnumerateSwapchainImages", p_xrEnumerateSwapchainImages) && ok;
    ok = LoadFn(g.instance, "xrAcquireSwapchainImage",    p_xrAcquireSwapchainImage)    && ok;
    ok = LoadFn(g.instance, "xrWaitSwapchainImage",       p_xrWaitSwapchainImage)       && ok;
    ok = LoadFn(g.instance, "xrReleaseSwapchainImage",    p_xrReleaseSwapchainImage)    && ok;
    ok = LoadFn(g.instance, "xrLocateViews",              p_xrLocateViews)              && ok;
    ok = LoadFn(g.instance, "xrLocateSpace",              p_xrLocateSpace)              && ok;
    ok = LoadFn(g.instance, "xrWaitFrame",                p_xrWaitFrame)                && ok;
    ok = LoadFn(g.instance, "xrBeginFrame",               p_xrBeginFrame)               && ok;
    ok = LoadFn(g.instance, "xrEndFrame",                 p_xrEndFrame)                 && ok;
    ok = LoadFn(g.instance, "xrPollEvent",                p_xrPollEvent)                && ok;
    ok = LoadFn(g.instance, "xrGetD3D11GraphicsRequirementsKHR",
                p_xrGetD3D11GraphicsRequirementsKHR) && ok;

    // Load action entry points (non-fatal if absent on some strange runtime)
    LoadFn(g.instance, "xrStringToPath",                      p_xrStringToPath);
    LoadFn(g.instance, "xrCreateActionSet",                   p_xrCreateActionSet);
    LoadFn(g.instance, "xrCreateAction",                      p_xrCreateAction);
    LoadFn(g.instance, "xrSuggestInteractionProfileBindings", p_xrSuggestInteractionProfileBindings);
    LoadFn(g.instance, "xrAttachSessionActionSets",           p_xrAttachSessionActionSets);
    LoadFn(g.instance, "xrCreateActionSpace",                 p_xrCreateActionSpace);
    LoadFn(g.instance, "xrSyncActions",                       p_xrSyncActions);
    LoadFn(g.instance, "xrGetActionStateBoolean",             p_xrGetActionStateBoolean);
    LoadFn(g.instance, "xrGetActionStateFloat",               p_xrGetActionStateFloat);
    LoadFn(g.instance, "xrGetActionStateVector2f",            p_xrGetActionStateVector2f);
    LoadFn(g.instance, "xrGetActionStatePose",                p_xrGetActionStatePose);
    LoadFn(g.instance, "xrApplyHapticFeedback",               p_xrApplyHapticFeedback);

    // Diagnostics only: which interaction profile is the runtime actually serving?
    // Without this, "the stick does nothing" is indistinguishable from "no binding
    // matched, so every action is inactive".
    LoadFn(g.instance, "xrGetCurrentInteractionProfile",     p_xrGetCurrentInteractionProfile);
    LoadFn(g.instance, "xrPathToString",                      p_xrPathToString);

    if (g.d3d12Requested) {
        LoadFn(g.instance, "xrGetD3D12GraphicsRequirementsKHR",
               p_xrGetD3D12GraphicsRequirementsKHR);   // diagnostics only
    }

    if (!ok) {
        SetErr("the runtime is missing one or more required entry points: %s", g_missingNames);
        return false;
    }
    return true;
}

bool GetSystemAndRequirements()
{
    XrSystemGetInfo sgi;
    memset(&sgi, 0, sizeof(sgi));
    sgi.type       = XR_TYPE_SYSTEM_GET_INFO;
    sgi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;

    XrResult r = p_xrGetSystem(g.instance, &sgi, &g.system);
    if (XR_FAILED(r)) {
        if (r == XR_ERROR_FORM_FACTOR_UNAVAILABLE) {
            SetErr("xrGetSystem -> %s (%d): no head mounted display is available. "
                   "Connect a headset and start SteamVR.", ResultName(r), static_cast<int>(r));
        } else {
            SetErr("xrGetSystem -> %s (%d)", ResultName(r), static_cast<int>(r));
        }
        return false;
    }

    XrSystemProperties sp;
    maxSwapW=maxSwapH=0;
    memset(&sp, 0, sizeof(sp));
    sp.type = XR_TYPE_SYSTEM_PROPERTIES;
    if (XR_SUCCEEDED(p_xrGetSystemProperties(g.instance, g.system, &sp))) {
        maxSwapW=sp.graphicsProperties.maxSwapchainImageWidth;
        maxSwapH=sp.graphicsProperties.maxSwapchainImageHeight;
        LogLine("system '%s' vendor=%u maxSwapchain=%ux%u", sp.systemName, sp.vendorId,
                sp.graphicsProperties.maxSwapchainImageWidth,
                sp.graphicsProperties.maxSwapchainImageHeight);
    }

    XrGraphicsRequirementsD3D11KHR gr;
    memset(&gr, 0, sizeof(gr));
    gr.type = XR_TYPE_GRAPHICS_REQUIREMENTS_D3D11_KHR;
    r = p_xrGetD3D11GraphicsRequirementsKHR(g.instance, g.system, &gr);
    if (XR_FAILED(r)) {
        SetErr("xrGetD3D11GraphicsRequirementsKHR -> %s (%d)", ResultName(r), static_cast<int>(r));
        return false;
    }
    g.adapterLuid = gr.adapterLuid;

    char luid[64];
    PrintLuid(luid, sizeof(luid), gr.adapterLuid);
    LogLine("D3D11 requirement: luid=%s minFeatureLevel=0x%04X", luid,
            static_cast<unsigned>(gr.minFeatureLevel));

    if (g.d3d12Requested && p_xrGetD3D12GraphicsRequirementsKHR) {
        XrGraphicsRequirementsD3D12KHR gr12;
        memset(&gr12, 0, sizeof(gr12));
        gr12.type = XR_TYPE_GRAPHICS_REQUIREMENTS_D3D12_KHR;
        const XrResult r12 = p_xrGetD3D12GraphicsRequirementsKHR(g.instance, g.system, &gr12);
        if (XR_SUCCEEDED(r12)) {
            PrintLuid(luid, sizeof(luid), gr12.adapterLuid);
            LogLine("D3D12 requirement: luid=%s minFeatureLevel=0x%04X", luid,
                    static_cast<unsigned>(gr12.minFeatureLevel));
        } else {
            LogLine("xrGetD3D12GraphicsRequirementsKHR -> %d %s", static_cast<int>(r12),
                    ResultName(r12));
        }
    }

    uint32_t vc = 0;
    r = p_xrEnumerateViewConfigurationViews(g.instance, g.system, g.viewConfig, 0, &vc, nullptr);
    if (XR_FAILED(r) || vc < 2) {
        SetErr("xrEnumerateViewConfigurationViews -> %s (%d), %u view(s); "
               "PRIMARY_STEREO needs two", ResultName(r), static_cast<int>(r), vc);
        return false;
    }

    XrViewConfigurationView vcv[2];
    for (int i = 0; i < 2; ++i) {
        memset(&vcv[i], 0, sizeof(vcv[i]));
        vcv[i].type = XR_TYPE_VIEW_CONFIGURATION_VIEW;
    }
    uint32_t got = 0;
    r = p_xrEnumerateViewConfigurationViews(g.instance, g.system, g.viewConfig, 2, &got, vcv);
    if (XR_FAILED(r) || got < 2) {
        SetErr("xrEnumerateViewConfigurationViews(list) -> %s (%d)",
               ResultName(r), static_cast<int>(r));
        return false;
    }
    g.viewCount = 2;
    LogLine("views: recommended %ux%u and %ux%u",
            vcv[0].recommendedImageRectWidth, vcv[0].recommendedImageRectHeight,
            vcv[1].recommendedImageRectWidth, vcv[1].recommendedImageRectHeight);
    return true;
}

bool EnumerateBlendModes()
{
    uint32_t count = 0;
    XrResult r = p_xrEnumerateEnvironmentBlendModes(g.instance, g.system, g.viewConfig, 0, &count, nullptr);
    if (XR_FAILED(r) || count == 0) {
        LogLine("xrEnumerateEnvironmentBlendModes -> %d %s, using OPAQUE",
                static_cast<int>(r), ResultName(r));
        g.blendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
        return true;
    }

    XrEnvironmentBlendMode* modes =
        static_cast<XrEnvironmentBlendMode*>(calloc(count, sizeof(XrEnvironmentBlendMode)));
    if (!modes) {
        g.blendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
        return true;
    }
    r = p_xrEnumerateEnvironmentBlendModes(g.instance, g.system, g.viewConfig, count, &count, modes);
    if (XR_FAILED(r) || count == 0) {
        free(modes);
        g.blendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
        return true;
    }

    g.blendMode = modes[0];
    for (uint32_t i = 0; i < count; ++i) {
        if (modes[i] == XR_ENVIRONMENT_BLEND_MODE_OPAQUE) { g.blendMode = modes[i]; break; }
    }
    LogLine("blend modes offered=%u, chosen=%d", count, static_cast<int>(g.blendMode));
    free(modes);
    return true;
}

static bool CreateStandaloneDeviceForAdapter(const LUID& wantLuid, ID3D11Device** outDev,
                                             ID3D11DeviceContext** outCtx)
{
    typedef HRESULT (WINAPI* PFN_CreateDXGIFactory1)(REFIID, void**);
    HMODULE dxgiMod = PvrLoadLibrary("dxgi.dll");
    if (!dxgiMod) return false;
    PFN_CreateDXGIFactory1 pCreate = reinterpret_cast<PFN_CreateDXGIFactory1>(
        GetProcAddress(dxgiMod, "CreateDXGIFactory1"));
    IDXGIFactory1* fac = nullptr;
    if (!pCreate || FAILED(pCreate(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&fac))) || !fac) {
        return false;
    }
    IDXGIAdapter1* chosen = nullptr;
    for (UINT i = 0; ; ++i) {
        IDXGIAdapter1* ad = nullptr;
        if (fac->EnumAdapters1(i, &ad) == DXGI_ERROR_NOT_FOUND) break;
        DXGI_ADAPTER_DESC1 desc = {};
        if (SUCCEEDED(ad->GetDesc1(&desc)) && LuidEqual(desc.AdapterLuid, wantLuid)) {
            chosen = ad;
            break;
        }
        ad->Release();
    }
    fac->Release();
    if (!chosen) return false;

    const D3D_FEATURE_LEVEL fls[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
    D3D_FEATURE_LEVEL gotFl = D3D_FEATURE_LEVEL_11_0;
    const HRESULT hr = D3D11CreateDevice(chosen, D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                                         D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                         fls, ARRAYSIZE(fls), D3D11_SDK_VERSION,
                                         outDev, &gotFl, outCtx);
    chosen->Release();
    return SUCCEEDED(hr) && *outDev && *outCtx;
}

// Device: reuse wgc's, else fall back to standalone device for GPU shared textures.
bool StartCaptureAndVerifyAdapter()
{
    g.ownsDevice = false;
    if (!wgc::Started()) {
        if (g.cfg.sourceWindow && wgc::Start(g.cfg.sourceWindow)) {
            g.captureStartedByUs = true;
            g.device  = wgc::Device();
            g.context = wgc::Context();
        } else {
            LogLine("wgc::Start skipped/failed (%s) - creating D3D11 device on runtime adapter for GPU shared path",
                    wgc::LastError());
            if (!CreateStandaloneDeviceForAdapter(g.adapterLuid, &g.device, &g.context)) {
                SetErr("wgc::Start failed (%s) and CreateStandaloneDeviceForAdapter failed", wgc::LastError());
                return false;
            }
            g.ownsDevice = true;
        }
    } else {
        LogLine("wgc capture already running, reusing it");
        g.device  = wgc::Device();
        g.context = wgc::Context();
    }

    if (!g.device || !g.context) {
        SetErr("D3D11 Device()/Context() is null");
        return false;
    }

    IDXGIDevice* dxgiDevice = nullptr;
    HRESULT hr = g.device->QueryInterface(__uuidof(IDXGIDevice),
                                          reinterpret_cast<void**>(&dxgiDevice));
    if (FAILED(hr) || !dxgiDevice) {
        SetErr("ID3D11Device has no IDXGIDevice (hr=0x%08lX)",
               static_cast<unsigned long>(hr));
        return false;
    }
    IDXGIAdapter* adapter = nullptr;
    hr = dxgiDevice->GetAdapter(&adapter);
    dxgiDevice->Release();
    if (FAILED(hr) || !adapter) {
        SetErr("IDXGIDevice::GetAdapter failed (hr=0x%08lX)", static_cast<unsigned long>(hr));
        return false;
    }

    DXGI_ADAPTER_DESC desc;
    memset(&desc, 0, sizeof(desc));
    hr = adapter->GetDesc(&desc);
    adapter->Release();
    if (FAILED(hr)) {
        SetErr("IDXGIAdapter::GetDesc failed (hr=0x%08lX)", static_cast<unsigned long>(hr));
        return false;
    }

    char a[64];
    char b[64];
    PrintLuid(a, sizeof(a), desc.AdapterLuid);
    PrintLuid(b, sizeof(b), g.adapterLuid);
    LogLine("device adapter '%ls' luid=%s / runtime wants luid=%s", desc.Description, a, b);

    if (!LuidEqual(desc.AdapterLuid, g.adapterLuid)) {
        char msg[512];
        _snprintf_s(msg, sizeof(msg), _TRUNCATE, "%ls", desc.Description);
        SetErr("adapter mismatch: wgc's D3D11 device is on LUID %s ('%s') but the runtime "
               "requires LUID %s. Capturing and rendering would go to a different GPU than "
               "the headset is wired to.", a, msg, b);
        return false;
    }
    return true;
}

// Which interaction profile is the runtime actually serving for each hand?  A NONE
// answer means no suggested binding matched, which makes every action inactive -- the
// exact state in which "the thumbstick does nothing" is true even though the code runs.
void LogCtrlInteractionProfiles(const char* why)
{
    if (!g.session || !g_pvrCtrl.ready) return;
    if (!p_xrGetCurrentInteractionProfile || !p_xrPathToString) {
        LogLine("[ctrl] profile (%s): runtime has no xrGetCurrentInteractionProfile", why);
        return;
    }
    for (int h = 0; h < 2; ++h) {
        const char* side = (h == 0) ? "left" : "right";
        XrInteractionProfileState st;
        memset(&st, 0, sizeof(st));
        st.type = XR_TYPE_INTERACTION_PROFILE_STATE;
        if (XR_FAILED(p_xrGetCurrentInteractionProfile(g.session, g_pvrCtrl.handPath[h], &st))) {
            LogLine("[ctrl] profile (%s) %s: query failed", why, side);
            continue;
        }
        if (st.interactionProfile == XR_NULL_PATH) {
            vrTracking.profile(h,"");
            LogLine("[ctrl] profile (%s) %s: NONE - no binding matched, all actions inactive",
                    why, side);
            continue;
        }
        char buf[256] = { 0 };
        uint32_t n = 0;
        if (XR_SUCCEEDED(p_xrPathToString(g.instance, st.interactionProfile,
                                          sizeof(buf) - 1, &n, buf))) {
            vrTracking.profile(h,buf);
            LogLine("[ctrl] profile (%s) %s: %s", why, side, buf);
        } else {
            LogLine("[ctrl] profile (%s) %s: path 0x%llX", why, side,
                    static_cast<unsigned long long>(st.interactionProfile));
        }
    }
}

// Which input components does this runtime actually know for each hand?  Paths are
// resolved by the runtime, so this is the cheapest way to see what a new controller
// (Steam Frame, for instance) exposes before trusting any button table.
void ProbeControllerPaths()
{
    if (!g.instance || !p_xrStringToPath) return;
    static const char* kComps[] = {
        "aim/pose", "grip/pose", "trigger/value", "trigger/click",
        "thumbstick", "thumbstick/click", "trackpad", "trackpad/click",
        "a/click", "b/click", "x/click", "y/click",
        "menu/click", "system/click", "squeeze/click", "select/click",
    };
    for (int h = 0; h < 2; ++h) {
        char line[600] = { 0 };
        size_t used = 0;
        for (size_t i = 0; i < sizeof(kComps) / sizeof(kComps[0]); ++i) {
            char full[160];
            _snprintf_s(full, sizeof(full), _TRUNCATE, "/user/hand/%s/input/%s",
                        h ? "right" : "left", kComps[i]);
            XrPath pth = XR_NULL_PATH;
            if (XR_SUCCEEDED(p_xrStringToPath(g.instance, full, &pth)) && pth != XR_NULL_PATH) {
                const size_t n = strlen(kComps[i]);
                if (used + n + 2 < sizeof(line)) {
                    memcpy(line + used, kComps[i], n);
                    used += n;
                    line[used++] = ' ';
                    line[used] = 0;
                }
            }
        }
        LogLine("[ctrl] %s hand: input paths the runtime knows -> %s",
                h ? "right" : "left", line[0] ? line : "(none)");
    }
}

bool CreateSession()
{
    XrGraphicsBindingD3D11KHR binding;
    memset(&binding, 0, sizeof(binding));
    binding.type   = XR_TYPE_GRAPHICS_BINDING_D3D11_KHR;
    binding.device = g.device;

    XrSessionCreateInfo sci;
    memset(&sci, 0, sizeof(sci));
    sci.type     = XR_TYPE_SESSION_CREATE_INFO;
    sci.next     = &binding;
    sci.systemId = g.system;

    const XrResult r = p_xrCreateSession(g.instance, &sci, &g.session);
    if (XR_FAILED(r)) {
        SetErr("xrCreateSession(D3D11) -> %s (%d)", ResultName(r), static_cast<int>(r));
        g.session = XR_NULL_HANDLE;
        return false;
    }
    LogLine("session created");
    if (PvrInitControllers(g.instance, g.session)) {
        LogLine("controllers: initialized OpenXR hand interaction actions & spaces");
        LogLine("[ctrl] binding suggestions (index,touch,vive,motion,simple) = [%s]  "
                "(0 = accepted by the runtime, negative = rejected)", g_pvrCtrl.suggestLog);
        LogCtrlInteractionProfiles("init");
        ProbeControllerPaths();
    } else {
        LogLine("controllers: initialization skipped or failed (will use gaze fallback)");
    }
    return true;
}

void DestroySpace()
{
    if (g.viewSpace != XR_NULL_HANDLE && p_xrDestroySpace) {
        p_xrDestroySpace(g.viewSpace);
    }
    g.viewSpace = XR_NULL_HANDLE;

    if (g.space != XR_NULL_HANDLE && p_xrDestroySpace) {
        p_xrDestroySpace(g.space);
    }
    g.space = XR_NULL_HANDLE;
}

// The head itself.  The runtime's eye poses are +-IPD apart, so neither eye pose is
// the head; a VIEW reference space is.  Optional: if the runtime refuses it, nothing
// is published and the consumer just sees a missing section.
bool CreateHeadSpace()
{
    if (!g.session || !p_xrCreateReferenceSpace) return false;

    XrReferenceSpaceCreateInfo ci;
    memset(&ci, 0, sizeof(ci));
    ci.type                 = XR_TYPE_REFERENCE_SPACE_CREATE_INFO;
    ci.referenceSpaceType   = XR_REFERENCE_SPACE_TYPE_VIEW;
    ci.poseInReferenceSpace = IdentityPose();

    const XrResult r = p_xrCreateReferenceSpace(g.session, &ci, &g.viewSpace);
    if (XR_SUCCEEDED(r) && g.viewSpace != XR_NULL_HANDLE) {
        LogLine("head space: VIEW created -> published to %s", PVR_HEAD_SHM_NAME);
        return true;
    }
    g.viewSpace = XR_NULL_HANDLE;
    LogLine("xrCreateReferenceSpace(VIEW) -> %d %s (no head pose published)",
            static_cast<int>(r), ResultName(r));
    return false;
}

// STAGE if the runtime offers it, LOCAL otherwise.
bool CreateSpace()
{
    if (!g.session || !p_xrCreateReferenceSpace) return false;

    const XrReferenceSpaceType order[2] = {
        XR_REFERENCE_SPACE_TYPE_STAGE,
        XR_REFERENCE_SPACE_TYPE_LOCAL
    };

    for (int i = 0; i < 2; ++i) {
        XrReferenceSpaceCreateInfo ci;
        memset(&ci, 0, sizeof(ci));
        ci.type                   = XR_TYPE_REFERENCE_SPACE_CREATE_INFO;
        ci.referenceSpaceType     = order[i];
        ci.poseInReferenceSpace   = IdentityPose();

        const XrResult r = p_xrCreateReferenceSpace(g.session, &ci, &g.space);
        if (XR_SUCCEEDED(r) && g.space != XR_NULL_HANDLE) {
            g.spaceType = order[i];
            LogLine("reference space: %s",
                    order[i] == XR_REFERENCE_SPACE_TYPE_STAGE ? "STAGE" : "LOCAL");
            g.spaceLogged = true;
            CreateHeadSpace();
            return true;
        }
        LogLine("xrCreateReferenceSpace(%s) -> %d %s",
                order[i] == XR_REFERENCE_SPACE_TYPE_STAGE ? "STAGE" : "LOCAL",
                static_cast<int>(r), ResultName(r));
        g.space = XR_NULL_HANDLE;
    }
    SetErr("no reference space could be created (STAGE and LOCAL both failed)");
    return false;
}

#include "white_gloves.h"
#include "table_debug.h"
static TableDebug tableDebug;
static TablePlay::Play tablePlay;
static EyeMirror eyeMirror;
static bool eyeMirrorSupported=false,deskPrepared=false;
static unsigned deskEyes=0;
static bool tableEnabled(){
    static const bool enabled=GetPrivateProfileIntW(L"table",L"Enabled",1,pvr_path_w(L"frame.ini"))!=0;
    return enabled;
}
// Decide before polling, so Frame and OpenXR reserve the exact same grip edges.
static bool ownsTableGrips(SpatialControl* room){
    if(!room)return false;
    if(!room->status && room->supported==RayGlass)return true;
    if(!tableEnabled())return false;
    if(tableDebug.active || tablePlay.busy())return true;
    if(room->status)return false;
    if(selectionRay(room->supported))return true;
    UiLayout ui={};
    const auto now=GetTickCount64();
    auto owns=[&](UiMailbox* m){
        return m->get(ui,now) && (ui.cardPage || ui.choice[0] || ui.choice[1] || ui.duel);
    };
    return room->screen==Match && (owns(gameUI(room)) || owns(shownUI(room)));
}
void ReleaseColorSwap(ColorSwap& color)
{
    if (color.views) {
        const uint32_t n = color.imageCount * 2u;
        for (uint32_t i = 0; i < n; ++i) {
            if (color.views[i]) color.views[i]->Release();
        }
        free(color.views);
    }
    if (color.handle != XR_NULL_HANDLE && p_xrDestroySwapchain) {
        p_xrDestroySwapchain(color.handle);
    }
    color={};
}

void DestroyColorSwap()
{
    gloves.release();
    ReleaseColorSwap(g.color);
}

void DestroyDepthSwap()
{
    if (g.depth.views) {
        const uint32_t n = g.depth.imageCount * 2u;
        for (uint32_t i = 0; i < n; ++i) {
            if (g.depth.views[i]) g.depth.views[i]->Release();
        }
        free(g.depth.views);
        g.depth.views = nullptr;
    }
    if (g.depth.handle != XR_NULL_HANDLE && p_xrDestroySwapchain) {
        p_xrDestroySwapchain(g.depth.handle);
    }
    g.depth.handle     = XR_NULL_HANDLE;
    g.depth.imageCount = 0;
    g.depth.width      = 0;
    g.depth.height     = 0;
    g.depth.format     = 0;
}

bool EnumerateFormats(int64_t** out, uint32_t* outCount)
{
    uint32_t count = 0;
    XrResult r = p_xrEnumerateSwapchainFormats(g.session, 0, &count, nullptr);
    if (XR_FAILED(r) || count == 0) {
        SetErr("xrEnumerateSwapchainFormats -> %s (%d), %u format(s)",
               ResultName(r), static_cast<int>(r), count);
        return false;
    }
    int64_t* list = static_cast<int64_t*>(calloc(count, sizeof(int64_t)));
    if (!list) {
        SetErr("out of memory listing swapchain formats");
        return false;
    }
    r = p_xrEnumerateSwapchainFormats(g.session, count, &count, list);
    if (XR_FAILED(r)) {
        free(list);
        SetErr("xrEnumerateSwapchainFormats(list) -> %s (%d)", ResultName(r), static_cast<int>(r));
        return false;
    }

    char line[512] = { 0 };
    for (uint32_t i = 0; i < count && i < 12; ++i) {
        strncat(line, FormatName(list[i]), sizeof(line) - strlen(line) - 1);
        if (i + 1 < count) strncat(line, " ", sizeof(line) - strlen(line) - 1);
    }
    LogLine("swapchain formats (%u): %s", count, line);

    *out      = list;
    *outCount = count;
    return true;
}

bool ContainsFormat(const int64_t* list, uint32_t count, int64_t want)
{
    for (uint32_t i = 0; i < count; ++i) {
        if (list[i] == want) return true;
    }
    return false;
}

bool PickColorFormat(const int64_t* list, uint32_t count, int64_t* out)
{
    const int64_t preference[4] = {
        static_cast<int64_t>(DXGI_FORMAT_R8G8B8A8_UNORM_SRGB),
        static_cast<int64_t>(DXGI_FORMAT_B8G8R8A8_UNORM_SRGB),
        static_cast<int64_t>(DXGI_FORMAT_R8G8B8A8_UNORM),
        static_cast<int64_t>(DXGI_FORMAT_B8G8R8A8_UNORM)
    };
    for (int i = 0; i < 4; ++i) {
        if (ContainsFormat(list, count, preference[i])) {
            *out = preference[i];
            return true;
        }
    }
    return false;
}

bool PickDepthFormat(const int64_t* list, uint32_t count, int64_t* out)
{
    const int64_t preference[3] = {
        static_cast<int64_t>(DXGI_FORMAT_D24_UNORM_S8_UINT),
        static_cast<int64_t>(DXGI_FORMAT_D32_FLOAT),
        static_cast<int64_t>(DXGI_FORMAT_D16_UNORM)
    };
    for (int i = 0; i < 3; ++i) {
        if (ContainsFormat(list, count, preference[i])) {
            *out = preference[i];
            return true;
        }
    }
    return false;
}

bool CreateColorSwapchain(ColorSwap& color, int64_t format, uint32_t w, uint32_t h)
{
    XrSwapchainCreateInfo ci;
    memset(&ci, 0, sizeof(ci));
    ci.type        = XR_TYPE_SWAPCHAIN_CREATE_INFO;
    ci.usageFlags  = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
    ci.format      = format;
    ci.sampleCount = 1;
    ci.width       = w;
    ci.height      = h;
    ci.faceCount   = 1;
    ci.arraySize   = 2;   // one slice per eye
    ci.mipCount    = 1;

    if(&color==&g.color)ci.usageFlags|=XR_SWAPCHAIN_USAGE_TRANSFER_SRC_BIT;
    XrResult r = p_xrCreateSwapchain(g.session, &ci, &color.handle);
    if(&color==&g.color){
        eyeMirrorSupported=XR_SUCCEEDED(r);
        // A dimension limit requires the smaller eye extent, not different usage flags.
        if(!eyeMirrorSupported && r!=XR_ERROR_LIMIT_REACHED){
            ci.usageFlags&=~XR_SWAPCHAIN_USAGE_TRANSFER_SRC_BIT;
            r=p_xrCreateSwapchain(g.session,&ci,&color.handle);
        }
    }
    if (XR_FAILED(r)) {
        color.handle = XR_NULL_HANDLE;
        SetErr("xrCreateSwapchain(color %s %ux%u) -> %s (%d)",
               FormatName(format), w, h, ResultName(r), static_cast<int>(r));
        return false;
    }
    color.format     = format;
    color.width      = w;
    color.height     = h;
    color.imageCount = 0;

    uint32_t count = 0;
    r = p_xrEnumerateSwapchainImages(color.handle, 0, &count, nullptr);
    if (XR_FAILED(r) || count == 0) {
        SetErr("xrEnumerateSwapchainImages(color) -> %s (%d), %u image(s)",
               ResultName(r), static_cast<int>(r), count);
        return false;
    }

    XrSwapchainImageD3D11KHR* images =
        static_cast<XrSwapchainImageD3D11KHR*>(calloc(count, sizeof(XrSwapchainImageD3D11KHR)));
    if (!images) {
        SetErr("out of memory for swapchain images");
        return false;
    }
    for (uint32_t i = 0; i < count; ++i) images[i].type = XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR;

    r = p_xrEnumerateSwapchainImages(color.handle, count, &count,
                                     reinterpret_cast<XrSwapchainImageBaseHeader*>(images));
    if (XR_FAILED(r)) {
        free(images);
        SetErr("xrEnumerateSwapchainImages(color, list) -> %s (%d)",
               ResultName(r), static_cast<int>(r));
        return false;
    }

    color.views = static_cast<ID3D11RenderTargetView**>(calloc(count * 2u, sizeof(ID3D11RenderTargetView*)));
    if (!color.views) {
        free(images);
        SetErr("out of memory for render target views");
        return false;
    }

    color.imageCount = count; // allow release of partially created views on retry
    for (uint32_t i = 0; i < count; ++i) {
        for (uint32_t eye = 0; eye < 2; ++eye) {
            D3D11_RENDER_TARGET_VIEW_DESC rd = {};
            rd.Format                         = static_cast<DXGI_FORMAT>(format);
            rd.ViewDimension                  = D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
            rd.Texture2DArray.MipSlice        = 0;
            rd.Texture2DArray.FirstArraySlice = eye;
            rd.Texture2DArray.ArraySize       = 1;
            HRESULT hr = g.device->CreateRenderTargetView(images[i].texture, &rd,
                                                          &color.views[i * 2u + eye]);
            if (FAILED(hr)) {
                free(images);
                SetErr("CreateRenderTargetView(color image %u slice %u) hr=0x%08lX",
                       i, eye, static_cast<unsigned long>(hr));
                return false;
            }
        }
    }
    free(images);
    LogLine("color swapchain: %ux%u %s arraySize=2 images=%u",
            w, h, FormatName(format), count);
    return true;
}

bool CreateDepthSwapchain(int64_t format, uint32_t w, uint32_t h)
{
    XrSwapchainCreateInfo ci;
    memset(&ci, 0, sizeof(ci));
    ci.type        = XR_TYPE_SWAPCHAIN_CREATE_INFO;
    ci.usageFlags  = XR_SWAPCHAIN_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    ci.format      = format;
    ci.sampleCount = 1;
    ci.width       = w;
    ci.height      = h;
    ci.faceCount   = 1;
    ci.arraySize   = 2;
    ci.mipCount    = 1;

    XrResult r = p_xrCreateSwapchain(g.session, &ci, &g.depth.handle);
    if (XR_FAILED(r)) {
        g.depth.handle = XR_NULL_HANDLE;
        SetErr("xrCreateSwapchain(depth %s %ux%u) -> %s (%d)",
               FormatName(format), w, h, ResultName(r), static_cast<int>(r));
        return false;
    }
    g.depth.format     = format;
    g.depth.width      = w;
    g.depth.height     = h;
    g.depth.imageCount = 0;

    uint32_t count = 0;
    r = p_xrEnumerateSwapchainImages(g.depth.handle, 0, &count, nullptr);
    if (XR_FAILED(r) || count == 0) {
        SetErr("xrEnumerateSwapchainImages(depth) -> %s (%d), %u image(s)",
               ResultName(r), static_cast<int>(r), count);
        return false;
    }

    XrSwapchainImageD3D11KHR* images =
        static_cast<XrSwapchainImageD3D11KHR*>(calloc(count, sizeof(XrSwapchainImageD3D11KHR)));
    if (!images) {
        SetErr("out of memory for depth swapchain images");
        return false;
    }
    for (uint32_t i = 0; i < count; ++i) images[i].type = XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR;

    r = p_xrEnumerateSwapchainImages(g.depth.handle, count, &count,
                                     reinterpret_cast<XrSwapchainImageBaseHeader*>(images));
    if (XR_FAILED(r)) {
        free(images);
        SetErr("xrEnumerateSwapchainImages(depth, list) -> %s (%d)",
               ResultName(r), static_cast<int>(r));
        return false;
    }

    g.depth.views = static_cast<ID3D11DepthStencilView**>(calloc(count * 2u, sizeof(ID3D11DepthStencilView*)));
    if (!g.depth.views) {
        free(images);
        SetErr("out of memory for depth stencil views");
        return false;
    }

    g.depth.imageCount = count;
    for (uint32_t i = 0; i < count; ++i) {
        for (uint32_t eye = 0; eye < 2; ++eye) {
            D3D11_DEPTH_STENCIL_VIEW_DESC dd = {};
            dd.Format                         = static_cast<DXGI_FORMAT>(format);
            dd.ViewDimension                  = D3D11_DSV_DIMENSION_TEXTURE2DARRAY;
            dd.Texture2DArray.MipSlice        = 0;
            dd.Texture2DArray.FirstArraySlice = eye;
            dd.Texture2DArray.ArraySize       = 1;
            HRESULT hr = g.device->CreateDepthStencilView(images[i].texture, &dd,
                                                          &g.depth.views[i * 2u + eye]);
            if (FAILED(hr)) {
                free(images);
                SetErr("CreateDepthStencilView(depth image %u slice %u) hr=0x%08lX",
                       i, eye, static_cast<unsigned long>(hr));
                return false;
            }
        }
    }
    free(images);
    LogLine("depth swapchain: %ux%u %s arraySize=2 images=%u",
            w, h, FormatName(format), count);
    return true;
}

// ---------------------------------------------------------------------------
// World-space HUD panel: creation, GDI drawing, upload, submission, dump
// ---------------------------------------------------------------------------

// Monotonic milliseconds.  GetTickCount64 is too coarse (15.6 ms) to measure a
// frame interval, so the interval accumulator uses the performance counter.
double QpcMs()
{
    static LARGE_INTEGER freq = { { 0 } };
    if (freq.QuadPart == 0) {
        if (!QueryPerformanceFrequency(&freq) || freq.QuadPart == 0) {
            freq.QuadPart = 1;
        }
    }
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) * 1000.0 / static_cast<double>(freq.QuadPart);
}

// Config::panelEnabled can be overridden without a rebuild:
//   XRPANEL=0 / off / no  -> off, regardless of the flag
//   XRPANEL=1 / on  / yes -> on,  regardless of the flag
// Unset or anything else keeps the flag.  A run with the panel off therefore
// allocates nothing and submits exactly the layers it submitted before.
bool PanelSwitchedOn(bool requested)
{
    char buf[16] = { 0 };
    const DWORD n = GetEnvironmentVariableA("XRPANEL", buf, sizeof(buf) - 1);
    if (n == 0 || n >= sizeof(buf)) return requested;

    if (buf[0] == '0' || _stricmp(buf, "off") == 0 || _stricmp(buf, "no") == 0 ||
        _stricmp(buf, "false") == 0) {
        return false;
    }
    if (buf[0] == '1' || _stricmp(buf, "on") == 0 || _stricmp(buf, "yes") == 0 ||
        _stricmp(buf, "true") == 0) {
        return true;
    }
    return requested;
}

bool PanelFormatIsRgba(int64_t format)
{
    return format == static_cast<int64_t>(DXGI_FORMAT_R8G8B8A8_UNORM) ||
           format == static_cast<int64_t>(DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
}

bool PickPanelFormat(const int64_t* list, uint32_t count, int64_t* out)
{
    const DXGI_FORMAT pref[4] = {
        DXGI_FORMAT_B8G8R8A8_UNORM,
        DXGI_FORMAT_B8G8R8A8_UNORM_SRGB,
        DXGI_FORMAT_R8G8B8A8_UNORM,
        DXGI_FORMAT_R8G8B8A8_UNORM_SRGB
    };
    for (int i = 0; i < 4; ++i) {
        const int64_t want = static_cast<int64_t>(pref[i]);
        if (ContainsFormat(list, count, want)) {
            *out = want;
            return true;
        }
    }
    return false;
}

void DestroyPanel()
{
    PanelSwap& p = g.panel;

    if (p.dc) {
        if (p.oldDib) SelectObject(p.dc, p.oldDib);
        p.oldDib = nullptr;
        if (p.dib) DeleteObject(p.dib);
        p.dib = nullptr;
        if (p.fontTitle) DeleteObject(p.fontTitle);
        if (p.fontLine)  DeleteObject(p.fontLine);
        if (p.fontSmall) DeleteObject(p.fontSmall);
        p.fontTitle = p.fontLine = p.fontSmall = nullptr;
        DeleteDC(p.dc);
        p.dc = nullptr;
    }
    p.bits = nullptr;

    free(p.swz);
    p.swz = nullptr;

    if (p.texRtv) { p.texRtv->Release(); p.texRtv = nullptr; }
    if (p.tex)    { p.tex->Release();    p.tex = nullptr; }

    if (p.imageRtvs) {
        for (uint32_t i = 0; i < p.imageCount; ++i) {
            if (p.imageRtvs[i]) p.imageRtvs[i]->Release();
        }
        free(p.imageRtvs);
        p.imageRtvs = nullptr;
    }
    if (p.images) {
        free(p.images);          // the textures belong to the swapchain
        p.images = nullptr;
    }
    if (p.handle != XR_NULL_HANDLE && p_xrDestroySwapchain) {
        p_xrDestroySwapchain(p.handle);
    }
    p.handle     = XR_NULL_HANDLE;
    p.imageCount = 0;
    p.format     = 0;
    p.prepared   = false;
}

// Creates the panel swapchain (its own, never the eye swapchain), the texture the
// HUD is drawn into, and the GDI surface.  Returns false with the reason in
// g_lastError; the caller decides whether that is fatal.

// ---------------------------------------------------------------------------
// backdrop: a still of the real in-game scene, hung behind everything else.
//
// A quad layer can only show a swapchain image, so the picture gets its own
// swapchain and is uploaded into each of its images once.  The point is to put the
// actual 3D gameplay view behind the menu (the menu has no world of its own: with
// Slate redirected the element texture comes out flat grey).
// ---------------------------------------------------------------------------
struct Backdrop
{
    bool      requested = false;
    bool      prepared  = false;
    XrSwapchain handle  = XR_NULL_HANDLE;
    int64_t   format    = 0;
    uint32_t  w         = 0;
    uint32_t  h         = 0;
    uint32_t  imageCount = 0;
    ID3D11Texture2D** images = nullptr;
    unsigned char*    pixels = nullptr;      // BGRA, top-down
    wchar_t   path[MAX_PATH] = { 0 };
    bool      submitLogged = false;
    float     widthM    = 12.0f;
    float     distM     = 4.0f;
    unsigned int submits = 0;
    bool      sUploadedAny = false;
    uint32_t  sUploadedIndex = 0;
};
static Backdrop g_back[2];      // [0] = left eye, [1] = right eye (a real stereo pair)

// Reads a 32-bit BI_RGB BMP into a top-down BGRA buffer.
static bool LoadBmpBgra(const wchar_t* path, unsigned char** out, uint32_t* ow, uint32_t* oh)
{
    FILE* f = _wfopen(path, L"rb");
    if (!f) return false;

    BITMAPFILEHEADER fh;
    BITMAPINFOHEADER ih;
    if (fread(&fh, sizeof(fh), 1, f) != 1 || fread(&ih, sizeof(ih), 1, f) != 1) {
        fclose(f);
        return false;
    }
    if (fh.bfType != 0x4D42 || ih.biBitCount != 32 || ih.biCompression != BI_RGB ||
        ih.biWidth <= 0 || ih.biHeight == 0) {
        fclose(f);
        return false;
    }
    const uint32_t w = static_cast<uint32_t>(ih.biWidth);
    const uint32_t h = static_cast<uint32_t>(ih.biHeight < 0 ? -ih.biHeight : ih.biHeight);
    const size_t rowBytes = static_cast<size_t>(w) * 4u;

    unsigned char* px = static_cast<unsigned char*>(malloc(rowBytes * h));
    if (!px) { fclose(f); return false; }
    if (fseek(f, static_cast<long>(fh.bfOffBits), SEEK_SET) != 0 ||
        fread(px, rowBytes, h, f) != h) {
        free(px);
        fclose(f);
        return false;
    }
    fclose(f);

    if (ih.biHeight > 0) {               // bottom-up: flip into top-down order
        unsigned char* tmp = static_cast<unsigned char*>(malloc(rowBytes));
        if (tmp) {
            for (uint32_t y = 0; y < h / 2; ++y) {
                unsigned char* a = px + y * rowBytes;
                unsigned char* b = px + (h - 1u - y) * rowBytes;
                memcpy(tmp, a, rowBytes);
                memcpy(a, b, rowBytes);
                memcpy(b, tmp, rowBytes);
            }
            free(tmp);
        }
    }
    *out = px;
    *ow  = w;
    *oh  = h;
    return true;
}

static bool PrepareBackdrop(int which)
{
    Backdrop& b = g_back[which & 1];
    if (!LoadBmpBgra(b.path, &b.pixels, &b.w, &b.h)) {
        SetErr("backdrop: cannot read %ls as a 32-bit BMP", b.path);
        return false;
    }

    int64_t* formats = nullptr;
    uint32_t formatCount = 0;
    if (!EnumerateFormats(&formats, &formatCount)) return false;
    int64_t format = 0;
    const bool haveFormat = PickPanelFormat(formats, formatCount, &format);
    free(formats);
    if (!haveFormat) {
        SetErr("backdrop: no 8-bit BGRA/RGBA swapchain format in the runtime's list");
        return false;
    }

    XrSwapchainCreateInfo ci;
    memset(&ci, 0, sizeof(ci));
    ci.type        = XR_TYPE_SWAPCHAIN_CREATE_INFO;
    ci.usageFlags  = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
    ci.format      = format;
    ci.sampleCount = 1;
    ci.width       = b.w;
    ci.height      = b.h;
    ci.faceCount   = 1;
    ci.arraySize   = 1;
    ci.mipCount    = 1;

    XrResult r = p_xrCreateSwapchain(g.session, &ci, &b.handle);
    if (XR_FAILED(r)) {
        b.handle = XR_NULL_HANDLE;
        SetErr("backdrop: xrCreateSwapchain(%ux%u) -> %s (%d)", b.w, b.h,
               ResultName(r), static_cast<int>(r));
        return false;
    }
    b.format = format;

    uint32_t count = 0;
    r = p_xrEnumerateSwapchainImages(b.handle, 0, &count, nullptr);
    if (XR_FAILED(r) || count == 0) {
        SetErr("backdrop: xrEnumerateSwapchainImages -> %s (%d)", ResultName(r),
               static_cast<int>(r));
        return false;
    }
    XrSwapchainImageD3D11KHR* images =
        static_cast<XrSwapchainImageD3D11KHR*>(calloc(count, sizeof(XrSwapchainImageD3D11KHR)));
    if (!images) { SetErr("backdrop: out of memory"); return false; }
    for (uint32_t i = 0; i < count; ++i) images[i].type = XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR;
    r = p_xrEnumerateSwapchainImages(b.handle, count, &count,
                                     reinterpret_cast<XrSwapchainImageBaseHeader*>(images));
    if (XR_FAILED(r)) {
        free(images);
        SetErr("backdrop: xrEnumerateSwapchainImages(list) -> %s (%d)", ResultName(r),
               static_cast<int>(r));
        return false;
    }
    b.images = static_cast<ID3D11Texture2D**>(calloc(count, sizeof(ID3D11Texture2D*)));
    for (uint32_t i = 0; i < count; ++i) b.images[i] = images[i].texture;
    free(images);
    b.imageCount = count;

    b.widthM = 12.0f;
    b.distM  = 4.0f;
    LogLine("backdrop: %ls loaded as %ux%u BGRA, swapchain %s images=%u, quad %.2f x %.2f m at %.2f m",
            b.path, b.w, b.h, FormatName(b.format), b.imageCount,
            static_cast<double>(b.widthM),
            static_cast<double>(b.widthM * static_cast<float>(b.h) / static_cast<float>(b.w)),
            static_cast<double>(b.distM));
    return true;
}

static void DestroyBackdrop()
{
  for (int i = 0; i < 2; ++i) {
    Backdrop& b = g_back[i];
    if (b.handle != XR_NULL_HANDLE && p_xrDestroySwapchain) {
        p_xrDestroySwapchain(b.handle);
    }
    b.handle = XR_NULL_HANDLE;
    if (b.images) { free(b.images); b.images = nullptr; }
    if (b.pixels) { free(b.pixels); b.pixels = nullptr; }
    b.prepared = false;
    b.imageCount = 0;
    b.sUploadedAny = false;
  }
}

static void ReleaseSharedTexCache(SharedTexCache& c)
{
    for (int i = 0; i < 2; ++i) {
        if (c.tex[i]) {
            c.tex[i]->Release();
            c.tex[i] = nullptr;
        }
        c.handles[i] = 0;
    }
}

static ID3D11Texture2D* ResolveSharedTex(SharedTexCache& c, uint32_t idx, uint64_t handleVal)
{
    if (!g.device || !handleVal) return nullptr;
    const uint32_t slot = idx & 1u;
    if (c.handles[slot] == handleVal && c.tex[slot]) {
        return c.tex[slot];
    }
    if (c.tex[slot]) {
        c.tex[slot]->Release();
        c.tex[slot] = nullptr;
    }
    c.handles[slot] = 0;

    ID3D11Texture2D* tex = nullptr;
    const HANDLE h = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(handleVal));
    const HRESULT hr = g.device->OpenSharedResource(h, __uuidof(ID3D11Texture2D),
                                                    reinterpret_cast<void**>(&tex));
    if (FAILED(hr) || !tex) {
        return nullptr;
    }
    c.handles[slot] = handleVal;
    c.tex[slot] = tex;
    return tex;
}

static bool closeMenu(){return g_windowPanel && !introScreen;}
static float menuWidth(){return introScreen?2.72f:closeMenu()?1.28f*(vrSettings.values[VrPreferences::MenuScale]*.01f):1.92f;}
static float menuHeight(){return menuWidth()*9/16;}
static UiHit menuFinger;
static bool menuTap=false,vrTabConsumes=false;
// Keep the visible point and the published click in the same frame and space,
// including gaps in the Slate button list and the first frame after a hand swap.
struct MenuRay {
    bool active,hit;
    float u,v;
    RoomPoint end;
    void cast(const RoomBoard& board,RoomPoint start,RoomPoint dir){
        active=true;hit=false;end=start+dir*.8f;
        auto normal=board.right.cross(board.up);
        float slope=dotRoom(dir,normal);
        if(slope>=-.0001f)return;
        float distance=dotRoom(board.center+start*(-1),normal)/slope;
        if(distance<=.05f)return;
        auto pos=start+dir*distance;
        auto delta=pos+board.center*(-1);
        u=.5f+dotRoom(delta,board.right)/menuWidth();
        v=.5f-dotRoom(delta,board.up)/menuHeight();
        hit=u>=0 && u<1 && v>=0 && v<1;
        if(hit)end=pos;
    }
};
static MenuRay menuRay={};
static void EnsurePanelAnchor(PanelSwap& p)
{
    const bool fileReanchor =
        (PvrGetFileAttributes(pvr_path("panel_reanchor")) != INVALID_FILE_ATTRIBUTES);
    if (p.anchorValid && !fileReanchor) return;
    if (fileReanchor) PvrDeleteFile(pvr_path("panel_reanchor"));

    const double nowPanelMs = QpcMs();
    const double qx = g.headQNow[0], qy = g.headQNow[1];
    const double qz = g.headQNow[2], qw = g.headQNow[3];
    const double yaw = atan2(2.0 * (qw * qy + qx * qz),
                             1.0 - 2.0 * (qy * qy + qz * qz));
    const double fx = -sin(yaw), fz = -cos(yaw);

    const double hx = g.headPosValid ? g.headPos[0] : 0.0;
    const double hy = g.headPosValid ? g.headPos[1] : 1.6;
    const double hz = g.headPosValid ? g.headPos[2] : 0.0;

    p.anchorYaw       = static_cast<float>(yaw);
    p.anchorOrigin[0] = static_cast<float>(hx);
    p.anchorOrigin[1] = static_cast<float>(hy);
    p.anchorOrigin[2] = static_cast<float>(hz);

    memset(&p.anchor, 0, sizeof(p.anchor));
    const double distance=closeMenu()?1.10:1.80;
    p.anchor.position.x  = static_cast<float>(hx + fx * distance);
    p.anchor.position.y  = static_cast<float>(hy - (closeMenu()?.11:.05));
    p.anchor.position.z  = static_cast<float>(hz + fz * distance);
    p.anchor.orientation.x = 0.0f;
    p.anchor.orientation.y = static_cast<float>(sin(yaw * 0.5));
    p.anchor.orientation.z = 0.0f;
    p.anchor.orientation.w = static_cast<float>(cos(yaw * 0.5));
    p.anchorAtMs  = nowPanelMs;
    p.anchorValid = true;

    LogLine("panel: ANCHORED yaw %.1f distance %.2f width %.2f height %.2f",
            yaw*57.29577951308232,distance,menuWidth(),menuHeight());
}

// Acquires an image (uploading the picture into it the first time) and fills the quad.
static bool SubmitBackdrop(int which, XrCompositionLayerQuad* out)
{
    Backdrop& b = g_back[which & 1];
    if (!b.prepared || b.handle == XR_NULL_HANDLE || !b.images || g.space == XR_NULL_HANDLE) {
        return false;
    }

    uint32_t index = 0;
    XrSwapchainImageAcquireInfo ai;
    memset(&ai, 0, sizeof(ai));
    ai.type = XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO;
    XrResult r = p_xrAcquireSwapchainImage(b.handle, &ai, &index);
    if (XR_FAILED(r) || index >= b.imageCount) return false;

    XrSwapchainImageWaitInfo wi;
    memset(&wi, 0, sizeof(wi));
    wi.type    = XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO;
    wi.timeout = XR_INFINITE_DURATION;
    r = p_xrWaitSwapchainImage(b.handle, &wi);
    if (XR_FAILED(r)) {
        XrSwapchainImageReleaseInfo ri;
        memset(&ri, 0, sizeof(ri));
        ri.type = XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO;
        p_xrReleaseSwapchainImage(b.handle, &ri);
        return false;
    }

    if (!b.sUploadedAny || b.sUploadedIndex != index) {
        g.context->UpdateSubresource(b.images[index], 0, nullptr, b.pixels,
                                     static_cast<UINT>(b.w) * 4u, 0);
        b.sUploadedAny = true;
        b.sUploadedIndex = index;
    }

    {
        XrSwapchainImageReleaseInfo ri;
        memset(&ri, 0, sizeof(ri));
        ri.type = XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO;
        p_xrReleaseSwapchainImage(b.handle, &ri);
    }

    EnsurePanelAnchor(g.panel);

    memset(out, 0, sizeof(*out));
    out->type           = XR_TYPE_COMPOSITION_LAYER_QUAD;
    out->next           = nullptr;
    out->layerFlags     = 0;
    out->space          = g.space;
    out->eyeVisibility  = (which & 1) ? XR_EYE_VISIBILITY_RIGHT : XR_EYE_VISIBILITY_LEFT;
    out->subImage.swapchain       = b.handle;
    out->subImage.imageArrayIndex = 0;
    out->subImage.imageRect.offset.x = 0;
    out->subImage.imageRect.offset.y = 0;
    out->subImage.imageRect.extent.width  = static_cast<int32_t>(b.w);
    out->subImage.imageRect.extent.height = static_cast<int32_t>(b.h);

    // Place each eye's backdrop quad at the exact asymmetric frustum center and angular
    // extent it was captured with (grow=1.0), anchored around the panel yaw & origin so
    // L/R views fuse instead of overlapping with a ~25-degree divergence.
    const int e = which & 1;
    const float tL = g.fovKnown ? tanf(g.fov[e][0]) : -1.46f;
    const float tR = g.fovKnown ? tanf(g.fov[e][1]) : +1.46f;
    const float tU = g.fovKnown ? tanf(g.fov[e][2]) : +1.05f;
    const float tD = g.fovKnown ? tanf(g.fov[e][3]) : -1.05f;
    const float cx = 0.5f * (tL + tR);
    const float cy = 0.5f * (tU + tD);
    const float D  = b.distM;

    const double yaw  = static_cast<double>(g.panel.anchorYaw);
    const double cyaw = cos(yaw), syaw = sin(yaw);
    const double hx   = static_cast<double>(g.panel.anchorOrigin[0]);
    const double hy   = static_cast<double>(g.panel.anchorOrigin[1]);
    const double hz   = static_cast<double>(g.panel.anchorOrigin[2]);
    const double ex   = g.fovKnown ? static_cast<double>(g.headToEye[e][0]) : 0.0;
    const double ey   = g.fovKnown ? static_cast<double>(g.headToEye[e][1]) : 0.0;
    const double ez   = g.fovKnown ? static_cast<double>(g.headToEye[e][2]) : 0.0;

    const double lx = ex + static_cast<double>(D * cx);
    const double ly = ey + static_cast<double>(D * cy);
    const double lz = ez - static_cast<double>(D);

    out->pose.position.x  = static_cast<float>(hx + cyaw * lx + syaw * lz);
    out->pose.position.y  = static_cast<float>(hy + ly);
    out->pose.position.z  = static_cast<float>(hz - syaw * lx + cyaw * lz);
    out->pose.orientation.x = 0.0f;
    out->pose.orientation.y = static_cast<float>(sin(yaw * 0.5));
    out->pose.orientation.z = 0.0f;
    out->pose.orientation.w = static_cast<float>(cos(yaw * 0.5));
    out->size.width  = D * (tR - tL);
    out->size.height = D * (tU - tD);

    b.submits++;
    if (!b.submitLogged) {
        b.submitLogged = true;
        LogLine("backdrop[%d]: %ux%u yaw=%+.1f pose=(%.2f,%.2f,%.2f) size %.2fx%.2f m cx=%.3f cy=%.3f",
                e, b.w, b.h, yaw * 57.29577951308232,
                static_cast<double>(out->pose.position.x),
                static_cast<double>(out->pose.position.y),
                static_cast<double>(out->pose.position.z),
                static_cast<double>(out->size.width),
                static_cast<double>(out->size.height),
                static_cast<double>(cx), static_cast<double>(cy));
    }
    return true;
}

// Hands the UI back to the game: from here on Slate is drawn into the scene again, which
// means the HUD sits where the game puts it and the UI-distance parallax applies (both
// eyes see it fused at that distance).  The panel is retired for the rest of the session.
static void SwitchToGameplay()
{
    // EXPERIMENT (default off): B:\vr demon\hud_quad makes gameplay keep the UI on the
    // panel quad as a head-relative HUD.  Off by default so a normal session always takes
    // the stable path.
    // ui_frame: keep the game's UI captured (uipipe float mode draws Slate once into its own
    // texture, so the glyphs survive) and let the presenter composite that texture into each
    // eye.  No Slate duplication, and NO second composition layer -- both were proven fatal
    // (glyphs lost / NVIDIA driver crash).  The panel layer stays retired.
    const bool uiInFrameMode =
        (PvrGetFileAttributes(pvr_path("ui_frame")) != INVALID_FILE_ATTRIBUTES);
    if (uiInFrameMode) {
        const char* cfg2 = pvr_path("out/uipipe_cfg.txt");
        FILE* f2 = PvrFopen(cfg2, "rb");
        char keep2[512] = { 0 };
        size_t n2 = 0;
        if (f2) { n2 = fread(keep2, 1, sizeof(keep2) - 1, f2); fclose(f2); }
        keep2[n2] = 0;
        f2 = PvrFopen(cfg2, "wb");
        if (f2) {
            char out2[1024];
            size_t o3 = 0;
            const char* p3 = keep2;
            while (p3 && *p3) {
                const char* eol = strchr(p3, '\n');
                const size_t len = eol ? static_cast<size_t>(eol - p3) : strlen(p3);
                if (!(len >= 8 && _strnicmp(p3, "ui_float", 8) == 0) &&
                    !(len >= 5 && _strnicmp(p3, "panel", 5) == 0) &&
                    !(len >= 4 && _strnicmp(p3, "dump", 4) == 0) &&
                    o3 + len + 48 < sizeof(out2)) {
                    memcpy(out2 + o3, p3, len);
                    o3 += len;
                    out2[o3++] = '\n';
                }
                p3 = eol ? eol + 1 : nullptr;
            }
            static const char tail2[] = "ui_float=1\npanel=1\ndump=0\n";
            memcpy(out2 + o3, tail2, sizeof(tail2) - 1);
            o3 += sizeof(tail2) - 1;
            fwrite(out2, 1, o3, f2);
            fclose(f2);
        }
        g.panel.disabled = true;          // no panel layer: the UI goes into the eye images
        g.panel.hudMode  = false;
        pvr_mode_write(g.headView, 1u);
        PvrDeleteFile(pvr_path("hud_dup"));
        LogLine("mode: GAMEPLAY (ui_frame) - UI captured once, composited into each eye");
        return;
    }

    const bool hudQuad =
        (PvrGetFileAttributes(pvr_path("hud_quad")) != INVALID_FILE_ATTRIBUTES);
    if (hudQuad) {
        g.panel.disabled = false;
        g.panel.hudMode  = true;
        pvr_mode_write(g.headView, 0u);
        LogLine("mode: GAMEPLAY (hud_quad experiment) - UI on the HUD quad");
        return;
    }

    // STABLE PATH.  The HUD-as-quad variant stopped the presenter from submitting frames
    // (publishes stayed at 1) and the game died right after.  Until that is understood,
    // gameplay keeps the original behaviour: panel retires, Slate is duplicated by
    // pukevr.  The readable-UI workaround is panel_hold / the launcher button.
    const char* cfg = pvr_path("out/uipipe_cfg.txt");
    FILE* f = PvrFopen(cfg, "rb");
    char keep[512] = { 0 };
    size_t n = 0;
    if (f) { n = fread(keep, 1, sizeof(keep) - 1, f); fclose(f); }
    keep[n] = 0;

    f = PvrFopen(cfg, "wb");
    if (f) {
        char out[1024];
        size_t o2 = 0;
        const char* p2 = keep;
        while (p2 && *p2) {
            const char* eol = strchr(p2, '\n');
            const size_t len = eol ? static_cast<size_t>(eol - p2) : strlen(p2);
            if (!(len >= 8 && _strnicmp(p2, "ui_float", 8) == 0) &&
                !(len >= 5 && _strnicmp(p2, "panel", 5) == 0) &&
                o2 + len + 32 < sizeof(out)) {
                memcpy(out + o2, p2, len);
                o2 += len;
                out[o2++] = '\n';
            }
            p2 = eol ? eol + 1 : nullptr;
        }
        static const char tail[] = "ui_float=0\npanel=0\ndump=0\n";
        memcpy(out + o2, tail, sizeof(tail) - 1);
        o2 += sizeof(tail) - 1;
        fwrite(out, 1, o2, f);
        fclose(f);
    }

    g.panel.disabled = true;
    g.panel.hudMode  = false;
    pvr_mode_write(g.headView, 1u);
    {
        FILE* hf = PvrFopen(pvr_path("hud_dup"), "wb");
        if (hf) { fwrite("1\n", 1, 2, hf); fclose(hf); }
    }
    LogLine("mode: GAMEPLAY - panel retires, Slate duplicated (stable)");
}

// The exact inverse of SwitchToGameplay(): put the floating panel and the tavern backdrop
// back without restarting the game.  Slate is redirected into our own texture again
// (ui_float=1), the panel is re-enabled and hud_dup is dropped, so the menu shape comes
// back byte-for-byte as it was before the switch.
static void RestoreMenuShape()
{
    const char* cfg = pvr_path("out/uipipe_cfg.txt");
    FILE* f = PvrFopen(cfg, "rb");
    char keep[512] = { 0 };
    size_t n = 0;
    if (f) { n = fread(keep, 1, sizeof(keep) - 1, f); fclose(f); }
    keep[n] = 0;

    f = PvrFopen(cfg, "wb");
    if (f) {
        char out[1024];
        size_t o2 = 0;
        const char* p2 = keep;
        while (p2 && *p2) {
            const char* eol = strchr(p2, '\n');
            const size_t len = eol ? static_cast<size_t>(eol - p2) : strlen(p2);
            if (!(len >= 8 && _strnicmp(p2, "ui_float", 8) == 0) &&
                !(len >= 5 && _strnicmp(p2, "panel", 5) == 0) &&
                !(len >= 4 && _strnicmp(p2, "dump", 4) == 0) &&
                o2 + len + 48 < sizeof(out)) {
                memcpy(out + o2, p2, len);
                o2 += len;
                out[o2++] = '\n';
            }
            p2 = eol ? eol + 1 : nullptr;
        }
        static const char tail[] = "ui_float=1\npanel=1\ndump=0\n";
        memcpy(out + o2, tail, sizeof(tail) - 1);
        o2 += sizeof(tail) - 1;
        fwrite(out, 1, o2, f);
        fclose(f);
    }

    g.panel.disabled = false;
    pvr_mode_write(g.headView, 0u);
    PvrDeleteFile(pvr_path("hud_dup"));
    LogLine("mode: MENU restored on request - ui_float=1 panel=1, hud_dup removed, "
            "SHM gameplayMode=0 (the floating menu and the tavern backdrop are back)");
}

// ---------------------------------------------------------------------------
// "Is the world layer rendering anything?"
// ---------------------------------------------------------------------------
// Non-blocking ping-pong probe: copies 40 pixels to g_probeStage[cur] and reads back
// g_probeStage[cur^1] from the previous probe (500+ ms earlier) with DO_NOT_WAIT.
static ID3D11Texture2D* g_probeStage[2]  = { nullptr, nullptr };
static int              g_probeCur       = 0;
static bool             g_probePrimed[2] = { false, false };
static DXGI_FORMAT      g_probeFmt       = DXGI_FORMAT_UNKNOWN;
static float            g_worldLuma      = -1.0f;   // -1 = not measured yet

static float ProbeWorldLuma(ID3D11Texture2D* src)
{
    if (!src || !g.device || !g.context)
        return g_worldLuma;

    D3D11_TEXTURE2D_DESC srcDesc;
    src->GetDesc(&srcDesc);
    const bool isBgra8 = (srcDesc.Format == DXGI_FORMAT_B8G8R8A8_UNORM ||
                          srcDesc.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB ||
                          srcDesc.Format == DXGI_FORMAT_R8G8B8A8_UNORM ||
                          srcDesc.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
    const bool is10Bit = (srcDesc.Format == DXGI_FORMAT_R10G10B10A2_UNORM);
    if (!isBgra8 && !is10Bit)
        return g_worldLuma;
    if (srcDesc.Width < 9 || srcDesc.Height < 6)
        return g_worldLuma;

    if (g_probeFmt != srcDesc.Format) {
        for (int i = 0; i < 2; ++i) {
            if (g_probeStage[i]) { g_probeStage[i]->Release(); g_probeStage[i] = nullptr; }
            g_probePrimed[i] = false;
        }
        g_probeFmt = srcDesc.Format;
    }

    for (int i = 0; i < 2; ++i) {
        if (!g_probeStage[i]) {
            D3D11_TEXTURE2D_DESC sd;
            memset(&sd, 0, sizeof(sd));
            sd.Width  = 8;
            sd.Height = 5;
            sd.MipLevels = 1;
            sd.ArraySize = 1;
            sd.Format = srcDesc.Format;
            sd.SampleDesc.Count = 1;
            sd.Usage = D3D11_USAGE_STAGING;
            sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            if (FAILED(g.device->CreateTexture2D(&sd, nullptr, &g_probeStage[i])) || !g_probeStage[i]) {
                g_probeStage[i] = nullptr;
                return g_worldLuma;
            }
        }
    }

    const int writeIdx = g_probeCur & 1;
    const int sx[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    const int sy[5] = { 1, 2, 3, 4, 5 };
    for (int j = 0; j < 5; ++j) {
        for (int i = 0; i < 8; ++i) {
            D3D11_BOX box;
            box.left   = static_cast<UINT>((srcDesc.Width  * sx[i]) / 9u);
            box.right  = box.left + 1;
            box.top    = static_cast<UINT>((srcDesc.Height * sy[j]) / 6u);
            box.bottom = box.top + 1;
            box.front  = 0;
            box.back   = 1;
            g.context->CopySubresourceRegion(g_probeStage[writeIdx], 0,
                                             static_cast<UINT>(i), static_cast<UINT>(j),
                                             0, src, 0, &box);
        }
    }
    g_probePrimed[writeIdx] = true;
    g.context->Flush();

    const int readIdx = writeIdx ^ 1;
    g_probeCur = readIdx;
    if (!g_probePrimed[readIdx] || !g_probeStage[readIdx])
        return g_worldLuma;

    D3D11_MAPPED_SUBRESOURCE m;
    memset(&m, 0, sizeof(m));
    const HRESULT hr = g.context->Map(g_probeStage[readIdx], 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m);
    if (FAILED(hr) || !m.pData) {
        return g_worldLuma;
    }

    unsigned long long sum = 0;
    for (int j = 0; j < 5; ++j) {
        const unsigned char* row = static_cast<const unsigned char*>(m.pData) + j * m.RowPitch;
        for (int i = 0; i < 8; ++i) {
            const unsigned char* px = row + i * 4u;
            if (is10Bit) {
                const uint32_t v = *reinterpret_cast<const uint32_t*>(px);
                const unsigned r = (v & 0x3FFu) >> 2;
                const unsigned gch = ((v >> 10) & 0x3FFu) >> 2;
                const unsigned b = ((v >> 20) & 0x3FFu) >> 2;
                sum += (gch * 3u + r + b) >> 2;
            } else {
                sum += (static_cast<unsigned>(px[1]) * 3u + px[0] + px[2]) >> 2;
            }
        }
    }
    g.context->Unmap(g_probeStage[readIdx], 0);
    g_worldLuma = static_cast<float>(sum) / 40.0f;
    return g_worldLuma;
}

bool PreparePanel(int sourceWidth,int sourceHeight)
{
    PanelSwap& p = g.panel;

    int64_t* formats = nullptr;
    uint32_t formatCount = 0;
    if (!EnumerateFormats(&formats, &formatCount)) return false;

    int64_t format = 0;
    const bool haveFormat = PickPanelFormat(formats, formatCount, &format);
    free(formats);
    if (!haveFormat) {
        SetErr("panel: none of B8G8R8A8_UNORM(_SRGB) / R8G8B8A8_UNORM(_SRGB) is in the "
               "runtime's swapchain format list");
        return false;
    }

    XrSwapchainCreateInfo ci;
    memset(&ci, 0, sizeof(ci));
    ci.type        = XR_TYPE_SWAPCHAIN_CREATE_INFO;
    ci.usageFlags  = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
    ci.format      = format;
    ci.sampleCount = 1;
    if(g_windowPanel && sourceWidth>=int(kPanelW) && sourceHeight>=int(kPanelH)){
        const uint32_t width=sourceWidth>3840?3840:sourceWidth;
        const uint32_t height=sourceHeight>2160?2160:sourceHeight;
        if(width<=maxSwapW && height<=maxSwapH){p.width=width;p.height=height;}
    }
    ci.width       = p.width;
    ci.height      = p.height;
    ci.faceCount   = 1;
    ci.arraySize   = 1;      // a quad layer sees one image, not one per eye
    ci.mipCount    = 1;

    XrResult r = p_xrCreateSwapchain(g.session, &ci, &p.handle);
    if(XR_FAILED(r) && (p.width!=kPanelW || p.height!=kPanelH)){
        LogLine("[quality] window panel %ux%u declined (%d), retrying 1080p",p.width,p.height,(int)r);
        ci.width=p.width=kPanelW;ci.height=p.height=kPanelH;
        p.handle=XR_NULL_HANDLE;
        r=p_xrCreateSwapchain(g.session,&ci,&p.handle);
    }
    if (XR_FAILED(r)) {
        p.handle = XR_NULL_HANDLE;
        SetErr("panel: xrCreateSwapchain(%s %ux%u) -> %s (%d)", FormatName(format),
               kPanelW, kPanelH, ResultName(r), static_cast<int>(r));
        return false;
    }
    p.format = format;

    uint32_t count = 0;
    r = p_xrEnumerateSwapchainImages(p.handle, 0, &count, nullptr);
    if (XR_FAILED(r) || count == 0) {
        SetErr("panel: xrEnumerateSwapchainImages -> %s (%d), %u image(s)",
               ResultName(r), static_cast<int>(r), count);
        return false;
    }

    XrSwapchainImageD3D11KHR* images =
        static_cast<XrSwapchainImageD3D11KHR*>(calloc(count, sizeof(XrSwapchainImageD3D11KHR)));
    if (!images) {
        SetErr("panel: out of memory for swapchain images");
        return false;
    }
    for (uint32_t i = 0; i < count; ++i) images[i].type = XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR;

    r = p_xrEnumerateSwapchainImages(p.handle, count, &count,
                                     reinterpret_cast<XrSwapchainImageBaseHeader*>(images));
    if (XR_FAILED(r)) {
        free(images);
        SetErr("panel: xrEnumerateSwapchainImages(list) -> %s (%d)",
               ResultName(r), static_cast<int>(r));
        return false;
    }

    p.images = static_cast<ID3D11Texture2D**>(calloc(count, sizeof(ID3D11Texture2D*)));
    if (!p.images) {
        free(images);
        SetErr("panel: out of memory for the image list");
        return false;
    }
    for (uint32_t i = 0; i < count; ++i) p.images[i] = images[i].texture;
    free(images);
    p.imageCount = count;

    p.imageRtvs = static_cast<ID3D11RenderTargetView**>(calloc(count, sizeof(ID3D11RenderTargetView*)));
    if (p.imageRtvs) {
        for (uint32_t i = 0; i < count; ++i) {
            D3D11_RENDER_TARGET_VIEW_DESC rd = {};
            rd.Format        = static_cast<DXGI_FORMAT>(format);
            rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
            g.device->CreateRenderTargetView(p.images[i], &rd, &p.imageRtvs[i]);
        }
    }

    // The HUD's own texture: B8G8R8A8_UNORM, top-down BGRA, exactly what GDI
    // writes (also bound as RTV for GPU --panel-dump).
    D3D11_TEXTURE2D_DESC td = {};
    td.Width            = kPanelW;
    td.Height           = kPanelH;
    td.MipLevels        = 1;
    td.ArraySize        = 1;
    td.Format           = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage            = D3D11_USAGE_DEFAULT;
    td.BindFlags        = D3D11_BIND_RENDER_TARGET;
    td.CPUAccessFlags   = 0;
    td.MiscFlags        = 0;
    HRESULT hr = g.device->CreateTexture2D(&td, nullptr, &p.tex);
    if (FAILED(hr)) {
        SetErr("panel: CreateTexture2D(%ux%u B8G8R8A8_UNORM) hr=0x%08lX",
               kPanelW, kPanelH, static_cast<unsigned long>(hr));
        return false;
    }
    g.device->CreateRenderTargetView(p.tex, nullptr, &p.texRtv);

    // GDI surface: a 32-bit top-down DIB section, which is BGRA in memory.
    p.dc = CreateCompatibleDC(nullptr);
    if (!p.dc) {
        SetErr("panel: CreateCompatibleDC failed (%lu)", GetLastError());
        return false;
    }
    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth       = static_cast<LONG>(kPanelW);
    bi.bmiHeader.biHeight      = -static_cast<LONG>(kPanelH);   // top-down
    bi.bmiHeader.biPlanes      = 1;
    bi.bmiHeader.biBitCount    = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    p.dib = CreateDIBSection(p.dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!p.dib || !bits) {
        SetErr("panel: CreateDIBSection(%ux%u) failed (%lu)", kPanelW, kPanelH, GetLastError());
        return false;
    }
    p.oldDib = SelectObject(p.dc, p.dib);
    p.bits   = bits;

    p.fontTitle = CreateFontW(-34, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                              DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    p.fontLine  = CreateFontW(-28, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                              DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    p.fontSmall = CreateFontW(-22, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                              DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    if (!p.fontTitle || !p.fontLine || !p.fontSmall) {
        SetErr("panel: CreateFontW failed (%lu)", GetLastError());
        return false;
    }

    if (PanelFormatIsRgba(format)) {
        p.swz = static_cast<unsigned char*>(malloc(static_cast<size_t>(kPanelW) * kPanelH * 4u));
        if (!p.swz) {
            SetErr("panel: out of memory for the RGBA swap buffer");
            return false;
        }
    }

    p.prepared = true;
    LogLine("panel: swapchain %ux%u %s images=%u | texture %ux%u B8G8R8A8_UNORM "
            "| quad pose(head-relative) size=1.600x0.900 m at 1.300 m eye=BOTH layer #2",
            p.width, p.height, FormatName(format), p.imageCount,
            kPanelW, kPanelH);

    _snprintf_s(p.summary, sizeof(p.summary), _TRUNCATE,
                "swapchain %ux%u %s images=%u | texture %ux%u B8G8R8A8_UNORM | "
                "quad anchored at the wearer's eye height, identity orientation, "
                "size=1.600x0.900 m (16:9) at 1.300 m, eyeVisibility=BOTH | own swapchain, "
                "appended after the main layer",
                p.width, p.height, FormatName(format), p.imageCount, kPanelW, kPanelH);
    return true;
}

// Head yaw/pitch straight out of the shared-memory frame: forward = R(q)*(0,0,-1)
// in OpenXR axes (+X right, +Y up, -Z forward), so yaw is + to the right and
// pitch is + upwards.  Returns false when the frame is stale or invalid.
bool PanelHeadAngles(double* yawDeg, double* pitchDeg)
{
    *yawDeg = 0.0;
    *pitchDeg = 0.0;
    if (!g.headView) return false;

    PvrHeadFrame f;
    memset(&f, 0, sizeof(f));
    if (!pvr_head_read(g.headView, &f)) return false;
    if (!f.valid) return false;

    const double x = static_cast<double>(f.q[0]);
    const double y = static_cast<double>(f.q[1]);
    const double z = static_cast<double>(f.q[2]);
    const double w = static_cast<double>(f.q[3]);

    const double fx = -2.0 * (y * w + z * x);
    const double fy =  2.0 * (x * w - z * y);
    const double fz = -1.0 + 2.0 * (x * x + y * y);

    const double kRad2Deg = 57.29577951308232;
    double s = fy;
    if (s >  1.0) s =  1.0;
    if (s < -1.0) s = -1.0;

    *yawDeg   = atan2(fx, -fz) * kRad2Deg;
    *pitchDeg = asin(s) * kRad2Deg;
    return true;
}

// ---------------------------------------------------------------------------
// Reprojection: read back "the pose the game rendered this frame with"
// ---------------------------------------------------------------------------
// pvr_applied.h explains the contract.  In short: the game composes the headset's
// rotation onto its camera and then writes the quaternion it used; this side declares
// it on the projection layer instead of the predicted display pose, which lets the
// OpenXR runtime reproject the head motion that happened after the frame was rendered.
//
// Only the *orientation* is taken.  The runtime's own view pose keeps its position:
// this runtime reports eye positions relative to the head while the head is untracked
// (`flags=0x3`, no POSITION_VALID), so mixing a world-space position from here with
// it would be a translation the image never had.  Rotation is what a head turn costs,
// and that is what is being fixed.
struct AppliedPoseRead
{
    XrQuaternionf q;
    XrVector3f    p;
    int           headPos;     // the game also composed the head position
    double        ageMs;       // age of the record when read
    uint32_t      seq;
};

// why the last ReadAppliedPose() said no -- printed with the 1 Hz [reproj] line so a
// refusal is always a readable fact and never a guess
static char g_apWhy[192] = "not read yet";

bool ReadAppliedPose(AppliedPoseRead* out)
{
    memset(out, 0, sizeof(*out));
    if (!g.headView)
    {
        _snprintf_s(g_apWhy, sizeof(g_apWhy), _TRUNCATE, "the section is not mapped here");
        return false;                       // the section is not mapped (no producer yet)
    }

    PvrAppliedPose a;
    memset(&a, 0, sizeof(a));
    if (!pvr_ap_read(pvr_ap_at(g.headView), &a))
    {
        _snprintf_s(g_apWhy, sizeof(g_apWhy), _TRUNCATE, "seqlock retries exhausted");
        return false;                       // seqlock busy: caller keeps its old behaviour
    }
    if (!pvr_ap_ok(&a))
    {
        _snprintf_s(g_apWhy, sizeof(g_apWhy), _TRUNCATE,
                    "block refused: magic=0x%08X (want 0x%08X) version=%u layout=%u (want %u) "
                    "valid=%u seq=%u",
                    a.magic, PVR_AP_MAGIC, a.version, a.layout,
                    static_cast<unsigned>(sizeof(PvrAppliedPose)), a.valid, a.seq);
        return false;                       // no block / foreign layout / valid==0
    }

    const double nowMs = static_cast<double>(GetTickCount64());
    out->ageMs   = nowMs - static_cast<double>(a.t_ms);
    out->q.x = a.q[0]; out->q.y = a.q[1]; out->q.z = a.q[2]; out->q.w = a.q[3];
    out->p.x = a.p[0]; out->p.y = a.p[1]; out->p.z = a.p[2];
    out->headPos = static_cast<int>(a.headPos);
    out->seq     = a.seq;
    _snprintf_s(g_apWhy, sizeof(g_apWhy), _TRUNCATE, "ok (seq=%u age=%.1f ms)", a.seq, out->ageMs);
    return true;
}

// angle between two orientations, degrees (0 = identical)
static double QuatAngleDeg(const XrQuaternionf& a, const XrQuaternionf& b)
{
    double d = static_cast<double>(a.x) * b.x + static_cast<double>(a.y) * b.y +
               static_cast<double>(a.z) * b.z + static_cast<double>(a.w) * b.w;
    if (d < 0.0) d = -d;                     // q and -q are the same rotation
    if (d > 1.0) d = 1.0;
    return 2.0 * acos(d) * (180.0 / 3.14159265358979323846);
}

void DrawPanelHud()
{
    PanelSwap& p = g.panel;
    if (!p.dc || !p.bits) return;

    // logical -> device now, so nothing below has to change scale
    SetMapMode(p.dc, MM_ANISOTROPIC);
    SetWindowExtEx(p.dc, kPanelLogicalW, kPanelLogicalH, nullptr);
    SetViewportExtEx(p.dc, static_cast<int>(kPanelW), static_cast<int>(kPanelH), nullptr);
    SetViewportOrgEx(p.dc, 0, 0, nullptr);

    const RECT all = { 0, 0, kPanelLogicalW, kPanelLogicalH };
    HBRUSH bg = CreateSolidBrush(RGB(10, 12, 20));
    FillRect(p.dc, &all, bg);
    DeleteObject(bg);

    // Accent bar on the left and a rule under the title: high contrast at 1.2 m.
    RECT bar = { 0, 0, 10, kPanelLogicalH };
    HBRUSH accent = CreateSolidBrush(RGB(0, 190, 255));
    FillRect(p.dc, &bar, accent);
    DeleteObject(accent);

    RECT rule = { 28, 96, kPanelLogicalW - 24, 100 };
    HBRUSH ruleBrush = CreateSolidBrush(RGB(0, 190, 255));
    FillRect(p.dc, &rule, ruleBrush);
    DeleteObject(ruleBrush);

    double yaw = 0.0;
    double pitch = 0.0;
    const bool headOk = PanelHeadAngles(&yaw, &pitch);

    double fps = 0.0;
    if (p.frameMs > 0.0) fps = 1000.0 / p.frameMs;

    wchar_t title[128];
    _snwprintf_s(title, _countof(title), _TRUNCATE,
                 L"XRP HUD PANEL  \u00B7  composition layer 2 of 2");

    wchar_t line2[192];
    if (p.frameMs > 0.0) {
        _snwprintf_s(line2, _countof(line2), _TRUNCATE,
                     L"mode %hs    frames %lld    %.1f ms/frame    %.1f Hz",
                     ModeName(g.cfg.mode), static_cast<long long>(g.frameIndex),
                     p.frameMs, fps);
    } else {
        _snwprintf_s(line2, _countof(line2), _TRUNCATE,
                     L"mode %hs    frames %lld    -- ms/frame    (measuring)",
                     ModeName(g.cfg.mode), static_cast<long long>(g.frameIndex));
    }

    wchar_t line3[192];
    if (headOk) {
        _snwprintf_s(line3, _countof(line3), _TRUNCATE,
                     L"head yaw %+.1f\u00B0   pitch %+.1f\u00B0   (shared memory)",
                     yaw, pitch);
    } else {
        _snwprintf_s(line3, _countof(line3), _TRUNCATE,
                     L"head yaw --   pitch --   (no valid shared-memory frame)");
    }

    wchar_t line4[192];
    _snwprintf_s(line4, _countof(line4), _TRUNCATE,
                 L"quad 1.60 x 0.90 m at 1.30 m   eye BOTH   drawn over the main layer");

    wchar_t line5[224];
    _snwprintf_s(line5, _countof(line5), _TRUNCATE,
                 L"tex %ux%u B8G8R8A8_UNORM   swapchain %hs   xrEndFrame %d (fails %d)",
                 kPanelW, kPanelH, FormatName(p.format),
                 g.endFrameCalls, g.endFrameFails);

    SetBkMode(p.dc, TRANSPARENT);

    SelectObject(p.dc, p.fontTitle);
    SetTextColor(p.dc, RGB(255, 255, 255));
    TextOutW(p.dc, 28, 20, title, static_cast<int>(wcslen(title)));

    SelectObject(p.dc, p.fontLine);
    SetTextColor(p.dc, RGB(0, 235, 255));
    TextOutW(p.dc, 28, 112, line2, static_cast<int>(wcslen(line2)));

    SetTextColor(p.dc, RGB(255, 255, 255));
    TextOutW(p.dc, 28, 200, line3, static_cast<int>(wcslen(line3)));

    SelectObject(p.dc, p.fontSmall);
    SetTextColor(p.dc, RGB(235, 215, 120));
    TextOutW(p.dc, 28, 300, line4, static_cast<int>(wcslen(line4)));

    SetTextColor(p.dc, RGB(190, 200, 215));
    TextOutW(p.dc, 28, 396, line5, static_cast<int>(wcslen(line5)));

    GdiFlush();          // batches are now in the DIB bits
    p.hudDrawn = true;
    p.hudDraws++;
    p.contentGen++;      // tell SubmitPanelLayer these bytes are new
}

// Uploads the DIB bytes into a D3D11 texture.  Both the panel's own texture and
// the acquired swapchain image are 8-bit 4-component, so this is a straight
// UpdateSubResource with a channel swap only when the swapchain is R8G8B8A8.
void UploadPanelBits(ID3D11Texture2D* dst)
{
    PanelSwap& p = g.panel;
    if (!dst || !g.context || !p.bits) return;

    const UINT rowPitch = kPanelW * 4u;
    const D3D11_BOX dib={0,0,0,kPanelW,kPanelH,1};
    if (!p.swz) {
        g.context->UpdateSubresource(dst, 0, &dib, p.bits, rowPitch, 0);
        return;
    }
    const unsigned char* src = static_cast<const unsigned char*>(p.bits);
    const size_t pixels = static_cast<size_t>(kPanelW) * static_cast<size_t>(kPanelH);
    for (size_t i = 0; i < pixels; ++i) {
        const unsigned char* s = src + i * 4u;
        unsigned char* d = p.swz + i * 4u;
        d[0] = s[2];
        d[1] = s[1];
        d[2] = s[0];
        d[3] = s[3];
    }
    g.context->UpdateSubresource(dst, 0, &dib, p.swz, rowPitch, 0);
}

// Rolls the frame interval measurement forward by one frame.  Called for every
// iteration of the loop, not only for submissions, so the panel can report the
// interval of the second that just passed even when the runtime stopped asking
// for frames (a sleeping headset).  frameMs is the mean over the last complete
// one-second window.
void NoteFrameInterval(double nowMs)
{
    PanelSwap& p = g.panel;
    if (p.lastQpcMs > 0.0) {
        const double delta = nowMs - p.lastQpcMs;
        if (delta > 0.0 && delta < 5000.0) {
            p.periodMs += delta;
            p.periodFrames++;
            if (p.periodMs >= 1000.0) {
                p.frameMs = p.periodMs / static_cast<double>(p.periodFrames);
                p.periodMs = 0.0;
                p.periodFrames = 0;
            }
        }
    }
    p.lastQpcMs = nowMs;
}

// 72 Hz head-ray or VR controller ray vs anchored 3D panel intersection + dwell/trigger click
static bool UpdatePanelGaze(PanelSwap& p, float reticleOut[4])
{
    if (!p.anchorValid) return false;

    double ox, oy, oz, fx, fy, fz;
    bool usingController = false;

    if (g_pvrCtrl.ready && g_pvrCtrl.hasAim) {
        ox = g_pvrCtrl.rayOrigin[0];
        oy = g_pvrCtrl.rayOrigin[1];
        oz = g_pvrCtrl.rayOrigin[2];
        fx = g_pvrCtrl.rayDir[0];
        fy = g_pvrCtrl.rayDir[1];
        fz = g_pvrCtrl.rayDir[2];
        usingController = true;
    } else {
        const double qx = g.headQNow[0], qy = g.headQNow[1];
        const double qz = g.headQNow[2], qw = g.headQNow[3];
        fx = -2.0 * (qy * qw + qz * qx);
        fy =  2.0 * (qx * qw - qz * qy);
        fz = -1.0 + 2.0 * (qx * qx + qy * qy);

        ox = g.headPosValid ? static_cast<double>(g.headPos[0]) : 0.0;
        oy = g.headPosValid ? static_cast<double>(g.headPos[1]) : 1.6;
        oz = g.headPosValid ? static_cast<double>(g.headPos[2]) : 0.0;
    }

    const double yaw = static_cast<double>(p.anchorYaw);
    const double nx  = sin(yaw), nz = cos(yaw);       // panel front normal
    const double ux  = cos(yaw), uz = -sin(yaw);      // panel right (+U)

    const double denom = fx * nx + fz * nz;
    bool isHit = false;
    int hitX = -1, hitY = -1;
    float normU = 0.0f, normV = 0.0f;

    if(menuRay.active){
        usingController=true;
        isHit=menuRay.hit;
        if(isHit){
            normU=menuRay.u;normV=menuRay.v;
            hitX=int(normU*kPanelW);hitY=int(normV*kPanelH);
        }
    }else if (denom < -1e-4) {
        const double dx = static_cast<double>(p.anchor.position.x) - ox;
        const double dy = static_cast<double>(p.anchor.position.y) - oy;
        const double dz = static_cast<double>(p.anchor.position.z) - oz;
        const double t  = (dx * nx + dz * nz) / denom;
        if (t > 0.05) {
            const double hx = ox + t * fx - static_cast<double>(p.anchor.position.x);
            const double hy = oy + t * fy - static_cast<double>(p.anchor.position.y);
            const double hz = oz + t * fz - static_cast<double>(p.anchor.position.z);
            const double um = hx * ux + hz * uz;
            const double vm = hy;
            normU = 0.5f + static_cast<float>(um / menuWidth());
            normV = 0.5f - static_cast<float>(vm / menuHeight());
            if (normU >= 0.0f && normU <= 1.0f && normV >= 0.0f && normV <= 1.0f) {
                isHit = true;
                hitX = static_cast<int>(normU * static_cast<float>(kPanelW));
                hitY = static_cast<int>(normV * static_cast<float>(kPanelH));
                if (hitX >= static_cast<int>(kPanelW)) hitX = static_cast<int>(kPanelW) - 1;
                if (hitY >= static_cast<int>(kPanelH)) hitY = static_cast<int>(kPanelH) - 1;
            }
        }
    }

    static ULONGLONG touchAt=0;
    static UiHit pressedButton;
    auto age=GetTickCount64()-touchAt;
    if(menuTap){pressedButton=menuFinger;touchAt=GetTickCount64();age=0;}
    if(age<95 && !introScreen && !vrOptions.setup.active)menuFinger=pressedButton;
    if(menuFinger.id){
        frameControls.navigation=false;
        normU=menuFinger.u;normV=menuFinger.v;
        hitX=int(normU*kPanelW);hitY=int(normV*kPanelH);
        isHit=usingController=true;
    }
    if(frameControls.navigation || (vrTabConsumes && !menuFinger.id)) isHit=false;
    const double nowMs = QpcMs();
    float dwellProgress = 0.0f;

    bool manualClicked = false;
    if (g_pvrCtrl.ready) {
        if (g_pvrCtrl.triggerClicked[0] || g_pvrCtrl.triggerClicked[1] ||
            g_pvrCtrl.buttonAClicked[0] || g_pvrCtrl.buttonAClicked[1]) {
            manualClicked = true;
        }
    }

    if (isHit) {
        p.lastHitX = hitX;
        p.lastHitY = hitY;

        if (menuTap || (manualClicked && age>=240)) {
            if(!menuTap)pressedButton={};
            p.clickCount++;
            dwellProgress = 1.0f;
            LogLine("[vr_ui] panel click #%u at (%d, %d)",
                    p.clickCount, hitX, hitY);
        }

        if (reticleOut) {
            reticleOut[0] = normU;
            reticleOut[1] = normV;
            reticleOut[2] = (menuRay.active || menuFinger.id) ? 0.f : usingController ? 0.016f : 0.012f;
            reticleOut[3] = 0.0f;
        }
    } else {
        p.lastHitX = -1;
        p.lastHitY = -1;
        // When navigating the menu with thumbstick (ray off-panel), Button A still confirms via Enter.
        if (manualClicked && age>=240 && (!menuRay.active || frameControls.navigation ||
                g_pvrCtrl.buttonAClicked[0] || g_pvrCtrl.buttonAClicked[1])) {
            PvrSendKeyPress(VK_RETURN, g.cfg.sourceWindow);
            LogLine("[vr_ui] MANUAL CONTROLLER BUTTON A -> VK_RETURN (off-panel confirm)");
        }
    }

    if (g.headView) {
        float stickX = g_pvrCtrl.ready ? g_pvrCtrl.thumbstick[0].x : 0.0f;
        float stickY = g_pvrCtrl.ready ? g_pvrCtrl.thumbstick[0].y : 0.0f;
        uint32_t btnMask = 0;
        if (g_pvrCtrl.ready) {
            if (g_pvrCtrl.buttonADown[0] || g_pvrCtrl.buttonADown[1]) btnMask |= 1;
            if (g_pvrCtrl.buttonBDown[0] || g_pvrCtrl.buttonBDown[1]) btnMask |= 2;
        }
        pvr_aim_publish(pvr_aim_at(g.headView), frameControls.navigation ? 0u : 1u, isHit ? 1 : 0,
                        hitX, hitY, dwellProgress, p.clickCount, GetTickCount64(), normU, normV,
                        stickX, stickY, btnMask,pressedButton.id);
    }
    return isHit;
}

// The UI aim/click state computed once per frame in the render loop, then consumed by
// SubmitPanelLayer.  Keeping it out of the submit path is what makes the controller
// cursor move and the trigger fire even on frames where the panel upload is skipped.
static float g_panelReticle[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
static bool  g_panelGazeHit    = false;
static unsigned long long g_panelStale = 0;   // frames where the panel could not be redrawn
static ID3D11Texture2D*    g_panelLastUi = nullptr;  // last texture we could draw
static unsigned long long g_panelReuse = 0;   // frames that reused it
static unsigned long long g_panelNoPipe = 0;  // frames the pipe gave us nothing
static unsigned long long g_panelAgeBad = 0;  // frames the UI frame was too old/new
static unsigned long long g_panelResolveFail = 0;

// Acquires a panel image, refreshes via GPU shared UI (preferred) or GDI fallback,
// releases the image and fills in the quad layer.

bool SubmitPanelLayer(XrCompositionLayerQuad* out)
{
    PanelSwap& p = g.panel;
    if (!p.enabled || !p.prepared || g.space == XR_NULL_HANDLE) return false;

    const double nowMs = QpcMs();
    const double nowS  = static_cast<double>(GetTickCount64()) / 1000.0;

    ID3D11Texture2D* uiSrc = nullptr;
    PvrPipeState ps;
    memset(&ps, 0, sizeof(ps));
    SetPhase("panel-pipe");
    if (g_windowPanel) {
        uiSrc = wgc::Texture();
        if (!uiSrc) return false;
    } else if (g.headView && pvr_pipe_read(g.headView, &ps) && ps.uiValid) {
        const double uiAge = nowS - ps.uiTimeS;
        const uint32_t uiSlot = ps.uiIdx & 1u;
        if (uiAge >= -1.0 && uiAge <= 2.5 && ps.uiHandles[uiSlot]) {
            SetPhase("panel-tex");
            uiSrc = ResolveSharedTex(g.sharedUi, uiSlot, ps.uiHandles[uiSlot]);
            if (!uiSrc) ++g_panelResolveFail;
        } else {
            ++g_panelAgeBad;
        }
    } else {
        ++g_panelNoPipe;
    }

    // Fall back to the last texture we could draw.  The panel swapchain has several
    // images and the compositor cycles through them: a frame that skips the blit leaves
    // whichever image it acquired holding much older content, so alternating between
    // refreshed and stale images is exactly the flicker that was reported.  Re-drawing
    // the last good texture into every acquired image keeps the rotation consistent.
    if (uiSrc) {
        g_panelLastUi = uiSrc;
    } else if (g_panelLastUi) {
        uiSrc = g_panelLastUi;
        ++g_panelReuse;
    }

    // While running with the game (ui_panel present) and not running --panel-dump,
    // wait cleanly up to 12 s for uipipe GPU UI instead of flashing an opaque GDI card.
    // Config::panelDumpPath is NULL unless --panel-dump was given, so it must be
    // null-checked before being indexed: without this the first panel frame (UI pipe not
    // published yet, so !uiSrc is true) dereferences NULL, the presenter dies, and the
    // launcher then stops the game -- which reads as "PukeVR cannot start the game".
    const bool noDumpRequested = (!g.cfg.panelDumpPath || g.cfg.panelDumpPath[0] == 0);
    if (!uiSrc && !p.gpuSharedUsed && noDumpRequested &&
        PvrGetFileAttributes(pvr_path("ui_panel")) != INVALID_FILE_ATTRIBUTES &&
        (nowMs - p.startWaitMs) < 12000.0) {
        return false;
    }

    SetPhase("panel-anchor");
    EnsurePanelAnchor(p);

    // The gaze/aim update already ran once in the frame loop (g_panelReticle /
    // g_panelGazeHit).  Recomputing it here would double-count manual clicks and would
    // drop the aim update on every frame where this function returns early.
    SetPhase("panel-memcpy");
    float panelReticle[4];
    memcpy(panelReticle, g_panelReticle, sizeof(panelReticle));
    const bool gazeHit = g_panelGazeHit;

    uint32_t index = 0;
    XrSwapchainImageAcquireInfo ai;
    memset(&ai, 0, sizeof(ai));
    ai.type = XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO;

    SetPhase("panel-acquire");
    XrResult r = p_xrAcquireSwapchainImage(p.handle, &ai, &index);
    if (XR_FAILED(r) || index >= p.imageCount) {
        if (!p.failLogged) {
            p.failLogged = true;
            LogLine("panel: xrAcquireSwapchainImage -> %d %s (image %u of %u) - "
                    "submitting without the panel", static_cast<int>(r), ResultName(r),
                    index, p.imageCount);
        }
        return false;
    }

    XrSwapchainImageWaitInfo wi;
    memset(&wi, 0, sizeof(wi));
    wi.type    = XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO;
    wi.timeout = XR_INFINITE_DURATION;
    r = p_xrWaitSwapchainImage(p.handle, &wi);
    if (XR_FAILED(r)) {
        XrSwapchainImageReleaseInfo ri;
        memset(&ri, 0, sizeof(ri));
        ri.type = XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO;
        p_xrReleaseSwapchainImage(p.handle, &ri);
        if (!p.failLogged) {
            p.failLogged = true;
            LogLine("panel: xrWaitSwapchainImage -> %d %s - submitting without the panel",
                    static_cast<int>(r), ResultName(r));
        }
        return false;
    }

    bool gpuDrew = false;
    SetPhase("panel-draw");
    if (uiSrc && p.imageRtvs && p.imageRtvs[index]) {
        const bool dstSrgb = IsSrgbFormat(static_cast<DXGI_FORMAT>(p.format));
        if (EnsureBlitter(g.panelBlit, g.device, g.context) &&
            EnsureSourceSrv(g.panelBlit, uiSrc, dstSrgb)) {
            static const float kFullUv[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
            if (DrawQuad(g.panelBlit, p.imageRtvs[index], nullptr, kFullUv,
                         static_cast<int>(p.width), static_cast<int>(p.height),
                         dstSrgb, gazeHit ? panelReticle : nullptr, !g_windowPanel)) {
                gpuDrew = true;
                if (!p.gpuSharedUsed) {
                    p.gpuSharedUsed = true;
                    if (g_windowPanel) LogLine("panel: window capture active (%dx%d)", wgc::Width(), wgc::Height());
                    else LogLine("panel: GPU shared-texture UI active (%ux%u fmt=%u, alpha=1)",
                            ps.uiW, ps.uiH, ps.uiFmt);
                }
                p.ink = ps.ink;
                p.lastUiFrame = ps.uiFrame;
                p.hudDrawn = true;
                p.uploads++;
            }
        }
    }

    if (!gpuDrew) ++g_panelStale;   // this frame re-submits the previous panel content

    if (!gpuDrew && !p.gpuSharedUsed) {
        if (!p.hudDrawn || nowMs >= p.nextDrawMs) {
            DrawPanelHud();
            UploadPanelBits(p.tex);
            p.nextDrawMs = nowMs + 1000.0;
        }
        if (index < 8u && p.imgGen[index] != p.contentGen) {
            UploadPanelBits(p.images[index]);
            p.imgGen[index] = p.contentGen;
            p.uploads++;
        } else {
            p.uploadSkips++;
        }
    }

    {
        XrSwapchainImageReleaseInfo ri;
        memset(&ri, 0, sizeof(ri));
        ri.type = XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO;
        const XrResult rr = p_xrReleaseSwapchainImage(p.handle, &ri);
        if (XR_FAILED(rr) && !p.failLogged) {
            p.failLogged = true;
            LogLine("panel: xrReleaseSwapchainImage -> %d %s", static_cast<int>(rr),
                    ResultName(rr));
        }
    }

    SetPhase("panel-fill");
    out->type                  = XR_TYPE_COMPOSITION_LAYER_QUAD;
    out->next                  = nullptr;
    out->layerFlags            = !g_windowPanel && (gpuDrew || p.gpuSharedUsed)
                                 ? (XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT |
                                    XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT)
                                 : 0;
    out->space                 = g.space;
    out->eyeVisibility         = XR_EYE_VISIBILITY_BOTH;
    out->subImage.swapchain    = p.handle;
    out->subImage.imageRect.offset.x      = 0;
    out->subImage.imageRect.offset.y      = 0;
    out->subImage.imageRect.extent.width  = static_cast<int32_t>(p.gpuSharedUsed?p.width:kPanelW);
    out->subImage.imageRect.extent.height = static_cast<int32_t>(p.gpuSharedUsed?p.height:kPanelH);
    out->subImage.imageArrayIndex = 0;
    if (p.hudMode) {
        // HUD: the pose was computed and validated in the frame loop.  Nothing is located
        // here -- if it is not valid this frame, no layer is submitted at all.
        if (!g_hudPoseValid) return false;
        out->pose       = g_hudPose;
        out->size.width  = g_hudW;
        out->size.height = g_hudH;
    } else {
        out->pose                  = p.anchor;
        out->size.width=menuWidth();
        out->size.height=menuHeight();
    }

    p.submits++;
    return true;
}

bool WritePanelBmp(const wchar_t* path, const unsigned char* bgra, int w, int h,
                   unsigned long long* inkPixels)
{
    BITMAPFILEHEADER fh;
    memset(&fh, 0, sizeof(fh));
    fh.bfType    = 0x4D42;
    fh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);

    const size_t rowBytes = static_cast<size_t>(w) * 4u;
    const size_t imageBytes = rowBytes * static_cast<size_t>(h);

    BITMAPINFOHEADER ih;
    memset(&ih, 0, sizeof(ih));
    ih.biSize        = sizeof(BITMAPINFOHEADER);
    ih.biWidth       = w;
    ih.biHeight      = -h;          // top-down, the way the DIB is laid out
    ih.biPlanes      = 1;
    ih.biBitCount    = 32;
    ih.biCompression = BI_RGB;
    ih.biSizeImage   = static_cast<DWORD>(imageBytes);
    fh.bfSize        = static_cast<DWORD>(fh.bfOffBits + imageBytes);

    FILE* f = _wfopen(path, L"wb");
    if (!f) return false;
    const bool ok = fwrite(&fh, sizeof(fh), 1, f) == 1
                 && fwrite(&ih, sizeof(ih), 1, f) == 1
                 && fwrite(bgra, 1, imageBytes, f) == imageBytes;
    fclose(f);
    if (!ok) return false;

    // How much of the surface is not the flat background: a blank texture would
    // score 0.  Corner pixel is the background, everything else is drawing.
    if (inkPixels) {
        const unsigned char* refPx = bgra + (static_cast<size_t>(h) - 1u) * rowBytes
                                     + (static_cast<size_t>(w) - 1u) * 4u;
        unsigned long long ink = 0;
        for (size_t i = 0; i < static_cast<size_t>(w) * static_cast<size_t>(h); ++i) {
            const unsigned char* s = bgra + i * 4u;
            if (s[0] != refPx[0] || s[1] != refPx[1] || s[2] != refPx[2]) ink++;
        }
        *inkPixels = ink;
    }
    return true;
}

// Draws the HUD once more (so the dump carries the final counters), reads the
// panel texture back through a staging copy and writes it as a BMP.
bool PanelDumpToFile(const wchar_t* path)
{
    PanelSwap& p = g.panel;
    if (!p.prepared || !p.tex || !g.device || !g.context || !path) return false;

    if (!p.gpuSharedUsed) {
        DrawPanelHud();
        UploadPanelBits(p.tex);
    } else if (p.texRtv && g.panelBlit.srv) {
        static const float kFullUv[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
        DrawQuad(g.panelBlit, p.texRtv, nullptr, kFullUv,
                 static_cast<int>(kPanelW), static_cast<int>(kPanelH),
                 false, nullptr, false);
    }

    D3D11_TEXTURE2D_DESC sd = {};
    sd.Width            = kPanelW;
    sd.Height           = kPanelH;
    sd.MipLevels        = 1;
    sd.ArraySize        = 1;
    sd.Format           = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.Usage            = D3D11_USAGE_STAGING;
    sd.BindFlags        = 0;
    sd.CPUAccessFlags   = D3D11_CPU_ACCESS_READ;

    ID3D11Texture2D* staging = nullptr;
    HRESULT hr = g.device->CreateTexture2D(&sd, nullptr, &staging);
    if (FAILED(hr)) {
        LogLine("panel dump: CreateTexture2D(staging) hr=0x%08lX",
                static_cast<unsigned long>(hr));
        return false;
    }
    g.context->CopyResource(staging, p.tex);

    D3D11_MAPPED_SUBRESOURCE mapped = {};
    hr = g.context->Map(staging, 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(hr)) {
        LogLine("panel dump: Map(staging) hr=0x%08lX", static_cast<unsigned long>(hr));
        staging->Release();
        return false;
    }

    const size_t rowBytes = static_cast<size_t>(kPanelW) * 4u;
    unsigned char* px = static_cast<unsigned char*>(malloc(rowBytes * kPanelH));
    if (!px) {
        g.context->Unmap(staging, 0);
        staging->Release();
        return false;
    }
    for (uint32_t y = 0; y < kPanelH; ++y) {
        const unsigned char* src = static_cast<const unsigned char*>(mapped.pData)
                                   + static_cast<size_t>(y) * mapped.RowPitch;
        memcpy(px + static_cast<size_t>(y) * rowBytes, src, rowBytes);
    }
    g.context->Unmap(staging, 0);
    staging->Release();

    unsigned long long ink = 0;
    const bool ok = WritePanelBmp(path, px, static_cast<int>(kPanelW),
                                  static_cast<int>(kPanelH), &ink);
    unsigned long long hash = 1469598103934665603ull;
    for (size_t i = 0; i < rowBytes * kPanelH; ++i) {
        hash ^= static_cast<unsigned long long>(px[i]);
        hash *= 1099511628211ull;
    }
    free(px);

    _snprintf_s(p.dumpReport, sizeof(p.dumpReport), _TRUNCATE,
                "panel dump %s: %ls | %ux%u B8G8R8A8_UNORM read back from the D3D texture | "
                "%llu of %llu pixels differ from the background | fnv1a64=0x%016llX | "
                "hudDraws=%u",
                ok ? "written" : "FAILED", path, kPanelW, kPanelH, ink,
                static_cast<unsigned long long>(kPanelW) * kPanelH, hash, p.hudDraws);
    LogLine("%s", p.dumpReport);
    return ok;
}

// Keep native SBS pixels when the runtime recommendation would discard
// detail. Bound extra allocation for very large desktops and low-end HMDs.
static uint32_t EyeExtent(uint32_t recommended,uint32_t source,uint32_t maxLeft,
                          uint32_t maxRight,uint32_t systemLimit)
{
    if(!recommended || !maxLeft || !maxRight || !systemLimit)return recommended;
    uint32_t limit=recommended+recommended/4;
    for(auto cap:{maxLeft,maxRight,systemLimit,2560u})if(cap<limit)limit=cap;
    if(source>limit)source=limit;
    return source>recommended?source:recommended;
}

bool CreateSwapchains(int sw,int sh)
{
    int64_t* formats = nullptr;
    uint32_t formatCount = 0;
    if (!EnumerateFormats(&formats, &formatCount)) return false;

    int64_t colorFormat = 0;
    if (!PickColorFormat(formats, formatCount, &colorFormat)) {
        free(formats);
        SetErr("none of the four preferred colour formats is in the runtime's swapchain "
               "format list");
        return false;
    }

    int64_t depthFormat = 0;
    const bool haveDepth = PickDepthFormat(formats, formatCount, &depthFormat);
    free(formats);

    uint32_t w=0,h=0,baseW=0,baseH=0;
    {
        XrViewConfigurationView vcv[2];
        for (int i = 0; i < 2; ++i) {
            memset(&vcv[i], 0, sizeof(vcv[i]));
            vcv[i].type = XR_TYPE_VIEW_CONFIGURATION_VIEW;
        }
        uint32_t got = 0;
        const XrResult r = p_xrEnumerateViewConfigurationViews(g.instance, g.system, g.viewConfig,
                                                              2, &got, vcv);
        if (XR_FAILED(r) || got < 2) {
            SetErr("xrEnumerateViewConfigurationViews(size) -> %s (%d)",
                   ResultName(r), static_cast<int>(r));
            return false;
        }
        baseW=w=vcv[0].recommendedImageRectWidth;
        baseH=h=vcv[0].recommendedImageRectHeight;
        menuLimitW=maxSwapW;menuLimitH=maxSwapH;
        for(const auto& v:vcv){
            if(v.maxImageRectWidth<menuLimitW)menuLimitW=v.maxImageRectWidth;
            if(v.maxImageRectHeight<menuLimitH)menuLimitH=v.maxImageRectHeight;
        }
        if(g.cfg.mode==xrp::Mode::Stereo_SBS && !g.sbsQuad && sw>=2 && sh>0){
            w=EyeExtent(w,(sw+1)/2,vcv[0].maxImageRectWidth,vcv[1].maxImageRectWidth,maxSwapW);
            h=EyeExtent(h,sh,vcv[0].maxImageRectHeight,vcv[1].maxImageRectHeight,maxSwapH);
        }
        LogLine("[quality] capture %dx%d, recommended %ux%u, requested per eye %ux%u",sw,sh,baseW,baseH,w,h);
    }
    if (w == 0 || h == 0) {
        SetErr("the runtime reported a recommended eye size of %ux%u", w, h);
        return false;
    }

    const bool needDepth=haveDepth && g.depthLayerEnabled;
    auto create=[&](){
        return CreateColorSwapchain(g.color,colorFormat,w,h) && (!needDepth || CreateDepthSwapchain(depthFormat,w,h));
    };
    if(!create()){
        if(w==baseW && h==baseH)return false;
        LogLine("[quality] %ux%u failed, retrying recommended eye size %ux%u",w,h,baseW,baseH);
        DestroyDepthSwap();DestroyColorSwap();g_lastError[0]=0;
        w=baseW;h=baseH;
        if(!create())return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Session state machine
// ---------------------------------------------------------------------------

bool BeginSessionInternal()
{
    XrSessionBeginInfo bi;
    memset(&bi, 0, sizeof(bi));
    bi.type                         = XR_TYPE_SESSION_BEGIN_INFO;
    bi.primaryViewConfigurationType = g.viewConfig;

    const XrResult r = p_xrBeginSession(g.session, &bi);
    if (XR_FAILED(r)) {
        SetErr("xrBeginSession -> %s (%d)", ResultName(r), static_cast<int>(r));
        g.fatal = true;
        return false;
    }
    g.sessionBegun = true;
    LogLine("xrBeginSession OK");
    return true;
}

void EndSessionInternal(const char* why)
{
    if (g.sessionBegun && g.session != XR_NULL_HANDLE && p_xrEndSession) {
        const XrResult r = p_xrEndSession(g.session);
        LogLine("xrEndSession (%s) -> %d %s", why, static_cast<int>(r), ResultName(r));
    }
    g.sessionBegun = false;
}

bool RecreateSpaceInternal()
{
    DestroySpace();
    if (!CreateSpace()) {
        LogLine("space recreation failed: %s", g_lastError);
        g.fatal = true;
        return false;
    }
    g.panel.anchorValid = false;
    return true;
}

// Drains the event queue.  Returns true if at least one event was consumed.
bool PumpEvents()
{
    bool consumed = false;

    for (;;) {
        XrEventDataBuffer ev;
        memset(&ev, 0, sizeof(ev));
        ev.type = XR_TYPE_EVENT_DATA_BUFFER;

        const XrResult r = p_xrPollEvent(g.instance, &ev);
        if (r == XR_EVENT_UNAVAILABLE) {
            return consumed;   // the caller sleeps 5 ms when it is not rendering
        }
        if (XR_FAILED(r)) {
            LogLine("xrPollEvent -> %d %s", static_cast<int>(r), ResultName(r));
            if (r == XR_ERROR_SESSION_LOST || r == XR_ERROR_INSTANCE_LOST) {
                g.fatal = true;
            }
            return consumed;
        }
        consumed = true;

        switch (ev.type) {
        case XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED: {
            const XrEventDataSessionStateChanged* sc =
                reinterpret_cast<const XrEventDataSessionStateChanged*>(&ev);
            LogLine("session state -> %s", StateName(sc->state));
            switch (sc->state) {
            case XR_SESSION_STATE_READY:
                if (!g.sessionBegun) {
                    if (!BeginSessionInternal()) return consumed;
                    if (g.space == XR_NULL_HANDLE && !CreateSpace()) { g.fatal = true; return consumed; }
                }
                break;
            case XR_SESSION_STATE_STOPPING:
                vrTracking.reset();
                g.focused = false;
                EndSessionInternal("session state STOPPING");
                break;
            case XR_SESSION_STATE_EXITING:
                LogLine("session state EXITING -> loop ends");
                InterlockedExchange(&g.stop, 1);
                break;
            case XR_SESSION_STATE_LOSS_PENDING:
                LogLine("session state LOSS_PENDING -> loop ends");
                g.fatal = true;
                InterlockedExchange(&g.stop, 1);
                break;
            case XR_SESSION_STATE_IDLE:
            case XR_SESSION_STATE_SYNCHRONIZED:
            case XR_SESSION_STATE_VISIBLE:
                g.focused = false;
                break;
            case XR_SESSION_STATE_FOCUSED:
                g.focused = true;
                if (!g.wasFocusedOnce) {
                    g.wasFocusedOnce = true;
                    g.panel.anchorValid = false;
                }
                LogCtrlInteractionProfiles("focused");
                break;
            case XR_SESSION_STATE_UNKNOWN:
            default:
                break;
            }
            break;
        }
        case XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING: {
            const XrEventDataInstanceLossPending* il =
                reinterpret_cast<const XrEventDataInstanceLossPending*>(&ev);
            LogLine("instance loss pending at time %lld -> loop ends",
                    static_cast<long long>(il->lossTime));
            g.fatal = true;
            InterlockedExchange(&g.stop, 1);
            break;
        }
        case XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED: {
            // The runtime re-evaluates which suggested profile serves these controllers
            // whenever a device (re)connects.  That string is the answer to "do our
            // bindings match this controller at all".
            LogCtrlInteractionProfiles("profile-changed");
            break;
        }
        case XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING: {
            const XrEventDataReferenceSpaceChangePending* rp =
                reinterpret_cast<const XrEventDataReferenceSpaceChangePending*>(&ev);
            LogLine("reference space change pending (type %d, changeTime=%lld, poseValid=%d)"
                    " -> recreating",
                    static_cast<int>(rp->referenceSpaceType),
                    static_cast<long long>(rp->changeTime), rp->poseValid ? 1 : 0);
            if (!RecreateSpaceInternal()) return consumed;
            break;
        }
        case XR_TYPE_EVENT_DATA_EVENTS_LOST: {
            const XrEventDataEventsLost* el =
                reinterpret_cast<const XrEventDataEventsLost*>(&ev);
            LogLine("events lost: %u", el->lostEventCount);
            break;
        }
        default:
            LogLine("unhandled event type %d", static_cast<int>(ev.type));
            break;
        }
    }
}

// ---------------------------------------------------------------------------
// One frame
// ---------------------------------------------------------------------------

void CountEndFrame(XrResult r, bool hadContent)
{
    g.endFrameCalls++;
    if (XR_FAILED(r)) {
        g.endFrameFails++;
        g.dropped++;
        LogLine("xrEndFrame -> %d %s", static_cast<int>(r), ResultName(r));
        return;
    }
    if (r == XR_FRAME_DISCARDED) {
        g.dropped++;
        if (!g.discardLogged) {
            g.discardLogged = true;
            LogLine("xrEndFrame returned XR_FRAME_DISCARDED (the runtime threw the frame away)");
        }
        return;
    }
    if (hadContent) g.submitted++;
    else            g.dropped++;
}

// Submits a frame with no layer at all, which is legal and required when there
// is nothing to show.
void EndFrameEmpty(XrTime displayTime)
{
    g.emptyFrames++;
    XrFrameEndInfo fei;
    memset(&fei, 0, sizeof(fei));
    fei.type                 = XR_TYPE_FRAME_END_INFO;
    fei.displayTime          = displayTime;
    fei.environmentBlendMode = g.blendMode;
    fei.layerCount           = 0;
    fei.layers               = nullptr;
    CountEndFrame(p_xrEndFrame(g.session, &fei), false);
}

bool PollSourceAppearance()
{
    // One missed publish used to flip the source on that very frame, and the log shows the
    // presenter alternating between "GPU shared scene active" and "pure WGC" every ~70 ms.
    // That thrash is what took DWM / the NVIDIA overlay down on 2026-12-11.  Falling back
    // now needs a run of misses, so a jittery producer can no longer bounce the source.
    static int s_sharedMisses = 0;
    // Prefer zero-copy GPU shared scene texture from uipipe.dll only during menu mode
    if (!g_windowPanel && g.headView && !g.panel.modeSwitched) {
        PvrPipeState ps;
        memset(&ps, 0, sizeof(ps));
        if (pvr_pipe_read(g.headView, &ps) && ps.sceneValid) {
            const double nowS = static_cast<double>(GetTickCount64()) / 1000.0;
            const double age  = nowS - ps.sceneTimeS;
            const uint32_t slot = ps.sceneIdx & 1u;
            if (age >= -1.0 && age <= 2.0 && ps.sceneW > 0 && ps.sceneH > 0 && ps.sceneHandles[slot]) {
                ID3D11Texture2D* sc = ResolveSharedTex(g.sharedScene, slot, ps.sceneHandles[slot]);
                if (sc && EnsureBlitter(g.blit, g.device, g.context) &&
                    EnsureSourceSrv(g.blit, sc, IsSrgbFormat(static_cast<DXGI_FORMAT>(g.color.format)))) {
                    if (!g.usingSharedScene) {
                        LogLine("source: GPU shared scene active (%ux%u fmt=%u) - bypassing WGC",
                                ps.sceneW, ps.sceneH, ps.sceneFmt);
                    }
                    g.usingSharedScene = true;
                    s_sharedMisses = 0;
                    g.sharedSceneW = static_cast<int>(ps.sceneW);
                    g.sharedSceneH = static_cast<int>(ps.sceneH);
                    return true;
                }
            }
        }
    }
    if (g.usingSharedScene) {
        if (++s_sharedMisses >= 30) {
            LogLine("source: switching to pure WGC for stable 3D gameplay (%d missed publishes)",
                    s_sharedMisses);
            g.usingSharedScene = false;
            s_sharedMisses = 0;
        }
    }

    if (!wgc::Started()) {
        if (g.cfg.sourceWindow && IsWindow(g.cfg.sourceWindow)) {
            static double s_nextWgcRetry = 0;
            const double nm = QpcMs();
            if (nm >= s_nextWgcRetry) {
                s_nextWgcRetry = nm + 1000.0;
                RECT cr;
                GetClientRect(g.cfg.sourceWindow, &cr);
                if ((cr.right - cr.left) > 800 && (cr.bottom - cr.top) > 400) {
                    if (wgc::Start(g.cfg.sourceWindow)) {
                        LogLine("wgc: dynamically connected to window 0x%p (%ldx%ld)", g.cfg.sourceWindow,
                                cr.right - cr.left, cr.bottom - cr.top);
                    }
                }
            }
        }
        if (!wgc::Started()) return false;
    }
    wgc::Poll();   // returns true for a new frame; the pointer check below decides

    ID3D11Texture2D* tex = wgc::Texture();
    const int w = wgc::Width();
    const int h = wgc::Height();
    if (!tex || w <= 0 || h <= 0) return false;

    if (!EnsureBlitter(g.blit, g.device, g.context)) return false;
    if (!EnsureSourceSrv(g.blit, tex, IsSrgbFormat(static_cast<DXGI_FORMAT>(g.color.format)))) {
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// per-eye frustum out (v2 of the contract, pukevr_head.h)
//
//   The compositor maps the image we hand it onto the fov we *declare*.  Declaring the
//   headset's own fov while the engine renders a narrower one is precisely the ~2x
//   stretch this fixes, so these numbers come straight out of xrLocateViews and are
//   re-published the moment they move.
//
//   Views are located on every frame on purpose: with an idle headset shouldRender is
//   false, the render path below never runs, and yet the injected device still needs
//   the frustum.  xrLocateViews is a query -- locating twice per rendered frame is
//   harmless and keeps the render path byte-for-byte as it was.
// ---------------------------------------------------------------------------

// eye position in head space: out = R(q_head)^-1 * (p_eye - p_head)
void HeadSpaceEye(const float q[4], const float hp[3], const XrPosef& eye, float out[3])
{
    const double d[3] = { static_cast<double>(eye.position.x) - static_cast<double>(hp[0]),
                          static_cast<double>(eye.position.y) - static_cast<double>(hp[1]),
                          static_cast<double>(eye.position.z) - static_cast<double>(hp[2]) };
    const double qc[4] = { -static_cast<double>(q[0]), -static_cast<double>(q[1]),
                           -static_cast<double>(q[2]),  static_cast<double>(q[3]) };
    double o[3];
    pvr_quat_rotate(qc, d, o);
    out[0] = static_cast<float>(o[0]);
    out[1] = static_cast<float>(o[1]);
    out[2] = static_cast<float>(o[2]);
}

// Publishes the frustum when it is first known and whenever it changes by more than
// the epsilon below.  A refused (insane) frustum publishes nothing: the consumer then
// keeps its symmetric fallback rather than a mirrored frustum.
bool UpdateFrustum(XrTime displayTime, const float hq[4], const float hp[3], bool headValid)
{
    if (!p_xrLocateViews || g.session == XR_NULL_HANDLE || g.space == XR_NULL_HANDLE) {
        return false;
    }

    XrViewLocateInfo vli;
    memset(&vli, 0, sizeof(vli));
    vli.type                  = XR_TYPE_VIEW_LOCATE_INFO;
    vli.viewConfigurationType = g.viewConfig;
    vli.displayTime           = displayTime;
    vli.space                 = g.space;

    XrViewState vs;
    memset(&vs, 0, sizeof(vs));
    vs.type = XR_TYPE_VIEW_STATE;

    XrView views[2];
    for (int i = 0; i < 2; ++i) {
        memset(&views[i], 0, sizeof(views[i]));
        views[i].type = XR_TYPE_VIEW;
    }

    uint32_t located = 0;
    const XrResult r = p_xrLocateViews(g.session, &vli, &vs, 2, &located, views);
    if (XR_FAILED(r) || located < 2) {
        g.fovLocateFail++;
        return false;
    }

    // The runtime here answers eye poses *relative to the head* (offset only), so
    // views[0].pose.position is not a world position: it reads (-0.035, 0, 0).  The world
    // head position comes in as hp[] from the caller (located separately).
    if (headValid) {
        g.headPos[0] = hp[0];
        g.headPos[1] = hp[1];
        g.headPos[2] = hp[2];
        g.headPosValid = true;
    }

    float fov[2][4];
    float hte[2][3];
    bool offsetSuspect = false;
    for (int e = 0; e < 2; ++e) {
        fov[e][0] = views[e].fov.angleLeft;
        fov[e][1] = views[e].fov.angleRight;
        fov[e][2] = views[e].fov.angleUp;
        fov[e][3] = views[e].fov.angleDown;

        // Eye offset in head space.  Two cases, both observed in the field:
        //   a) eye pose and head pose are in the same space (per spec: both in
        //      vli.space)  ->  offset = R(q_head)^-1 * (p_eye - p_head)
        //   b) the runtime answers the eye poses relative to the *head*, with the head
        //      orientation already applied -- then p_eye is the offset itself.  SteamVR
        //      does this here: eye L=(-0.035 0 0) R=(+0.035 0 0) while the head pose is
        //      at (0.028 1.433 -0.044).
        // Anything else publishes 0 = "unknown": a wrong offset moves the camera, an
        // unknown one just leaves the consumer's own constant in place.
        hte[e][0] = hte[e][1] = hte[e][2] = 0.0f;
        g.eyeOffsetCase = 0;
        if (headValid) {
            const double dx = static_cast<double>(views[e].pose.position.x) - static_cast<double>(hp[0]);
            const double dy = static_cast<double>(views[e].pose.position.y) - static_cast<double>(hp[1]);
            const double dz = static_cast<double>(views[e].pose.position.z) - static_cast<double>(hp[2]);
            const double ex = static_cast<double>(views[e].pose.position.x);
            const double ey = static_cast<double>(views[e].pose.position.y);
            const double ez = static_cast<double>(views[e].pose.position.z);
            float cand[3] = { 0.0f, 0.0f, 0.0f };
            int took = 0;
            if (dx * dx + dy * dy + dz * dz < 0.25) {          // same space, < 0.5 m apart
                HeadSpaceEye(hq, hp, views[e].pose, cand);
                took = 1;
            } else if (ex * ex + ey * ey + ez * ez < 0.25) {  // eye poses are head-relative
                cand[0] = static_cast<float>(ex);
                cand[1] = static_cast<float>(ey);
                cand[2] = static_cast<float>(ez);
                took = 2;
            }
            const double mag = sqrt(static_cast<double>(cand[0]) * cand[0] +
                                    static_cast<double>(cand[1]) * cand[1] +
                                    static_cast<double>(cand[2]) * cand[2]);
            if (took && mag > 0.005 && mag < 0.2) {           // 5 mm .. 200 mm
                hte[e][0] = cand[0];
                hte[e][1] = cand[1];
                hte[e][2] = cand[2];
                if (g.eyeOffsetCase == 0 || g.eyeOffsetCase == took) {
                    g.eyeOffsetCase = took;
                }
            } else {
                offsetSuspect = true;
            }
        }
    }

    if (!pvr_fov_sane(fov, hte)) {
        if (!g.fovRefusedLogged) {
            g.fovRefusedLogged = true;
            LogLine("head fov: REFUSED (not a frustum) L=(%.6f %.6f %.6f %.6f) "
                    "R=(%.6f %.6f %.6f %.6f) - publishing nothing, consumer keeps its fallback",
                    static_cast<double>(fov[0][0]), static_cast<double>(fov[0][1]),
                    static_cast<double>(fov[0][2]), static_cast<double>(fov[0][3]),
                    static_cast<double>(fov[1][0]), static_cast<double>(fov[1][1]),
                    static_cast<double>(fov[1][2]), static_cast<double>(fov[1][3]));
        }
        return false;
    }

    // 1e-4 rad = 0.006 deg, 1e-4 m = 0.1 mm: below panel/pose noise, above nothing.
    const float kEpsAngle = 1.0e-4f;
    const float kEpsPos   = 1.0e-4f;

    if (offsetSuspect) {
        const double nowDiag = static_cast<double>(GetTickCount64()) / 1000.0;
        if (nowDiag >= g.fovDiagNextAt) {
            g.fovDiagNextAt = nowDiag + 1.0;
            LogLine("head eye offset: NOT derivable - eye pose is %.3f m (L) / %.3f m (R) from the "
                    "head pose -> publishing 0 (unknown), consumer keeps its own constant | "
                    "eye L=(%.3f %.3f %.3f) R=(%.3f %.3f %.3f) head=(%.3f %.3f %.3f)",
                    sqrt(static_cast<double>(views[0].pose.position.x - hp[0]) * static_cast<double>(views[0].pose.position.x - hp[0]) +
                         static_cast<double>(views[0].pose.position.y - hp[1]) * static_cast<double>(views[0].pose.position.y - hp[1]) +
                         static_cast<double>(views[0].pose.position.z - hp[2]) * static_cast<double>(views[0].pose.position.z - hp[2])),
                    sqrt(static_cast<double>(views[1].pose.position.x - hp[0]) * static_cast<double>(views[1].pose.position.x - hp[0]) +
                         static_cast<double>(views[1].pose.position.y - hp[1]) * static_cast<double>(views[1].pose.position.y - hp[1]) +
                         static_cast<double>(views[1].pose.position.z - hp[2]) * static_cast<double>(views[1].pose.position.z - hp[2])),
                    static_cast<double>(views[0].pose.position.x), static_cast<double>(views[0].pose.position.y),
                    static_cast<double>(views[0].pose.position.z),
                    static_cast<double>(views[1].pose.position.x), static_cast<double>(views[1].pose.position.y),
                    static_cast<double>(views[1].pose.position.z),
                    static_cast<double>(hp[0]), static_cast<double>(hp[1]), static_cast<double>(hp[2]));
        }
    }

    bool changed = !g.fovKnown;
    for (int e = 0; e < 2; ++e) {
        for (int i = 0; i < 4; ++i) {
            if (fov[e][i] > g.fov[e][i] + kEpsAngle || fov[e][i] < g.fov[e][i] - kEpsAngle) {
                changed = true;
            }
        }
        for (int i = 0; i < 3; ++i) {
            if (hte[e][i] > g.headToEye[e][i] + kEpsPos ||
                hte[e][i] < g.headToEye[e][i] - kEpsPos) {
                changed = true;
            }
        }
    }

    memcpy(g.fov, fov, sizeof(fov));
    memcpy(g.headToEye, hte, sizeof(hte));

    if (!changed) {
        return true;
    }

    g.fovKnown = true;
    const double nowSec = static_cast<double>(GetTickCount64()) / 1000.0;
    pvr_head_publish_fov(g.headView, nowSec, fov, hte, 1u);
    g.fovPublishes++;

    LogLine("head fov #%llu: L=(%.6f %.6f %.6f %.6f) R=(%.6f %.6f %.6f %.6f) rad | "
            "eye L=(%+.4f %+.4f %+.4f) R=(%+.4f %+.4f %+.4f) m (case %d) | H=%.3f/%.3f V=%.3f/%.3f deg "
            "flags=0x%llx located=%u",
            static_cast<unsigned long long>(g.fovPublishes),
            static_cast<double>(fov[0][0]), static_cast<double>(fov[0][1]),
            static_cast<double>(fov[0][2]), static_cast<double>(fov[0][3]),
            static_cast<double>(fov[1][0]), static_cast<double>(fov[1][1]),
            static_cast<double>(fov[1][2]), static_cast<double>(fov[1][3]),
            static_cast<double>(hte[0][0]), static_cast<double>(hte[0][1]),
            static_cast<double>(hte[0][2]), static_cast<double>(hte[1][0]),
            static_cast<double>(hte[1][1]), static_cast<double>(hte[1][2]),
            g.eyeOffsetCase,
            (fov[0][1] - fov[0][0]) * 57.29577951308232,
            (fov[1][1] - fov[1][0]) * 57.29577951308232,
            (fov[0][2] - fov[0][3]) * 57.29577951308232,
            (fov[1][2] - fov[1][3]) * 57.29577951308232,
            static_cast<unsigned long long>(vs.viewStateFlags), located);
    return true;
}

// ---------------------------------------------------------------------------
// head tracking out (contract: pukevr_head.h)
//   Called once per frame, right after xrBeginFrame, so a pose is published whether
//   or not the runtime asks for a frame.  That matters: with an idle headset
//   shouldRender is false, and a pose published only in the render path would never
//   appear at all.
// ---------------------------------------------------------------------------
void PublishHeadPose(XrTime displayTime)
{
    if (!g.headView) {
        if (g.headMapTried) return;
        g.headMapTried = true;
        if (pvr_head_create(&g.headMap, &g.headView)) {
            memset(spatialControl(g.headView),0,sizeof(SpatialControl));
            pvr_mode_write(g.headView, 0u);
            LogLine("head shm: %s created (%u bytes reserved, frame=%u bytes)",
                    PVR_HEAD_SHM_NAME, PVR_HEAD_SHM_SIZE, static_cast<unsigned>(sizeof(PvrHeadFrame)));
        } else {
            LogLine("head shm: CreateFileMappingA(%s) failed -> %lu",
                    PVR_HEAD_SHM_NAME, GetLastError());
            return;
        }
    }

    if (!p_xrLocateSpace || g.viewSpace == XR_NULL_HANDLE || g.space == XR_NULL_HANDLE)
        return;

    XrSpaceLocation loc;
    memset(&loc, 0, sizeof(loc));
    loc.type = XR_TYPE_SPACE_LOCATION;

    const XrResult r = p_xrLocateSpace(g.viewSpace, g.space, displayTime, &loc);

    // VALID means "this pose is usable"; the TRACKED bits are a quality statement
    // (a runtime may report a valid but untracked pose, e.g. inertial-only, or an
    // idle headset on a desk).  Requiring TRACKED here would throw away every pose
    // in exactly the unattended case this has to work in.
    const XrSpaceLocationFlags orientBits = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    const XrSpaceLocationFlags posBits    = XR_SPACE_LOCATION_POSITION_VALID_BIT;

    float    q[4]  = { 0.0f, 0.0f, 0.0f, 1.0f };
    float    p[3]  = { 0.0f, 0.0f, 0.0f };
    uint32_t valid = 0;

    g.headFlags = static_cast<unsigned long long>(loc.locationFlags);
    g.headResult = static_cast<int>(r);

    if (XR_SUCCEEDED(r) && (loc.locationFlags & orientBits) == orientBits) {
        q[0] = loc.pose.orientation.x;
        q[1] = loc.pose.orientation.y;
        q[2] = loc.pose.orientation.z;
        q[3] = loc.pose.orientation.w;
        if ((loc.locationFlags & posBits) == posBits) {
            p[0] = loc.pose.position.x;
            p[1] = loc.pose.position.y;
            p[2] = loc.pose.position.z;
        }
        valid = 1;
    } else {
        g.headInvalid++;   // orientation not valid: publish valid=0, never garbage
    }

    const double nowSec = static_cast<double>(GetTickCount64()) / 1000.0;

    // The frustum rides the same contract.  Published before the pose so a consumer
    // that only wants the projection matrix never depends on the pose being valid.
    // Use the unfiltered HMD for physical eye separation. The shared camera
    // and the geometry in its view then use the same filtered centre pose.
    vrTracking.recenter(spatialControl(g.headView)->center);
    const bool hasPosition=(loc.locationFlags & posBits)!=0;
    if(!hasPosition)loc.pose.position={};
    XrPosef stable=loc.pose;
    if(!valid || !vrTracking.head.apply(stable,displayTime,vrSettings.values[1],true)){
        valid=0;vrTracking.head.last=0;
        q[0]=q[1]=q[2]=0;q[3]=1;p[0]=p[1]=p[2]=0;
    }
    UpdateFrustum(displayTime, q, p, valid != 0);
    if(valid){
        auto r=stable.orientation;q[0]=r.x;q[1]=r.y;q[2]=r.z;q[3]=r.w;
        if(hasPosition){
            p[0]=stable.position.x;p[1]=stable.position.y;p[2]=stable.position.z;
            memcpy(g.headPos,p,sizeof(p));
        }else vrTracking.head.last=0;
    }
    g.headPosValid=valid && hasPosition;

    pvr_head_publish(g.headView, valid, nowSec, q, p);
    g.headPublishes++;

    // What the game will read this frame, kept for the reprojection sanity check: it is
    // the same VIEW->LOCAL orientation the applied-pose block carries, whereas the eye
    // poses from xrLocateViews are a different source (and, with an idle headset, come
    // back with an identity orientation while this one still carries the real yaw).
    g.headQNow[0] = q[0]; g.headQNow[1] = q[1];
    g.headQNow[2] = q[2]; g.headQNow[3] = q[3];
    g.headQNowValid = (valid != 0);

    if (nowSec >= g.headLogNextAt) {
        g.headLogNextAt = nowSec + 1.0;
        LogLine("head: publishing seq=%u valid=%u q=(%.4f, %.4f, %.4f, %.4f) "
                "p=(%.3f, %.3f, %.3f) publishes=%llu invalid=%u flags=0x%llx locate=%d %s | "
                "fov known=%d publishes=%llu locateFail=%llu",
                g.headView->seq, g.headView->valid,
                static_cast<double>(q[0]), static_cast<double>(q[1]),
                static_cast<double>(q[2]), static_cast<double>(q[3]),
                static_cast<double>(p[0]), static_cast<double>(p[1]), static_cast<double>(p[2]),
                static_cast<unsigned long long>(g.headPublishes), g.headInvalid,
                g.headFlags, g.headResult, ResultName(r),
                g.fovKnown ? 1 : 0,
                static_cast<unsigned long long>(g.fovPublishes),
                static_cast<unsigned long long>(g.fovLocateFail));
    }
}

struct BoardDrag {
    int hand=-1;
    LONG serial=0;
    float distance=0;
    RoomPoint start={},shift={},localGrab={},arm={};
    BoardAngles initial={},grip={};
    float heading=0;
    MoveBar bounds={};
    static BoardAngles direction(RoomPoint d){
        return {atan2f(-d.x,-d.z),atan2f(d.y,sqrtf(d.x*d.x+d.z*d.z))};
    }
    bool update(SpatialControl* room,const MoveBar* bar,const RoomBoard& anchor,int pointer,ULONGLONG now){
        auto bus=room?touchBus(room):nullptr;
        auto ray=[](int h,RoomPoint& from,RoomPoint& dir){
            auto p=g_pvrCtrl.aimPose[h];
            float inv[]={-p.orientation.x,-p.orientation.y,-p.orientation.z,p.orientation.w};
            from=RoomPoint{p.position.x,p.position.y,p.position.z}+GloveDraw::aimOrigin(h).view(inv);
            dir=RoomPoint{0,0,-1}.view(inv);
        };
        RoomPoint from,dir;
        if(hand>=0){
            if(!bar || serial!=room->center || !g_pvrCtrl.aimValid[hand] || !g_pvrCtrl.triggerDown[hand]){
                LogLine("[drag] release hand=%d",hand);
                hand=-1;
                if(bus)bus->dragTime=now;
                return false;
            }
            ray(hand,from,dir);
            auto a=direction(dir);
            float dx=a.yaw-grip.yaw;
            BoardAngles turn={fmaxf(-1.22f,fminf(1.22f,initial.yaw+atan2f(sinf(dx),cosf(dx)))),
                              fmaxf(-.70f,fminf(.70f,initial.pitch+a.pitch-grip.pitch))};
            RoomBoard basis={};basis.orient(heading+turn.yaw,turn.pitch);
            // Rotate about the grabbed point, not the user's head or board centre.
            auto delta=from+dir*distance+start*(-1)+arm+basis.worldVector(localGrab)*(-1);
            bus->move(serial,bounds.limit(shift+delta),turn);
            bus->dragTime=now;
            return true;
        }
        if(!bar)return false;
        for(int h=0;h<2;h++){
            if(!g_pvrCtrl.aimValid[h] || (h!=pointer && !g_pvrCtrl.triggerClicked[h]))continue;
            ray(h,from,dir);
            float d;
            if(!bar->hit(from,dir,d))continue;
            // Reserve the next trigger edge before the input helper can forward it.
            bus->dragTime=now;
            if(g_pvrCtrl.triggerClicked[h] && bus->offset(room->center,shift,&initial)){
                hand=h;serial=room->center;distance=d;start=from+dir*d;
                grip=direction(dir);
                heading=atan2f(-anchor.right.z,anchor.right.x)-initial.yaw;
                RoomBoard basis={};basis.orient(heading,0);
                bounds.right=basis.right;bounds.up=basis.up;bounds.normal=basis.right.cross(basis.up);
                basis.orient(heading+initial.yaw,initial.pitch);
                arm=start+anchor.center*(-1);
                localGrab={dotRoom(arm,basis.right),dotRoom(arm,basis.up),dotRoom(arm,basis.right.cross(basis.up))};
                LogLine("[drag] begin hand=%d distance=%.3f",h,d);
            }
            return true;
        }
        return false;
    }
};
#include "desk_glass.h"
static void prepareHands(SpatialControl* room,bool playing,bool menu,const RoomBoard* story=nullptr) {
    deskPrepared=false;deskEyes=0;
    menuFinger={};menuTap=false;menuRay={};
    gloves.begin();
    static HANDLE cups=CreateEventW(nullptr,TRUE,FALSE,PVR_SELECTION_NAME);
    bool visible=(playing || menu || story) && room && g.headQNowValid && g.headPosValid && g.fovKnown && g_pvrCtrl.ready;
    static bool wasSelecting=false;
    const LONG requested=playing && visible?room->supported:RayOff;
    bool choosing=selectionRay(requested) && !room->status && cups && WaitForSingleObject(cups,0)==WAIT_OBJECT_0;
    const bool inspecting=requested==RayInspect && room->screen==Match && !room->status;
    if(choosing!=wasSelecting){
        // Changing input modes must not move a world anchor.
        LogLine("[glass] selection=%d kind=%ld",choosing,requested);
        wasSelecting=choosing;
    }
    bool selecting=(choosing || inspecting) &&
        (!room->stickTime || GetTickCount()-(DWORD)room->stickTime>600);
    RoomPoint hand={},dir={};
    bool aim=false;
    static int preferred=-1;
    if(!visible || (preferred>=0 && !g_pvrCtrl.aimValid[preferred]))preferred=-1;
    int firstHand=vrSettings.values[VrPreferences::Pointer]-1;
    int pointer=firstHand>=0 && g_pvrCtrl.aimValid[firstHand]?firstHand:
        preferred>=0?preferred:g_pvrCtrl.activeHand;
    if(visible && (pointer<0 || pointer>1 || !g_pvrCtrl.aimValid[pointer]))
        pointer=g_pvrCtrl.aimValid[1]?1:g_pvrCtrl.aimValid[0]?0:-1;
    // A light pull lets the other hand take over before confirmation.
    if(g_pvrCtrl.triggerValue[0]>.12f && g_pvrCtrl.triggerValue[1]<.1f && g_pvrCtrl.aimValid[0]) pointer=0;
    if(g_pvrCtrl.triggerValue[1]>.12f && g_pvrCtrl.triggerValue[0]<.1f && g_pvrCtrl.aimValid[1]) pointer=1;
    if(visible)preferred=pointer;
    const int controllerProfile=vrTracking.selected(universal.source==1,pointer);
    gloves.labels.setProfile(controllerProfile);
    static Finger fingers[2];
    static FingerFilter filtering[2];
    static RoomPoint lastChoiceTip[2]={};
    static bool choiceHeld[2]={};
    static ULONGLONG lastTap=0;
    auto bus=room?touchBus(room):nullptr;
    ULONGLONG now=GetTickCount64();
    FingerPacket packet={};
    unsigned tracked=visible && readFingers(packet,now)?packet.valid:0;
    static unsigned previous=~0u;
    if(previous!=tracked){
        LogLine("[hands] SteamVR mask=%u levels=%d,%d",tracked,packet.hand[0].level,packet.hand[1].level);
        previous=tracked;
    }
    if(room)InterlockedExchange(&vrPageAt(room)->profile,controllerProfile);
    DWORD settingsTab=0;
    static VrSettingsHost host;
    bool pageComplete=false;
    const bool pageAllowed=room && !story && !room->status && !introScreen;
    const int rawPage=pageAllowed?vrPageAt(room)->read(DWORD(now),&settingsTab,&pageComplete):0;
    const int page=host.resolve(rawPage,pageComplete,pageAllowed,menu,room?room->center:0,now);
    // Wait for a real title screen, never a logo or a cinematic. Some saves
    // resume directly into an interactive scene without waiting at the title.
    static ULONGLONG lastSheetTap=0;
    if(visible && !introScreen && !story && !room->status && vrOptions.firstDue()){
        bool title=menu && page==1 && room->screen==Normal;
        UiLayout scene={};
        bool resumed=playing && !menu && !page && (room->screen==Normal || room->screen==Match) &&
            gameUI(room)->get(scene,now) && (scene.exploring || scene.battle) &&
            !scene.story && !scene.itemPage && !scene.skill && !tablePlay.busy() && !tableDebug.active;
        if(title || resumed){
            vrOptions.calibrate(true);lastSheetTap=now;
            if(menu){g.panel.anchorValid=false;EnsurePanelAnchor(g.panel);}
            LogLine("[calibration] first visit in %s",menu?"menu":"world");
        }
    }
    bool firstSetup=vrOptions.onboarding();
    if(pageAllowed && vrOptions.setup.active){
        const auto tracking=XR_SPACE_LOCATION_POSITION_TRACKED_BIT|XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
        auto q=g.headQNow;
        bool upright=1.f-2.f*(q[0]*q[0]+q[2]*q[2])>.90f;
        vrOptions.track(now,g.spaceType==XR_REFERENCE_SPACE_TYPE_STAGE,
            visible && !room->status && !story && (g.headFlags&tracking)==tracking,upright,g.headPos);
    }
    UiLayout ui={};
    UiHit focus={};
    int focusHand=-1;
    bool nearUI=false,layoutVisible=false;
    bool itemBeam=false;
    RoomPoint beamStart={},beamEnd={};
    bool canTouch=visible && !room->status && room->screen==(menu?Normal:Match) && (g_pvrCtrl.aimValid[0] || g_pvrCtrl.aimValid[1]);
    DWORD geometry=0;
    static DWORD lastGeometry=0;
    RoomBoard anchor={};
    float aspect=0;
    MoveBar bar={};
    bool barVisible=false;
    if(story){
        anchor=*story;aspect=16.f/9;
        visible=visible && room->status && room->screen==Comic && gameUI(room)->get(ui,now) && ui.story==Comic && ui.count;
        canTouch=visible && (g_pvrCtrl.aimValid[0] || g_pvrCtrl.aimValid[1]);
        geometry=room->center;
        ui.panels[0]={0,0,1,1,0,0,0,storyWidth,0};
    }else if(menu){
        auto& p=g.panel;
        auto pos=p.anchor.position;
        anchor={true,{pos.x,pos.y,pos.z},{cosf(p.anchorYaw),0,-sinf(p.anchorYaw)},{0,1,0}};
        aspect=16.f/9;
        bool haveButtons=visible && gameUI(room)->get(ui,now) && ui.count;
        canTouch=(canTouch || page==2) && haveButtons;
        memset(ui.panels,0,sizeof(ui.panels));
        ui.panels[0]={0,0,1,1,0,0,0,menuWidth(),0};
        layoutVisible=visible;
    }else if(canTouch || (page==2 && playing)){
        canTouch=false;
        for(int attempt=0;attempt<3;attempt++){
            LONG serial=bus->layoutSeq;
            if(serial&1)continue;
            MemoryBarrier();
            anchor=bus->anchor;aspect=bus->aspect;
            auto center=bus->layoutCenter;
            geometry=bus->geometry;
            auto stamp=bus->layoutTime;
            bool live=shownUI(room)->get(ui,now);
            MemoryBarrier();
            if(serial!=bus->layoutSeq)continue;
            const auto checked=GetTickCount64();
            bool shown=live && anchor.valid && aspect>0 && checked>=stamp && checked-stamp<110 && stamp && center==room->center;
            if(inspecting && ui.checkPage!=CheckStatus && !ui.rerollPage())shown=false;
            barVisible=shown && ui.battle && bar.locate(ui.panels,anchor,aspect);
            layoutVisible=shown;
            canTouch=shown && ui.count && (g_pvrCtrl.aimValid[0] || g_pvrCtrl.aimValid[1]);
            break;
        }
    }
    static BoardDrag drag;
    bool barHot=drag.update(room,barVisible && !vrOptions.open && !tablePlay.busy()?&bar:nullptr,anchor,pointer,now);
    RoomPoint head={g.headPos[0],g.headPos[1],g.headPos[2]};
    auto& panel=gloves.panel;
    using Opt=VrPreferences;
    using Sheet=VrSettingsSheet;
    // Reuse the full title plane. If the game resumes in 3D, keep a stable
    // world anchor independent of the underlying deck and moving labels.
    static RoomBoard firstPlane;
    static LONG firstCenter=0;
    // The controllers may go idle or lose tracking. Keep drawing the
    // settings and calibration sheets at their original world anchors.
    const bool showSheet=pageAllowed && (menu || playing) && g.headQNowValid && g.headPosValid && g.fovKnown;
    if(firstSetup){
        if(showSheet){
            RoomBoard plane;
            if(menu)plane=ui.panels[0].plane(anchor,aspect);
            else{
                if(!firstPlane.valid || firstCenter!=room->center){
                    firstPlane.place(g.headQNow,g.headPos,1.05f,16.f/9);
                    firstCenter=room->center;
                }
                plane=firstPlane;
                plane.right=plane.right*(vrSettings.values[Opt::MenuScale]*.01f);
                plane.up=plane.up*(vrSettings.values[Opt::MenuScale]*.01f);
            }
            panel.place(plane,menuWidth(),head,g.headQNow,controllerProfile,true);
        }
    }else if(page!=2){
        if(vrOptions.open)LogLine("[VR tab] left settings page=%d live=%d",rawPage,int(pageComplete));
        vrOptions.cancel();vrOptions.tab=0;
    }
    if(!firstSetup && menu && page==1)panel.place(anchor,menuWidth(),head,g.headQNow,controllerProfile,false);
    UiRect tabs[3]={};
    if(page==2 && settingsTab>=1 && settingsTab<=3)vrOptions.tab=int(settingsTab)-1;
    if(!firstSetup && page==2 && showSheet){
        RoomBoard plane={};
        if(menu){
            // The title already owns a full 16:9 surface. Game widget
            // enumeration and its animated bounds cannot change that plane.
            plane=ui.panels[0].plane(anchor,aspect);
        }else{
            if(layoutVisible && anchor.valid && aspect>0){
                for(auto& tile:ui.panels){
                    if(!tile.active() || tile.flat() || !tile.contains(.5f,.5f) || !tile.contains(.82f,.28f))continue;
                    host.world=tile.plane(anchor,aspect);
                    break;
                }
            }
            plane=host.world;
        }
        if(plane.valid)panel.place(plane,2.f*sqrtf(dotRoom(plane.right,plane.right)),
                                  head,g.headQNow,controllerProfile,true);
        // Only a live hit may forward to the native page. No cached ids.
        if(pageComplete && layoutVisible && canTouch){
            for(unsigned j=0;j<ui.count;j++){
                auto a=ui.buttons[j];
                if(fabsf(a.t-.250f)>.016f || fabsf(a.b-.326f)>.016f || fabsf(a.r-a.l-.267f)>.018f)continue;
                for(int i=0;i<3;i++)if(fabsf(.5f*(a.l+a.r)-(.22222f+.27778f*i))<.016f)tabs[i]=a;
            }
        }
    }
    // In a cinematic the sheet intentionally yields to the story. During
    // a pose dropout retain modal input so no blind click reaches the game.
    bool overSettings=vrOptions.open && pageAllowed && (firstSetup || page==2);
    if(!overSettings || !panel.visible)vrOptions.back=false;
    static bool touching[2]={};
    static int armedTab[2]={-1,-1};
    if(vrOptions.back && vrOptions.open){
        vrOptions.previous();lastSheetTap=now;
    }else if(panel.visible && panel.settings){
        int which=-1;
        bool click=false;
        RoomPoint from={},end={};
        bool rayHit=false;
        if(pointer>=0 && g_pvrCtrl.aimValid[pointer]){
            auto p=g_pvrCtrl.aimPose[pointer];
            float inv[]={-p.orientation.x,-p.orientation.y,-p.orientation.z,p.orientation.w};
            from=RoomPoint{p.position.x,p.position.y,p.position.z}+GloveDraw::aimOrigin(pointer).view(inv);
            auto ray=RoomPoint{0,0,-1}.view(inv);
            rayHit=panel.point(from,ray,end);
            if(rayHit){
                which=pointer;
                click=g_pvrCtrl.aimTracked[pointer] && (g_pvrCtrl.triggerClicked[pointer] ||
                    (!frameControls.navigation && g_pvrCtrl.buttonAClicked[pointer]));
            }else if(vrOptions.open)end=from+ray*.72f;
        }
        bool poke=false;
        for(int h=0;h<2;++h){
            int prev=armedTab[h];armedTab[h]=-1;
            if(!g_pvrCtrl.aimValid[h] || !g_pvrCtrl.aimTracked[h])continue;
            const auto& pose=g_pvrCtrl.aimPose[h];
            float inv[]={-pose.orientation.x,-pose.orientation.y,-pose.orientation.z,pose.orientation.w};
            auto f=(tracked&(1u<<h))?packet.hand[h]:basicFingers(g_pvrCtrl.triggerValue[h],g_pvrCtrl.handGrip[h]);
            auto tip=RoomPoint{pose.position.x,pose.position.y,pose.position.z}+GloveDraw::fingertip(f,h).view(inv);
            auto depth=dotRoom(tip+panel.board.center*(-1),unitRoom(panel.board.right.cross(panel.board.up)));
            if(depth>.04f)touching[h]=false;
            float u,v;
            if(click || touching[h] || depth<-.04f || depth>.105f || !pointingFinger(f.curl[1],g_pvrCtrl.triggerValue[h]) ||
               !panel.uv(tip,u,v))continue;
            auto item=Sheet::pick(u,v,vrOptions);
            if(item.id==Sheet::Empty)continue;
            if(depth>.016f || prev==item.id)armedTab[h]=item.id;
            if(prev==item.id && depth<=.011f)click=touching[h]=true;
            if(depth<.055f){panel.hover=item;which=h;poke=true;}
        }
        overSettings|=poke || rayHit;
        if(!poke && pointer>=0 && g_pvrCtrl.aimValid[pointer] && (rayHit || vrOptions.open))
            gloves.beam((from+head*(-1)).view(g.headQNow),(end+head*(-1)).view(g.headQNow),false,panel.hover.id>=0);
        const bool nativeTab=panel.hover.id>=Sheet::General && panel.hover.id<=Sheet::Language;
        const bool validTarget=!nativeTab || tabs[panel.hover.id-Sheet::General].id;
        if(which>=0 && click && panel.hover.id!=Sheet::Empty && validTarget && now-lastSheetTap>=145){
            lastSheetTap=now;
            int id=panel.hover.id;
            bool recenter=false;
            if(id==Sheet::Recalibrate)vrOptions.calibrate(false);
            else if(id==Sheet::Later)vrOptions.abortSetup();
            else if(id==Sheet::Previous)vrOptions.previous();
            else if(id==Sheet::Next)recenter=vrOptions.next(now,pvr_path_w(L"vr_settings.ini"));
            else if(id==Sheet::Measure)vrOptions.measure(now);
            else if(id==Sheet::Estimate)vrOptions.estimate();
            else if(id==Sheet::ChooseSeat || id==Sheet::ChooseStand)
                vrOptions.setBody(id==Sheet::ChooseSeat?VrFit::Seated:VrFit::Standing,vrOptions.setup.fit.bodyCm);
            else if(id==Sheet::Height){
                int cm=panel.hover.part==2?120+int(panel.hover.ratio*100+.5f):vrOptions.setup.fit.bodyCm+panel.hover.part;
                vrOptions.setBody(vrOptions.setup.fit.posture,cm);
            }else if(id>=Sheet::General && id<=Sheet::Language){
                auto target=tabs[id-Sheet::General];
                vrOptions.cancel();vrOptions.tab=id-Sheet::General;
                float u=(target.l+target.r)*.5f,v=(target.t+target.b)*.5f;
                if(menu){
                    menuFinger={target.id,u,v};menuTap=true;
                }else if(bus && canTouch){
                    InterlockedIncrement(&bus->tapSeq);
                    bus->tapId=target.id;bus->u=u;bus->v=v;bus->tapGeometry=geometry;bus->tapTime=now;
                    InterlockedIncrement(&bus->tapSeq);
                }
            }else if(id==Sheet::VR)vrOptions.enter();
            else if(id==Sheet::ViewGroup || id==Sheet::HandsGroup)vrOptions.group=id-Sheet::ViewGroup;
            else if(id==Sheet::Back)vrOptions.cancel();
            else if(id==Sheet::Save){
                bool apply=vrOptions.pendingCenter;
                recenter=vrOptions.save(pvr_path_w(L"vr_settings.ini")) && apply;
            }else if(id==Sheet::Reset){
                vrSettings.defaults(false);vrSettings.fit=vrOptions.original.fit;vrOptions.pendingCenter=false;
            }else if(id==Opt::Recenter)recenter=true;
            else if(id>=0 && id<Opt::Count)
                vrSettings.values[id]=Sheet::adjust(panel.hover,vrSettings.values[id]);
            if(recenter){
                if(room)InterlockedIncrement(&room->center);
                if(menu)g.panel.anchorValid=false;
            }
            PvrTriggerHaptic(g.session,which,.024f,vrOptions.error?.10f:.36f);
            LogLine("[VR tab] scene=%s target=%d hand=%d value=%d editing=%d error=%d",
                menu?"title":"world",id,which,id>=0 && id<Opt::Count?vrSettings.values[id]:0,int(vrOptions.open),int(vrOptions.error));
        }
    }else{
        for(int h=0;h<2;h++){armedTab[h]=-1;touching[h]=false;}
    }
    if(firstSetup && !vrOptions.onboarding()){panel.begin();firstPlane={};}
    if(overSettings){canTouch=false;selecting=false;barVisible=false;}
    vrTabConsumes=overSettings;
    if(page>=2){barVisible=false;selecting=false;}
    if(barVisible)gloves.handle(bar,head,g.headQNow,barHot,drag.hand>=0);
    if(barHot || (bus && bus->dragTime && now-bus->dragTime<140)){
        canTouch=false;selecting=false;
        if(barHot && drag.hand<0 && pointer>=0 && g_pvrCtrl.aimValid[pointer]){
            auto p=g_pvrCtrl.aimPose[pointer];
            float inv[]={-p.orientation.x,-p.orientation.y,-p.orientation.z,p.orientation.w};
            auto from=RoomPoint{p.position.x,p.position.y,p.position.z}+GloveDraw::aimOrigin(pointer).view(inv);
            auto forward=RoomPoint{0,0,-1}.view(inv);
            float distance;
            if(bar.hit(from,forward,distance) && distance>0)
                gloves.beam((from+head*(-1)).view(g.headQNow),(from+forward*distance+head*(-1)).view(g.headQNow));
        }
    }
    bool available=playing && visible && !story && !menu && !overSettings && page<2 && (tableEnabled() || requested==RayGlass) && !barHot &&
        !(bus->dragTime && now-bus->dragTime<140) &&
        (tablePlay.two.phase || (canTouch && (ui.palmOnly || ui.palmDuel)) ||
         (fabsf(g_pvrCtrl.thumbstick[0].x)+fabsf(g_pvrCtrl.thumbstick[0].y)<.5f &&
          !frameControls.worldPad && !(room->stickTime && GetTickCount()-DWORD(room->stickTime)<600))) &&
        (room->screen==Match || selectionRay(requested) || tablePlay.busy());
    // The entire native draw-card list can disappear before its controls
    // are painted. A passive fan never receives clickable ids from this path.
    if(available && room && !canTouch && room->screen==Match){
        UiLayout scanned={};
        if(gameUI(room)->get(scanned,now) && scanned.handInfo().count && !scanned.checkPage &&
           !scanned.coveredChoice && !scanned.skill && !scanned.story && !scanned.itemPage && !scanned.exploring){
            ui={};ui.setHand(scanned.handInfo());
        }
    }
    TablePlay::Input input={now,room,available,canTouch,selecting,requested,geometry,ui,anchor,aspect,head,g.headQNow};
    static bool swallow[2]={},blockA[2]={},blockB[2]={};
    const bool pendingUse=tableDebug.active || tablePlay.awaitingUse();
    input.tapReady=now-lastTap>300;
    input.back=frameControls.cancelTable || (!blockB[1] && g_pvrCtrl.buttonBDown[1]);
    // Trigger actions can be live during pose loss. Such a hand can veto
    // competing palm choices, never initiate a tap of its own.
    for(int h=0;h<2;h++){
        input.hands[h].triggerHeld=!overSettings && g_pvrCtrl.triggerDown[h];
        if(!g_pvrCtrl.aimValid[h] || !g_pvrCtrl.aimTracked[h])continue;
        const auto& p=g_pvrCtrl.aimPose[h];
        float inv[]={-p.orientation.x,-p.orientation.y,-p.orientation.z,p.orientation.w};
        auto& a=input.hands[h];
        a.valid=true;a.grip=g_pvrCtrl.handGrip[h];a.trigger=!overSettings && g_pvrCtrl.triggerClicked[h];
        a.p={p.position.x,p.position.y,p.position.z};
        a.x=RoomPoint{1,0,0}.view(inv);a.y=RoomPoint{0,1,0}.view(inv);a.z=RoomPoint{0,0,1}.view(inv);
    }
    // Simple has only Select and Menu. Keep Select per hand on palm
    // choices. In the deck it becomes a hold, with the free hand acting
    // as trigger only once a prop is in hand.
    if(universal.source!=1 && available && !ui.palmOnly && !overSettings){
        for(int h=0;h<2;h++){
            auto& a=input.hands[h];
            if(!a.valid || vrTracking.profiles[h]!=6)continue;
            if(h==1 && input.simpleDiscard())continue;
            const bool acting=tablePlay.actor==h || (tableDebug.active && h==1);
            // Simple's Select must stay a grip from the card handoff
            // through the catch. The native glass ray goes away in between.
            const bool catching=tablePlay.coin.phase>=TablePlay::CoinPlay::Card &&
                                tablePlay.coin.phase<=TablePlay::CoinPlay::Closed;
            if(acting || catching || selectionRay(requested) || (h==1 && ui.cardPage && (!ui.palmDuel || tablePlay.preview || (!ui.duel && !ui.handInfo().discard)))){
                a.grip=g_pvrCtrl.triggerDown[h];
                a.trigger=acting && input.hands[1-h].valid && g_pvrCtrl.triggerClicked[1-h];
                if(a.trigger)input.hands[1-h].trigger=false;
            }
        }
    }
    gloves.worldUp=RoomPoint{0,1,0}.view(g.headQNow);
    const bool desk=room && playing && !menu && !story && page<2 && !overSettings && tableEnabled() && g.fovKnown &&
            g.headQNowValid && g.headPosValid && gloves.props.ready && room->screen==Match && !room->status;
    if(room && !desk)deskGlassBus(room)->ready=0;
    const auto beforeCoin=tablePlay.coin.phase;
    const bool wasPair=tablePlay.two.phase!=TablePlay::TwoGlass::Idle;
    auto action=tableDebug.update(tablePlay,input,gloves);
    if(tableDebug.active)aim=false;
    if(desk){
        auto carried=[&](int h)->DWORD{
            auto& b=tablePlay.held[h];
            if(action.cup[h])return action.cup[h];
            return b.kind==RayGlass && b.state>=TablePlay::Hold::Locked?b.id:0u;
        };
        const auto queued=drawDeskGlass(room,gloves,now,carried(0),carried(1),action.highlight,action.marked,
            tableDebug.active || tablePlay.two.phase || tablePlay.tool.phase || tablePlay.coin.phase || tablePlay.actor>=0 || action.highlight || action.marked,action.broken);
        DeskGlassFrame space={};
        bool seated=deskGlassBus(room)->snapshot(space,now) && space.seat.valid;
        deskPrepared=action.broken || (gloves.props.count && (queued || carried(0) || carried(1))) ||
                     (seated && !space.count);
        if(seated)
            gloves.labels.onFelt(space.seat,head,g.headQNow);
    }
    if(beforeCoin!=tablePlay.coin.phase)
        LogLine("[coin] phase=%d hand=%d target=%u face=%u",int(tablePlay.coin.phase),
                tablePlay.coin.hand,tablePlay.coin.target,tablePlay.coin.face);
    static int previousPair=-1;
    if(previousPair!=int(tablePlay.two.phase)){
        auto& pair=tablePlay.two;
        previousPair=int(pair.phase);
        LogLine("[double] phase=%d stage=%llu left=%lu right=%lu hand=%d serial=%ld taken=%d retry=%d native=%ld",
            previousPair,pair.stage,pair.id[0],pair.id[1],pair.hand,pair.serial,int(pair.taken),int(pair.retried),requested);
    }
    if(action.cancelled){
        if(wasPair)LogLine("[double] cancelled or timed out, native=%ld",requested);
        else LogLine("[table] cancelled before submit");
    }
    for(int h=0;h<2;h++){
        if(action.buzz[h])PvrTriggerHaptic(g.session,h,.029f,action.buzz[h]);
        // Preserve consumption across a lost pose. A synthetic zero during
        // tracking loss cannot re-arm a still-pressed button on recovery.
        const bool valid=input.hands[h].valid;
        if((overSettings || action.capture) && (g_pvrCtrl.triggerValue[h]>=.12f || g_pvrCtrl.triggerClicked[h]))swallow[h]=true;
        else if(valid && g_pvrCtrl.triggerValue[h]<.12f)swallow[h]=false;
        if((overSettings || action.capture) && (g_pvrCtrl.buttonADown[h] || g_pvrCtrl.buttonAClicked[h]))blockA[h]=true;
        else if(valid && !g_pvrCtrl.buttonADown[h])blockA[h]=false;
        if((pendingUse || overSettings) && g_pvrCtrl.buttonBDown[h])blockB[h]=true;
        else if(valid && !g_pvrCtrl.buttonBDown[h])blockB[h]=false;
        if(swallow[h]){
            // Both pad publications below must see the same consumed pull.
            g_pvrCtrl.triggerValue[h]=0;g_pvrCtrl.triggerClicked[h]=g_pvrCtrl.triggerDown[h]=false;
        }
        if(blockA[h])g_pvrCtrl.buttonADown[h]=g_pvrCtrl.buttonAClicked[h]=false;
        if(blockB[h])g_pvrCtrl.buttonBDown[h]=g_pvrCtrl.buttonBClicked[h]=false;
    }
    if(action.capture || action.rayHand>=0 || (ui.palmDuel && action.focus.id && !focus.id)){
        canTouch=false;selecting=false;
        focus=action.focus;focusHand=action.focusHand;nearUI=focus.id!=0;
        if((wasPair || tablePlay.two.phase) && action.rayHand<0)aim=false;
        if(action.rayHand>=0){
            pointer=action.rayHand;aim=input.selecting;hand=action.origin;dir=action.dir;
        }
        if(action.tap.id && now-lastTap>300 && input.canTouch){
            lastTap=now;
            InterlockedIncrement(&bus->tapSeq);
            bus->u=action.tap.u;bus->v=action.tap.v;bus->tapId=action.tap.id|(DWORD(focusHand+1)<<24);
            bus->tapTime=now;bus->tapGeometry=geometry;
            InterlockedIncrement(&bus->tapSeq);
            LogLine("[table] confirm hand=%d id=%u skill=%u",focusHand,action.tap.id,tablePlay.skill);
        }else if(action.tap.id && (tablePlay.coin.phase==TablePlay::CoinPlay::Card || tablePlay.tool.phase==TablePlay::AimedTool::Card ||
                                   tablePlay.two.phase==TablePlay::TwoGlass::Opening)){
            tablePlay.clear(room);
        }
    }
    static unsigned prevCard=0,prevHeld[2]={};
    if(prevCard!=tablePlay.card){
        prevCard=tablePlay.card;
        if(prevCard)LogLine("[table] draw id=%u skill=%u",prevCard,tablePlay.skill);
    }
    for(int h=0;h<2;h++){
        const auto& b=tablePlay.held[h];
        if(prevHeld[h]!=b.state){
            LogLine("[table] hand=%d held=%d kind=%ld target=%u stage=%llu",h,int(b.state),b.kind,b.id,b.stage);
            prevHeld[h]=b.state;
        }
    }
    for(int j=0;j<2;j++)if(!canTouch || geometry!=lastGeometry || !g_pvrCtrl.aimValid[j])fingers[j]=Finger{};
    lastGeometry=geometry;
    FamHands fam={};
    for(int h=0;visible && h<2;++h){
        if(!g_pvrCtrl.aimValid[h])continue;
        auto p=g_pvrCtrl.aimPose[h];
        float inv[]={-p.orientation.x,-p.orientation.y,-p.orientation.z,p.orientation.w};
        auto axis=[&](RoomPoint v){return v.view(inv).view(g.headQNow);};
        RoomPoint origin=RoomPoint{p.position.x-g.headPos[0],p.position.y-g.headPos[1],
                                  p.position.z-g.headPos[2]}.view(g.headQNow);
        RoomPoint back=axis({0,0,1});
        bool active=selecting && h==pointer;
        auto target=(tracked&(1u<<h))?packet.hand[h]:basicFingers(g_pvrCtrl.triggerValue[h],g_pvrCtrl.handGrip[h]);
        if(action.pose[h])target=GloveDraw::holding(action.pose[h]);
        // The prop appears in this frame. A filtered half-open pose can
        // leave it outside the palm for several frames at low refresh rates.
        if(action.grip[h].valid)filtering[h].last=0;
        auto handPose=filtering[h].update(target,now);
        RoomPoint indexTip=GloveDraw::fingertip(handPose,h);
        if(playing && !overSettings && page<2 && !menu && !story && !action.capture && !aim && !selecting && !barHot && drag.hand<0){
            fam.tracked|=1u<<h;
            fam.tip[h]=origin+axis(indexTip);
            fam.palm[h]=origin+axis({0,-.011f,.016f});
        }
        if(active){aim=true;hand=origin+axis(GloveDraw::aimOrigin(h));dir=back*(-1);}
        RoomPoint handBase={p.position.x,p.position.y,p.position.z};
        RoomPoint tip=handBase+indexTip.view(inv);
        // A redraw during Reroll can temporarily remove both nav widgets.
        // Do not re-arm a resting fingertip just because the page returned.
        RoomPoint travel=tip+lastChoiceTip[h]*(-1);
        if(dotRoom(travel,travel)>.04f*.04f)choiceHeld[h]=false;
        bool contact=false;
        if(canTouch && !action.grip[h].valid && pointingFinger(handPose.curl[1],g_pvrCtrl.triggerValue[h])){
            float u=0,v=0;
            bool tap=fingers[h].sample(anchor,aspect,tip,now,u,v,contact,ui.panels,&ui);
            auto button=contact?ui.hit(u,v):nullptr;
            tap=fingers[h].onButton(button?button->id:0,tap,ui.panels);
            if(ui.deliberate(button) && choiceHeld[h])tap=false;
            if(!button)contact=false;
            if(contact){
                if(!nearUI || (tap && now-lastTap>300)){
                    focus.id=button->id;focus.u=u;focus.v=v;focusHand=h;
                    nearUI=true;
                }
                if(tap && now-lastTap>300){
                    lastTap=now;
                    if(ui.deliberate(button)){lastChoiceTip[h]=tip;choiceHeld[h]=true;}
                    if(menu)menuTap=true;
                    else {
                        InterlockedIncrement(&bus->tapSeq);
                        bus->u=u;bus->v=v;bus->tapId=button->id;bus->tapTime=now;
                        bus->tapGeometry=geometry;
                        InterlockedIncrement(&bus->tapSeq);
                    }
                    PvrTriggerHaptic(g.session,h,.026f,.38f);
                    LogLine("[touch] hand=%d button=%u uv=%.3f %.3f",h,button->id,u,v);
                }
            }
        }else fingers[h]=Finger{};
        if(menu && !overSettings && !nearUI && pointer==h && !frameControls.navigation){
            auto start=handBase+GloveDraw::aimOrigin(h).view(inv);
            menuRay.cast(anchor,start,RoomPoint{0,0,-1}.view(inv));
            beamStart=(start+head*(-1)).view(g.headQNow);
            beamEnd=(menuRay.end+head*(-1)).view(g.headQNow);
            if(canTouch && menuRay.hit){
                auto button=ui.hit(menuRay.u,menuRay.v);
                if(button){focus={button->id,menuRay.u,menuRay.v};focusHand=h;}
            }
        }else if(canTouch && !menu && !nearUI && pointer==h && (!choosing || selecting)){
            // Keep the projected cursor fixed while the index curls to click.
            auto start=handBase+RoomPoint{h?.00324f:-.00324f,-.003f,-.03f}.view(inv);
            if(focus.cast(ui,anchor,aspect,start,RoomPoint{0,0,-1}.view(inv))){
                focusHand=h;
                beamStart=origin+axis(GloveDraw::aimOrigin(h));
                beamEnd=(focus.point+RoomPoint{-g.headPos[0],-g.headPos[1],-g.headPos[2]}).view(g.headQNow);
            }else if(ui.itemPage || ui.skill || story){
                itemBeam=true;
                beamStart=origin+axis(GloveDraw::aimOrigin(h));
                beamEnd=beamStart+back*(story?-1.05f:ui.skill?-.42f:-.72f);
            }
        }
        gloves.hand(origin,axis({1,0,0}),axis({0,1,0}),back,h,handPose,false,false,contact,action.grip[h]);
    }
    // Resolve both fingertips and the visible panel first, then draw just one ray.
    if(focus.id || now-lastTap<180)aim=false;
    if(itemBeam && !nearUI && !aim)gloves.beam(beamStart,beamEnd,false,false);
    if(aim && !action.hideRay)gloves.beam(hand,hand+dir*(inspecting?1.6f:1.15f),true,!inspecting && room->hovered && room->enabled==requested &&
                       bus->rayHand==DWORD(pointer+1) && now-bus->rayTime<100 && bus->rayTime>bus->raySince);
    if(menu && nearUI && !overSettings){menuFinger=focus;menuRay={};}
    if(menuRay.active)gloves.beam(beamStart,beamEnd,false,menuRay.hit);
    if(focus.id){
        if(!nearUI && !menu)gloves.beam(beamStart,beamEnd);
        if(!ui.palmDuel || focus.id!=action.focus.id)gloves.cornerMarks(ui,anchor,aspect,focus,{g.headPos[0],g.headPos[1],g.headPos[2]},g.headQNow);
    }
    static unsigned lastId=0;
    static ULONGLONG buzz=0;
    if(lastId!=focus.id && focus.id && now-buzz>110){
        if(ui.isChoice(focus.id))LogLine("[choice] %s hand=%d id=%u uv=%.3f %.3f",nearUI?"near":"ray",focusHand,focus.id,focus.u,focus.v);
        if(ui.isCheck(focus.id))LogLine("[check] %s %s hand=%d id=%u uv=%.3f %.3f",focus.id==ui.handButton?"hand":"status",nearUI?"near":"ray",focusHand,focus.id,focus.u,focus.v);
        PvrTriggerHaptic(g.session,focusHand,.012f,.13f);
        buzz=now;
    }
    lastId=focus.id;
    if(room){
        auto mailbox=famMailbox(room);
        mailbox->send(fam,now);
        static unsigned lastPat=0;
        unsigned currentPat=unsigned(mailbox->feedback)&fam.tracked;
        for(int h=0;h<2;++h)if((currentPat&~lastPat)&(1u<<h))
            PvrTriggerHaptic(g.session,h,.024f,.18f);
        lastPat=currentPat;
        auto cursor=pointerUI(room);
        InterlockedIncrement(&cursor->seq);
        cursor->id=menu?0:focus.id;cursor->u=focus.u;cursor->v=focus.v;cursor->tick=now;
        bus->pointerGeometry=geometry;
        InterlockedIncrement(&cursor->seq);
        InterlockedIncrement(&room->seq);
        if(aim && (room->enabled!=requested || bus->rayHand!=DWORD(pointer+1))){
            bus->raySince=now;
            bus->rayHand=pointer+1;
        }
        room->enabled=aim?requested:RayOff;
        room->time=GetTickCount64();
        memcpy(room->hand,&hand,12);memcpy(room->dir,&dir,12);
        InterlockedIncrement(&room->seq);
    }
}
#ifdef PVR_VALIDATE_EYES
// Diagnostic builds only. Compare centre pixels before hands are drawn. No
// screenshots are written and release builds never stall for a GPU readback.
static void ValidateEye(ID3D11RenderTargetView* target,UINT eye,const xrp::EyeCrop& crop){
    static UINT n[2]={};
    if(!g.panel.modeSwitched || !g.blit.srvTex || ++n[eye]>870 || n[eye]%145)return;
    constexpr UINT side=512;
    if(crop.width!=g.color.width || crop.height!=g.color.height || crop.width<side || crop.height<side)return;
    ID3D11Resource* output=nullptr;
    target->GetResource(&output);
    if(!output)return;
    ID3D11Texture2D* cpu[2]={};
    D3D11_MAPPED_SUBRESOURCE rows[2]={};
    D3D11_TEXTURE2D_DESC src={};g.blit.srvTex->GetDesc(&src);
    D3D11_TEXTURE2D_DESC d={};d.Width=d.Height=side;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
    d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    const bool rgba=g.color.format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || g.color.format==DXGI_FORMAT_R8G8B8A8_UNORM;
    for(UINT i=0;i<2;i++){
        d.Format=i?(DXGI_FORMAT)g.color.format:src.Format;
        if(FAILED(g.device->CreateTexture2D(&d,nullptr,&cpu[i])))break;
        UINT x=(g.color.width-side)/2+(i?0:crop.x),y=(g.color.height-side)/2;
        D3D11_BOX box={x,y,0,x+side,y+side,1};
        g.context->CopySubresourceRegion(cpu[i],0,0,0,0,i?output:g.blit.srvTex,i?eye:0,&box);
    }
    if(cpu[1] && src.Format==DXGI_FORMAT_B8G8R8A8_UNORM &&
       SUCCEEDED(g.context->Map(cpu[0],0,D3D11_MAP_READ,0,&rows[0])) &&
       SUCCEEDED(g.context->Map(cpu[1],0,D3D11_MAP_READ,0,&rows[1]))){
        int worst=0,diff=0,edges[2]={};
        for(UINT y=0;y<side;++y){
            BYTE* a=(BYTE*)rows[0].pData+rows[0].RowPitch*y;
            BYTE* b=(BYTE*)rows[1].pData+rows[1].RowPitch*y;
            for(UINT x=0;x<side;x++,a+=4,b+=4){
                for(int k=0;k<3;k++){
                    int delta=abs(int(a[k])-int(b[rgba?2-k:k]));
                    if(delta>worst)worst=delta;
                    diff+=delta;
                }
                if(x){edges[0]+=abs(int(a[1])-a[-3]);edges[1]+=abs(int(b[1])-b[-3]);}
            }
        }
        LogLine("[pixel-check] eye=%u frame=%u rgb_max=%d sum=%d green_edges=%d/%d",eye,n[eye],worst,diff,edges[0],edges[1]);
    }
    for(int i=0;i<2;i++)if(cpu[i]){
        if(rows[i].pData)g.context->Unmap(cpu[i],0);
        cpu[i]->Release();
    }
    output->Release();
}
#endif
#include "menu_stereo.h"
void RenderOneFrame()
{
    XrFrameWaitInfo fwi;
    memset(&fwi, 0, sizeof(fwi));
    fwi.type = XR_TYPE_FRAME_WAIT_INFO;

    XrFrameState fs;
    memset(&fs, 0, sizeof(fs));
    fs.type = XR_TYPE_FRAME_STATE;

    XrResult r = p_xrWaitFrame(g.session, &fwi, &fs);
    if (XR_FAILED(r)) {
        LogLine("xrWaitFrame -> %d %s", static_cast<int>(r), ResultName(r));
        g.dropped++;
        if (r == XR_ERROR_SESSION_LOST || r == XR_ERROR_CALL_ORDER_INVALID) g.fatal = true;
        return;
    }

    XrFrameBeginInfo fbi;
    memset(&fbi, 0, sizeof(fbi));
    fbi.type = XR_TYPE_FRAME_BEGIN_INFO;

    r = p_xrBeginFrame(g.session, &fbi);
    if (XR_FAILED(r)) {
        // Leave the frame in a clean state before the next xrWaitFrame.
        LogLine("xrBeginFrame -> %d %s", static_cast<int>(r), ResultName(r));
        XrFrameEndInfo fei;
        memset(&fei, 0, sizeof(fei));
        fei.type                 = XR_TYPE_FRAME_END_INFO;
        fei.displayTime          = fs.predictedDisplayTime;
        fei.environmentBlendMode = g.blendMode;
        fei.layerCount           = 0;
        CountEndFrame(p_xrEndFrame(g.session, &fei), false);
        if (r == XR_ERROR_SESSION_LOST) g.fatal = true;
        return;
    }

    // A layer needs a reference space; without one only an empty frame is legal.
    // The head pose is published before the shouldRender test: an idle headset does
    // not ask for frames, and its pose is still valid.
    g_frameTime = fs.predictedDisplayTime;

    // HUD placement for this frame (only when the panel is acting as the in-scene HUD).
    // Every field is validated here, so the submit path never forwards a garbage pose.
    g_hudPoseValid = false;
    if (g.panel.hudMode && g.viewSpace != XR_NULL_HANDLE && p_xrLocateSpace) {
        XrSpaceLocation sl = { XR_TYPE_SPACE_LOCATION };
        const XrResult lr = p_xrLocateSpace(g.viewSpace, g.space, fs.predictedDisplayTime, &sl);
        if (XR_SUCCEEDED(lr) &&
            (sl.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) &&
            (sl.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT)) {
            const float depth = 1.6f;
            const float qx = sl.pose.orientation.x, qy = sl.pose.orientation.y;
            const float qz = sl.pose.orientation.z, qw = sl.pose.orientation.w;
            const float fx = -2.0f * (qx * qz + qw * qy);      // OpenXR forward is -Z
            const float fy = -2.0f * (qy * qz - qw * qx);
            const float fz = -(1.0f - 2.0f * (qx * qx + qy * qy));
            g_hudPose.orientation = sl.pose.orientation;
            g_hudPose.position.x = sl.pose.position.x + fx * depth;
            g_hudPose.position.y = sl.pose.position.y + fy * depth;
            g_hudPose.position.z = sl.pose.position.z + fz * depth;
            g_hudW = 1.92f * (depth / 1.80f);
            g_hudH = 1.08f * (depth / 1.80f);
            const bool finite = g_hudPose.position.x == g_hudPose.position.x &&
                                g_hudPose.position.y == g_hudPose.position.y &&
                                g_hudPose.position.z == g_hudPose.position.z &&
                                fabsf(g_hudPose.position.x) < 100.0f &&
                                fabsf(g_hudPose.position.y) < 100.0f &&
                                fabsf(g_hudPose.position.z) < 100.0f;
            g_hudPoseValid = finite;
        }
    }
    if(!vrOptions.open)vrSettings.refresh(GetTickCount());
    vrSettings.comfort().send(g.headView);
    PublishHeadPose(fs.predictedDisplayTime);

    auto room=g.headView?spatialControl(g.headView):nullptr;
    bool cinema=room && room->status && g.panel.modeSwitched;
    bool intro=room && useTheatre((ScreenKind)room->screen) && !g.panel.modeSwitched && g_windowPanel;
    if(intro!=introScreen){introScreen=intro;g.panel.anchorValid=false;}
    static bool lastCinema=false,lastStory=false;
    const bool story=cinema && storyScreen((ScreenKind)room->screen);
    static bool screenPlaced=false;
    static XrPosef screenPose;
    static RoomBoard storyAnchor;
    if(lastCinema!=cinema || lastStory!=story) {
        LogLine("[cinema] screen=%ld active=%d story=%d",room?room->screen:0,cinema,story);
        lastCinema=cinema;lastStory=story;screenPlaced=false;
        if(room) InterlockedIncrement(&room->center);
    }
    if(room && g.panel.modeSwitched && PvrGetFileAttributes(pvr_path("panel_reanchor"))!=INVALID_FILE_ATTRIBUTES){
        PvrDeleteFile(pvr_path("panel_reanchor"));
        InterlockedIncrement(&room->center);
        screenPlaced=false;
    }
    if(cinema && !screenPlaced && g.headQNowValid && g.headPosValid) {
        RoomBoard screen;
        screen.place(g.headQNow,g.headPos,story?storyDepth:3.2f,16.f/9);
        float yaw=atan2f(-screen.right.z,screen.right.x);
        if(story){
            storyAnchor=screen;storyAnchor.orient(yaw,0);
            LogLine("[story] distance=%.2f width=%.2f",storyDepth,storyWidth);
        }
        screenPose.orientation={0,sinf(yaw*.5f),0,cosf(yaw*.5f)};
        screenPose.position={screen.center.x,screen.center.y,screen.center.z};
        screenPlaced=true;
    }
    // Poll VR controllers every frame
    if(room)vrTracking.recenter(room->center);
    PvrPollControllers(g.session, g.space, fs.predictedDisplayTime, p_xrLocateSpace, g.panel.modeSwitched, g.cfg.sourceWindow, ownsTableGrips(room),tablePlay.awaitingUse(),
                       room && !room->status && !introScreen);

    bool menuHands=closeMenu() && g.cfg.mode==xrp::Mode::Stereo_SBS && !g.panel.modeSwitched && g.panel.enabled && g.panel.prepared &&
        !g.panel.disabled && !g.sbsQuad && g_back[0].prepared && g_back[1].prepared &&
        g.headQNowValid && g.headPosValid && room && !room->status &&
        PvrGetFileAttributes(pvr_path("panel_world"))==INVALID_FILE_ATTRIBUTES &&
        PvrGetFileAttributes(pvr_path("ui_frame"))==INVALID_FILE_ATTRIBUTES;
    if(menuHands)EnsurePanelAnchor(g.panel);
    const bool haveSource = (g.space != XR_NULL_HANDLE) && PollSourceAppearance();
    const bool storyPass=story && screenPlaced && g.cfg.mode==xrp::Mode::Stereo_SBS && !g.sbsQuad &&
        g.headQNowValid && g.headPosValid && g.fovKnown && haveSource && fs.shouldRender && stereoMenu.initShader();
    prepareHands(room,!cinema && g.panel.modeSwitched,menuHands,storyPass?&storyAnchor:nullptr);
    const bool mirrorMatch=eyeMirrorSupported && room && room->screen==Match && !room->status &&
        !cinema && !menuHands && !storyPass && g.panel.modeSwitched && fs.shouldRender && haveSource;
    eyeMirror.tick(mirrorMatch);
    // Keep the guide readable while controllers are resting or reacquiring.
    menuHands=menuHands && (gloves.suit.tracked!=0 || gloves.panel.visible);
    // Movement telemetry: says whether a stick push actually became a key event, and to
    // which window it went.  Without it "the stick does nothing" cannot be split into
    // "no input reached us" vs "the game ignored the synthetic key".
    {
        static int s_lastMove = 0;
        const int nowMove = (g_pvrCtrl.keyHoldingW ? 1 : 0) | (g_pvrCtrl.keyHoldingA ? 2 : 0) |
                            (g_pvrCtrl.keyHoldingS ? 4 : 0) | (g_pvrCtrl.keyHoldingD ? 8 : 0);
        if (nowMove != s_lastMove) {
            s_lastMove = nowMove;
            LogLine("[move] WASD mask=0x%X (W=%d A=%d S=%d D=%d) stickL=(%.2f,%.2f) "
                    "stickR=(%.2f,%.2f) hwnd=%p desktopFocus=%p",
                    nowMove, g_pvrCtrl.keyHoldingW ? 1 : 0, g_pvrCtrl.keyHoldingA ? 1 : 0,
                    g_pvrCtrl.keyHoldingS ? 1 : 0, g_pvrCtrl.keyHoldingD ? 1 : 0,
                    static_cast<double>(g_pvrCtrl.thumbstick[0].x),
                    static_cast<double>(g_pvrCtrl.thumbstick[0].y),
                    static_cast<double>(g_pvrCtrl.thumbstick[1].x),
                    static_cast<double>(g_pvrCtrl.thumbstick[1].y),
                    (void*)g.cfg.sourceWindow, (void*)GetForegroundWindow());
        }
    }

    // Frame interval for the panel, measured on every iteration: the runtime keeps
    // pacing xrWaitFrame at its own rate even when it asks for no rendering.
    if (g.panel.enabled && g.panel.prepared) NoteFrameInterval(QpcMs());

    auto padPull=[](int h){
        float value=g_pvrCtrl.triggerValue[h];
        return g_pvrCtrl.triggerDown[h]?fmaxf(.56f,value):fminf(.24f,value);
    };
    // Publish the gamepad state BEFORE the render check: a skipped frame must not freeze
    // the pad, and with an idle headset nothing renders at all.
    {
        PvrPadState pad;
        memset(&pad, 0, sizeof(pad));
        if (g_pvrCtrl.ready) {
            pad.lx = g_pvrCtrl.thumbstick[0].x;
            pad.ly = g_pvrCtrl.thumbstick[0].y;
            pad.rx = g_pvrCtrl.thumbstick[1].x;
            pad.ry = g_pvrCtrl.thumbstick[1].y;
            pad.lt = padPull(0);
            pad.rt = padPull(1);
            uint32_t b = 0;
            if (g_pvrCtrl.buttonADown[0] || g_pvrCtrl.buttonADown[1]) b |= 1u << 0;
            if (g_pvrCtrl.buttonBDown[0] || g_pvrCtrl.buttonBDown[1]) b |= 1u << 1;
            if (g_pvrCtrl.lastNavDown[0] || g_pvrCtrl.lastNavDown[1]) b |= 1u << 2;
            if (g_pvrCtrl.lastNavUp[0]   || g_pvrCtrl.lastNavUp[1])   b |= 1u << 3;
            if (g_pvrCtrl.triggerDown[0]) b |= 1u << 4;
            if (g_pvrCtrl.triggerDown[1]) b |= 1u << 5;
        pad.turnYaw = s_turnYawPublished;
            pad.buttons = b | frameControls.worldPad;
        }
        if (g.headView) pvr_pad_write(g.headView, &pad);
    }

    if ((!fs.shouldRender && !g.forceSubmit) || !haveSource) {
        if (!haveSource && fs.shouldRender && g.frameIndex < 3) {
            LogLine("nothing to show (space=%d source=%d), submitting an empty frame",
                    (g.space != XR_NULL_HANDLE) ? 1 : 0, wgc::Texture() ? 1 : 0);
        }
        EndFrameEmpty(fs.predictedDisplayTime);
        g.frameIndex++;
        return;
    }
    if (!fs.shouldRender && g.forceSubmit)
        g.forcedFrames++;

    const auto& color=stereoMenu.target(menuHands);
    if(menuHands && (!stereoMenu.init() || !gloves.init(g.device,color.width,color.height))){
        static bool logged=false;
        if(!logged)LogLine("[menu] stereo pass unavailable, retaining panel cursor");
        logged=true;menuHands=false;menuRay={};
    }
    const auto& frameColor=menuHands?color:g.color;

    // ---- acquire ---------------------------------------------------------
    uint32_t colorIndex = 0;
    XrSwapchainImageAcquireInfo ai;
    memset(&ai, 0, sizeof(ai));
    ai.type = XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO;
    r = p_xrAcquireSwapchainImage(frameColor.handle, &ai, &colorIndex);
    if (XR_FAILED(r)) {
        LogLine("xrAcquireSwapchainImage(color) -> %d %s", static_cast<int>(r), ResultName(r));
        if(&frameColor!=&g.color)stereoMenu.fallback();
        EndFrameEmpty(fs.predictedDisplayTime);
        g.frameIndex++;
        return;
    }
    if (colorIndex >= frameColor.imageCount || !frameColor.views) {
        LogLine("acquired colour image index %u out of range (%u images)", colorIndex,
                frameColor.imageCount);
        XrSwapchainImageReleaseInfo ri;
        memset(&ri, 0, sizeof(ri));
        ri.type = XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO;
        p_xrReleaseSwapchainImage(frameColor.handle, &ri);
        if(&frameColor!=&g.color)stereoMenu.fallback();
        EndFrameEmpty(fs.predictedDisplayTime);
        g.frameIndex++;
        return;
    }

    XrSwapchainImageWaitInfo wi;
    memset(&wi, 0, sizeof(wi));
    wi.type    = XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO;
    wi.timeout = XR_INFINITE_DURATION;
    r = p_xrWaitSwapchainImage(frameColor.handle, &wi);
    if (XR_FAILED(r)) {
        LogLine("xrWaitSwapchainImage(color) -> %d %s", static_cast<int>(r), ResultName(r));
        XrSwapchainImageReleaseInfo ri;
        memset(&ri, 0, sizeof(ri));
        ri.type = XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO;
        p_xrReleaseSwapchainImage(frameColor.handle, &ri);
        if(&frameColor!=&g.color)stereoMenu.fallback();
        EndFrameEmpty(fs.predictedDisplayTime);
        g.frameIndex++;
        return;
    }

    uint32_t depthIndex = 0;
    bool depthAcquired = false;
    if (!menuHands && !storyPass && g.depth.handle != XR_NULL_HANDLE) {
        r = p_xrAcquireSwapchainImage(g.depth.handle, &ai, &depthIndex);
        if (XR_SUCCEEDED(r)) {
            r = p_xrWaitSwapchainImage(g.depth.handle, &wi);
            if (XR_SUCCEEDED(r)) {
                depthAcquired = true;
            } else {
                XrSwapchainImageReleaseInfo ri;
                memset(&ri, 0, sizeof(ri));
                ri.type = XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO;
                p_xrReleaseSwapchainImage(g.depth.handle, &ri);
                LogLine("xrWaitSwapchainImage(depth) -> %d %s", static_cast<int>(r), ResultName(r));
            }
        } else {
            LogLine("xrAcquireSwapchainImage(depth) -> %d %s", static_cast<int>(r), ResultName(r));
        }
    }

    // ---- fill ------------------------------------------------------------
    const int srcW = g.usingSharedScene ? g.sharedSceneW : wgc::Width();
    const int srcH = g.usingSharedScene ? g.sharedSceneH : wgc::Height();
    xrp::EyeCrop crops[2];
    // ---- the captured UI (ONE Slate draw, glyphs intact) -------------------
    // uipipe's float mode renders Slate once into its own texture and shares it; drawing it
    // here, per eye, is what replaces the lost second Slate draw without ever submitting a
    // second composition layer (that combination crashed the driver).
    ID3D11Texture2D* uiTex = nullptr;
    uint32_t uiWsrc = 0, uiHsrc = 0;
    const bool uiInFrame =
        (PvrGetFileAttributes(pvr_path("ui_frame")) != INVALID_FILE_ATTRIBUTES);
    if (uiInFrame && g.headView) {
        PvrPipeState ps;
        memset(&ps, 0, sizeof(ps));
        if (pvr_pipe_read(g.headView, &ps) && ps.uiValid && ps.uiW && ps.uiH) {
            const double nowUi = static_cast<double>(GetTickCount64()) / 1000.0;
            if (nowUi - ps.uiTimeS <= 2.0) {
                const uint32_t uSlot = ps.uiIdx & 1u;
                uiTex = ResolveSharedTex(g.sharedUi, uSlot, ps.uiHandles[uSlot]);
                uiWsrc = ps.uiW;
                uiHsrc = ps.uiH;
            }
        }
    }

    xrp::ComputeEyeCrops(g.cfg.mode, srcW, srcH, crops);
    static int loggedW=0,loggedH=0,loggedState=-1;
    const int state=cinema?2:g.panel.modeSwitched?1:menuHands?3:0;
    if(loggedW!=srcW || loggedH!=srcH || loggedState!=state){
        LogLine("[quality] %s source %dx%d, L %dx%d R %dx%d -> %ux%u per eye, panel %ux%u",
            cinema?"cinema":state==1?"play":"menu",srcW,srcH,crops[0].width,crops[0].height,
            crops[1].width,crops[1].height,frameColor.width,frameColor.height,g.panel.width,g.panel.height);
        loggedW=srcW;loggedH=srcH;loggedState=state;
    }

    bool drew = false;
    for (uint32_t eye = 0; eye < 2; ++eye) {
        float uv[4];
        UvFromCrop(crops[eye], srcW, srcH, uv);
        ID3D11DepthStencilView* dsv = nullptr;
        if (depthAcquired && g.depth.views && depthIndex < g.depth.imageCount) {
            dsv = g.depth.views[depthIndex * 2u + eye];
        }
        ID3D11RenderTargetView* rtv = frameColor.views[colorIndex * 2u + eye];
        if(menuHands || storyPass){
            stereoMenu.draw(eye,rtv,frameColor,storyPass?&storyAnchor:nullptr);
            drew=true;
            continue;
        }

        // Stereoscopic reticle in each eye's true asymmetric OpenXR frustum
        // converging straight ahead at ~1.6 m depth.
        float reticle[4] = { 0.5f, 0.5f, 0.012f, 0.0f };
        if (g.fovKnown) {
            const float tL = tanf(g.fov[eye][0]);
            const float tR = tanf(g.fov[eye][1]);
            const float tU = tanf(g.fov[eye][2]);
            const float tD = tanf(g.fov[eye][3]);
            float tx = 0.0f, ty = 0.0f;
            if (g.cfg.mode == xrp::Mode::Stereo_SBS) {
                const float dz = 1.6f + g.headToEye[eye][2];
                if (dz > 0.1f) {
                    tx = -g.headToEye[eye][0] / dz;
                    ty = -g.headToEye[eye][1] / dz;
                }
            }
            if ((tR - tL) > 0.1f && (tU - tD) > 0.1f) {
                reticle[0] = (tx - tL) / (tR - tL);
                reticle[1] = (tU - ty) / (tU - tD);
            }
        } else if (g.cfg.mode == xrp::Mode::Stereo_SBS) {
            reticle[0] += (eye == 0) ? +0.0055f : -0.0055f;
        }

        if (!DrawQuad(g.blit, rtv, dsv, uv, static_cast<int>(g.color.width),
                      static_cast<int>(g.color.height),
                      IsSrgbFormat(static_cast<DXGI_FORMAT>(g.color.format)),
                      nullptr)) {   // reticle overlay removed: it is drawn ON TOP of the
                                    // game image (cyan ring + magenta dot), which is what
                                    // the user saw as a stray crosshair in VR.  Interaction
                                    // is buttons-only now, so nothing needs it.
            LogLine("draw failed for eye %u", eye);
            break;
        }
        drew = true;

        if (uiTex &&
            EnsureBlitter(g.uiBlit, g.device, g.context) &&
            EnsureSourceSrv(g.uiBlit, uiTex,
                            IsSrgbFormat(static_cast<DXGI_FORMAT>(g.color.format))) &&
            DrawQuadOverlay(g.uiBlit, rtv, static_cast<int>(g.color.width),
                            static_cast<int>(g.color.height),
                            IsSrgbFormat(static_cast<DXGI_FORMAT>(g.color.format)))) {
            static int s_uiDrawn = 0;
            if (s_uiDrawn < 4) {
                ++s_uiDrawn;
                LogLine("ui: composited %ux%u UI into eye %u of the SBS frame",
                        uiWsrc, uiHsrc, eye);
            }
        }
#ifdef PVR_VALIDATE_EYES
        ValidateEye(rtv,eye,crops[eye]);
#endif
        if(gloves.draw(g.device,g.context,rtv,g.color.width,g.color.height,g.fov[eye],g.headToEye[eye]))
            deskEyes|=1u<<eye;
        if(!eye && mirrorMatch)
            eyeMirror.present(g.cfg.sourceWindow,g.context,rtv,g.fovKnown?g.fov[0]:nullptr);
    }
    g.context->Flush();

    if (depthAcquired) {
        XrSwapchainImageReleaseInfo ri;
        memset(&ri, 0, sizeof(ri));
        ri.type = XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO;
        const XrResult rr = p_xrReleaseSwapchainImage(g.depth.handle, &ri);
        if (XR_FAILED(rr)) {
            LogLine("xrReleaseSwapchainImage(depth) -> %d %s", static_cast<int>(rr), ResultName(rr));
        }
    }

    {
        XrSwapchainImageReleaseInfo ri;
        memset(&ri, 0, sizeof(ri));
        ri.type = XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO;
        r = p_xrReleaseSwapchainImage(frameColor.handle, &ri);
        if (XR_FAILED(r)) {
            LogLine("xrReleaseSwapchainImage(color) -> %d %s", static_cast<int>(r), ResultName(r));
        }
    }

    if (!drew) {
        EndFrameEmpty(fs.predictedDisplayTime);
        g.frameIndex++;
        return;
    }

    // ---- layers ----------------------------------------------------------
    XrSwapchainSubImage sub;
    memset(&sub, 0, sizeof(sub));
    sub.swapchain          = frameColor.handle;
    sub.imageRect.offset.x = 0;
    sub.imageRect.offset.y = 0;
    sub.imageRect.extent.width  = static_cast<int32_t>(frameColor.width);
    sub.imageRect.extent.height = static_cast<int32_t>(frameColor.height);

    XrCompositionLayerQuad quad;
    memset(&quad, 0, sizeof(quad));
    // Stereo floating screen: one quad per eye, same pose, half-width sub-rects of the
    // SBS source.  A projection layer always fills the whole field of view (so the image
    // is welded to the face); a quad pair keeps the panel anchored in the room while
    // still giving each eye its own perspective of the same plane.
    XrCompositionLayerQuad quadL;
    memset(&quadL, 0, sizeof(quadL));
    XrCompositionLayerQuad quadR;
    memset(&quadR, 0, sizeof(quadR));
    XrCompositionLayerCylinderKHR cyl;   // XR_KHR_composition_layer_cylinder
    memset(&cyl, 0, sizeof(cyl));
    XrCompositionLayerProjection proj;
    memset(&proj, 0, sizeof(proj));
    XrCompositionLayerProjectionView pv[2];
    memset(pv, 0, sizeof(pv));
    XrCompositionLayerDepthInfoKHR depthInfo[2];
    memset(depthInfo, 0, sizeof(depthInfo));

    const XrCompositionLayerBaseHeader* layers[2] = { nullptr, nullptr };
    bool layerOk = false;

    // ---- which layer type ------------------------------------------------
    // MonoCylinder uses a cylinder layer only when Init() managed to enable
    // XR_KHR_composition_layer_cylinder; otherwise it is exactly Mono.
    const bool wantCylinder = (g.cfg.mode == xrp::Mode::MonoCylinder);
    const bool cylinderPath = wantCylinder && g.cylinderEnabled;

    if (cylinderPath) {
        // Radius is the screen distance, i.e. the viewer sits on the cylinder
        // axis and the image is the same 3 m in front as the Mono quad.
        float radius = g.cfg.screenDistanceMeters;
        if (!(radius > 0.0f)) radius = 1.0f;
        float widthM = g.cfg.screenWidthMeters;
        if (!(widthM > 0.0f)) widthM = 1.0f;

        // The arc that is screenWidthMeters long: arc = radius * centralAngle,
        // so centralAngle = width / radius, clamped to the extension's usable
        // range (a full turn is the widest arc a cylinder can carry).
        const float kPi             = 3.14159265358979323846f;
        const float kMaxCentralAngle = 2.0f * kPi;
        const float kMinCentralAngle = 0.01f;   // ~0.57 deg, below that a sliver
        float centralAngle = widthM / radius;
        if (centralAngle > kMaxCentralAngle) centralAngle = kMaxCentralAngle;
        if (centralAngle < kMinCentralAngle) centralAngle = kMinCentralAngle;

        // aspectRatio is the image's height/width; the runtime derives the
        // on-screen height as arc * aspectRatio, which reproduces the source
        // aspect exactly.
        float aspect = 1.0f;
        if (srcW > 0 && srcH > 0) {
            aspect = static_cast<float>(srcH) / static_cast<float>(srcW);
        }
        if (!(aspect > 0.0f)) aspect = 0.5f;

        sub.imageArrayIndex = 0;
        cyl.type          = XR_TYPE_COMPOSITION_LAYER_CYLINDER_KHR;
        cyl.next          = nullptr;
        cyl.layerFlags    = 0;
        cyl.space         = g.space;
        cyl.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
        cyl.subImage      = sub;
        cyl.pose          = IdentityPose();   // at the origin, identity orientation
        cyl.radius        = radius;
        cyl.centralAngle  = centralAngle;
        cyl.aspectRatio   = aspect;

        if (!g.cylinderLogged) {
            g.cylinderLogged = true;
            const float arcM   = radius * centralAngle;
            const float heightM = arcM * aspect;
            LogLine("cylinder: radius=%.3f m (screenDistanceMeters=%.3f) "
                    "width=%.3f m -> centralAngle=width/radius=%.5f rad (%.2f deg), "
                    "arc=%.3f m aspect=h/w=%.5f (source %dx%d) -> height=arc*aspect=%.3f m",
                    static_cast<double>(radius),
                    static_cast<double>(g.cfg.screenDistanceMeters),
                    static_cast<double>(widthM),
                    static_cast<double>(centralAngle),
                    static_cast<double>(centralAngle) * 180.0 / 3.14159265358979323846,
                    static_cast<double>(arcM),
                    static_cast<double>(aspect), srcW, srcH,
                    static_cast<double>(heightM));
        }

        layers[0] = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&cyl);
        layerOk = true;
    } else if (wantCylinder || g.cfg.mode == xrp::Mode::Mono) {
        // Mono, and MonoCylinder when the extension is missing.
        float widthM = g.cfg.screenWidthMeters;
        float distM  = g.cfg.screenDistanceMeters;
        if (widthM <= 0.0f) widthM = 1.0f;
        if (distM <= 0.0f)  distM  = 1.0f;

        // Aspect preserved from the source: the quad maps the whole image rect,
        // so the quad's own aspect must equal the source's aspect.
        float heightM = widthM;
        if (srcW > 0 && srcH > 0) {
            heightM = widthM * (static_cast<float>(srcH) / static_cast<float>(srcW));
        }
        if (heightM <= 0.0f) heightM = 0.1f;

        sub.imageArrayIndex = 0;
        quad.type            = XR_TYPE_COMPOSITION_LAYER_QUAD;
        quad.layerFlags      = 0;
        quad.space           = g.space;
        quad.eyeVisibility   = XR_EYE_VISIBILITY_BOTH;
        quad.subImage        = sub;
        quad.pose            = IdentityPose();
        quad.pose.position.z = -distM;
        quad.size.width      = widthM;
        quad.size.height     = heightM;

        layers[0] = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&quad);
        layerOk = true;
    } else if (g.sbsQuad && g.color.width >= 2) {
        // ---- stereo floating screen (one quad per eye) ----------------------
        float widthM = g.cfg.screenWidthMeters;
        float distM  = g.cfg.screenDistanceMeters;
        if (widthM <= 0.0f) widthM = 2.4f;
        if (distM  <= 0.0f) distM  = 2.0f;

        // Geometry follows the *source* crop, not the swapchain: the eye image is one
        // half of an SBS frame (8:9 here), while the swapchain is the runtime's square
        // recommended size.  Using the swapchain aspect produced a 2 x 4 m sliver.
        const int32_t halfW = static_cast<int32_t>(g.color.width) / 2;
        const int32_t hgt   = static_cast<int32_t>(g.color.height);
        const float eyeAspect = (srcW > 0 && srcH > 0)
                              ? (static_cast<float>(srcW) * 0.5f) / static_cast<float>(srcH)
                              : 1.0f;
        float heightM = (eyeAspect > 0.01f) ? widthM / eyeAspect : widthM;
        if (heightM <= 0.0f) heightM = 0.1f;

        quadL.type            = XR_TYPE_COMPOSITION_LAYER_QUAD;
        quadL.layerFlags      = 0;
        quadL.space           = g.space;
        quadL.eyeVisibility   = XR_EYE_VISIBILITY_LEFT;
        quadL.subImage.swapchain        = g.color.handle;
        quadL.subImage.imageArrayIndex  = 0;
        quadL.subImage.imageRect.offset.x       = 0;
        quadL.subImage.imageRect.offset.y       = 0;
        quadL.subImage.imageRect.extent.width   = halfW;
        quadL.subImage.imageRect.extent.height  = hgt;
        quadL.pose            = IdentityPose();
        quadL.pose.position.z = -distM;
        quadL.size.width      = widthM;
        quadL.size.height     = heightM;

        quadR = quadL;
        quadR.eyeVisibility = XR_EYE_VISIBILITY_RIGHT;
        quadR.subImage.imageRect.offset.x = halfW;

        layers[0] = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&quadL);
        layers[1] = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&quadR);
        layerOk = true;

        static bool quadLogged = false;
        if (!quadLogged) {
            quadLogged = true;
            LogLine("sbs quad pair: %.3f x %.3f m at %.3f m, eye L/R halves of %dx%d "
                    "(floating screen, not a projection layer; quad aspect %.4f from source %dx%d)",
                    static_cast<double>(widthM), static_cast<double>(heightM),
                    static_cast<double>(distM), static_cast<int>(g.color.width),
                    static_cast<int>(g.color.height), static_cast<double>(eyeAspect), srcW, srcH);
        }
    } else {
        XrViewLocateInfo vli;
        memset(&vli, 0, sizeof(vli));
        vli.type                  = XR_TYPE_VIEW_LOCATE_INFO;
        vli.viewConfigurationType = g.viewConfig;
        vli.displayTime           = fs.predictedDisplayTime;
        vli.space                 = g.space;

        XrViewState vs;
        memset(&vs, 0, sizeof(vs));
        vs.type = XR_TYPE_VIEW_STATE;

        for (int i = 0; i < 2; ++i) {
            memset(&g.views[i], 0, sizeof(g.views[i]));
            g.views[i].type = XR_TYPE_VIEW;
        }
        uint32_t located = 0;
        r = p_xrLocateViews(g.session, &vli, &vs, 2, &located, g.views);
        if (XR_FAILED(r) || located < 2) {
            LogLine("xrLocateViews -> %d %s, located %u - empty frame",
                    static_cast<int>(r), ResultName(r), located);
            EndFrameEmpty(fs.predictedDisplayTime);
            g.frameIndex++;
            return;
        }
        if ((vs.viewStateFlags & XR_VIEW_STATE_POSITION_VALID_BIT) == 0 && g.frameIndex < 2) {
            LogLine("view positions not valid yet (orientationValid=%d positionValid=%d)",
                    (vs.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT) ? 1 : 0,
                    (vs.viewStateFlags & XR_VIEW_STATE_POSITION_VALID_BIT) ? 1 : 0);
        }

        // ---- reprojection: declare the pose the frame was rendered with -------
        // Sampled once per frame, before the two view structs are filled.
        XrQuaternionf nowQ;
        nowQ.x = g.headQNow[0]; nowQ.y = g.headQNow[1];
        nowQ.z = g.headQNow[2]; nowQ.w = g.headQNow[3];

        AppliedPoseRead ap;
        memset(&ap, 0, sizeof(ap));
        bool apOk = false;
        if (!g.noReproj) {
            apOk = ReadAppliedPose(&ap) && ap.ageMs >= -50.0 &&
                   ap.ageMs <= PVR_AP_STALE_S * 1000.0;
            if (apOk) {
                // Sanity: the declared pose is at most a few frames of head motion away
                // from the pose published this frame (which is the one the game consumed).
                // Anything larger is not a lag but a mismatch -- a foreign space, a stale
                // block, or a rotation the game clamped or undid -- and declaring it would
                // tear the image.  Fall back to the display pose instead of guessing.
                const double deltaDeg = QuatAngleDeg(ap.q, nowQ);
                if (deltaDeg > 45.0 || !g.headQNowValid) {
                    _snprintf_s(g_apWhy, sizeof(g_apWhy), _TRUNCATE,
                                "read ok q=(%.4f %.4f %.4f %.4f) but %.1f deg away from the pose "
                                "published this frame q=(%.4f %.4f %.4f %.4f) (limit 45, valid=%d)",
                                static_cast<double>(ap.q.x), static_cast<double>(ap.q.y),
                                static_cast<double>(ap.q.z), static_cast<double>(ap.q.w),
                                deltaDeg,
                                static_cast<double>(nowQ.x), static_cast<double>(nowQ.y),
                                static_cast<double>(nowQ.z), static_cast<double>(nowQ.w),
                                g.headQNowValid ? 1 : 0);
                    apOk = false;
                }
            }
            if (apOk) {
                g.reprojUsed++;
            } else {
                g.reprojSkipped++;
            }
            if (!g.reprojLogged || (static_cast<double>(GetTickCount64()) / 1000.0) >= g.reprojLogAt) {
                g.reprojLogAt = static_cast<double>(GetTickCount64()) / 1000.0 + 1.0;
                g.reprojLogged = true;
                if (apOk) {
                    LogLine("[reproj] declaring the RENDER pose: q=(%.4f %.4f %.4f %.4f) "
                            "age %.1f ms, %.2f deg behind the pose published now (headPos=%d) "
                            "-> the runtime reprojects that difference | used %lld skipped %lld",
                            static_cast<double>(ap.q.x), static_cast<double>(ap.q.y),
                            static_cast<double>(ap.q.z), static_cast<double>(ap.q.w),
                            ap.ageMs, QuatAngleDeg(ap.q, nowQ),
                            ap.headPos, g.reprojUsed, g.reprojSkipped);
                } else {
                    LogLine("[reproj] no usable render pose this frame - declaring the predicted "
                            "display pose (the pre-reprojection behaviour) | used %lld skipped %lld | "
                            "reason: %s", g.reprojUsed, g.reprojSkipped, g_apWhy);
                }
            }
        }

        for (uint32_t eye = 0; eye < 2; ++eye) {
            XrSwapchainSubImage s = sub;
            s.imageArrayIndex = eye;
            pv[eye].type     = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
            pv[eye].next     = nullptr;
            pv[eye].pose     = g.views[eye].pose;
            if (apOk && !g.noReproj)
                pv[eye].pose.orientation = ap.q;   // position stays the runtime's own
            pv[eye].fov      = g.views[eye].fov;
            pv[eye].subImage = s;

            if (g.depthLayerEnabled && depthAcquired) {
                depthInfo[eye].type                  = XR_TYPE_COMPOSITION_LAYER_DEPTH_INFO_KHR;
                depthInfo[eye].next                  = nullptr;
                depthInfo[eye].subImage.swapchain     = g.depth.handle;
                depthInfo[eye].subImage.imageRect.offset.x = 0;
                depthInfo[eye].subImage.imageRect.offset.y = 0;
                depthInfo[eye].subImage.imageRect.extent.width  = static_cast<int32_t>(g.depth.width);
                depthInfo[eye].subImage.imageRect.extent.height = static_cast<int32_t>(g.depth.height);
                depthInfo[eye].subImage.imageArrayIndex = eye;
                depthInfo[eye].minDepth = 0.0f;
                depthInfo[eye].maxDepth = 1.0f;
                depthInfo[eye].nearZ    = 0.05f;
                depthInfo[eye].farZ     = 100.0f;
                pv[eye].next = &depthInfo[eye];
            }
        }

        proj.type      = XR_TYPE_COMPOSITION_LAYER_PROJECTION;
        proj.next      = nullptr;
        proj.layerFlags = 0;
        proj.space     = g.space;
        proj.viewCount = 2;
        proj.views     = pv;

        layers[0] = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&proj);
        layerOk = true;
    }

    // ---- which layers this frame carries ----------------------------------
    // Two shapes only:
    //   menu with tracked hands: one stereo projection including both planes
    //   intro or untracked menu: original backdrop and panel quads
    //   gameplay     [ world projection ]               -- the HUD lives in the scene
    // The switch is driven by the game's own report of the scene's brightness, which it
    // measures from the scene texture every 1.5 s (see uipipe.cpp, probe round).
    const bool haveBackdrop = g_back[0].prepared && g_back[1].prepared;
    bool panelLive = g.panel.enabled && g.panel.prepared && !g.panel.disabled && !g.sbsQuad;

    // EXPERIMENT (default off, gated by B:\\vr demon\\panel_world): keep the floating panel
    // while the LIVE world is behind it, instead of substituting the tavern backdrop.
    //
    // Why: two AddSlateDrawElementsPass calls in one frame lose every glyph, even with an
    // identical matrix (measured 2026-12-11), so Slate duplication can never carry the text.
    // The float path keeps the UI in its own texture, uipipe ships that copy with the glyphs
    // intact, and the world keeps rendering behind it -- the panel is then the only UI on
    // screen, so nothing doubles up.
    //
    // The shape switch is NOT used here: modeSwitched stays 0 so PollSourceAppearance keeps
    // taking the zero-copy GPU shared scene.  Only the choice of background layer follows
    // s_worldLive, and switching that never touches the game (no cfg rewrite, no restart).
    const bool panelWorldMode =
        (PvrGetFileAttributes(pvr_path("panel_world")) != INVALID_FILE_ATTRIBUTES);
    // ui_frame: ONE shape for the whole session.  The UI is captured once by uipipe and
    // composited into each eye image, so there is nothing to switch between -- and the
    // mode churn was rewriting uipipe_cfg mid-session, which stalled the capture.
    const bool uiFrameMode =
        (PvrGetFileAttributes(pvr_path("ui_frame")) != INVALID_FILE_ATTRIBUTES);
    if (uiFrameMode) panelLive = false;   // no panel layer: the UI lives in the frame
    static bool s_worldLive = false;
    bool menuMode = (haveBackdrop && !g.panel.modeSwitched && !(panelWorldMode && s_worldLive)
                     && !uiFrameMode);

    // The game measures its own *scene* texture every 1.5 s and reports the mean luma in
    // the UI block.  That is the only signal that separates the two worlds correctly: a
    // title screen, the opening film and every pure-UI screen leave the scene black, while
    // gameplay always has one -- and because ui_float removes Slate from the scene, a
    // bright *UI* screen cannot be mistaken for a world (which a screenshot of the window
    // absolutely can: the opening film is bright).
    // Which shape this session is in.  Until an in-game signal proves reliable this is
    // explicit: B:\vr demon\out\vr_mode.txt containing "play" moves the session to
    // gameplay (once), anything else -- or no file -- keeps the menu shape.  The automatic
    // version needs the scene-texture probe (uipipe has it) wired without disturbing the
    // UI readback; that is the next step, not something to guess at.
    // (menuMode itself is decided above, together with the panel_world layer choice.)

    // Keep the UI interaction (controller ray / gaze -> panel pixel -> click) alive for as
    // long as the panel exists, INDEPENDENT of whether this frame's panel upload succeeds.
    // It used to be computed inside SubmitPanelLayer, so any frame where the upload was
    // skipped also dropped the aim update -- the cursor froze and the trigger did nothing.
    g_panelGazeHit = false;
    memset(g_panelReticle, 0, sizeof(g_panelReticle));
    uint32_t camMoved = 0;
    float camPos[3] = { 0.0f, 0.0f, 0.0f };
    const bool haveWorldState = g.headView && pvr_world_read(g.headView, &camMoved, camPos);
    const bool autoGameplay = haveWorldState && camMoved != 0;
    if (panelLive && !autoGameplay && !g.panel.modeSwitched) {
        EnsurePanelAnchor(g.panel);
        g_panelGazeHit = UpdatePanelGaze(g.panel, g_panelReticle);
    }


    // ---- stick turning --------------------------------------------------------
    // The right thumbstick integrates into an absolute yaw offset that pukevr.dll adds to
    // the camera rotation.  Absolute (not a rate delta) so a dropped frame cannot leave
    // the view creeping, and the value survives the frames where nothing is submitted.
    {
        static float s_turnYaw = 0.0f;
        static float s_turnPitch = 0.0f;
        static double s_lastTurnMs = 0.0;
        const double nowTurnMs = QpcMs();
        const double dtSec = (s_lastTurnMs > 0.0) ? (nowTurnMs - s_lastTurnMs) / 1000.0 : 0.0;
        s_lastTurnMs = nowTurnMs;

        // Turning only in the gameplay shape: in the menu the right stick is navigation,
        // and rotating the title camera there would just be confusing.
        // Gameplay horizontal stick owns camera yaw; menu uses discrete navigation.
        // right_stick_nav is an explicit override for in-world selection screens.
        const bool seated=atSeat(room,GetTickCount());
        const bool turnActive = !cinema && g.panel.modeSwitched &&
            (!seated || (!room->supported && !tablePlay.busy() && !frameControls.worldPad)) &&
            PvrGetFileAttributes(pvr_path("right_stick_nav")) == INVALID_FILE_ATTRIBUTES;
        const float rawX = (turnActive && g_pvrCtrl.ready) ? g_pvrCtrl.thumbstick[1].x : 0.0f;
        const bool gameLook = !seated && PvrGetFileAttributes(pvr_path("game_look")) != INVALID_FILE_ATTRIBUTES;
        const bool onSettings=vrOptions.open || (room && vrPageAt(room)->read(GetTickCount())>=2);
        static VrTurning turning;
        static float exploreYaw=0;
        const float rawY=g_pvrCtrl.ready?g_pvrCtrl.thumbstick[1].y:0.f;
        auto delta=turning.sample(rawX,rawY,float(dtSec),turnActive && g_pvrCtrl.ready && !onSettings,seated,vrSettings);
        const float rate=dtSec>0.f?delta.yaw/float(dtSec):0.f;
        if(gameLook){
            // A snap is an exact tracked yaw step, independent of the game's
            // mouse sensitivity and frame time. Preserve it on a mode switch.
            bool snap=vrSettings.values[VrPreferences::TurnMode]==2;
            if(snap)exploreYaw=remainderf(exploreYaw+delta.yaw,360.f);
            float k=dtSec>.04?.04f/float(dtSec):1.f;
            GameLook(g.cfg.sourceWindow,snap?0:delta.yaw*k,delta.pitch*k);
            s_turnYaw=exploreYaw;s_turnPitch=0;
        }else{
            s_turnPitch=fmaxf(-80.f,fminf(80.f,s_turnPitch+delta.pitch));
            s_turnYaw=remainderf(s_turnYaw+delta.yaw,360.f);
        }
        s_turnYawPublished = s_turnYaw;
        if (g.headView) pvr_turn_write(g.headView, s_turnYaw, QpcMs() / 1000.0, s_turnPitch);

        // ---- publish the controller as a gamepad -------------------------
        {
            PvrPadState pad;
            memset(&pad, 0, sizeof(pad));
            if (g_pvrCtrl.ready) {
                pad.lx = g_pvrCtrl.thumbstick[0].x;
                pad.ly = g_pvrCtrl.thumbstick[0].y;
                pad.rx = g_pvrCtrl.thumbstick[1].x;
                pad.ry = g_pvrCtrl.thumbstick[1].y;
                pad.lt = padPull(0);
                pad.rt = padPull(1);
                uint32_t b = 0;
                if (g_pvrCtrl.buttonADown[0] || g_pvrCtrl.buttonADown[1]) b |= 1u << 0;
                if (g_pvrCtrl.buttonBDown[0] || g_pvrCtrl.buttonBDown[1]) b |= 1u << 1;
                if (g_pvrCtrl.lastNavDown[0] || g_pvrCtrl.lastNavDown[1]) b |= 1u << 2;
                if (g_pvrCtrl.lastNavUp[0]   || g_pvrCtrl.lastNavUp[1])   b |= 1u << 3;
                if (g_pvrCtrl.triggerDown[0]) b |= 1u << 4;
                if (g_pvrCtrl.triggerDown[1]) b |= 1u << 5;
                pad.buttons = b | frameControls.worldPad;
            }
            pad.turnYaw = s_turnYaw;
            if (g.headView) pvr_pad_write(g.headView, &pad);
        }

        // ---- button navigation pulses -------------------------------------
        // Selection must be reachable with buttons, not only with the ray: X/Y are
        // published as one-shot direction pulses; the game-side injector nudges the
        // pointer by PVR_NAV_STEP_PX and sends the matching arrow key.
        {
            static uint32_t s_navCount = 0;
            static uint32_t s_navDir = 0;
            uint32_t dir = 0;
            if (g_pvrCtrl.ready) {
                if (g_pvrCtrl.navUpClicked[0] || g_pvrCtrl.navUpClicked[1])   dir = 1;
                else if (g_pvrCtrl.navDownClicked[0] || g_pvrCtrl.navDownClicked[1]) dir = 2;
            }
            if (dir) {
                s_navDir = dir;
                ++s_navCount;
                LogLine("[nav] button %s pulse #%u", dir == 1 ? "UP(Y)" : "DOWN(X)", s_navCount);
            }
            if (g.headView) pvr_nav_write(g.headView, s_navDir, s_navCount);
        }

        // Telemetry: proves the stick input became a turn offset (and how fast).
        static float s_lastLoggedTurn = 0.0f;
        static double s_nextTurnLog = 0.0;
        const double logNow = QpcMs();
        if ((rate != 0.0f && logNow >= s_nextTurnLog) ||
            (s_turnYaw > s_lastLoggedTurn + 5.0f || s_turnYaw < s_lastLoggedTurn - 5.0f)) {
            s_nextTurnLog = logNow + 1000.0;
            s_lastLoggedTurn = s_turnYaw;
            LogLine("[turn] stickR.x=%+.2f rate=%+.0f deg/s -> yaw offset %+.1f deg",
                    static_cast<double>(rawX), static_cast<double>(rate),
                    static_cast<double>(s_turnYaw));
        }
    }

    // Controller telemetry at 1 Hz.  Without it there is no way to tell "the controller
    // is not tracking" from "the ray misses the panel" when the cursor looks dead.
    {
        static double s_nextCtrlLog = 0.0;
        const double nowC = QpcMs();
        if (nowC >= s_nextCtrlLog) {
            s_nextCtrlLog = nowC + 1000.0;
            // The profile is only resolvable once the runtime has synced the controllers,
            // which is later than session creation -- log it as soon as anything is active.
            static bool s_profiledWhenActive = false;
            if (!s_profiledWhenActive && g_pvrCtrl.actMask != 0) {
                s_profiledWhenActive = true;
                LogCtrlInteractionProfiles("first-active");
            }
            LogLine("[ctrl] ready=%d act=0x%03X sync=%d trig=(%.2f,%.2f) stickL=(%.2f,%.2f) stickR=(%.2f,%.2f) "
                    "A=(%d,%d) B=(%d,%d) aim=(%d,%d) hand=%d gazeHit=%d clicks=%u",
                    g_pvrCtrl.ready ? 1 : 0,
                    g_pvrCtrl.actMask, g_pvrCtrl.lastSyncResult,
                    g_pvrCtrl.triggerValue[0], g_pvrCtrl.triggerValue[1],
                    g_pvrCtrl.thumbstick[0].x, g_pvrCtrl.thumbstick[0].y,
                    g_pvrCtrl.thumbstick[1].x, g_pvrCtrl.thumbstick[1].y,
                    g_pvrCtrl.buttonADown[0] ? 1 : 0, g_pvrCtrl.buttonADown[1] ? 1 : 0,
                    g_pvrCtrl.buttonBDown[0] ? 1 : 0, g_pvrCtrl.buttonBDown[1] ? 1 : 0,
                    g_pvrCtrl.aimValid[0] ? 1 : 0, g_pvrCtrl.aimValid[1] ? 1 : 0,
                    g_pvrCtrl.activeHand, g_panelGazeHit ? 1 : 0, g.panel.clickCount);
        }
    }

    // ---- shape control: explicit, reversible, and free of heuristics ----------
    // out\vr_mode.txt is the single source of truth: "play" -> gameplay, "menu" -> menu.
    // Every automatic signal this project tried (scene luma, UI ink, camera position) has
    // misfired at least once and retired the floating panel while the main menu was still
    // on screen.  That single failure produced all four reported symptoms at once: the raw
    // SBS menu glued to the face, no tavern backdrop, a frozen controller cursor and a dead
    // confirm button.  The launcher writes this file, so the player owns the shape.
    {
        static double nextModeReadMs = 0.0;
        const double nowM = QpcMs();
        if (nowM >= nextModeReadMs) {
            nextModeReadMs = nowM + 400.0;
            char buf[64] = { 0 };
            FILE* f = PvrFopen(pvr_path("out/vr_mode.txt"), "rb");
            if (f) {
                fread(buf, 1, sizeof(buf) - 1, f);
                fclose(f);
                // Consume the command.  A file left behind kept re-asserting "menu" (or
                // "play") every frame and fought the automatic switch.
                PvrDeleteFile(pvr_path("out/vr_mode.txt"));
            }
            const bool play = (strstr(buf, "play") != nullptr);
            const bool menu = (strstr(buf, "menu") != nullptr);
            if (play != g.panel.wantPlay || menu != g.panel.wantMenu) {
                g.panel.wantPlay = play;
                g.panel.wantMenu = menu;
                LogLine("[shape] vr_mode.txt -> play=%d menu=%d (modeSwitched=%d panelLive=%d)",
                        play ? 1 : 0, menu ? 1 : 0, g.panel.modeSwitched ? 1 : 0,
                        panelLive ? 1 : 0);
            }
        }

        // ---- automatic shape switch ------------------------------------------
        // Driven by the engine's own view location, published by pukevr.dll: the title
        // screen pins the camera to the boot pose (0,0,64) and it only leaves it once the
        // player is in the world, held for 2 s.  UI ink was tried first and rejected: on
        // this canvas it swings between 0 and 1000 within 600 ms on the SAME screen, so
        // any threshold drawn on it fires at random -- which is exactly what retired the
        // floating panel while the main menu was still up.


        // panel_world: the world simply replaces the tavern backdrop behind the panel.  No
        // switch, no cfg rewrite, no hud_dup -- so the fast shared-scene source stays.
        if (panelWorldMode && autoGameplay != s_worldLive) {
            s_worldLive = autoGameplay;
            LogLine("[shape] panel_world: %s (panel %s, modeSwitched=%d)",
                    s_worldLive ? "LIVE world behind the panel"
                                : "world idle -> tavern backdrop behind the panel",
                    panelLive ? "live" : "off", g.panel.modeSwitched ? 1 : 0);
        }

        static int s_lastAutoLogged = -1;
        if (s_lastAutoLogged < 0 || autoGameplay != (s_lastAutoLogged == 1))
        {
            s_lastAutoLogged = autoGameplay ? 1 : 0;
            LogLine("[auto] camera %s the boot pose (loc=%.0f,%.0f,%.0f uu) -> %s",
                    haveWorldState ? (autoGameplay ? "LEFT" : "still at") : "state unknown at",
                    static_cast<double>(camPos[0]), static_cast<double>(camPos[1]),
                    static_cast<double>(camPos[2]),
                    autoGameplay ? "gameplay shape" : "menu shape");
        }

        const bool autoGameplayDecided = autoGameplay;
        (void)autoGameplayDecided;

        // panel_hold: stay on the floating panel.  The panel carries a captured copy of the
        // game's UI, and that copy keeps its text -- while the in-scene HUD loses glyphs in
        // stereo (the UI is laid out for the full SBS width but drawn into a half-width
        // view, so centred text is clipped).  This is the readable path for dialogue and
        // choice screens until the HUD path is fixed properly.
        // Holding the panel: either the file flag or the user's own "back to menu" click.
        // A hold must survive the camera-based auto switch, otherwise pressing the button
        // bounced straight back to the scene and the readable UI was gone again.
        // ONLY the explicit file holds the panel.  Latching it from wantMenu (the GUI's
        // button or a vr_mode.txt line) blocked the automatic switch into gameplay for the
        // rest of the session -- the headset stayed on the menu backdrop.
        const bool panelHold =
            (PvrGetFileAttributes(pvr_path("panel_hold")) != INVALID_FILE_ATTRIBUTES);
        const bool autoPlayAllowed = autoGameplay && !panelHold;

        const bool wasWantPlay = g.panel.wantPlay;
        if (!uiFrameMode && !panelWorldMode && (g.panel.wantPlay || autoPlayAllowed) && !g.panel.modeSwitched) {
            // Measured: writing vr_mode.txt / setting wantPlay here latched the session
            // into gameplay, because the return condition requires !wantPlay -- so coming
            // back to the main menu never switched shapes.  The automatic switch must
            // leave the "the user asked for this" flags alone; modeSwitched records the
            // shape and vr_mode.txt is now written only by the GUI.
            g.panel.modeSwitched = true;
            if(room) InterlockedIncrement(&room->center);
            const bool byCamera = autoPlayAllowed && !wasWantPlay;
            SwitchToGameplay();
            panelLive = false;
            menuMode = false;
            LogLine("[shape] gameplay switch (%s): camMoved=%u loc=(%.0f,%.0f,%.0f) uu",
                    byCamera ? "automatic - the camera left the menu pose" : "explicit mode file",
                    camMoved,
                    static_cast<double>(camPos[0]), static_cast<double>(camPos[1]),
                    static_cast<double>(camPos[2]));
        } else if (!uiFrameMode && !panelWorldMode && ((g.panel.wantMenu ||
                    (g.panel.modeSwitched && (!autoGameplay || panelHold))) &&
                   !g.panel.wantPlay) && g.panel.modeSwitched) {
            // Returning to the main menu has to be automatic too: the camera comes back to
            // the boot pose and pukevr clears camMoved, so `autoGameplay` goes false.  The
            // old code only reacted to vr_mode.txt, so the session stayed in the gameplay
            // shape and the menu never came back properly.
            const bool byCamera = !g.panel.wantMenu;
            RestoreMenuShape();
            g.panel.modeSwitched = false;
            g.panel.wantPlay     = false;
            g.panel.wantMenu     = false;
            // Re-place the floating menu in front of the player.  The anchor is a world
            // position captured once at startup; after walking around (or physically
            // moving) it no longer sits at a comfortable distance, which is what made the
            // menu look stuck to the face on return.
            g.panel.anchorValid  = false;
            panelLive = g.panel.enabled && g.panel.prepared && !g.panel.disabled && !g.sbsQuad;
            menuMode = (haveBackdrop && !g.panel.modeSwitched);
            LogLine("[shape] menu switch (%s): re-placing the panel",
                    byCamera ? "automatic - the camera returned to the menu pose"
                             : "explicit mode file");
        }
    }

    if ((!panelLive || autoGameplay || g.panel.modeSwitched) && g.headView) {
        // Invalidate the last menu hit even if the controllers went inactive.
        pvr_aim_publish(pvr_aim_at(g.headView), 0, 0, -1, -1, 0, 0,
                        GetTickCount64(), 0, 0, 0, 0, 0);
        if (!PvrPadMode() && !ownsTableGrips(room) && g_pvrCtrl.ready &&
            (g_pvrCtrl.triggerClicked[0] || g_pvrCtrl.triggerClicked[1] ||
             g_pvrCtrl.buttonAClicked[0] || g_pvrCtrl.buttonAClicked[1])) {
            PvrSendKeyPress(VK_RETURN, g.cfg.sourceWindow);
        }
    }

    XrCompositionLayerQuad bd[2];
    memset(bd, 0, sizeof(bd));
    bool bdOk[2] = { false, false };
    const bool mergedMenu=menuMode && menuHands && panelLive && layerOk && proj.viewCount==2;
    if (menuMode && !introScreen && !mergedMenu) {
        SetPhase("backdrop-0");
        bdOk[0] = SubmitBackdrop(0, &bd[0]);
        SetPhase("backdrop-1");
        bdOk[1] = SubmitBackdrop(1, &bd[1]);
    }

    XrCompositionLayerQuad panelLayer;
    memset(&panelLayer, 0, sizeof(panelLayer));
    SetPhase("panel-submit");
    bool panelOk = false;
    if(mergedMenu){
        panelOk=true;
        panelLayer.pose=g.panel.anchor;
        panelLayer.size={menuWidth(),menuHeight()};
        ++g.panel.submits;
    }else if (panelLive) {
        const double t0 = QpcMs();
        panelOk = SubmitPanelLayer(&panelLayer);
        const double dt = QpcMs() - t0;
        static int slowCount = 0;
        if (dt > 50.0) {
            ++slowCount;
            LogLine("[panel] submit took %.1f ms (%s) - slow #%d", dt,
                    panelOk ? "ok" : "failed", slowCount);
            if (dt > 500.0 || slowCount >= 3) {
                g.panel.disabled = true;
                g.panel.hudMode  = false;
                LogLine("[panel] giving up on the panel layer for this session");
            }
        }
    }

    const XrCompositionLayerBaseHeader* outLayers[3];
    uint32_t outCount = 0;
    if (bdOk[0]) outLayers[outCount++] = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&bd[0]);
    if (bdOk[1]) outLayers[outCount++] = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&bd[1]);
    if(mergedMenu){
        outLayers[outCount++]=MenuStereo::projection(proj,pv);
        static unsigned prior=0;
        unsigned state=gloves.suit.tracked|(menuRay.active?8:0);
        if(prior!=state){
            LogLine("[menu] hands=%u ray=%d stereo=merged views=%u layers=%u",gloves.suit.tracked,menuRay.active,proj.viewCount,outCount);
            prior=state;
        }
    }else if(storyPass && !menuMode && layerOk && proj.viewCount==2){
        outLayers[outCount++]=MenuStereo::projection(proj,pv);
    }else if (cinema && screenPlaced && !menuMode && layerOk && proj.viewCount==2) {
        quad.type=XR_TYPE_COMPOSITION_LAYER_QUAD;
        quad.space=g.space;
        quad.eyeVisibility=XR_EYE_VISIBILITY_BOTH;
        quad.subImage=pv[0].subImage;
        quad.pose=screenPose;
        const float width=story?storyWidth:5.12f;
        quad.size={width,width*9/16};
        outLayers[outCount++]=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&quad);
    } else if (!menuMode) {
        if (layerOk && layers[0]) outLayers[outCount++] = layers[0];
        if (layerOk && layers[1]) outLayers[outCount++] = layers[1];
    }
    if (panelOk && !mergedMenu) outLayers[outCount++] = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&panelLayer);

    if (haveBackdrop && panelLive && (!g.modeLogged || g.modeLast != menuMode)) {        g.modeLogged = true;
        g.modeLast = menuMode;
        LogLine("mode: %s  (captured frame luma %.1f/255, ui ink %u/1000) -> %u layer(s): %s",
                menuMode ? "MENU (no world on screen)" : "GAMEPLAY (world rendering)",
                static_cast<double>(g_worldLuma), g.panel.ink, outCount,
                mergedMenu ? "stereo menu" : menuMode ? "backdrop L+R + panel" : (panelOk ? "world + panel" : "world"));
    }

    // Per-second layer telemetry: a layer missing on some frames is exactly what a viewer
    // sees as flicker (and when the missing one is the panel, the raw stereo menu flashes
    // up glued to the face).
    {
        static unsigned long long s_frames = 0, s_noPanel = 0, s_noBd0 = 0, s_noBd1 = 0;
        static double s_nextLayers = 0.0;
        ++s_frames;
        if (!panelOk) ++s_noPanel;
        if (!mergedMenu && !bdOk[0]) ++s_noBd0;
        if (!mergedMenu && !bdOk[1]) ++s_noBd1;
        const double nowL = QpcMs();
        if (nowL >= s_nextLayers) {
            s_nextLayers = nowL + 1000.0;
            LogLine("[layers] %llu frames, %u layer(s) | missing: panel=%llu backdropL=%llu "
                    "backdropR=%llu | stale-panel=%llu reuse=%llu nopipe=%llu agebad=%llu "
                    "resolvefail=%llu | mode=%s",
                    s_frames, outCount, s_noPanel, s_noBd0, s_noBd1, g_panelStale,
                    g_panelReuse, g_panelNoPipe, g_panelAgeBad, g_panelResolveFail,
                    menuMode ? "MENU" : "PLAY");
            s_frames = s_noPanel = s_noBd0 = s_noBd1 = 0;
            g_panelStale = g_panelReuse = g_panelNoPipe = g_panelAgeBad = g_panelResolveFail = 0;
        }
    }

    XrFrameEndInfo fei;
    memset(&fei, 0, sizeof(fei));
    fei.type                 = XR_TYPE_FRAME_END_INFO;
    fei.displayTime          = fs.predictedDisplayTime;
    fei.environmentBlendMode = g.blendMode;
    fei.layerCount           = outCount;
    fei.layers               = outCount ? outLayers : nullptr;

    SetPhase("end-frame");
    const XrResult endResult = p_xrEndFrame(g.session, &fei);
    if(room)deskGlassBus(room)->ready=(deskPrepared && deskEyes==3 && drew && outCount &&
            endResult==XR_SUCCESS)?LONG(GetTickCount()):0;
    CountEndFrame(endResult, outCount > 0);

    if (panelOk) {
        g.panel.lastEndResult  = static_cast<long long>(endResult);
        g.panel.lastLayerCount = fei.layerCount;
        if (!g.panel.submitLogged) {
            g.panel.submitLogged = true;
            LogLine("xrEndFrame(panel) -> %d %s layerCount=%u (layers=[%s]) "
                    "space=%d pose=(%.3f,%.3f,%.3f) size=%.3fx%.3f m "
                    "swapchain=%ux%u %s images=%u tex=%ux%u B8G8R8A8_UNORM hudDraws=%u",
                    static_cast<int>(endResult), ResultName(endResult), fei.layerCount,
                    mergedMenu?"stereo menu":"panel and scene", (g.space != XR_NULL_HANDLE) ? 1 : 0,
                    static_cast<double>(panelLayer.pose.position.x),
                    static_cast<double>(panelLayer.pose.position.y),
                    static_cast<double>(panelLayer.pose.position.z),
                    static_cast<double>(panelLayer.size.width),
                    static_cast<double>(panelLayer.size.height),
                    g.panel.width, g.panel.height, FormatName(g.panel.format), g.panel.imageCount,
                    kPanelW, kPanelH, g.panel.hudDraws);
        }
    }

    // 1 Hz panel placement telemetry: the distance from the head to the panel is the
    // number that decides "is the menu stuck to my face", so measure it instead of arguing.
    // panelLive edge detection has to live outside the block, or it would latch true and
    // never fire again after the panel is retired for gameplay.
    static bool s_prevPanelLive = false;
    if (panelOk && g.headView) {
        // Every time the panel layer comes back (menu after gameplay) place it again: the
        // anchor is a world position, and coming back to it from a different spot is what
        // made the menu look glued to the face.
        if (!s_prevPanelLive) {
            g.panel.anchorValid = false;
            LogLine("[panel] re-enabling the panel layer - placing it again");
        }
        s_prevPanelLive = true;

        static double s_nextPanelLog = 0.0;
        const double tNow = QpcMs();
        if (tNow >= s_nextPanelLog) {
            s_nextPanelLog = tNow + 1000.0;
            // locate the head NOW: the anchor is a world position, so the only number
            // that explains "stuck to my face" is the live head-to-panel distance
            XrPosef hp = IdentityPose();
            if (g.viewSpace != XR_NULL_HANDLE && p_xrLocateSpace) {
                XrSpaceLocation sl = { XR_TYPE_SPACE_LOCATION };
                if (XR_SUCCEEDED(p_xrLocateSpace(g.viewSpace, g.space,
                                                 fs.predictedDisplayTime, &sl)) &&
                    (sl.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT)) {
                    hp = sl.pose;
                }
            }
            // A world-space anchor left behind by a walk (real or in-game) stops being
            // comfortable.  Re-place it when the player is more than 1.2 m from the spot it
            // was made for -- checked at 1 Hz, never in the hot path.
            {
                const double ax = static_cast<double>(g.panel.anchorOrigin[0]) - hp.position.x;
                const double ay = static_cast<double>(g.panel.anchorOrigin[1]) - hp.position.y;
                const double az = static_cast<double>(g.panel.anchorOrigin[2]) - hp.position.z;
                const double drift = sqrt(ax * ax + ay * ay + az * az);
                if (drift > 1.2) {
                    g.panel.anchorValid = false;
                    LogLine("[panel] anchor is %.2f m behind the player - placing it again", drift);
                }
            }
            const double dx = static_cast<double>(panelLayer.pose.position.x) - hp.position.x;
            const double dy = static_cast<double>(panelLayer.pose.position.y) - hp.position.y;
            const double dz = static_cast<double>(panelLayer.pose.position.z) - hp.position.z;
            LogLine("[panel] pos=(%.2f,%.2f,%.2f) head=(%.2f,%.2f,%.2f) dist=%.2f m "
                    "size=%.2fx%.2f m",
                    static_cast<double>(panelLayer.pose.position.x),
                    static_cast<double>(panelLayer.pose.position.y),
                    static_cast<double>(panelLayer.pose.position.z),
                    static_cast<double>(hp.position.x), static_cast<double>(hp.position.y),
                    static_cast<double>(hp.position.z),
                    sqrt(dx * dx + dy * dy + dz * dz),
                    static_cast<double>(panelLayer.size.width),
                    static_cast<double>(panelLayer.size.height));
        }
    }

    if (!(panelOk && g.headView)) s_prevPanelLive = false;

    if (cylinderPath && !g.cylinderSubmitLogged) {
        g.cylinderSubmitLogged = true;
        LogLine("xrEndFrame(cylinder) -> %d %s layerCount=%u radius=%.3f centralAngle=%.5f aspect=%.5f",
                static_cast<int>(endResult), ResultName(endResult), fei.layerCount,
                static_cast<double>(cyl.radius),
                static_cast<double>(cyl.centralAngle),
                static_cast<double>(cyl.aspectRatio));
    }

    if (g.frameIndex == 0) {
        LogLine("first frame: mode=%s source=%dx%d crop0=[%d,%d %dx%d] crop1=[%d,%d %dx%d] "
                "colorIndex=%u depth=%d endFrame=%d",
                ModeName(g.cfg.mode),
                srcW, srcH,
                crops[0].x, crops[0].y, crops[0].width, crops[0].height,
                crops[1].x, crops[1].y, crops[1].width, crops[1].height,
                colorIndex, depthAcquired ? 1 : 0, static_cast<int>(endResult));
    }
    g.frameIndex++;
}

void TeardownModule()
{
    eyeMirror.reset();eyeMirrorSupported=false;
    if (g.sessionBegun && g.session != XR_NULL_HANDLE && p_xrEndSession) {
        p_xrEndSession(g.session);
    }
    g.sessionBegun = false;

    DestroyColorSwap();
    DestroyDepthSwap();
    DestroyPanel();
    stereoMenu.release();
    DestroyBackdrop();
    DestroySpace();
    ReleaseSharedTexCache(g.sharedUi);
    ReleaseSharedTexCache(g.sharedScene);
    DestroyBlit(g.panelBlit);
    DestroyBlit(g.uiBlit);
    for (int i = 0; i < 2; ++i) {
        if (g_probeStage[i]) { g_probeStage[i]->Release(); g_probeStage[i] = nullptr; }
        g_probePrimed[i] = false;
    }
    g_probeFmt = DXGI_FORMAT_UNKNOWN;

    if (g.headView) {
        LogLine("head shm: closing after %llu publishes", static_cast<unsigned long long>(g.headPublishes));
        pvr_head_close(g.headMap, g.headView);
        g.headView = NULL;
        g.headMap  = NULL;
    }

    if (g.session != XR_NULL_HANDLE && p_xrDestroySession) {
        p_xrDestroySession(g.session);
    }
    g.session = XR_NULL_HANDLE;

    if (g.instance != XR_NULL_HANDLE && p_xrDestroyInstance) {
        p_xrDestroyInstance(g.instance);
    }
    g.instance = XR_NULL_HANDLE;
    g.system   = XR_NULL_SYSTEM_ID;
}

void ReleaseLoader()
{
    p_xrGetInstanceProcAddr                  = nullptr;
    p_xrEnumerateInstanceExtensionProperties = nullptr;
    p_xrCreateInstance                       = nullptr;
    p_xrDestroyInstance                      = nullptr;
    p_xrGetInstanceProperties                = nullptr;
    p_xrGetSystem                            = nullptr;
    p_xrGetSystemProperties                  = nullptr;
    p_xrEnumerateViewConfigurationViews      = nullptr;
    p_xrEnumerateEnvironmentBlendModes       = nullptr;
    p_xrEnumerateSwapchainFormats            = nullptr;
    p_xrCreateSession                        = nullptr;
    p_xrDestroySession                       = nullptr;
    p_xrBeginSession                         = nullptr;
    p_xrEndSession                           = nullptr;
    p_xrCreateReferenceSpace                 = nullptr;
    p_xrDestroySpace                         = nullptr;
    p_xrCreateSwapchain                      = nullptr;
    p_xrDestroySwapchain                     = nullptr;
    p_xrEnumerateSwapchainImages             = nullptr;
    p_xrAcquireSwapchainImage                = nullptr;
    p_xrWaitSwapchainImage                   = nullptr;
    p_xrReleaseSwapchainImage                = nullptr;
    p_xrLocateViews                          = nullptr;
    p_xrLocateSpace                          = nullptr;
    p_xrWaitFrame                            = nullptr;
    p_xrBeginFrame                           = nullptr;
    p_xrEndFrame                             = nullptr;
    p_xrPollEvent                            = nullptr;
    p_xrGetD3D11GraphicsRequirementsKHR      = nullptr;
    p_xrGetD3D12GraphicsRequirementsKHR      = nullptr;

    if (g.loader) {
        FreeLibrary(g.loader);
        g.loader = nullptr;
    }
}

} // anonymous namespace

// ===========================================================================
// Public API
// ===========================================================================

namespace xrp {

const char* LastError()
{
    return g_lastError;
}

namespace {

// Unwinds whatever part of Init() got built, without clearing the reason it
// failed.  Also stops the capture again if this module was the one that
// started it, so a failed Init leaves no session behind.
bool FailInit()
{
    TeardownModule();
    ReleaseLoader();
    DestroyBlit(g.blit);
    DestroyBlit(g_offBlit);
    if (g.captureStartedByUs) {
        wgc::Stop();
        g.captureStartedByUs = false;
    }
    if (g.ownsDevice) {
        if (g.context) { g.context->Release(); g.context = nullptr; }
        if (g.device)  { g.device->Release();  g.device = nullptr; }
        g.ownsDevice = false;
    }
    g.device      = nullptr;
    g.context     = nullptr;
    g.initialised = false;
    return false;
}

} // anonymous namespace

bool Init(const Config& cfg)
{
    // Reset any previous run.  Shutdown() never touches g_lastError, so a
    // failure recorded below survives a later Shutdown().
    Shutdown();

    g_windowPanel = GetEnvironmentVariableA("PUKEVR_WINDOW_PANEL", nullptr, 0) != 0;
    g.cfg         = cfg;
    g.submitted   = 0;
    g.dropped     = 0;
    g.endFrameCalls = 0;
    g.endFrameFails = 0;
    g.emptyFrames = 0;
    g.frameIndex  = 0;
    g.fatal       = false;
    g.sessionBegun = false;
    g.discardLogged = false;
    g.captureStartedByUs = false;
    g.d3d12Requested = false;
    g.depthLayerEnabled = false;
    g.cylinderEnabled = false;
    g.cylinderLogged = false;
    g.cylinderSubmitLogged = false;
    {
        char q[16] = { 0 };
        const DWORD qn = GetEnvironmentVariableA("XRQUAD", q, sizeof(q) - 1);
        g.sbsQuad = (qn > 0) && (q[0] == '1' || !_stricmp(q, "on") || !_stricmp(q, "yes"));
        LogLine("flags: XRQUAD len=%lu raw='%s' -> sbsQuad=%d", (unsigned long)qn, q, g.sbsQuad ? 1 : 0);
    }
    {
        // Reprojection is on unless explicitly switched off, so an A/B run needs no
        // rebuild: XRPRESENT_NO_REPROJ=1 restores the pre-change behaviour exactly.
        char q[16] = { 0 };
        const DWORD qn = GetEnvironmentVariableA("XRPRESENT_NO_REPROJ", q, sizeof(q) - 1);
        g.noReproj = (qn > 0) && (q[0] == '1' || !_stricmp(q, "on") || !_stricmp(q, "yes"));
        LogLine("flags: XRPRESENT_NO_REPROJ len=%lu raw='%s' -> noReproj=%d "
                "(0 = declare the pose the game rendered with)", (unsigned long)qn, q, g.noReproj ? 1 : 0);
    }
    {
        // Evidence-run only: with the headset asleep the runtime says shouldRender=0 and
        // the whole submit path (including what pose we declare) is skipped, so nothing
        // about it could ever be measured headlessly.  This forces the path; the
        // compositor still drops the frames, which is exactly what we want to leave alone.
        char q[16] = { 0 };
        const DWORD qn = GetEnvironmentVariableA("XRPRESENT_FORCE_SUBMIT", q, sizeof(q) - 1);
        g.forceSubmit = (qn > 0) && (q[0] == '1' || !_stricmp(q, "on") || !_stricmp(q, "yes"));
        LogLine("flags: XRPRESENT_FORCE_SUBMIT len=%lu raw='%s' -> forceSubmit=%d",
                (unsigned long)qn, q, g.forceSubmit ? 1 : 0);
    }
    g.spaceLogged = false;
    g_extNamesValid = false;
    g_extNameCount = 0;
    g_missingCount = 0;
    g_missingNames[0] = 0;
    InterlockedExchange(&g.stop, 0);
    g_lastError[0] = 0;

    LogLine("=== Init mode=%s d3d12=%d screen=%.2fm/%.2fm hwnd=%p ===",
            ModeName(cfg.mode),
            cfg.enableD3D12 ? 1 : 0,
            static_cast<double>(cfg.screenWidthMeters),
            static_cast<double>(cfg.screenDistanceMeters),
            reinterpret_cast<void*>(cfg.sourceWindow));

    if (!cfg.sourceWindow) {
        SetErr("Config::sourceWindow is null - there is nothing to capture");
        return false;
    }

    // Everything from here on can fail; FailInit() unwinds a half-built module.
    if (!LoadLoader())                  return FailInit();
    if (!LoadGlobalFns())               return FailInit();
    if (!CreateInstance())              return FailInit();
    if (!LoadInstanceFns())             return FailInit();
    if (!GetSystemAndRequirements())    return FailInit();
    if (!StartCaptureAndVerifyAdapter())return FailInit();
    if (!CreateSession())               return FailInit();
    if (!EnumerateBlendModes())         return FailInit();

    // A space can normally be created on a session that is not begun yet.  If a
    // runtime disagrees, this is not fatal: the state machine retries on READY.
    if (!CreateSpace()) {
        LogLine("space creation deferred to session READY (%s)", g_lastError);
        g_lastError[0] = 0;
    }

    if (!CreateSwapchains(wgc::Width(),wgc::Height()))return FailInit();
    // Decode once before the first frame instead of stalling a grab.
    gloves.props.initialize(g.device,g.context);
    // The VR settings sheet used to scale its original PNG artwork and rasterise
    // every glyph set on the render thread the first time a tab was opened,
    // producing a 30-90 ms hitch in game.  Build the CPU artwork and GPU page
    // here so opening/adjusting settings only redraws the small dynamic parts.
    VrSettingsSheet::warm();
    gloves.panel.init(g.device);

    // The HUD panel is an optional second layer.  A panel that cannot be created
    // leaves the screen working, so it is reported and skipped rather than failing
    // Init(); PanelActive() then says so instead of pretending the layer exists.
    g.panel = PanelSwap();
    g.panel.startWaitMs = QpcMs();
    g.focused = false;
    g.wasFocusedOnce = false;
    g.usingSharedScene = false;
    g.panel.enabled = PanelSwitchedOn(cfg.panelEnabled);
    if (g.panel.enabled) {
        if (!PreparePanel(wgc::Width(),wgc::Height())) {
            const char* why = g_lastError;
            LogLine("panel requested but not created (%s) - continuing without it", why);
            DestroyPanel();
            _snprintf_s(g.panel.summary, sizeof(g.panel.summary), _TRUNCATE,
                        "panel requested but NOT active: %s", why);
            g_lastError[0] = 0;
        }
    } else if (cfg.panelEnabled) {
        LogLine("panel switched off by the XRPANEL environment override");
    }

    // XRBACKDROP=<bmp> hangs a still of the real in-game scene behind everything.
    {
        char bp[MAX_PATH] = { 0 };
        const DWORD bn = GetEnvironmentVariableA("XRBACKDROP", bp, sizeof(bp) - 1);
        {
            // Per-eye paths: XRBACKDROP_L / XRBACKDROP_R, else the pair the harness keeps
            // in out\ (stereo halves of a clean in-game frame).
            static const char* kDefault[2] = { pvr_path("out/backdrop_L.bmp"),
                                               pvr_path("out/backdrop_R.bmp") };
            char each[MAX_PATH] = { 0 };
            for (int i = 0; i < 2; ++i) {
                const char* use = bp;
                const char* var = (i == 0) ? "XRBACKDROP_L" : "XRBACKDROP_R";
                char mine[MAX_PATH] = { 0 };
                const DWORD mn = GetEnvironmentVariableA(var, mine, sizeof(mine) - 1);
                if (mn > 1) use = mine;
                else if (PvrGetFileAttributes(kDefault[i]) != INVALID_FILE_ATTRIBUTES) use = kDefault[i];
                if (!use || !use[0] || PvrGetFileAttributes(use) == INVALID_FILE_ATTRIBUTES) {
                    continue;
                }
                g_back[i].requested = true;
                MultiByteToWideChar(CP_UTF8, 0, use, -1, g_back[i].path, MAX_PATH);
                g_back[i].prepared = PrepareBackdrop(i);
                (void)each;
            }
        }
        if (bn > 1 || g_back[0].prepared || g_back[1].prepared) {
            if (!g_back[0].prepared || !g_back[1].prepared) {
                LogLine("backdrop requested but not created (%s) - continuing without it",
                        g_lastError);
                DestroyBackdrop();
                g_lastError[0] = 0;
            }
        }
    }

    SetUnhandledExceptionFilter(PresentCrashFilter);
    g.initialised = true;
    LogLine("Init OK: %ux%u per eye, %s, space=%s, depthLayer=%d, cylinderLayer=%d",
            g.color.width, g.color.height,
            FormatName(g.color.format),
            (g.space == XR_NULL_HANDLE) ? "deferred"
                                        : (g.spaceType == XR_REFERENCE_SPACE_TYPE_STAGE ? "STAGE" : "LOCAL"),
            g.depthLayerEnabled ? 1 : 0,
            g.cylinderEnabled ? 1 : 0);
    return true;
}

void RequestStop()
{
    InterlockedExchange(&g.stop, 1);
}

void RunLoop()
{
    if (!g.initialised || g.session == XR_NULL_HANDLE || !p_xrPollEvent) {
        LogLine("RunLoop called without a live session - returning immediately");
        return;
    }

    LogLine("RunLoop start");

    while (InterlockedCompareExchange(&g.stop, 0, 0) == 0) {
        const bool consumed = PumpEvents();
        if (g.fatal) break;
        if (InterlockedCompareExchange(&g.stop, 0, 0) != 0) break;

        if (g.sessionBegun) {
            RenderOneFrame();
        } else if (!consumed) {
            Sleep(5);   // waiting for READY: do not spin
        }
    }

    LogLine("RunLoop end: submitted=%d dropped=%d endFrame=%d failures=%d empty=%d",
            g.submitted, g.dropped, g.endFrameCalls, g.endFrameFails, g.emptyFrames);

    // --panel-dump: draw the HUD one final time (so it carries the final
    // counters) and read the panel texture back as a BMP.  Proof that the
    // texture holds a drawing, not a blank surface.
    if (g.panel.enabled && g.panel.prepared && g.cfg.panelDumpPath) {
        PanelDumpToFile(g.cfg.panelDumpPath);
    }
}

void Shutdown()
{
    PvrReleaseKeys();
    TeardownModule();
    ReleaseLoader();
    DestroyBlit(g.blit);
    DestroyBlit(g_offBlit);
    if (g.captureStartedByUs) {
        wgc::Stop();
        g.captureStartedByUs = false;
    }
    if (g.ownsDevice) {
        if (g.context) { g.context->Release(); g.context = nullptr; }
        if (g.device)  { g.device->Release();  g.device = nullptr; }
        g.ownsDevice = false;
    }
    g.device  = nullptr;
    g.context = nullptr;
    g.initialised = false;
    LogLine("Shutdown complete");
}

int SubmittedFrames() { return g.submitted; }
int DroppedFrames()   { return g.dropped; }
int EndFrameCalls()   { return g.endFrameCalls; }
int EndFrameFailures(){ return g.endFrameFails; }
int EmptyFrames()     { return g.emptyFrames; }
bool SessionRunning() { return g.sessionBegun; }

bool PanelActive()
{
    return g.panel.enabled && g.panel.prepared;
}

int PanelSubmits()
{
    return g.panel.submits;
}

const char* PanelSummary()
{
    return g.panel.summary[0] ? g.panel.summary : "";
}

const char* PanelDumpReport()
{
    return g.panel.dumpReport[0] ? g.panel.dumpReport : "";
}

void SetLogPath(const wchar_t* path)
{
    if (g_log) {
        fclose(g_log);
        g_log = nullptr;
    }
    g_logPath = path;
}

} // namespace xrp
