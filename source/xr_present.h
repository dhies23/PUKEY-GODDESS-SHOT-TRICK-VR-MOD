// xr_present.h -- OpenXR presenter: a captured desktop window shown in an HMD.
//
// Surface required by the task is exactly as documented below.  Everything else
// in this header is additive: diagnostics and the offscreen eye-blit entry point
// that lets the test harness exercise the real shader / UV-transform code with
// no headset and no OpenXR runtime at all.
//
// Threading contract:
//   * Init() / Shutdown() / RunLoop() are called on one thread.
//   * RequestStop() may be called from any other thread and is the only safe
//     cross-thread call.
//   * Shutdown() must not race a running RunLoop().
//
// Failure contract:
//   * Init() returning false is an expected, non-fatal outcome (no runtime, no
//     HMD, adapter mismatch, ...).  LastError() then holds a human-readable
//     reason that always includes the numeric XrResult where one exists.
//   * Shutdown() is safe to call twice, safe to call after a failed Init(), and
//     safe to call on a module that was never initialised.

#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <d3d11.h>

namespace xrp {

// How the source image is interpreted.
enum class Mode {
    Mono,        // whole source, both eyes, shown as a quad in space
    Stereo_SBS,  // left half -> eye 0, right half -> eye 1, projection layer
    MonoCylinder // whole source, both eyes, wrapped on a cylinder layer
                 // (XR_KHR_composition_layer_cylinder); falls back to the Mono
                 // quad layer automatically when the runtime does not list it.
                 // Eye images are identical to Mono - the layer type is the only
                 // difference, so ComputeEyeCrops/RenderEyesOffscreen treat it
                 // exactly like Mono.
};

struct Config {
    HWND  sourceWindow         = nullptr; // window to capture with wgc
    Mode  mode                 = Mode::Mono;
    float screenWidthMeters    = 2.0f;    // screen width (arc length) in Mono modes
    float screenDistanceMeters = 3.0f;    // distance / cylinder radius in Mono modes
    bool  enableD3D12          = false;   // request XR_KHR_D3D12_enable too

    // World-space HUD panel: a second composition layer (a quad in the same
    // reference space, 1.2 m out) whose texture this module draws itself with
    // GDI.  Off by default, so nothing about a run with panelEnabled == false
    // differs from a build that has no panel code at all.  The environment
    // variable XRPANEL ("1"/"on" / "0"/"off") overrides this field at Init(),
    // which is how the panel is turned off without a rebuild.
    bool           panelEnabled  = false;
    // When set, the finished panel texture is written as a 32-bit BMP once the
    // render loop ends: proof of what the texture actually contains.
    const wchar_t* panelDumpPath = nullptr;
};

// Whole lifecycle.  Returns false with a reason in LastError() when no XR
// runtime is reachable - that is an expected, non-fatal outcome.
bool Init(const Config& cfg);

// Structured like an sprintf result but never null: "" until something fails.
const char* LastError();

// Runs the render loop on the calling thread until RequestStop() is called from
// another thread (or the runtime reports EXITING / LOSS_PENDING / instance loss).
// Polls wgc for frames, fills the eye images, submits a frame each iteration at
// the runtime's predicted display time: xrWaitFrame -> xrBeginFrame -> fill ->
// xrEndFrame, in that order, never reordered.
void RunLoop();

void RequestStop();

// Destroys swapchains / space / session / instance in reverse creation order.
void Shutdown();

// ---- frame accounting -----------------------------------------------------
// SubmittedFrames(): xrEndFrame succeeded and carried a real layer.
// DroppedFrames():   anything else that reached xrEndFrame with no image
//                    (empty frame because the source is missing / shouldRender
//                    was false) or whose xrEndFrame failed.
int SubmittedFrames();
int DroppedFrames();

// ---- additional diagnostics (additive) ------------------------------------
int  EndFrameCalls();      // every xrEndFrame invocation
int  EndFrameFailures();   // those that returned an error
int  EmptyFrames();        // layerCount == 0 submissions
bool SessionRunning();     // xrBeginSession succeeded and not yet ended

void SetLogPath(const wchar_t* path);

// ---- world-space HUD panel (additive) ------------------------------------
// PanelActive(): the panel swapchain and texture exist and the panel layer is
//                being appended to every submitted frame.
// PanelSubmits(): frames whose layer array carried the panel (per frame, so a
//                layerCount of 2 was actually handed to xrEndFrame).
// PanelSummary(): what the panel layer looks like (swapchain, pose, size), or
//                "" when the panel is inactive.
// PanelDumpReport(): what Config::panelDumpPath produced, or "" when nothing
//                was written.
bool        PanelActive();
int         PanelSubmits();
const char* PanelSummary();
const char* PanelDumpReport();

// ---- offscreen eye blit (additive) ---------------------------------------
// Half-open pixel crop of the source that each eye samples.  For Mono both
// entries are the whole source; for Stereo_SBS they are the two halves
// (left = [0, W/2), right = [W/2, W), so an odd width stays covered).
struct EyeCrop {
    int x;
    int y;
    int width;
    int height;
};

void ComputeEyeCrops(Mode mode, int srcW, int srcH, EyeCrop crops[2]);

// Runs the very same shader and UV transform the presenter uses into two
// caller-supplied render targets, without any OpenXR object.  `targets[1]` may
// be null (only eye 0 is filled).  Returns false on any D3D failure.
bool RenderEyesOffscreen(ID3D11Device* device, ID3D11DeviceContext* context,
                         ID3D11Texture2D* source, Mode mode,
                         ID3D11RenderTargetView* const targets[2],
                         int targetWidth, int targetHeight,
                         EyeCrop cropsOut[2]);

} // namespace xrp
