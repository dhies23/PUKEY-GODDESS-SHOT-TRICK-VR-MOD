// wgc_capture.h -- minimal, self-contained Windows Graphics Capture window grabber.
//
// Raw COM only: no C++/WinRT, no ATL, no WRL.  The two "interop" headers that
// normally carry IGraphicsCaptureItemInterop / IDirect3DDxgiInterfaceAccess
// (winrt\windows.graphics.capture.interop.h and
//  winrt\windows.graphics.directx.direct3d11.interop.h) are NOT installed on
// this machine, so both interfaces are hand-declared in the .cpp instead.
//
// Threading: everything here is single-threaded.  Call Start/Poll/Stop from one
// thread (or serialise externally).  The frame pool is created with
// CreateFreeThreaded and polled with TryGetNextFrame -- no event handler, no
// delegate object, no dispatcher queue.
//
// Texture() always aims to return 8-bit BGRA.  If the capture surface comes back
// as a wide-gamut / HDR format (R16G16B16A16_FLOAT, R10G10B10A2_UNORM, ...) the
// frame is converted on the GPU with a full-screen triangle and a pixel shader
// compiled at runtime by D3DCompile.  If that shader cannot be built, the module
// falls back to handing back the native texture and Format() reports the native
// format so the caller can deal with it.

#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d11.h>

namespace wgc {

// Creates the D3D11 device, the capture item for `hwnd`, the free-threaded frame
// pool and the capture session, then starts it.  Idempotent: a second call with
// the same HWND is a no-op returning true; a call with a different HWND stops the
// previous capture first.  Every failing step is written to the log file.
bool Start(HWND hwnd);

// Tears everything down and releases the cached frame texture.
void Stop();

ID3D11Device*        Device();
ID3D11DeviceContext* Context();

// Pulls the newest pending frame if one is waiting.
// Returns true if a NEW frame was received since the last call.
// Safe to call once per tick; returns false when nothing is pending.
bool Poll();

// The last received frame as an 8-bit BGRA texture owned by the module.
// Null before the first frame arrives.  Valid until the next Poll()/Stop().
ID3D11Texture2D* Texture();

int         Width();
int         Height();
DXGI_FORMAT Format();

// ---- extras (diagnostics) -------------------------------------------------

bool           Started();             // a session is live
bool           IsConverting();        // HDR/widergamut -> BGRA conversion is active
DXGI_FORMAT    NativeFormat();        // format WGC actually handed us
unsigned long long FrameCount();      // frames received since Start()
double         StartToFirstFrameMs(); // -1.0 until the first frame lands
const char*    LastError();           // last failure text, "" if none

// Override the log path (default L"B:\\vr demon\\log\\wgc.log").
void SetLogPath(const wchar_t* path);

// TEST HOOK.  Forces the GPU conversion path to run even when the capture
// surface is already 8-bit BGRA.  In that mode the shader is switched to a
// pass-through so the output should equal the input byte-for-byte -- this
// exercises D3DCompile, the full-screen triangle, the sampler and the render
// target end to end without needing an HDR display.
void ForceConversion(bool on);
bool ForceConversionActive();

} // namespace wgc
