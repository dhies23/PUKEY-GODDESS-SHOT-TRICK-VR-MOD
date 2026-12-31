#include "pvr_paths.h"
// pukevr.dll — runtime-injected side-by-side stereo for
// PUKEY GODDESS SHOT TRICK (UE 5.8.4, CL 58902052, monolithic Shipping).
//
// Nothing in the game directory is touched: we inline-hook UGameViewportClient::Draw,
// read GEngine, and publish a hand-built IStereoRendering object into
// UEngine::StereoRenderingDevice (a fake TSharedPtr).
//
// Runtime switch: if  "B:\vr demon\stereo_on"  exists the interface reports stereo
// enabled and implements it; otherwise every query answers "mono" exactly as before.
//
// ---------------------------------------------------------------------------
// Virtual list, derived from
//   K:\vr demon\UE_5.8\Engine\Source\Runtime\Engine\Public\StereoRendering.h
// (declaration order == slot order; single inheritance, no virtual bases,
//  no RTTI slot in Shipping; free/static helpers are NOT virtual and take no slot)
//
//  slot  decl    signature (x64 MSVC: this = RCX unless a hidden return pointer
//                 takes RCX, in which case this = RDX)
//  ---------------------------------------------------------------------------
//    0   L43   virtual ~IStereoRendering()                       -> one dtor slot
//    1   L48   bool IsStereoEnabled() const
//    2   L54   bool IsStereoEnabledOnNextFrame() const
//    3   L60   bool EnableStereo(bool stereo = true)
//    4   L66   int32 GetDesiredNumberOfViews(bool bStereoRequested) const
//    5   L71   EStereoscopicPass GetViewPassForIndex(bool, int32) const   (int32 in EAX)
//    6   L123  uint32 GetLODViewIndex() const
//    7   L131  bool IsStandaloneStereoOnlyDevice() const
//    8   L139  void AdjustViewRect(int32 ViewIndex, int32& X, int32& Y,
//                                  uint32& SizeX, uint32& SizeY) const
//              -> this=RCX, ViewIndex=EDX, &X=R8, &Y=R9,
//                 &SizeX=[rsp+0x28], &SizeY=[rsp+0x30]   (5th/6th arg on stack)
//    9   L144  void SetFinalViewRect(FRHICommandListImmediate&, int32, const FIntRect&)
//   10   L150  FVector2D GetTextSafeRegionBounds() const
//              -> FVector2D = TVector2<double> = 16 B: MEMORY return,
//                 hidden ptr in RCX, this in RDX
//   11   L156  void CalculateStereoViewOffset(int32 ViewIndex, FRotator& ViewRotation,
//                                              const float WorldToMeters, FVector& ViewLocation)
//              -> this=RCX, ViewIndex=EDX, &ViewRotation=R8,
//                 WorldToMeters=XMM3 (4th slot is a float), &ViewLocation=R9
//   12   L162  FMatrix GetStereoProjectionMatrix(int32 ViewIndex) const
//              -> FMatrix = UE::Math::TMatrix<double> = alignas(16) 16 * double = 128 B
//                 (Matrix.h:42 "struct alignas(16) TMatrix { alignas(16) T M[4][4]; }")
//                 MEMORY return: hidden ptr in RCX, this in RDX, ViewIndex in R8D
//   13   L168  bool HasExternalViewState(int32) const
//   14   L178  FSceneViewStateInterface* GetExternalViewState(int32)
//   15   L186  void RenderTexture_RenderThread(FRHICommandListImmediate&, FRHITexture*,
//                                              FRHITexture*, FVector2D) const final
//              (final + UE_DEPRECATED(5.6): occupies a slot, never implemented by us)
//   16   L187  void RenderTexture_RenderThread(FRDGBuilder&, FRDGTextureRef,
//                                              FRDGTextureRef, FVector2f) const
//   17   L192  IStereoRenderTargetManager* GetRenderTargetManager()
//   18   L197  IStereoLayers* GetStereoLayers()
//   19   L200  void StartFinalPostprocessSettings(FPostProcessSettings*, EStereoscopicPass, int32)
//   20   L201  bool OverrideFinalPostprocessSettings(FPostProcessSettings*, EStereoscopicPass,
//                                                    int32, float&)
//   21   L202  void EndFinalPostprocessSettings(FPostProcessSettings*, EStereoscopicPass, int32)
//  => 22 slots, indices 0..21.
//
// EStereoscopicPass (L21): eSSP_FULL=0, eSSP_PRIMARY=1, eSSP_SECONDARY=2
// EStereoscopicEye  (L31): eSSE_MONOSCOPIC=-1, eSSE_LEFT_EYE=0, eSSE_RIGHT_EYE=1
// ---------------------------------------------------------------------------

#include <windows.h>
#include <intrin.h>
#include <stdio.h>
#include <stdarg.h>
#include <math.h>
#include <float.h>
#include <atomic>

#include "pukevr_head.h"   // head-tracking contract shared with the OpenXR producer
#include "spatial_ui.h"
#include "vr_comfort.h"
#include "fam_touch.h"
#include "near_targets.h"
#include "cinema_widgets.h"
#include "card_identity.h"
#include "table_bus.h"
#include "pvr_applied.h"   // "the pose this frame was rendered with", for reprojection
#include "uipipe_head.h"   // shared mode coordination (PvrPipeMode)

#ifndef PVR_LOG_DIR
#define PVR_LOG_DIR pvr_path("log/")
#endif
#ifndef PVR_STEREO_FLAG
#define PVR_STEREO_FLAG pvr_path("stereo_on")
#endif
#ifndef PVR_DIAG_FLAG
#define PVR_DIAG_FLAG pvr_path("diag_on")
#endif
// Slate element pass: probe only by default (log the FSlateDrawElementsPassInputs);
// when this file exists the pass is called twice with a half-width clip-space
// transform so each eye's half of the SBS frame carries a complete HUD.
#ifndef PVR_HUD_DUP_FLAG
#define PVR_HUD_DUP_FLAG pvr_path("hud_dup")
#endif
#ifndef PVR_PROJ_TEST
#define PVR_PROJ_TEST pvr_path("proj_test")
#endif
#ifndef PVR_PROJ_SPLIT
#define PVR_PROJ_SPLIT pvr_path("proj_split")
#endif
// Literal "+" sign of the off-centre formula as printed in the brief, for A/B only.
// Off by default: the shipped sign is the one whose frustum edges land on the image
// edges and whose angles round-trip -- see the derivation in pukevr_head.h.
#ifndef PVR_PROJ_SPEC_SIGN
#define PVR_PROJ_SPEC_SIGN pvr_path("proj_spec_sign")
#endif
#ifndef PVR_HEAD_POS_FLAG
#define PVR_HEAD_POS_FLAG pvr_path("head_pos")
// "B:\vr demon\hud_depth" holds the distance in metres the game's 2D UI is placed at
// (0 = the old zero-parallax duplication).  Absent = 2.0 m.
#define PVR_HUD_DEPTH_FLAG pvr_path("hud_depth")
#endif

// ---- anchors (game exe RVAs) -------------------------------------------------
static const GameBuild* g_build=nullptr;
static const DWORD OFF_STEREO_DEVICE = 0x1120;    // UEngine::StereoRenderingDevice
static const DWORD OFF_XR_SYSTEM     = 0x1130;    // UEngine::XRSystem

// prologue of Draw at its entry: 48 89 5C 24 20  (mov [rsp+0x20], rbx) - exactly 5 bytes
static const BYTE EXPECTED_PROLOGUE[5] = {0x48, 0x89, 0x5C, 0x24, 0x20};

// ?AddSlateDrawElementsPass@@YAXAEAVFRDGBuilder@@AEBVFSlateRHIRenderingPolicy@@
//   AEBUFSlateDrawElementsPassInputs@@V?$TArrayView@$$CBVFSlateRenderBatch@@H@@HU?$TInterval@H@@@Z
// resolved from UnrealGame-Win64-Shipping.exe 0x33717F0 by masked-prefix match
// (src/vpslate.py): 24-instruction prefix, 713 further instructions identical,
// first 24 bytes byte-for-byte equal:
//   4C 8B DC 55 56 57 41 55 41 56 49 8D AB 48 FE FF FF 48 81 EC 90 02 00 00
// entry is: mov r11,rsp / push rbp / push rsi -> 3+1+1 = exactly 5 bytes
static const BYTE EXPECTED_PROLOGUE_SLATE[5] = {0x4C, 0x8B, 0xDC, 0x55, 0x56};
static const BYTE playerEntry[]={0x48,0x89,0x5c,0x24,0x10,0x55,0x56,0x41,0x56,0x48,0x8b,0xec};
static const BYTE cinemaFlag[]={0x8b,0x86,0xb8,4,0,0,0x43,0x8d,0x0c,0x12,0x83,0xe0,0xfd};
static bool validGlassCall(const BYTE* base,const GameBuild& build){
    auto call=base+build.glassCall;
    INT32 displacement;
    memcpy(&displacement,call+1,sizeof(displacement));
    return call[0]==0xe8 && call[5]==0x3c && call[6]==1 &&
        (INT64)build.glassCall+5+displacement==build.project;
}
static const GameBuild* verifiedBuild(const BYTE* base){
    auto dos=(const IMAGE_DOS_HEADER*)base;
    if(dos->e_magic!=IMAGE_DOS_SIGNATURE || dos->e_lfanew<64 || dos->e_lfanew>4096)return nullptr;
    auto nt=(const IMAGE_NT_HEADERS*)(base+dos->e_lfanew);
    auto build=gameBuildFor(nt->FileHeader.TimeDateStamp);
    if(!build || nt->Signature!=IMAGE_NT_SIGNATURE || nt->FileHeader.Machine!=IMAGE_FILE_MACHINE_AMD64 ||
       nt->OptionalHeader.SizeOfImage<build->engine+sizeof(void*))return nullptr;
    if(memcmp(base+build->draw,EXPECTED_PROLOGUE,sizeof(EXPECTED_PROLOGUE)) ||
       memcmp(base+build->slate,EXPECTED_PROLOGUE_SLATE,sizeof(EXPECTED_PROLOGUE_SLATE)) ||
       memcmp(base+build->playerView,playerEntry,sizeof(playerEntry)) ||
       memcmp(base+build->cinema,cinemaFlag,sizeof(cinemaFlag)) || !validGlassCall(base,*build))return nullptr;
    if(build->steam==27430232){
        // Slate and the viewport must resolve the same engine singleton.
        const DWORD load=build->slate+0x63;
        INT32 displacement;
        memcpy(&displacement,base+load+3,4);
        if(nt->OptionalHeader.SizeOfImage!=0x93de000 || (INT64)load+7+displacement!=build->engine)return nullptr;
    }
    return build;
}

// FSlateDrawElementsPassInputs, offsets computed by src/layout_probe.cpp
// (clang-cl, MSVC x64 ABI) from the 5.8 header; sizeof = 192, alignof = 16.
#define SPI_STENCIL      0
#define SPI_ELEMENTS     8
#define SPI_SCENE        16
#define SPI_LOADACTION   24
#define SPI_MATRIX       48   // FMatrix44f, 16 floats, row-vector: M[row*4+col]
#define SPI_OFFSET       112
#define SPI_SCENEVIEWRECT 120
#define SPI_SCALEUI      180
#define SPI_SIZE         192

// ---- tiny logging ------------------------------------------------------------
static HANDLE g_log = INVALID_HANDLE_VALUE;
static CRITICAL_SECTION g_logCs;

static void log_init(void)
{
    InitializeCriticalSection(&g_logCs);
    PvrCreateDirectory(pvr_path("log"), NULL);
    g_log = PvrCreateFile(pvr_path("log/pukevr.log"), GENERIC_WRITE, FILE_SHARE_READ,
                        NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
}

static void logf(const char* fmt, ...)
{
    if (g_log == INVALID_HANDLE_VALUE)
        return;
    char buf[1200];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf) - 3, fmt, ap);
    va_end(ap);
    if (n < 0)
        return;
    buf[n++] = '\r';
    buf[n++] = '\n';
    EnterCriticalSection(&g_logCs);
    DWORD wrote = 0;
    WriteFile(g_log, buf, (DWORD)n, &wrote, NULL);
    LeaveCriticalSection(&g_logCs);
}

// ---- engine value types, sizes taken from the 5.8 headers --------------------
struct FVec3  { double X, Y, Z; };                 // TVector<double>   24 B
struct FRot   { double Pitch, Yaw, Roll; };        // TRotator<double>  24 B
struct FVec2d { double X, Y; };                    // TVector2<double>  16 B
struct alignas(16) FMat44 { double M[4][4]; };     // TMatrix<double>  128 B

// ---- vtable slots ------------------------------------------------------------
enum
{
    VT_DTOR = 0,
    VT_IS_STEREO_ENABLED,
    VT_IS_STEREO_ENABLED_NEXT,
    VT_ENABLE_STEREO,
    VT_DESIRED_VIEWS,
    VT_VIEW_PASS_FOR_INDEX,
    VT_LOD_VIEW_INDEX,
    VT_STANDALONE_ONLY,
    VT_ADJUST_VIEW_RECT,
    VT_SET_FINAL_VIEW_RECT,
    VT_TEXT_SAFE_REGION,
    VT_CALC_STEREO_OFFSET,
    VT_STEREO_PROJECTION,
    VT_HAS_EXTERNAL_VIEW_STATE,
    VT_GET_EXTERNAL_VIEW_STATE,
    VT_RENDER_TEXTURE_RHI,
    VT_RENDER_TEXTURE_RDG,
    VT_RENDER_TARGET_MANAGER,
    VT_GET_STEREO_LAYERS,
    VT_START_FINAL_PP,
    VT_OVERRIDE_FINAL_PP,
    VT_END_FINAL_PP,
    VT_COUNT
};

static const char* const SLOT_NAME[VT_COUNT] =
{
    "dtor", "IsStereoEnabled", "IsStereoEnabledOnNextFrame", "EnableStereo",
    "GetDesiredNumberOfViews", "GetViewPassForIndex", "GetLODViewIndex",
    "IsStandaloneStereoOnlyDevice", "AdjustViewRect", "SetFinalViewRect",
    "GetTextSafeRegionBounds", "CalculateStereoViewOffset", "GetStereoProjectionMatrix",
    "HasExternalViewState", "GetExternalViewState", "RenderTexture_RT_rhi",
    "RenderTexture_RT_rdg", "GetRenderTargetManager", "GetStereoLayers",
    "StartFinalPostprocessSettings", "OverrideFinalPostprocessSettings",
    "EndFinalPostprocessSettings"
};

static volatile LONG g_calls[VT_COUNT];
static volatile LONG g_frames = 0;
static volatile LONG g_film=0, g_movieSignal=0, g_skill=0;
static std::atomic<uintptr_t> g_frameTexture{0};
static SRWLOCK g_choiceLock=SRWLOCK_INIT;
static ChoiceInk g_choiceInk={};
static std::atomic<ULONGLONG> g_drinkUntil{0};
static bool g_knownCinema=false,g_cupSupport=false;
static CursorOwner g_cursorOwner={},g_viewOwner={};
static volatile LONG g_stereoOn = 0;
static volatile LONG g_hudDup = 0;
static void* g_base = NULL;

// first-seen return address per slot (RVA inside the game image) = where it is called from
static volatile LONG g_firstCallLogged[VT_COUNT];
static void* g_retRva[VT_COUNT];

#define TICK(idx)                                                                \
    do {                                                                          \
        InterlockedIncrement(&g_calls[idx]);                                      \
        if (!g_firstCallLogged[idx]) {                                            \
            g_firstCallLogged[idx] = 1;                                           \
            void* ra_ = _ReturnAddress();                                         \
            g_retRva[idx] = (void*)((ULONG_PTR)ra_ - (ULONG_PTR)g_base);          \
        }                                                                         \
    } while (0)

// ---- event ring: last N stereo calls with their arguments ---------------------
struct Ev { LONG slot; LONG frame; LONG a0, a1, a2; };
#define EV_N 128
static Ev g_ev[EV_N];
static volatile LONG g_evIdx = 0;

static void ev(LONG slot, LONG a0, LONG a1, LONG a2)
{
    LONG i = InterlockedIncrement(&g_evIdx) - 1;
    Ev* e = &g_ev[i & (EV_N - 1)];
    e->slot = slot; e->frame = g_frames;
    e->a0 = a0; e->a1 = a1; e->a2 = a2;
}

static int file_present(const char* p)
{
    DWORD a = PvrGetFileAttributes(p);
    return (a != INVALID_FILE_ATTRIBUTES) && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

// ---- observed arguments (racy snapshot, for logging only) --------------------
static volatile LONG g_lastAdjustView = -999;
static volatile LONG g_lastAdjustX = 0, g_lastAdjustY = 0;
static volatile LONG g_lastAdjustSX = 0, g_lastAdjustSY = 0;
static volatile LONG g_inFullW = 0, g_inFullH = 0, g_inX = 0, g_inY = 0;

static volatile LONG g_lastOffsetView = -999;
static double g_offBeforeX, g_offBeforeY, g_offBeforeZ;
static double g_viewYawBefore;
static volatile LONG g_haveOffset = 0;
static double g_offAfterX, g_offAfterY, g_offAfterZ;
static volatile LONG g_ipdSrc = -1;        // 0 = +-3.15 uu constant, 1 = published headToEye
static double g_ipdUnits = 0.0;

// Distance the game's 2D UI is given, in metres.
//
// The Slate pass draws *one* picture across the whole SBS frame, so both eyes get the
// identical pixels and the UI has zero disparity -- the eyes have to diverge to fuse it,
// which is what "doubled, glued to my face, unreadable" was.  Giving each eye's copy the
// parallax a real plane at this distance would have makes the UI fuse at that distance
// instead: the eyes converge normally and the text is sharp.
//
// Shift (in the eye's ndc) = ipd * M00 / depth, applied +shift to the left eye's copy
// and -shift to the right one, with the copy scaled by (1 - 2*shift) so nothing is
// clipped at the seam.  File B:\vr demon\hud_depth holds the metres (0 = old behaviour).
static double g_hudDepthM = 2.0;      // metres; 0 disables the parallax
static float  g_lastM00    = 0.6947f; // most recent projection's 1/tan(half width)
static double g_ipdMeters  = 0.063;   // measured interpupillary distance
static float  g_hudShift   = 0.0f;    // shift actually applied (for the log)

static volatile LONG g_lastProjView = -999;
static volatile LONG g_haveProj = 0;
static double g_projM00, g_projM11, g_projM20, g_projM21, g_projM22, g_projM23, g_projM32, g_projM33;

// viewport geometry as handed to AdjustViewRect (un-split), used for the projection aspect
static volatile LONG g_fullW = 2560, g_fullH = 1440;

static int g_projTest = 0, g_projSplit = 0;     // diagnostic knobs
static int g_diag = 0;

// stereo knob
static const double kIpdMeters      = 0.063;   // 63 mm interpupillary distance
static const double kNearZ          = 10.0;    // UE units (GNearClippingPlane-ish)
static const double kFarZ           = 100000.0;
static const double kFullTanHalfFovX= 1.0;     // 90 deg horizontal for the *full* viewport

// =============================================================================
//  head tracking in   (contract: pukevr_head.h, producer: xrpresent_test.exe)
//
//  Never blocks, never allocates, never calls an engine export.  If the section is
//  absent (no producer), its pose is stale, or valid==0, the camera is left exactly
//  as the game computed it and nothing is written to ViewRotation.
// =============================================================================
static HANDLE        g_headMap      = NULL;
static const PvrHeadFrame* g_headView = NULL;
static DWORD         g_headAttachAt = 0;      // ms of the last OpenFileMappingA attempt
static DWORD         g_headLogAt    = 0;      // ms of the last [head] line
static int           g_headPos      = 0;      // pvr_path("head_pos") present (re-read 1/s)

static volatile LONG g_headReads      = 0;    // consistent seqlock snapshots
static volatile LONG g_headApplied    = 0;    // frames the rotation was added to
static volatile LONG g_headStale      = 0;    // valid==0 or older than 250 ms
static volatile LONG g_headMissing    = 0;    // no mapping (producer not running)
static volatile LONG g_headLastSeq    = 0;
static volatile LONG g_headLastValid  = 0;
static volatile LONG g_headLastAgeMs  = 0;
static volatile LONG g_headSeqChurn   = 0;    // seqlock retries exhausted

// ---- "the pose this frame was rendered with" (pvr_applied.h) ----------------
// The presenter declares this pose on its projection layer so the OpenXR runtime can
// reproject the head motion that happened after the frame was rendered.  Written once
// per eye per frame, from the exact quaternion the camera was composed with.
static HANDLE          g_apMap      = NULL;
static PvrAppliedPose* g_ap         = NULL;
static DWORD           g_apAttachAt = 0;      // ms of the last open attempt
static volatile LONG   g_apPublishes = 0;
static volatile LONG   g_apLastAgeMs = 0;     // writer's own age at publish (diagnostic)
static float           g_apQ[4] = { 0.0f, 0.0f, 0.0f, 1.0f };  // last q handed to the block

// Head position is published as an absolute point in the LOCAL space, but the engine's
// camera sits at whatever place the game put it.  Adding the absolute point would shove
// the world by the wearer's height the first time it is applied; instead the first valid
// position becomes the origin and only the movement since then is composed.  That is a
// recentre, and it is what makes head_pos behave like leaning rather than teleporting.
static int             g_headPosOriginValid = 0;
static __declspec(thread) VrComfort g_exploreTrim={};
static float           g_headPosOrigin[3]   = { 0.0f, 0.0f, 0.0f };
static double          g_lastPosDelta[3]    = { 0.0, 0.0, 0.0 };

static int   g_padMode = 0;
// g_yawWrite: we own the engine's ControlRotation yaw, so the view is declared
// absolutely and the two can never disagree.  Off until the writer is verified.
static int   g_yawWrite = 0;

// right-thumbstick turning, degrees, added to the camera yaw in head_apply()
static float           g_turnYaw           = 0.0f;
static float           g_turnPitch         = 0.0f;

// what the most recent call applied, and the rotator it produced (logged 1/s)
static double g_hYaw = 0.0, g_hPitch = 0.0, g_hRoll = 0.0;
static double g_rotB[3] = { 0.0, 0.0, 0.0 };  // pitch, yaw, roll as received
static double g_rotA[3] = { 0.0, 0.0, 0.0 };  // pitch, yaw, roll after composing

// =============================================================================
//  the headset's frustum in (v2 of the same contract)
//
//  The published per-eye fov is what the compositor will stretch our image onto, so
//  the engine must render exactly that frustum.  Everything here degrades to the
//  symmetric projection the DLL has always built: no mapping, an old (v1) mapping,
//  a mapping from another build (layout mismatch), a refused frustum, or a producer
//  that stopped publishing all leave stereo working exactly as before.
// =============================================================================
static int    g_fovValid   = 0;        // a sane, fresh frustum is in hand
static float  g_fov[2][4];             // [eye] angleLeft, angleRight, angleUp, angleDown
static float  g_eye[2][3];             // [eye] eye position in head space, metres, XR axes
static double g_fovAgeMs   = 1.0e9;
static int    g_projSpecSign = 0;      // pvr_path("proj_spec_sign"): literal sign of the brief

static volatile LONG g_fovPublishes = 0;   // frustum changes observed in the section
static volatile LONG g_fovRejects   = 0;   // frames refused: magic/version/layout mismatch
static volatile LONG g_fovBad       = 0;   // frames refused: fov_valid=0, insane or aged out
static volatile LONG g_fovReads     = 0;

// last matrix handed to the engine, per eye (diagnostics only; the engine owns the copy)
static double g_projEye[2][16];
static int    g_haveProjEye[2];
static int    g_projEyeSrc[2];         // 0 = symmetric fallback, 1 = published frustum
static float  g_projEyeIn[2][4];       // the fov that built it
static float  g_projEyeBack[2][4];     // what the matrix implies (round trip)

static int fov_same(const float a[4], const float b[4])
{
    for (int i = 0; i < 4; ++i)
    {
        if (a[i] > b[i] + 1.0e-4f || a[i] < b[i] - 1.0e-4f)
            return 0;
    }
    return 1;
}

// Read the frustum block out of the section.  Cheap (one seqlock read) and called
// from the two slots that need it, so it is always as fresh as the pose.
static void fov_refresh(void)
{
    if (!g_headView)
        return;                                  // head_attach_slow() owns the attach

    PvrHeadFrame f;
    if (!pvr_head_read(g_headView, &f))
        return;                                  // seqlock busy: keep the last good one

    InterlockedIncrement(&g_fovReads);

    // magic + version + the writer's own sizeof: a stale or foreign mapping is
    // refused here, never reinterpreted
    if (!pvr_head_frame_v2(&f))
    {
        g_fovValid = 0;
        InterlockedIncrement(&g_fovRejects);
        return;
    }

    const double nowS = (double)GetTickCount64() / 1000.0;
    const double ageS = nowS - f.fov_time_s;
    g_fovAgeMs = ageS * 1000.0;

    // A frustum is constant data: it does not go wrong just because nobody refreshed it.
    // The pose stays on a tight staleness budget; the frustum only needs the integrity
    // checks below (magic/version/layout/sane), so the window here is generous.
    if (!f.fov_valid || !(ageS <= 3600.0) || !(ageS >= -1.0) || !pvr_fov_sane(f.fov, f.headToEye))
    {
        g_fovValid = 0;
        InterlockedIncrement(&g_fovBad);
        return;
    }

    if (!g_fovValid || !fov_same(f.fov[0], g_fov[0]) || !fov_same(f.fov[1], g_fov[1]))
        InterlockedIncrement(&g_fovPublishes);

    for (int e = 0; e < 2; ++e)
    {
        for (int i = 0; i < 4; ++i) g_fov[e][i] = f.fov[e][i];
        for (int i = 0; i < 3; ++i) g_eye[e][i] = f.headToEye[e][i];
    }
    g_fovValid = 1;
}

static void ap_attach_slow(void)
{
    HANDLE h = NULL;
    PvrAppliedPose* a = NULL;
    if (!pvr_ap_map_rw(&h, &a))
        return;                       // the section does not exist yet: retried later
    g_apMap = h;
    g_ap    = a;
    logf("[reproj] attached to %s +%u (block=%p) - publishing the pose each frame renders with",
         PVR_HEAD_SHM_NAME, PVR_AP_OFFSET, (void*)a);
}

static void head_attach_slow(void)
{
    HANDLE h = NULL;
    PvrHeadFrame* v = NULL;
    if (!pvr_head_attach(&h, &v))
        return;                       // not an error: the producer may simply be absent
    g_headMap  = h;
    g_headView = v;
    logf("[head] attached to %s (view=%p) - producer is publishing", PVR_HEAD_SHM_NAME, (void*)v);

    if (!g_ap)
        ap_attach_slow();
}

// Compose the head pose onto the engine's ViewRotation (and optionally ViewLocation).
// Called twice per frame (once per eye) with the engine's own per-view rotation, so
// the delta is always added to the game's value, never accumulated by us.
static void head_apply(FRot* rot, FVec3* loc, double w2m)
{
    const DWORD nowMs = GetTickCount();
    const char* why   = "applied";
    PvrHeadFrame f;
    double ageMs = 0.0;
    int applied  = 0;

    if (!g_headView && (DWORD)(nowMs - g_headAttachAt) >= 1000u)
    {
        g_headAttachAt = nowMs;
        head_attach_slow();
    }

    // The applied-pose block lives in the same section but is mapped for writing, and
    // the presenter may well have started after us: keep retrying on its own clock.
    if (!g_ap && (DWORD)(nowMs - g_apAttachAt) >= 1000u)
    {
        g_apAttachAt = nowMs;
        ap_attach_slow();
    }

    if (!g_headView)
    {
        why = "no mapping";
        InterlockedIncrement(&g_headMissing);
    }
    else if (!pvr_head_read(g_headView, &f))
    {
        why = "seqlock busy";
        InterlockedIncrement(&g_headSeqChurn);
    }
    else
    {
        InterlockedIncrement(&g_headReads);
        g_headLastSeq   = (LONG)f.seq;
        g_headLastValid = (LONG)f.valid;

        ageMs = ((double)GetTickCount64() / 1000.0 - f.time_s) * 1000.0;
        g_headLastAgeMs = (LONG)ageMs;

        PvrUeRotator hr;
        if (!f.valid)
        {
            why = "valid==0";
            InterlockedIncrement(&g_headStale);
        }
        else if (!(ageMs <= PVR_HEAD_STALE_S * 1000.0) || !(ageMs >= -250.0))
        {
            why = "stale";
            InterlockedIncrement(&g_headStale);
        }
        else if (!pvr_quat_to_ue_rotator(f.q, &hr))
        {
            why = "bad quaternion";
        }
        else
        {
            pvr_rotator_clamp_pitch(&hr, 89.0);      // never fight the game's own clamp

            if (rot)
            {
                const double bp = rot->Pitch, by = rot->Yaw, br = rot->Roll;

                double ny;
                if (g_padMode && g_yawWrite) {
                    // The pad is steering the engine's yaw toward the head, so declare the
                    // head directly; the difference to the engine yaw is exactly what the
                    // pad has not turned yet.  A cutscene that swings the engine camera far
                    // away falls back to the additive form, which keeps its framing.
                    double diff = hr.yaw - by;
                    while (diff > 180.0)  diff -= 360.0;
                    while (diff < -180.0) diff += 360.0;
                    ny = (diff < 120.0 && diff > -120.0) ? (hr.yaw + g_turnYaw)
                                                         : (by + hr.yaw + g_turnYaw);
                } else {
                    ny = by + hr.yaw + g_turnYaw;
                }
                double np = bp + hr.pitch + g_turnPitch;
                double nr = br + hr.roll;

                // UE's canonical rotator ranges
                if (ny >  180.0) ny -= 360.0;
                if (ny < -180.0) ny += 360.0;
                if (nr >  180.0) nr -= 360.0;
                if (nr < -180.0) nr += 360.0;
                if (np >   89.0) np =  89.0;
                if (np <  -89.0) np = -89.0;

                if ((np == np) && (ny == ny) && (nr == nr))
                {
                    rot->Pitch = np;
                    rot->Yaw   = ny;
                    rot->Roll  = nr;

                    g_rotB[0] = bp; g_rotB[1] = by; g_rotB[2] = br;
                    g_rotA[0] = np; g_rotA[1] = ny; g_rotA[2] = nr;
                    g_hYaw = hr.yaw; g_hPitch = hr.pitch; g_hRoll = hr.roll;

                    InterlockedIncrement(&g_headApplied);
                    applied = 1;
                }
                else
                {
                    why = "NaN guard";
                }
            }

            // optional: head position, metres -> UE units, same axis map.  Recentred on
            // the first valid sample so the first application moves nothing (see above).
            if (loc && g_headPos)
            {
                if (!g_headPosOriginValid)
                {
                    g_headPosOrigin[0] = f.p[0];
                    g_headPosOrigin[1] = f.p[1];
                    g_headPosOrigin[2] = f.p[2];
                    g_headPosOriginValid = 1;
                    logf("[head] position origin set to (%.3f, %.3f, %.3f) m: head_pos composes "
                         "only the movement from here on", (double)f.p[0], (double)f.p[1], (double)f.p[2]);
                }
                const float rel[3] = { f.p[0] - g_headPosOrigin[0],
                                       f.p[1] - g_headPosOrigin[1],
                                       f.p[2] - g_headPosOrigin[2] };
                double d[3];
                pvr_pos_m_to_ue(rel, w2m, d);
                const double x = loc->X + d[0], y = loc->Y + d[1], z = loc->Z + d[2];
                if ((x == x) && (y == y) && (z == z))
                {
                    loc->X = x; loc->Y = y; loc->Z = z;
                    g_lastPosDelta[0] = d[0]; g_lastPosDelta[1] = d[1]; g_lastPosDelta[2] = d[2];
                }
            }

            // ---- publish "this is the pose this frame was rendered with" -----
            // Only when the rotation really was composed: a frame that rendered with the
            // game's own camera without any head offset is not a pose we can declare, and
            // a stale declaration would be worse than none.
            if (applied && g_ap)
            {
                pvr_ap_publish(g_ap, 1u, GetTickCount64(), f.q, f.p,
                               (uint32_t)((loc && g_headPos) ? 1u : 0u));
                InterlockedIncrement(&g_apPublishes);
                g_apLastAgeMs = (LONG)ageMs;
                g_apQ[0] = f.q[0]; g_apQ[1] = f.q[1]; g_apQ[2] = f.q[2]; g_apQ[3] = f.q[3];
            }
        }
    }

    if (!applied)
    {   // nothing was composed onto this view: report a zero delta, not a stale one
        g_hYaw = 0.0; g_hPitch = 0.0; g_hRoll = 0.0;
    }

    // ---- at most one line per second; correctness must be judgeable from it alone
    if ((DWORD)(nowMs - g_headLogAt) >= 1000u)
    {
        g_headLogAt = nowMs;
        logf("[head] %-14s seq=%ld valid=%ld age=%.1fms  applied yaw=%+.3f pitch=%+.3f roll=%+.3f  "
             "ViewRotation before=(P%+.3f Y%+.3f R%+.3f) after=(P%+.3f Y%+.3f R%+.3f)  pos=%d "
             "dLoc=(%+.2f,%+.2f,%+.2f)uu",
             why, (long)g_headLastSeq, (long)g_headLastValid, ageMs,
             g_hYaw, g_hPitch, g_hRoll,
             g_rotB[0], g_rotB[1], g_rotB[2], g_rotA[0], g_rotA[1], g_rotA[2], g_headPos,
             g_lastPosDelta[0], g_lastPosDelta[1], g_lastPosDelta[2]);
    }
}

// =============================================================================
//  slot implementations
// =============================================================================

// 0
static void* vt_dtor(void* self, unsigned int /*flags*/) { return self; }

// 1, 2
static bool vt_is_stereo_enabled(const void*)      { return g_stereoOn != 0; }
static bool vt_is_stereo_next(const void*)         { return g_stereoOn != 0; }

// 3
static bool vt_enable_stereo(void*, bool)          { return g_stereoOn != 0; }

// 4
static int vt_desired_views(const void*, bool bStereo) { return bStereo ? 2 : 1; }

// 5
static int vt_view_pass(const void*, bool bStereo, int viewIndex)
{
    if (!bStereo) return 0;                  // eSSP_FULL
    return (viewIndex == 0) ? 1 : 2;         // eSSP_PRIMARY / eSSP_SECONDARY
}

// 6, 7
static unsigned int vt_lod_view(const void*)       { return 0; }
static bool vt_standalone(const void*)             { return false; }

// 8  AdjustViewRect(const int32, int32& X, int32& Y, uint32& SizeX, uint32& SizeY)
static void vt_adjust_view_rect(const void*, int viewIndex, int* X, int* Y,
                                unsigned int* SizeX, unsigned int* SizeY)
{
    if (!X || !Y || !SizeX || !SizeY) return;

    // remember what the engine offered: this is the *full* viewport, before splitting
    unsigned int fullW = *SizeX;
    unsigned int fullH = *SizeY;
    int inX = *X, inY = *Y;
    g_inFullW = (LONG)fullW; g_inFullH = (LONG)fullH;
    g_inX = inX; g_inY = inY;
    if (fullW >= 2 && fullH >= 2) { g_fullW = (LONG)fullW; g_fullH = (LONG)fullH; }

    int halfW = (int)(fullW / 2);
    if (halfW < 1) halfW = (int)fullW;       // degenerate: do not touch

    if (viewIndex & 1)                        // right eye -> second half
        *X = inX + halfW;
    else
        *X = inX;
    *Y = inY;
    *SizeX = (unsigned int)halfW;
    // SizeY untouched: both eyes are full height

    g_lastAdjustView = viewIndex;
    g_lastAdjustX = *X; g_lastAdjustY = *Y;
    g_lastAdjustSX = (LONG)*SizeX; g_lastAdjustSY = (LONG)*SizeY;
}

// 9
static void vt_set_final_view_rect(void*, void*, int, const void*) {}

// 10  FVector2D GetTextSafeRegionBounds() const  -> 16 B memory return
static FVec2d* vt_text_safe_region(const void*, FVec2d* out)
{
    if (out) { out->X = 0.75; out->Y = 0.75; }
    return out;
}

// Record one centre-eye frame on the Draw thread after all tracking offsets.
static __declspec(thread) unsigned g_drawDepth = 0;
struct FamCamera { FVec3 pos; FRot rot; double units; bool valid; };
static __declspec(thread) FamCamera g_famCamera={};
static FVec3 toGame(RoomPoint point,FRot rot);
#include "match_camera.h"
// 11  CalculateStereoViewOffset(int32, FRotator&, const float WorldToMeters, FVector&)
static void vt_calc_offset(void*, int viewIndex, FRot* rot, float worldToMeters, FVec3* loc)
{
    if (!loc) return;

    g_offBeforeX = loc->X; g_offBeforeY = loc->Y; g_offBeforeZ = loc->Z;
    if (rot && _finite(rot->Yaw)) g_viewYawBefore = rot->Yaw;
    g_haveOffset = 1;
    if (g_film) return; // leave the authored camera untouched, including IPD

    double w2m = (worldToMeters > 1.0f && worldToMeters < 100000.0f) ? (double)worldToMeters : 100.0;
    double halfIpdUnits = 0.5 * kIpdMeters * w2m;      // 100 units == 1 m

    // eye axis = rotation's Y (right) axis. With no roll that is (-sin(yaw), cos(yaw), 0),
    // exactly the row FRotationMatrix gives for EAxis::Y. No camera rotation is applied.
    double yaw = (rot ? rot->Yaw : 0.0) * (3.14159265358979323846 / 180.0);
    double rx = -sin(yaw);
    double ry =  cos(yaw);

    double sign;
    if (viewIndex == 0)       sign = -1.0;    // eSSE_LEFT_EYE  -> shift left
    else if (viewIndex == 1)  sign = +1.0;    // eSSE_RIGHT_EYE -> shift right
    else                      sign =  0.0;    // eSSE_MONOSCOPIC / anything else: centre

    // The headset's own eye offset replaces the hard-coded +-3.15 uu when it is
    // published: headToEye is metres in XR axes, so the same axis map the pose uses
    // turns it into (forward, right, up) and the *right* component is the IPD term
    // this slot adds along the eye axis.
    double latUnits = sign * halfIpdUnits;
    int    ipdSrc   = 0;                        // 0 = constant, 1 = published headToEye

    fov_refresh();
    if ((viewIndex == 0 || viewIndex == 1) && g_fovValid)
    {
        double ue[3];
        pvr_eye_offset_ue(g_eye[viewIndex], w2m, ue);
        const double lateral = ue[1];
        if (lateral > 0.01 || lateral < -0.01)
        {
            // plausible eye offset: >0.01 uu (0.1 mm) and <20 uu (20 cm)
            if (lateral < 20.0 && lateral > -20.0)
            {
                latUnits = lateral;
                ipdSrc   = 1;
            }
        }
    }
    g_ipdSrc   = ipdSrc;
    g_ipdUnits = latUnits;
    if (w2m > 1.0)
    {
        // latUnits is one eye's lateral offset in UE units, so the IPD is twice it
        const double ipd = 2.0 * (latUnits < 0.0 ? -latUnits : latUnits) / w2m;
        if (ipd > 0.03 && ipd < 0.12)      // 30..120 mm: plausible, otherwise keep the old
            g_ipdMeters = ipd;
    }

    // A dropped tracking sample must not jump back to the flat game's
    // animated camera. Keep the last transform for both eyes without
    // publishing stale tracking, pointer or near-target data.
    if(g_drawDepth==1 && g_seat.active && g_seat.anchored && rot && (viewIndex==0 || viewIndex==1)){
        const auto cam=g_seat.camera(w2m);
        *rot=cam.rot;
        // Apply the physical head-to-eye vector in the final tracked basis,
        // including roll. Keep the centre separate for picking and near touch.
        const float* eye=g_eye[viewIndex];
        RoomPoint shift={float(latUnits/w2m),ipdSrc?eye[1]:0.f,ipdSrc?eye[2]:0.f};
        auto v=toGame(shift,cam.rot);
        *loc={cam.pos.X+w2m*v.X,cam.pos.Y+w2m*v.Y,cam.pos.Z+w2m*v.Z};
        if(viewIndex==0 && g_seat.tracked){
            g_seat.rendered=g_famCamera=cam;
            auto& pose=g_seat.pose;
            pvr_ap_publish(g_ap,1u,g_seat.tick,pose.q,pose.p,1u);
            InterlockedIncrement(&g_apPublishes);
            InterlockedIncrement(&g_headApplied);
        }
        g_offAfterX=loc->X;g_offAfterY=loc->Y;g_offAfterZ=loc->Z;
        g_lastOffsetView=viewIndex;
        return;
    }
    loc->X += latUnits * rx;
    loc->Y += latUnits * ry;
    // Z untouched

    if (!(loc->X == loc->X) || !(loc->Y == loc->Y) || !(loc->Z == loc->Z))
    {   // NaN guard: never poison the camera transform
        loc->X = g_offBeforeX; loc->Y = g_offBeforeY; loc->Z = g_offBeforeZ;
    }

    // head tracking: compose the head orientation onto the engine's rotation (and,
    // only behind B:\vr demon\head_pos, the head position onto ViewLocation)
    const LONG priorApplied=g_headApplied;
    head_apply(rot, loc, w2m);
    if(g_drawDepth==1 && (viewIndex==0 || viewIndex==1) && g_headApplied!=priorApplied)
        loc->Z+=g_exploreTrim.explorationZ(w2m);
    if(g_drawDepth && rot && viewIndex==0 && g_headApplied!=priorApplied){
        g_famCamera={{loc->X-latUnits*rx,loc->Y-latUnits*ry,loc->Z},*rot,w2m,true};
    }

    // NOTE: there is deliberately NO automatic "we are now in the 3D world" signal here.
    // The camera in this game moves inside the main menu too (the tavern backdrop is real
    // geometry) and every cutscene moves it further, so a camera-position heuristic fires
    // while the menu is still up, retires the panel and kills controller aim -- which is
    // exactly the regression that must never come back.  The presenter decides the shape
    // from the UI ink the game itself reports (see xr_present.cpp), plus the explicit
    // "进对局" button which writes out\vr_mode.txt=play.

    g_offAfterX = loc->X; g_offAfterY = loc->Y; g_offAfterZ = loc->Z;
    g_lastOffsetView = viewIndex;

    // ---- the world-state signal the presenter switches shapes with ------------
#ifdef PVR_NO_WORLD
    /* A/B build: the camera->presenter channel compiled out */
#else
    /* the channel is published from the Draw detour instead -- see publish_world_state() */
#endif
}

// 12  FMatrix GetStereoProjectionMatrix(int32) const -> 128 B memory return
//      hidden ptr in RCX, this in RDX, ViewIndex in R8D
static FMat44* vt_stereo_projection(const void*, FMat44* out, int viewIndex)
{
    if (!out) return out;

    double fullW = (double)g_fullW, fullH = (double)g_fullH;
    if (fullW < 2.0 || fullH < 2.0) { fullW = 2560.0; fullH = 1440.0; }
    double aspectFull = fullW / fullH;

    double m[4][4];
    int eye = (viewIndex == 1) ? 1 : 0;
    int src = 0;

    // --- 1. the headset's own frustum, when the producer published one --------
    //      This is the whole point: the compositor stretches our image onto *that*
    //      frustum, so anything narrower (the old symmetric M00 = 2) comes out
    //      magnified by the ratio of the two angular spans.
    fov_refresh();
    if (viewIndex >= 0 && g_fovValid &&
        pvr_proj_from_fov(g_fov[eye], kNearZ, kFarZ, m,
                          g_projSpecSign ? PVR_PROJ_OFFCENTRE_SPEC : PVR_PROJ_OFFCENTRE_EDGE))
    {
        src = 1;

        g_lastM00 = (float)m[0][0];       // the UI parallax is derived from this

        if (g_projTest || (g_projSplit && viewIndex == 1))
        {   // same 4x zoom diagnostics as the fallback path: divide the tangents
            m[0][0] *= 4.0;
            m[1][1] *= 4.0;
        }
    }
    else
    {
        // --- 2. fallback: today's symmetric reversed-Z frustum, unchanged -----
        // Half-angle tangents. The engine's own TReversedZPerspectiveMatrix(HalfFOV, W, H, ..)
        // uses   M[0][0] = 1/tan(HalfFOV)   and   M[1][1] = (W/H)/tan(HalfFOV),
        // i.e. HalfFOV is *horizontal*; we keep the vertical tangent of the full view and
        // narrow the horizontal one to the half-width viewport (each eye is W/2 wide).
        double tanY = kFullTanHalfFovX / aspectFull;

        double tanX;
        if (viewIndex < 0)
            tanX = kFullTanHalfFovX;                 // eSSE_MONOSCOPIC: spans the whole viewport
        else
            tanX = tanY * (0.5 * fullW / fullH);     // per-eye: half-width viewport, same height

        if (!(tanX > 1e-6)) tanX = 1e-3;
        if (!(tanY > 1e-6)) tanY = 1e-3;

        // diagnostic knobs (file switches, re-read once per second):
        //   proj_test  -> both eyes 4x zoom   : proves our projection reaches the visible image
        //   proj_split -> right eye 4x zoom   : proves which eye view the visible image comes from
        if (g_projTest || (g_projSplit && viewIndex == 1))
        {
            tanX *= 4.0;
            tanY *= 4.0;
        }

        // Reversed-Z (near -> 1, far -> 0), symmetric frustum, row-vector convention
        // (UE multiplies v * M, M[row][col]).
        //   M[2] = (0, 0, Near/(Near-Far), 1)
        //   M[3] = (0, 0, -Far*Near/(Near-Far), 0)
        for (int i = 0; i < 16; i++) m[i / 4][i % 4] = 0.0;
        m[0][0] = 1.0 / tanX;
        m[1][1] = 1.0 / tanY;
        m[2][2] = (kNearZ == kFarZ) ? 0.0 : kNearZ / (kNearZ - kFarZ);
        m[2][3] = 1.0;
        m[3][2] = (kNearZ == kFarZ) ? kNearZ : -kFarZ * kNearZ / (kNearZ - kFarZ);
        m[3][3] = 0.0;
    }

    if (g_film) {
        m[0][0]=1.0; m[1][1]=16.0/9.0;
        m[2][0]=m[2][1]=0;
    }
    memcpy((void*)out, m, 16 * sizeof(double));

    // ---- diagnostics: keep the last matrix per eye so it can be read back ----
    if (viewIndex >= 0)
    {
        for (int i = 0; i < 16; ++i) g_projEye[eye][i] = m[i / 4][i % 4];
        for (int i = 0; i < 4; ++i)
        {
            g_projEyeIn[eye][i]   = (src ? g_fov[eye][i] : 0.0f);
            g_projEyeBack[eye][i] = 0.0f;
        }
        if (!pvr_proj_implied_fov(m, g_projEyeBack[eye]))
            for (int i = 0; i < 4; ++i) g_projEyeBack[eye][i] = 0.0f;
        g_projEyeSrc[eye] = src;
        g_haveProjEye[eye] = 1;
    }

    g_lastM00 = (float)m[0][0];      // the UI parallax is derived from this
    g_projM00 = m[0][0]; g_projM11 = m[1][1];
    g_projM20 = m[2][0]; g_projM21 = m[2][1];
    g_projM22 = m[2][2]; g_projM23 = m[2][3];
    g_projM32 = m[3][2]; g_projM33 = m[3][3];
    g_lastProjView = viewIndex;
    g_haveProj = 1;
    return out;
}

// 13, 14
static bool vt_has_ext_state(const void*, int)     { return false; }
static void* vt_get_ext_state(void*, int)          { return NULL; }

// 15, 16  RenderTexture_RenderThread — never implemented; must be harmless
static void vt_render_tex_rhi(const void*)         {}
static void vt_render_tex_rdg(const void*)         {}

// 17, 18
static void* vt_rt_manager(void*)                  { return NULL; }
static void* vt_stereo_layers(void*)               { return NULL; }

// 19, 20, 21
static void vt_start_pp(void*, void*, int, int)                 {}
static bool vt_override_pp(void*, void*, int, int, float*)      { return false; }
static void vt_end_pp(void*, void*, int, int)                   {}

// ---- counted wrappers --------------------------------------------------------
static void* w_dtor(void* self, unsigned int flags) { TICK(VT_DTOR); return vt_dtor(self, flags); }
static bool w_is_enabled(const void* s)
{
    TICK(VT_IS_STEREO_ENABLED);
    bool r = vt_is_stereo_enabled(s);
    ev(VT_IS_STEREO_ENABLED, r ? 1 : 0, 0, 0);
    return r;
}
static bool w_is_next(const void* s) { TICK(VT_IS_STEREO_ENABLED_NEXT); return vt_is_stereo_next(s); }
static bool w_enable(void* s, bool b) { TICK(VT_ENABLE_STEREO); return vt_enable_stereo(s, b); }
static int  w_views(const void* s, bool b)
{
    TICK(VT_DESIRED_VIEWS);
    int r = vt_desired_views(s, b);
    ev(VT_DESIRED_VIEWS, b ? 1 : 0, r, 0);
    return r;
}
static int  w_pass(const void* s, bool b, int i)
{
    TICK(VT_VIEW_PASS_FOR_INDEX);
    int r = vt_view_pass(s, b, i);
    ev(VT_VIEW_PASS_FOR_INDEX, b ? 1 : 0, i, r);
    return r;
}
static unsigned int w_lod(const void* s) { TICK(VT_LOD_VIEW_INDEX); return vt_lod_view(s); }
static bool w_standalone(const void* s) { TICK(VT_STANDALONE_ONLY); return vt_standalone(s); }
static void w_adjust(const void* s, int vi, int* x, int* y, unsigned int* sx, unsigned int* sy)
{
    TICK(VT_ADJUST_VIEW_RECT);
    unsigned int inSX = sx ? *sx : 0, inSY = sy ? *sy : 0;
    int inX = x ? *x : 0;
    vt_adjust_view_rect(s, vi, x, y, sx, sy);
    int outX = x ? *x : 0;
    unsigned int outSX = sx ? *sx : 0;
    ev(VT_ADJUST_VIEW_RECT, vi, (LONG)(inX * 65536 + (inSX & 0xFFFF)),
       (LONG)(outX * 65536 + (outSX & 0xFFFF)));
    (void)inSY;
}
static void w_setfinal(void* s, void* c, int i, const void* r)
{ TICK(VT_SET_FINAL_VIEW_RECT); vt_set_final_view_rect(s, c, i, r); }
static FVec2d* w_saferegion(const void* s, FVec2d* o)
{ TICK(VT_TEXT_SAFE_REGION); return vt_text_safe_region(s, o); }
static void w_offset(void* s, int vi, FRot* r, float w2m, FVec3* loc)
{ TICK(VT_CALC_STEREO_OFFSET); ev(VT_CALC_STEREO_OFFSET, vi, 0, 0); vt_calc_offset(s, vi, r, w2m, loc); }
static FMat44* w_proj(const void* s, FMat44* o, int vi)
{ TICK(VT_STEREO_PROJECTION); FMat44* r = vt_stereo_projection(s, o, vi); ev(VT_STEREO_PROJECTION, vi, 0, 0); return r; }
static bool w_hasext(const void* s, int i) { TICK(VT_HAS_EXTERNAL_VIEW_STATE); return vt_has_ext_state(s, i); }
static void* w_getext(void* s, int i) { TICK(VT_GET_EXTERNAL_VIEW_STATE); return vt_get_ext_state(s, i); }
static void w_rt_rhi(const void* s) { TICK(VT_RENDER_TEXTURE_RHI); vt_render_tex_rhi(s); }
static void w_rt_rdg(const void* s) { TICK(VT_RENDER_TEXTURE_RDG); vt_render_tex_rdg(s); }
static void* w_rtmgr(void* s) { TICK(VT_RENDER_TARGET_MANAGER); return vt_rt_manager(s); }
static void* w_layers(void* s) { TICK(VT_GET_STEREO_LAYERS); return vt_stereo_layers(s); }
static void w_startpp(void* s, void* p, int a, int b) { TICK(VT_START_FINAL_PP); vt_start_pp(s, p, a, b); }
static bool w_overpp(void* s, void* p, int a, int b, float* w) { TICK(VT_OVERRIDE_FINAL_PP); return vt_override_pp(s, p, a, b, w); }
static void w_endpp(void* s, void* p, int a, int b) { TICK(VT_END_FINAL_PP); vt_end_pp(s, p, a, b); }

static void* g_vtable[VT_COUNT];
static void* g_object = NULL;
static void* g_control = NULL;

static void build_vtable(void)
{
    for (int i = 0; i < VT_COUNT; i++) g_vtable[i] = (void*)w_dtor;
    g_vtable[VT_DTOR]                    = (void*)w_dtor;
    g_vtable[VT_IS_STEREO_ENABLED]       = (void*)w_is_enabled;
    g_vtable[VT_IS_STEREO_ENABLED_NEXT]  = (void*)w_is_next;
    g_vtable[VT_ENABLE_STEREO]           = (void*)w_enable;
    g_vtable[VT_DESIRED_VIEWS]           = (void*)w_views;
    g_vtable[VT_VIEW_PASS_FOR_INDEX]     = (void*)w_pass;
    g_vtable[VT_LOD_VIEW_INDEX]          = (void*)w_lod;
    g_vtable[VT_STANDALONE_ONLY]         = (void*)w_standalone;
    g_vtable[VT_ADJUST_VIEW_RECT]        = (void*)w_adjust;
    g_vtable[VT_SET_FINAL_VIEW_RECT]     = (void*)w_setfinal;
    g_vtable[VT_TEXT_SAFE_REGION]        = (void*)w_saferegion;
    g_vtable[VT_CALC_STEREO_OFFSET]      = (void*)w_offset;
    g_vtable[VT_STEREO_PROJECTION]       = (void*)w_proj;
    g_vtable[VT_HAS_EXTERNAL_VIEW_STATE] = (void*)w_hasext;
    g_vtable[VT_GET_EXTERNAL_VIEW_STATE] = (void*)w_getext;
    g_vtable[VT_RENDER_TEXTURE_RHI]      = (void*)w_rt_rhi;
    g_vtable[VT_RENDER_TEXTURE_RDG]      = (void*)w_rt_rdg;
    g_vtable[VT_RENDER_TARGET_MANAGER]   = (void*)w_rtmgr;
    g_vtable[VT_GET_STEREO_LAYERS]       = (void*)w_layers;
    g_vtable[VT_START_FINAL_PP]          = (void*)w_startpp;
    g_vtable[VT_OVERRIDE_FINAL_PP]       = (void*)w_overpp;
    g_vtable[VT_END_FINAL_PP]            = (void*)w_endpp;
}

// TSharedPtr<T> = { T* Object; FReferenceControllerBase* SharedReferenceCount; }
// FReferenceControllerBase = { void* vtbl; int32 SharedRefs; int32 WeakRefs; }
struct RefCtrl
{
    void* vtbl;
    volatile LONG shared;
    volatile LONG weak;
};

static void ctrl_dtor(void*) {}
static void* g_ctrlVtbl[1] = {(void*)ctrl_dtor};

static void make_shared_stub(void** outObject, void** outControl)
{
    static RefCtrl ctrl;
    ctrl.vtbl = g_ctrlVtbl;
    ctrl.shared = 0x10000000;   // never reaches zero -> never destroyed
    ctrl.weak = 0x10000000;
    *outControl = &ctrl;
    *outObject = g_object;
}

// ---- hook --------------------------------------------------------------------
typedef void (*PFN_Draw)(void* self, void* viewport, void* canvas);

static BYTE* g_trampoline = NULL;
static PFN_Draw g_origDraw = NULL;
static BYTE* g_relay = NULL;
static BYTE* g_drawAddr = NULL;
static int g_hookInstalled = 0;
static int g_installedStereo = 0;
static void** g_gengineSlot = NULL;
typedef void (*PFN_PlayerView)(void*, FVec3*, FRot*);
static PFN_PlayerView g_origPlayerView = NULL;

static void detour_PlayerView(void* self, FVec3* loc, FRot* rot)
{
    g_origPlayerView(self, loc, rot);
    if(self && g_drawDepth && g_knownCinema && g_base && g_build && g_seat.active)
        g_viewOwner.observe((BYTE*)g_base,*g_build,(BYTE*)self);
    if (g_knownCinema && self)
        g_movieSignal = (((const BYTE*)self)[0x4b8] & 2) != 0;
    if (g_film) return;
    uint32_t mode = 0;
    if (g_drawDepth || !g_stereoOn || !rot || !g_headView ||
        !pvr_mode_read(g_headView, &mode) || mode == 0) return;
    if(g_seat.active){
        if(g_seat.fresh(GetTickCount64(),spatialControl((void*)g_headView)->center)){
            if(loc)*loc=g_seat.rendered.pos;
            *rot=g_seat.rendered.rot;
        }
        return;
    }
    PvrHeadFrame frame;
    PvrUeRotator head;
    if (!pvr_head_read(g_headView, &frame) || !frame.valid) return;
    const double age = (double)GetTickCount64() / 1000.0 - frame.time_s;
    if (!(age >= -0.25 && age <= PVR_HEAD_STALE_S) ||
        !pvr_quat_to_ue_rotator(frame.q, &head)) return;
    pvr_rotator_clamp_pitch(&head, 89.0);
    if(loc)loc->Z+=g_exploreTrim.explorationZ(g_famCamera.valid?g_famCamera.units:100.);
    const double pitch = rot->Pitch + head.pitch + g_turnPitch;
    const double yaw = rot->Yaw + head.yaw + g_turnYaw;
    const double roll = rot->Roll + head.roll;
    if (!_finite(pitch) || !_finite(yaw) || !_finite(roll)) return;
    rot->Pitch = fmax(-89.0, fmin(89.0, pitch));
    rot->Yaw = remainder(yaw, 360.0);
    rot->Roll = remainder(roll, 360.0);
    static DWORD lastLog = 0;
    const DWORD now = GetTickCount();
    if (now - lastLog >= 2000) {
        lastLog = now;
        logf("[interaction] query aligned P=%.2f Y=%.2f headAge=%.1fms",
             rot->Pitch, rot->Yaw, age * 1000.0);
    }
}

static int install_stereo_device(void* gengine)
{
    DWORD oldProt = 0;
    void** slot = (void**)((BYTE*)gengine + OFF_STEREO_DEVICE);
    void** xr = (void**)((BYTE*)gengine + OFF_XR_SYSTEM);

    void* curObj = slot[0];
    void* curCtrl = slot[1];
    logf("[dev] before: StereoRenderingDevice.obj=%p ctrl=%p  XRSystem.obj=%p",
         curObj, curCtrl, xr[0]);

    if (curObj != NULL || curCtrl != NULL)
    {
        logf("[dev] slot not empty / inconsistent (obj=%p ctrl=%p) - abort install", curObj, curCtrl);
        return 0;
    }

    if (!VirtualProtect(slot, 16, PAGE_READWRITE, &oldProt))
    {
        logf("[dev] VirtualProtect failed %lu", GetLastError());
        return 0;
    }
    void* obj = NULL, *ctrl = NULL;
    make_shared_stub(&obj, &ctrl);
    slot[0] = obj;
    slot[1] = ctrl;
    VirtualProtect(slot, 16, oldProt, &oldProt);
    g_installedStereo = 1;
    logf("[dev] installed our IStereoRendering at %p (+0x%X), ctrl=%p", obj, OFF_STEREO_DEVICE, ctrl);
    return 1;
}

// pvr_head_attach maps g_headView read-only. Draw opens a separate writable
// view once, then publishes it for the lifetime of the render and input hooks.
static std::atomic<void*> g_worldView{nullptr};
static SpatialControl* active_room()
{
    void* base = g_worldView.load(std::memory_order_acquire);
    return base ? spatialControl(base) : nullptr;
}

static void* world_view(void)
{
    static int   s_tried = 0;
    static ULONGLONG s_nextTry = 0;
    if (void* view = g_worldView.load(std::memory_order_acquire)) return view;

    const ULONGLONG now = GetTickCount64();
    if (s_tried && now < s_nextTry) return NULL;
    s_tried = 1;
    s_nextTry = now + 1000ULL;

    HANDLE h = OpenFileMappingA(FILE_MAP_ALL_ACCESS, FALSE, PVR_HEAD_SHM_NAME);
    if (!h) return NULL;
    void* v = MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, PVR_HEAD_SHM_SIZE);
    CloseHandle(h);           // the mapped view keeps the section alive
    if (v) {
        g_worldView.store(v,std::memory_order_release);
        logf("[world] writable view of %s at %p (shape signal channel up)",
             PVR_HEAD_SHM_NAME, v);
    }
    return v;
}

// Publishes "the camera has left the title-screen pose" once per frame.  This lives in
// the Draw detour on purpose: the stereo slot (CalculateStereoViewOffset) is called from
// deep inside the camera code and any extra work there -- even a log line -- is enough to
// take the game down, which the A/B build proved.  Here the context is an ordinary
// per-frame hook and the values are already sitting in file-scope globals.
static bool cameraAway(){
    const double dx=g_offBeforeX,dy=g_offBeforeY,dz=g_offBeforeZ-64.;
    return g_haveOffset && (dx || dy || g_offBeforeZ) &&
        dx*dx+dy*dy+dz*dz > PVR_WORLD_AWAY_UU*PVR_WORLD_AWAY_UU;
}
static LONG monitorMode(bool stereo,bool play,bool dup,bool film,ScreenKind screen,bool away){
    if(!stereo)return 1;
    if(film)return 3;
    return play || dup || screen==Match || screen==PlayerAnimation || (away && !useTheatre(screen)) ? 2 : 1;
}
static void publish_world_state(void)
{
#ifdef PVR_NO_WORLD
    return;
#else
    void* view = world_view();
    if (!view)
        return;

    // Stick turning: the presenter integrates the right thumbstick into an absolute yaw
    // offset; applied in head_apply() so it composes with head tracking instead of
    // fighting it.  Read here (ordinary per-frame context), never in the stereo slot.
    {
        float yaw = 0.0f;
        float pitch = 0.0f;
        if (pvr_turn_read(view, &yaw, &pitch)) {
            if (pitch >= -80.0f && pitch <= 80.0f) g_turnPitch = pitch;
            if (yaw > g_turnYaw + 1.0f || yaw < g_turnYaw - 1.0f) {
                logf("[turn] stick yaw offset -> %+.1f deg (camera yaw gets this added)",
                     (double)yaw);
            }
            g_turnYaw = yaw;
        }
    }

    if (!g_haveOffset)
        return;

    // The engine's OWN view location (captured before we touched it) stays exactly at the
    // boot pose while the title screen is up and only leaves it once the player is really
    // in the world.  Requiring 2 s of continuous displacement makes a single cinematic cut
    // or a menu dissolve incapable of triggering the shape switch.
    // (0,0,0) is not a camera pose -- it is what the slot reports for the first frames
    // while the world is still coming up.  Ignoring it keeps load transients from looking
    // like "the player walked away from the title screen".
    if (g_offBeforeX == 0.0 && g_offBeforeY == 0.0 && g_offBeforeZ == 0.0)
        return;

    const bool away = cameraAway();

    static ULONGLONG s_awaySince = 0;
    const ULONGLONG nowMs = GetTickCount64();
    if (away) { if (s_awaySince == 0) s_awaySince = nowMs; }
    else      { s_awaySince = 0; }

    const uint32_t moved = (s_awaySince != 0 && (nowMs - s_awaySince) >= PVR_WORLD_AWAY_MS)
                         ? 1u : 0u;

    static uint32_t s_lastMoved = 0xFFFFFFFFu;
    static ULONGLONG s_lastWriteMs = 0;
    if (moved != s_lastMoved || (nowMs - s_lastWriteMs) >= 250ULL)
    {
        s_lastWriteMs = nowMs;
        // controlYaw is the engine's OWN view yaw -- the frame WASD movement is relative
        // to.  Publishing it lets the input side rotate the stick direction by the
        // difference to where the head looks, which is what makes "walk where I face".
        pvr_world_write(view, moved, (float)g_offBeforeX, (float)g_offBeforeY,
                        (float)g_offBeforeZ, (double)nowMs / 1000.0, (float)g_viewYawBefore);
        if (moved != s_lastMoved)
        {
            s_lastMoved = moved;
            logf("[world] camera %s the boot pose: loc=(%.1f, %.1f, %.1f) uu -> camMoved=%u",
                 moved ? "LEFT" : "returned to",
                 g_offBeforeX, g_offBeforeY, g_offBeforeZ, moved);
        }
    }
#endif
}

static void famUpdate(SpatialControl* room,bool enabled){
    static FamFlags flags;
    static FamTouch touch;
    static bool checked=false;
    const auto now=GetTickCount64();
    if(enabled && !checked){
        checked=true;
        logf("[fam] exploration pack=%d view=%d",flags.init(),g_famCamera.valid);
    }
    auto mailbox=room?famMailbox(room):nullptr;
    FamHands hands={};
    const auto& cam=g_famCamera;
    const auto& p=cam.pos;
    RoomPoint head={float(p.X),float(p.Y),float(p.Z)};
    auto world=[&](RoomPoint v){
        auto d=toGame(v,cam.rot);
        return head+RoomPoint{float(d.X),float(d.Y),float(d.Z)}*float(cam.units);
    };
    enabled=enabled && flags.ready && mailbox && cam.valid && mailbox->read(hands,now);
    unsigned desired=touch.update(enabled,head,hands,world,now);
    unsigned active=flags.set(desired);
    if(flags.error){
        logf("[fam] marker unavailable error=%lu",flags.error);
        flags.error=0;
    }
    const LONG feedback=LONG(touch.feedback(active));
    static unsigned lastGesture=0;
    if(mailbox && (lastGesture!=active || feedback!=mailbox->feedback)){
        lastGesture=active;
        InterlockedExchange(&mailbox->feedback,feedback);
        logf("[fam] gesture=%u feedback=%ld tracked=%u",active,feedback,hands.tracked);
    }
}

// The project's UE4SS.log (UStruct, FField, FProperty) supplies the reflection
// layout. Resolve the game-specific component fields by name on live classes.
// Never save a component pointer or assume a fixed actor/transform offset.
static int targetProperty(BYTE** names,BYTE* cls,const char* name,int width){
    const int size=*(int*)(cls+0x58);
    if(size<width || size>65536)return -1;
    auto field=*(BYTE**)(cls+0x50);
    for(unsigned i=0;field && i<256;++i,field=*(BYTE**)(field+0x18)){
        // FField::NamePrivate at 0x20, UObject::NamePrivate at 0x18.
        if(!namedWidget(names,field+(0x20-0x18),name))continue;
        int offset=*(int*)(field+0x44);
        if(*(int*)(field+0x30)!=1 || *(int*)(field+0x34)!=width ||
           offset<0x28 || offset>size-width || offset%8)return -1;
        return offset;
    }
    return -1;
}
static bool targetCenter(BYTE* base,const GameBuild& build,DWORD id,bool pickup,FVec3& center,BYTE** part=nullptr){
    __try {
        auto slot=liveEntry(base,build,id-1);
        if(!slot)return false;
        auto actor=*(BYTE**)(slot+8);
        auto cls=*(BYTE**)(actor+16);
        auto names=(BYTE**)(base+build.names);
        if(!cls || (pickup?!isDroppedItem(names,cls):*(BYTE**)actor!=base+build.glass))return false;
        int offset=targetProperty(names,cls,pickup?"KeyImage":"PaperFlipbook_Glass",sizeof(BYTE*));
        if(offset<0)return false;
        auto component=*(BYTE**)(actor+offset);
        if(!component)return false;
        auto instance=liveEntry(base,build,*(DWORD*)(component+12));
        if(!instance || *(BYTE**)(instance+8)!=component || *(BYTE**)(component+0xa8)!=actor)return false;
        auto scene=*(BYTE**)(component+16);
        if(!namedWidget(names,scene,pickup?"StaticMeshComponent":"PaperFlipbookComponent"))return false;
        for(int i=0;i<12 && scene && !namedWidget(names,scene,"SceneComponent");++i)
            scene=*(BYTE**)(scene+0x40);
        if(!namedWidget(names,scene,"SceneComponent"))return false;
        // UE 5.8 SceneComponent.h: ClientAttachedChildren, NetOldAttachParent,
        // Bounds, RelativeLocation, RelativeRotation. MathFwd.h defines
        // FBoxSphereBounds as two double vectors and one double radius.
        struct WorldBounds { FVec3 origin,extent; double radius; };
        static_assert(sizeof(WorldBounds)==56,"UE 5.8 FBoxSphereBounds");
        const int children=targetProperty(names,scene,"ClientAttachedChildren",16);
        const int location=targetProperty(names,scene,"RelativeLocation",24);
        if(children<0 || location!=children+16+8+sizeof(WorldBounds) ||
           targetProperty(names,scene,"RelativeRotation",24)!=location+24)return false;
        WorldBounds bounds;
        memcpy(&bounds,component+location-sizeof(bounds),sizeof(bounds));
        const auto& e=bounds.extent;
        if(!(bounds.radius>0 && _finite(bounds.radius) && e.X>=0 && e.Y>=0 && e.Z>=0 &&
             e.X+e.Y+e.Z>0 && _finite(e.X+e.Y+e.Z)))return false;
        center=bounds.origin;
        if(part)*part=component;
        return _finite(center.X) && _finite(center.Y) && _finite(center.Z);
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}

struct TargetFrame {
    FVec3 centers[5];
    unsigned ids[5],count;
    WorldRay kind;
    ULONGLONG tick;
    void collect(BYTE* base,const GameBuild& build,const GlassSample& sample,
                 const DWORD (&candidates)[5],ULONGLONG now){
        tick=now;
        kind=sample.ray();
        for(unsigned i=0;i<sample.count && i<5;++i){
            if(targetCenter(base,build,candidates[i],sample.pickup,centers[count]))
                ids[count++]=candidates[i];
        }
    }
    void publish(SpatialControl* room,const FamCamera& camera) const {
        if(!room)return;
        NearTarget result[5];
        unsigned n=0;
        if(count && camera.valid && camera.units>1 && camera.units<100000 && room->supported==kind){
            // toGame is orthonormal. Its transpose recovers XR head space,
            // including roll, pitch, centre-eye position and WorldToMeters.
            FVec3 x=toGame({1,0,0},camera.rot),y=toGame({0,1,0},camera.rot),z=toGame({0,0,1},camera.rot);
            for(unsigned i=0;i<count;++i){
                auto project=[&](FVec3 axis){
                    return float(((centers[i].X-camera.pos.X)*axis.X+(centers[i].Y-camera.pos.Y)*axis.Y+
                                  (centers[i].Z-camera.pos.Z)*axis.Z)/camera.units);
                };
                RoomPoint point={project(x),project(y),project(z)};
                if(point.z<0 && dotRoom(point,point)<4.f)result[n++]={point,ids[i]};
            }
        }
        nearMailbox(room)->send(result,n,kind,tick);
    }
};

#include "desk_world.h"
static void detour_Draw(void* self, void* viewport, void* canvas)
{
    long frame = InterlockedIncrement(&g_frames);
    if (frame <= 3)
        logf("[draw] detour hit frame=%ld self=%p viewport=%p", frame, self, viewport);

    if (!g_installedStereo)
    {
        void* gengine = g_gengineSlot ? *g_gengineSlot : NULL;
        if (frame <= 3)
            logf("[draw] GEngine=%p", gengine);
        if (gengine)
            install_stereo_device(gengine);
    }

    publish_world_state();
    bool seatEnabled=false;
    if(!g_drawDepth)g_exploreTrim={};
    LONG seatCenter=0;
    bool famEnabled=false;
    TargetFrame targets={};
    static GlassRoster roster={};
    static const bool tableMode=GetPrivateProfileIntW(L"table",L"Enabled",1,pvr_path_w(L"frame.ini"))!=0;
    static bool deskStage=false;
    static ULONGLONG glassEffectUntil=0;
    static DWORD carriedId=0;
    DWORD highlight=0;
    if (void* base=world_view()) {
        static FilmGate gate;
        auto c=spatialControl(base);
        uint32_t mode=0;
        bool play=pvr_mode_read(base,&mode) && mode!=0;
        static ULONGLONG nextScan=0;
        static ScreenKind screen=Normal;
        static int selectorIndex=-1;
        static bool modal=false;
        static bool exploring=false;
        static bool seatScene=false;
        static bool settingsPage=false;
        static CheckPage checking=NoCheck;
        static bool changeDrink=false;
        ULONGLONG now=GetTickCount64();
        // Arm on the same tracked lift request that selects a drinking glass.
        // No dependence on the simulated liquid level, which can empty first.
        static LONG seenLift=0;
        auto lift=liftRequest(c);
        LONG entry=lift->seq;MemoryBarrier();
        if(carriedId && entry==seenLift && now>lift->tick+280 && *liftAcknowledged(c)!=seenLift){
            carriedId=0;g_drinkUntil=0;
        }
        if(tableMode && play && screen==Match && entry && !(entry&1) && entry!=seenLift){
            DWORD id=lift->id,kind=lift->kind;auto tick=lift->tick;
            const bool drinking=cardPreview(c)->drinkSerial==entry;
            MemoryBarrier();
            if(entry==lift->seq){
                seenLift=entry;
                if(id && kind==RayGlass && now>=tick && now-tick<250 && drinking){
                    carriedId=id;g_drinkUntil=now+15000;
                    logf("[drink] tracked lift id=%u age=%llu",id,now-tick);
                }else if(carriedId){carriedId=0;g_drinkUntil=0;}
            }
        }
        static bool coinWasPending=false;
        const auto pending=coinBus(c)->pendingCard;
        const bool newCoin=tableMode && play && pending && DWORD(now-pending)<250;
        if(g_knownCinema && (now>=nextScan || (newCoin && !coinWasPending))){
            coinWasPending=newCoin;
            nextScan=now+(screen==Match?45:90);
            UiLayout options={};
            uintptr_t frameTexture=0;
            BYTE coinState=0;
            auto coin=coinBus(c);
            const bool coinPending=coin->pendingCard && DWORD(now-coin->pendingCard)<250;
            ChoiceInk ink={};roster={};
            HandScan::DiscardMarks marks{};
            int vrPage=0;DWORD settingsTab=0;
            const auto before=NativePrompts::adapter.changed;
            ScreenKind current=scanScreens((BYTE*)g_base,*g_build,&options,(float)g_fullW,(float)g_fullH,&selectorIndex,&frameTexture,&coinState,coinPending,&ink,&roster,&vrPage,&settingsTab,tableMode && play,int(vrPageAt(c)->profile),&marks);
            if(!before && NativePrompts::adapter.changed)logf("[vr] native UMG guide active, profile=%ld",vrPageAt(c)->profile);
            // The reroll page keeps the two 更改/就是它了 choices. Read the
            // page flag before tableMode clears palmOnly so this stays true
            // even when gestures are turned off.
            changeDrink=options.palmOnly && options.choice[0] && options.choice[1];
            if(vrPageAt(c)->kind!=vrPage)logf("[vr] menu page=%d",vrPage);
            vrPageAt(c)->publish(vrPage,DWORD(now),settingsTab);
            if(!play || !tableMode || options.story || options.exploring || options.itemPage ||
               options.palmOnly || options.cardPage || options.skill || now>=g_drinkUntil.load()){
                g_drinkUntil=0;carriedId=0;
            }
            static unsigned previousPlayerCount=0;
            if(previousPlayerCount!=ink.playerCount){
                previousPlayerCount=ink.playerCount;
                logf("[drink] player materials=%u",ink.playerCount);
            }
            AcquireSRWLockExclusive(&g_choiceLock);
            g_choiceInk=ink;
            ReleaseSRWLockExclusive(&g_choiceLock);
            if(!play || options.exploring || options.checkPage || options.itemPage || (current!=Normal && current!=Match))coinState=0;
            if(CoinBus::phase(coin->widget)!=coinState)logf("[coin] native=%u",coinState);
            coin->publish(coinState,now);
            // Inspecting or blessing a glass temporarily sets SelectedBy,
            // just like drinking. Keep the 3D glass while its effect resolves.
            auto input=touchBus(c);
            if(!tableMode || !play || options.story || options.exploring || options.palmOnly)
                glassEffectUntil=0;
            else if(now-input->tapTime<250){
                auto n=deckSkills(c)->get(input->tapId&0xffffff,now);
                if(n==1 || n==4)glassEffectUntil=input->tapTime+3400;
            }
            deckSkills(c)->publish(options,now,[&](unsigned id){
                BYTE* asset=nullptr;
                unsigned code=cardSkill((BYTE*)g_base,*g_build,id,&asset);
                if(code)marks.observe(id,asset);
                return code;
            });
            if(g_frameTexture.exchange(frameTexture)!=frameTexture)
                logf("[frame] T_MainGame_RunSkillFrame loaded=%d",frameTexture!=0);
            // A conversation can use the board renderer without being a battle.
            options.battle=battlePanel(current,options,play);
            changeDrink=changeDrink && options.battle;

            options.palmOnly=options.palmOnly && options.battle && tableMode;
            options.coveredChoice=options.coveredChoice && tableMode;
            bool hasHand=false;
            if(options.cardPage){
                auto hand=options.handInfo();
                static DWORD prior[44]={};
                for(unsigned j=0;j<options.count;++j)if(options.card[j]){
                    hasHand=true;
                    auto id=options.buttons[j].id;
                    auto value=deckSkills(c)->get(id,now);
                    if(value&32)hand.discard=1;
                    auto key=id|(value<<24);
                    if(key!=prior[j])logf("[cards] slot=%u id=%u skill=%u",j,id,value);
                    prior[j]=key;
                }
                if(tableMode && options.battle && hand.discard){
                    if(hand.selected)hand.marked=marks.inFan(options);
                    options.setHand(hand);
                }
            }
            options.palmDuel=tableMode && options.battle && (options.duel || hasHand) && options.cardPage;
            deskStage=tableMode && (options.skill || (options.battle && !options.palmOnly && !options.checkPage &&
                      !options.choice[0] && !options.choice[1] && (options.cardPage || c->supported==RayGlass || !options.fullPage)));
            exploring=famExplore(options);
            static int lastBoard=-1;
            int boardState=int(options.battle) | (options.exploring<<1);
            if(lastBoard!=boardState){
                lastBoard=boardState;
                logf("[board] battle=%u search=%u viewport=%d",options.battle,options.exploring,current);
            }
            if(checking!=options.checkPage){
                checking=options.checkPage;
                logf("[check] page=%s buttons=%u world=%d",checking==CheckStatus?"status":checking==CheckHand?"hand":"closed",
                     options.count,g_cupSupport);
            }
            static bool changeDrinkSeen=false;
            if(changeDrink!=changeDrinkSeen){
                changeDrinkSeen=changeDrink;
                logf("[check] reroll=%d left=%u right=%u",changeDrink,options.choice[0],options.choice[1]);
            }
            if(g_skill!=options.skill){
                g_skill=options.skill;
                logf("[skill] active=%d back=%d skip=%d",!!g_skill,!!(g_skill&SkillBack),!!(g_skill&SkillSkip));
            }
            const bool coinAim=coinPending && !coinState && options.skill==(SkillActive|SkillBack);
            settingsPage=vrPage>=2;
            // Pausing during a hand must not move the camera back to the
            // authored cut-in, or allow the hand layout to crop the settings.
            if(!settingsPage)seatScene=seatStage(current,options,coinState || coinPending,seatScene);
            modal=checking || coinState || options.itemPage || (!coinAim && (options.skill || (options.fullPage && options.count)));
            if(settingsPage && play && (current==Normal || current==Match)){
                modal=true;current=Match;
                options.fullPage=true;options.battle=false;
                options.palmOnly=options.palmDuel=options.coveredChoice=options.cardPage=false;
                options.skill=0;options.choice[0]=options.choice[1]=0;
                changeDrink=false;
            }
            if(current!=Match && screenForControls(current,options,play)==Match){
                current=Match;options.fullPage=true;
            }
            if(current==Match || storyScreen(current) || (current==Normal && !play)){
                if(current==Match)options.arrange();
                if(settingsPage && play){
                    options.groupBody();
                    options.panels[3].width*=VrComfort::read(base).menu*.01f;
                }
                gameUI(c)->send(options,now);
                static ULONGLONG cardLog=0;
                static unsigned lastRaised=0;
                if((options.cardPage || options.statusButton || options.handButton) && (now>=cardLog || lastRaised!=options.raised)){
                    cardLog=now+1500;lastRaised=options.raised;
                    auto hand=options.handInfo();
                    if(hand.count || hand.discard)
                        logf("[hand] count=%u discard=%u required=%u selected=%u mask=%x",hand.count,hand.discard,hand.required,hand.selected,hand.marked);
                    logf("[cards] page=%u battle=%u duel=%u status=%u raised=%u slot=%d handCheck=%u",options.cardPage,options.battle,options.duel,options.statusButton,options.raised,int(options.handPage)-1,options.handButton);
                    for(unsigned i=0;i<options.count;i++){
                        auto& a=options.buttons[i];
                        if(options.card[i] || a.id==options.duel || options.isCheck(a.id))
                            logf("[cards] id=%u angle=%d uv=%.3f,%.3f..%.3f,%.3f",a.id,options.card[i]?int(options.card[i])-90:0,a.l,a.t,a.r,a.b);
                    }
                }
                static unsigned prior[2]={};
                static ULONGLONG choiceLog=0;
                if(memcmp(prior,options.choice,sizeof(prior)) ||
                   ((prior[0] || prior[1]) && now>=choiceLog)){
                    choiceLog=now+1500;
                    memcpy(prior,options.choice,sizeof(prior));
                    logf("[choice] left=%u right=%u viewport=%ldx%ld",prior[0],prior[1],g_fullW,g_fullH);
                    for(unsigned i=0;i<options.count;i++){
                        auto a=options.buttons[i];
                        if(a.id==prior[0] || a.id==prior[1])
                            logf("[choice] button=%u uv=%.3f,%.3f..%.3f,%.3f",a.id,a.l,a.t,a.r,a.b);
                    }
                }
                static int oldCount=-1;
                if(oldCount!=(int)options.count){
                    logf("[controls] live targets=%u",options.count);
                    oldCount=(int)options.count;
                }
            }
            if(screen!=current) logf("[cinema] viewport=%d",current);
            screen=current;
        }
        c->screen=screen;
        bool film=updateCinema(gate,play,screen,now);
        if(film!=!!g_film) logf("[cinema] active=%d signal=%ld screen=%d",film,g_movieSignal,screen);
        g_film=film;
        c->status=film;
        seatEnabled=play && g_stereoOn && seatScene && !film;
        if(!g_drawDepth && play && g_stereoOn && !film && !seatScene &&
           (screen==Normal || screen==Match) && (exploring || settingsPage))
            g_exploreTrim=VrComfort::read(base);
        *seatTick(c)=seatEnabled?LONG(now):0;
        seatCenter=c->center;
        const bool allowSelection=g_cupSupport && play && !film && !modal && !changeDrink &&
            !useTheatre(screen) && screen!=PlayerAnimation;
        auto bus=touchBus(c);
        auto mailbox=glassMailbox(base);
        const bool traced=allowSelection && selectionRay(c->enabled) && c->enabled==c->supported &&
            bus->rayTime>bus->raySince && bus->rayTime>mailbox->since && now-bus->rayTime<100;
        auto actor=traced?g_cursorOwner.actor((BYTE*)g_base,*g_build):nullptr;
        DWORD candidates[5]={};
        auto glasses=allowSelection?sampleSelector((BYTE*)g_base,*g_build,selectorIndex,actor,&candidates):GlassSample{};
        if(glasses.ray()==RayGlass)highlight=glasses.selected;
        if(!g_drawDepth && glasses.count && g_stereoOn)
            targets.collect((BYTE*)g_base,*g_build,glasses,candidates,now);
        auto prior=mailbox->value;
        if(prior.ray()!=glasses.ray() || prior.count!=glasses.count || prior.mode!=glasses.mode ||
           prior.selected!=glasses.selected || prior.componentHit!=glasses.componentHit)
            logf("[selection] kind=%ld count=%u mode=%u target=%u component=%d",long(glasses.ray()),
                 glasses.count,glasses.mode,glasses.selected,glasses.componentHit);
        auto receipt=allowSelection?readGlassReceipt((BYTE*)g_base,*g_build,liftRequest(c),now):GlassReceipt{};
        mailbox->send(glasses,now,receipt);
        const bool inspect=g_cupSupport && play && !film && screen==Match &&
            (checking==CheckStatus || changeDrink);
        c->supported=inspect?RayInspect:glasses.ray();
        famEnabled=exploring && play && !modal && !film && g_stereoOn &&
                   (screen==Normal || screen==Match) && c->supported==RayOff;
        // The headset deliberately waits for camera motion to settle. The
        // monitor must mask the SBS scene during that wait as well.
        *desktopState(c)=monitorMode(g_stereoOn!=0,play,g_hudDup!=0,film,screen,cameraAway());
    }

    if(!g_drawDepth){
        g_famCamera.valid=false;
        if(seatEnabled!=g_seat.active || (seatEnabled && seatCenter!=g_seat.serial))
            logf("[seat] active=%d center=%ld base=(0,-88,165) targetDistance=52uu at 100uu/m",seatEnabled,seatCenter);
        g_seat.begin(seatEnabled,seatCenter,GetTickCount64());
    }
    DeskWorld desk={};
    if(!g_drawDepth && g_seat.tracked && g_knownCinema && g_base && g_build){
        auto room=active_room();
        DWORD broken=room && tableMode?cardPreview(room)->fractured(GetTickCount64(),room->center):0;
        if(room && (deskStage || carriedId || broken || (room->supported==RayGlass && tableMode)))
            desk.prepare(room,roster,highlight,GetTickCount64()<glassEffectUntil,carriedId,broken);
    }
    ++g_drawDepth;
    g_origDraw(self, viewport, canvas);
    --g_drawDepth;
    if(!g_drawDepth){
        auto room=active_room();
        desk.finish(room,g_famCamera);
        targets.publish(room,g_famCamera);
        famUpdate(room,famEnabled);
    }
}

// ---- near allocation & absolute jumps ----------------------------------------
#define ABS_JMP_LEN 14

static void emit_abs_jmp(BYTE* at, void* target)
{
    at[0] = 0xFF;               // jmp qword ptr [rip+0]
    at[1] = 0x25;
    *(DWORD*)(at + 2) = 0;
    *(void**)(at + 6) = target;
}

static BYTE* alloc_near(void* target, SIZE_T size)
{
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    ULONG_PTR gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    ULONG_PTR t = (ULONG_PTR)target;
    ULONG_PTR p = (t + gran - 1) & ~(gran - 1);
    ULONG_PTR limit = t + 0x70000000ULL;
    MEMORY_BASIC_INFORMATION mbi;

    if (size < gran)
        size = gran;

    int probes = 0, allocTries = 0, allocFails = 0, qFails = 0;
    DWORD qErr = 0, aErr = 0;

    while (p < limit)
    {
        if (!VirtualQuery((LPCVOID)p, &mbi, sizeof(mbi)))
        {
            qErr = GetLastError();
            qFails++;
            break;
        }
        probes++;
        if (probes <= 6)
            logf("[near] probe %p state=0x%lx protect=0x%lx size=0x%llx",
                 (void*)p, (unsigned long)mbi.State, (unsigned long)mbi.Protect,
                 (unsigned long long)mbi.RegionSize);
        if (mbi.State == MEM_FREE && (ULONG_PTR)mbi.RegionSize >= size)
        {
            allocTries++;
            void* r = VirtualAlloc((LPVOID)p, size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
            if (r)
            {
                logf("[near] allocated %p after %d probes (+0x%llx from target)",
                     r, probes, (unsigned long long)((ULONG_PTR)r - t));
                return (BYTE*)r;
            }
            allocFails++;
            if (!aErr) aErr = GetLastError();
        }
        ULONG_PTR next = (ULONG_PTR)mbi.BaseAddress + mbi.RegionSize;
        if (next <= p)
            break;
        p = next;
    }
    logf("[near] walk failed: probes=%d free-hit=%d allocFails=%d qFails=%d qErr=%lu aErr=%lu lastP=%p limit=%p target=%p",
         probes, allocTries, allocFails, qFails, (unsigned long)qErr, (unsigned long)aErr,
         (void*)p, (void*)limit, target);

    const ULONG_PTR stride = 0x1000000;
    int hits = 0;
    for (int i = 1; i <= 120; i++)
    {
        ULONG_PTR tryUp = t + i * stride;
        if (tryUp + size < limit)
        {
            void* r = VirtualAlloc((LPVOID)tryUp, size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
            if (r)
            {
                logf("[near] stride fallback allocated %p (+0x%llx)", r,
                     (unsigned long long)((ULONG_PTR)r - t));
                return (BYTE*)r;
            }
            hits++;
        }
    }
    logf("[near] stride fallback also failed (%d tries)", hits);
    return NULL;
}

// Only the cursor hit-test used for registered selections or BP_Drink hover. Every unrelated
// query uses the original deprojection and never consumes a controller pose.
using CursorProject=bool (*)(void*,const void*,FVec3*,FVec3*);
static CursorProject nativeProject;
static FVec3 toGame(RoomPoint point,FRot rot){
    double p=rot.Pitch*.0174532925199433,y=rot.Yaw*.0174532925199433,r=rot.Roll*.0174532925199433;
    double f=-point.z,right=point.x*cos(r)+point.y*sin(r),up=point.y*cos(r)-point.x*sin(r);
    double forward=f*cos(p)-up*sin(p);
    return {forward*cos(y)-right*sin(y),forward*sin(y)+right*cos(y),f*sin(p)+up*cos(p)};
}
static bool glassProject(void* pc,const void* xy,FVec3* source,FVec3* direction) {
    RoomPoint h,d;
    auto room=active_room();
    if(!g_film && !g_drawDepth && pc && source && direction && g_headView && room &&
       readHand(room,h,d,GetTickCount64())) {
        FVec3 pos={};FRot rot={};double units=100.;
        if(g_seat.active){
            if(!g_seat.fresh(GetTickCount64(),room->center))return false;
            auto& cam=g_seat.rendered;
            pos=cam.pos;rot=cam.rot;units=cam.units;
        }else detour_PlayerView(pc,&pos,&rot);
        FVec3 offset=toGame(h,rot),v=toGame(d,rot);
        if(_finite(v.X)&&_finite(v.Y)&&_finite(v.Z)&&_finite(pos.X)&&_finite(pos.Y)&&_finite(pos.Z)){
            *source={pos.X+units*offset.X,pos.Y+units*offset.Y,pos.Z+units*offset.Z};
            *direction=v;
            if(g_build && selectionRay(room->enabled))g_cursorOwner.observe((BYTE*)g_base,*g_build,(BYTE*)pc);
            touchBus(room)->rayTime=GetTickCount64();
            return true;
        }
    }
    return nativeProject(pc,xy,source,direction);
}
static bool installGlassCursor(BYTE* base) {
    if(!g_knownCinema || !validGlassCall(base,*g_build))return false;
    BYTE* call=base+g_build->glassCall;
    BYTE* relay=alloc_near(call,32);
    if(!relay) return false;
    LONG_PTR delta=(LONG_PTR)relay-(LONG_PTR)(call+5);
    if(delta<INT32_MIN || delta>INT32_MAX) {VirtualFree(relay,0,MEM_RELEASE);return false;}
    nativeProject=(CursorProject)(base+g_build->project);
    emit_abs_jmp(relay,(void*)glassProject);
    FlushInstructionCache(GetCurrentProcess(),relay,14);
    DWORD protect;
    if(!VirtualProtect(call,5,PAGE_EXECUTE_READWRITE,&protect)) {VirtualFree(relay,0,MEM_RELEASE);return false;}
    INT32 offset=(INT32)delta;
    memcpy(call+1,&offset,4);
    FlushInstructionCache(GetCurrentProcess(),call,5);
    VirtualProtect(call,5,protect,&protect);
    return true;
}

static int install_player_view_hook(void)
{
    BYTE* entry = (BYTE*)g_base + g_build->playerView;
    if (memcmp(entry, playerEntry, sizeof(playerEntry)) != 0) {
        logf("[interaction] signature mismatch; query hook disabled");
        return 0;
    }
    // Same shipping build as the selection helper. Verify SetCinematicMode's
    // read and mask before sampling the flag on this live PlayerController.
    BYTE* base=(BYTE*)g_base;
    g_knownCinema=!memcmp(base+g_build->cinema,cinemaFlag,sizeof(cinemaFlag));
    logf("[cinema] controller flag verified=%d",g_knownCinema);
    BYTE* storage = alloc_near(entry, 64);
    if (!storage) return 0;
    const LONG_PTR delta = (LONG_PTR)storage - (LONG_PTR)(entry + 5);
    if (delta > 0x7FFFFFFFLL || delta < -0x80000000LL) {
        VirtualFree(storage, 0, MEM_RELEASE);
        return 0;
    }
    emit_abs_jmp(storage, (void*)&detour_PlayerView);
    memcpy(storage + 16, entry, 5);
    emit_abs_jmp(storage + 21, entry + 5);
    DWORD oldProtect = 0;
    if (!VirtualProtect(entry, 5, PAGE_EXECUTE_READWRITE, &oldProtect)) {
        VirtualFree(storage, 0, MEM_RELEASE);
        return 0;
    }
    g_origPlayerView = (PFN_PlayerView)(storage + 16);
    BYTE patch[5] = {0xE9};
    *(INT32*)(patch + 1) = (INT32)delta;
    memcpy(entry, patch, sizeof(patch));
    FlushInstructionCache(GetCurrentProcess(), storage, 40);
    FlushInstructionCache(GetCurrentProcess(), entry, sizeof(patch));
    VirtualProtect(entry, 5, oldProtect, &oldProtect);
    logf("[interaction] PlayerView hook installed; Draw queries excluded");
    return 1;
}

static int install_hook(void)
{
    BYTE* fn = (BYTE*)g_base + g_build->draw;
    if (memcmp(fn, EXPECTED_PROLOGUE, 5) != 0)
    {
        logf("[hook] FATAL: prologue mismatch at %p: %02X %02X %02X %02X %02X",
             fn, fn[0], fn[1], fn[2], fn[3], fn[4]);
        return 0;
    }
    BYTE* relay = alloc_near(fn, ABS_JMP_LEN);
    if (!relay)
    {
        logf("[hook] FATAL: no free page within +-2 GB of %p for the relay", fn);
        return 0;
    }
    emit_abs_jmp(relay, (void*)&detour_Draw);

    g_trampoline = alloc_near(fn, 5 + ABS_JMP_LEN);
    if (!g_trampoline)
    {
        logf("[hook] FATAL: no free page within +-2 GB of %p for the trampoline", fn);
        return 0;
    }
    memcpy(g_trampoline, fn, 5);
    emit_abs_jmp(g_trampoline + 5, (void*)(fn + 5));
    g_origDraw = (PFN_Draw)g_trampoline;
    g_relay = relay;

    DWORD oldProt = 0;
    if (!VirtualProtect(fn, 16, PAGE_EXECUTE_READWRITE, &oldProt))
    {
        logf("[hook] VirtualProtect(code) failed %lu", GetLastError());
        return 0;
    }
    BYTE patch[5];
    patch[0] = 0xE9;
    LONG_PTR delta = (LONG_PTR)relay - (LONG_PTR)(fn + 5);
    if (delta > 0x7FFF0000LL || delta < -0x7FFF0000LL)
    {
        logf("[hook] FATAL: relay %p out of rel32 range from %p (delta=%lld)",
             relay, fn, (long long)delta);
        return 0;
    }
    *(INT32*)(patch + 1) = (INT32)delta;
    memcpy(fn, patch, 5);
    FlushInstructionCache(GetCurrentProcess(), fn, 5);
    VirtualProtect(fn, 16, oldProt, &oldProt);
    g_drawAddr = fn;
    g_hookInstalled = 1;
    logf("[hook] hooked Draw at %p", fn);
    logf("[hook]   relay      %p (delta %lld, rel32 ok)", relay, (long long)delta);
    logf("[hook]   detour     %p (abs jmp from relay)", &detour_Draw);
    logf("[hook]   trampoline %p (abs jmp back to %p)", g_trampoline, fn + 5);
    return 1;
}

// ---- slate element pass hook --------------------------------------------------
// FSlateRHIRenderer::DrawWindow_RenderThread builds one FRDG pass per window and
// the UI render target reaches it as FSlateDrawElementsPassInputs::ElementsTexture
// (an FRDGTexture*).  That function's parameter structs are opaque in shipping
// headers, but AddSlateDrawElementsPass takes a struct that *is* in the shipped
// header, so this is the one place where the UI target is named and typed.
//
// Default behaviour: log the inputs, then call the engine once (unchanged).
// With B:\vr demon\hud_dup present: skip that call and instead call it twice with
// an extra half-width clip-space transform (x' = 0.5x -/+ 0.5), so the left and
// right half of the SBS frame each contain the whole HUD.
typedef struct { int Min; int Max; } TIntervalI32;
typedef void (*PFN_SlatePass)(void* gb, const void* policy, const void* inputs,
                              const void* batchView, int firstBatch, TIntervalI32 layerRange);

static PFN_SlatePass g_origSlatePass = NULL;
static void* g_slateTramp = NULL;
static int   g_slateHooked = 0;
static volatile long g_slateCalls = 0;
static volatile long g_slateDup = 0;
static volatile long g_slateProbe = 0;   // 0 = batch-mutation probe not yet run

// Two experiments for the missing HUD glyphs, switchable at runtime so one restart at a
// choice screen can tell them apart:
//   hud_dup_once    - draw the UI only once (no duplication at all)
//   hud_dup_noscale - duplicate with the SAME matrix (no 0.5 scale, no half offset)
// If noscale shows the text, the scale transform is what kills it; if even noscale has no
// text, the second AddSlateDrawElementsPass call loses the font atlas binding.
static int   g_dupOnce   = 0;
static int   g_dupNoScale = 0;
// hud_dup_nodraw: second call gets an EMPTY layer range, so its pass draws nothing.
// If the glyphs still vanish, recording the pass is what destroys them.
static int   g_dupNoDraw = 0;
static ULONGLONG g_dupFlagAt = 0;

static void read_dup_experiments(void)
{
    const ULONGLONG now = GetTickCount64();
    if (now - g_dupFlagAt < 1000ULL) return;
    g_dupFlagAt = now;
    g_dupOnce    = (PvrGetFileAttributes(pvr_path("hud_dup_once"))    != INVALID_FILE_ATTRIBUTES);
    g_dupNoScale = (PvrGetFileAttributes(pvr_path("hud_dup_noscale")) != INVALID_FILE_ATTRIBUTES);
g_dupNoDraw = (PvrGetFileAttributes(pvr_path("hud_dup_nodraw")) != INVALID_FILE_ATTRIBUTES);
}




// how far away the game's 2D UI should appear.  Absent file = 2.0 m, "0" = old behaviour.
static double read_hud_depth(void)
{
    HANDLE f = PvrCreateFile(PVR_HUD_DEPTH_FLAG, GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return 2.0;
    char buf[64] = { 0 };
    DWORD n = 0;
    ReadFile(f, buf, sizeof(buf) - 1, &n, NULL);
    CloseHandle(f);
    buf[n] = 0;
    double v = atof(buf);
    if (!(v > 0.0)) v = 0.0;
    if (v > 20.0)   v = 20.0;
    return v;
}

// ---- VR UI duplication: rebuild the Slate batch list per eye ------------------
// Measured on the running game (2026-12-11, log/slatefix.log): the batch list handed
// to AddSlateDrawElementsPass carries a PIXEL-SPACE scissor clip on the text batches
// (the two answer buttons: 1475..2366 x 904..1045 and 1099..1240).  The background
// batches use the full-screen clip and the text has its own.  Scaling only the Slate
// matrix into one eye half leaves those rects at their original size, so every scaled
// glyph quad lands outside its own clip and is discarded -- the labels vanish while the
// button plates keep drawing.  Transforming matrix AND clip zones together restores
// both eyes (out/choice_clipfix.png, captured live).  This is a geometric bug, NOT a
// lost font atlas: drawing twice with the untouched matrix keeps the text, and drawing
// twice scaled loses it, with no font resource involved.
//
// The layout below was validated against live memory (8 batches, 3 clips, coordinates
// equal to the on-screen button rects), not taken on faith from a header mirror.
struct SF_V2   { float x, y; };
struct SF_Zone { SF_V2 tl, tr, bl, br; unsigned char bits, pad[3]; };
struct SF_Zones{ SF_Zone* data; int num, max; };
struct SF_Opt  { SF_Zone value; unsigned char set, pad[3]; };
struct SF_Clip { SF_Zones stencil; SF_Opt scissor; unsigned char flags, pad[7]; };
struct SF_Batch {
    float shader[12];
    SF_V2 dyn;
    const SF_Clip* clip;
    const void* resource;
    void* instance; void* vertices; void* indices; void* custom;
    int layer, vo, io, nv, ni, next, instCount, instOffset;
    unsigned short flags;
    unsigned char shaderType, primitive, effects, post;
    signed char scene;
    unsigned char bits;
};
struct SF_View { const SF_Batch* data; int num, pad; };
typedef char sf_size_check[(sizeof(SF_Clip) == 64 && sizeof(SF_Zone) == 36 &&
                            sizeof(SF_View) == 16 && sizeof(SF_Batch) == 144) ? 1 : -1];
typedef char sf_off_check[(offsetof(SF_Batch, clip) == 56 && offsetof(SF_Batch, nv) == 116 &&
                           offsetof(SF_Batch, next) == 124) ? 1 : -1];

#define SF_MAX_BATCH  1024
#define SF_MAX_CLIPS  128
#define SF_MAX_ZONES  64
constexpr int sfTileLimit=13; // 2 side notches, status, Back and four flat tiles
// Allow one extra pass per eye on a split failure, plus the common
// frame, hand, choice, dialogue and player filters.
#define SF_SLOTS      (8 * (2 * (sfTileLimit + 1) + 5))
#define SF_SLOT_BYTES (512 * 1024)

// A fixed ring, never an ever-growing heap: the pass may be recorded into RDG and read
// back later in the frame, so the newest records must stay untouched, but old slots are
// recycled instead of leaked. Keep at least eight complete match frames.
static unsigned char* g_sfArena = NULL;
static volatile LONG  g_sfSlot  = 0;
static volatile LONG  g_sfFallbacks = 0;

static unsigned char* sf_slot_begin(void)
{
    if (!g_sfArena)
    {
        void* p = VirtualAlloc(NULL, (size_t)SF_SLOTS * SF_SLOT_BYTES,
                               MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!p) return NULL;
        InterlockedCompareExchangePointer((PVOID volatile*)&g_sfArena, p, NULL);
    }
    if (!g_sfArena) return NULL;
    const LONG n = InterlockedIncrement(&g_sfSlot);
    return g_sfArena + (size_t)((n - 1) % SF_SLOTS) * (size_t)SF_SLOT_BYTES;
}

static void* sf_take(unsigned char** p, unsigned char* end, size_t n)
{
    const size_t a = (n + 15) & ~(size_t)15;
    if ((size_t)(end - *p) < a) return NULL;
    void* r = *p;
    *p += a;
    return r;
}

static_assert(offsetof(SF_Batch,resource)==64,"Slate shader resource offset");
// In Shipping, FSlateBaseUTextureResource::TextureObject follows the
// FSlateShaderResource vptr. No texture or widget is modified.
static bool sf_frame_batch(const SF_Batch& batch,uintptr_t texture){
    if(!texture || !batch.resource || batch.custom || batch.instance)return false;
    uintptr_t identity=0;
    memcpy(&identity,(const BYTE*)batch.resource+sizeof(void*),sizeof(identity));
    return identity==texture;
}

// Detach just the frame batches before choosing the native, stereo or fallback
// path. Preserve indices, layer ranges, and the lifetime of deferred RDG data.
static int sf_remove_frame(const void*& batchView,int& first,uintptr_t texture){
    if(!texture || !batchView || first<0)return 0;
    __try{
        auto src=(const SF_View*)batchView;
        if(!src->data || src->num<=0 || src->num>SF_MAX_BATCH)return 0;
        SF_View* view=nullptr;
        SF_Batch* copy=nullptr;
        int head=first,prev=-1,removed=0,visited=0;
        for(int i=first;i>=0;i=src->data[i].next){
            if(i>=src->num || ++visited>src->num)return 0;
            auto& b=src->data[i];
            if(!sf_frame_batch(b,texture)){prev=i;continue;}
            if(!copy){
                static_assert(sizeof(SF_View)+sizeof(SF_Batch)*SF_MAX_BATCH<=SF_SLOT_BYTES,"frame list");
                view=(SF_View*)sf_slot_begin();
                if(!view)return 0;
                copy=(SF_Batch*)(view+1);
                memcpy(copy,src->data,sizeof(SF_Batch)*src->num);
                *view={copy,src->num,0};
            }
            if(prev<0)head=b.next;
            else copy[prev].next=b.next;
            ++removed;
        }
        if(removed){batchView=view;first=head;}
        return removed;
    }__except(EXCEPTION_EXECUTE_HANDLER){return 0;}
}

static bool sf_text_batch(const SF_Batch& b)
{
    return b.shaderType==2 || b.shaderType==8 || b.shaderType==9;
}

#include "slate_dialogue.h"

// Layer adjacency alone does not imply the same caption. Respect a
// separate source scissor, even before either eye has been projected.
static bool sf_disjoint(const SF_Clip* a,const SF_Clip* b){
    if(!a || !b || a==b)return false;
    __try{
        if(a->scissor.set!=1 || b->scissor.set!=1)return false;
        const auto& x=a->scissor.value;const auto& y=b->scissor.value;
        if(!(x.tl.x<x.br.x && x.tl.y<x.br.y && y.tl.x<y.br.x && y.tl.y<y.br.y))return false;
        return x.br.x<=y.tl.x || y.br.x<=x.tl.x || x.br.y<=y.tl.y || y.br.y<=x.tl.y;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}

// WB_Choise paints adjacent left/right animation quads, then its two HandUI
// brushes, optional fee icon and text. Focus moves the entire layer range.
// Detach that range once for both eyes, retaining help, score and hand check.
// When a hand menu enters, its first paint can precede the next widget
// scan. Detect the actual painted hand/card resources during this gap.
static bool sf_pending_hands(const void* batchView,int first){
    if(!batchView || first<0)return false;
    AcquireSRWLockShared(&g_choiceLock);
    auto ink=g_choiceInk;
    ReleaseSRWLockShared(&g_choiceLock);
    __try{
        auto src=(const SF_View*)batchView;
        if(!src->data || src->num<=0 || src->num>SF_MAX_BATCH)return false;
        int visited=0;
        for(int i=first;i>=0;i=src->data[i].next){
            if(i>=src->num || ++visited>src->num)return false;
            auto& b=src->data[i];
            if(b.custom || b.instance || b.shaderType || !b.resource)continue;
            uintptr_t id=0;
            memcpy(&id,(const BYTE*)b.resource+sizeof(void*),sizeof(id));
            if(id && (ink.has(id) || ink.isCard(id)))return true;
        }
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    return false;
}
static bool sf_remove_choices(const void*& batchView,int& first,const ChoiceInk& ink,bool single=false){
    if(!ink.n || !batchView || first<0)return false;
    __try{
        auto src=(const SF_View*)batchView;
        if(!src->data || src->num<=0 || src->num>SF_MAX_BATCH)return false;
        int order[SF_MAX_BATCH],n=0,start=-1,end=-1,inkLayer=0;
        const SF_Clip* artClip=nullptr;
        for(int i=first;i>=0;i=src->data[i].next){
            if(i>=src->num || n==src->num)return false;
            order[n++]=i;
            auto& b=src->data[i];
            if(b.custom || b.instance)continue;
            uintptr_t id=0;
            if(!b.shaderType && b.resource)memcpy(&id,(const BYTE*)b.resource+sizeof(void*),sizeof(id));
            if(id && ink.has(id)){
                if(start<0){
                    if(n<(single?2:3))return false;
                    auto& z=src->data[order[n-2]];
                    if(z.shaderType || z.nv!=4 || b.layer-z.layer!=(single?21:11))return false;
                    start=n-2;
                    if(!single){
                        auto& a=src->data[order[n-3]];
                        if(a.shaderType || a.nv!=4 || z.layer-a.layer!=13)return false;
                        --start;
                    }
                }
                end=n-1;inkLayer=b.layer;artClip=b.clip;
            }else if(end==n-2 && start>=0 && b.layer>=inkLayer && b.layer-inkLayer<=32 &&
                     sf_text_batch(b) && !sf_disjoint(artClip,b.clip))end=n-1;
            else if(start>=0)break;
        }
        if(start<0 || end<start)return false;
        auto after=src->data[order[end]].next;
        if(!start){first=after;return true;}
        auto view=(SF_View*)sf_slot_begin();
        if(!view)return false;
        auto copy=(SF_Batch*)(view+1);
        memcpy(copy,src->data,sizeof(SF_Batch)*src->num);
        copy[order[start-1]].next=after;
        *view={copy,src->num,0};batchView=view;
        return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
// A raised card and its description paint the same source pixels. Scissoring
// alone duplicates the card behind the text. Classify the live list once,
// then select matching batches while building each eye's private links.
struct SF_PalmLayers {
    enum Group : BYTE { Hud, Info, Check, Hidden, Wallet, Challenge, Readout, Counter };
    BYTE group[SF_MAX_BATCH];
    bool info,check,isolateCoin,strict,walletOnly,discard;
    unsigned readouts;
    unsigned cardsHidden;
    bool read(const void* batchView,int first,const ChoiceInk& ink,bool cards){
        if(!batchView || first<0)return false;
        __try{
            auto v=(const SF_View*)batchView;
            if(!v->data || v->num<1 || v->num>SF_MAX_BATCH)return false;
            memset(group,0,sizeof(group));info=check=false;cardsHidden=readouts=0;
            int visited=0,infoStart=-1,checkStart=-1,moneyStart=-1;
            const SF_Clip *infoClip=nullptr,*checkClip=nullptr,*moneyClip=nullptr;
            for(int i=first;i>=0;i=v->data[i].next){
                if(i>=v->num || ++visited>v->num)return false;
                auto& b=v->data[i];
                uintptr_t id=0;
                if(!b.shaderType && b.resource && !b.custom && !b.instance)
                    memcpy(&id,(const BYTE*)b.resource+sizeof(void*),sizeof(id));
                // The currency strip animates in before WB_Coin has stable
                // bounds. Keep its brush and two value runs on the left tile
                // only, including the last frame after that tile disappears.
                if(id && id==ink.wallet){
                    checkStart=infoStart=-1;
                    moneyStart=b.layer;moneyClip=b.clip;group[i]=Wallet;continue;
                }
                if(moneyStart>=0){
                    if(b.layer>=moneyStart && b.layer-moneyStart<=12 && !sf_disjoint(moneyClip,b.clip) &&
                       (b.shaderType==2 || b.shaderType==8 || b.shaderType==9)){
                        group[i]=Wallet;continue;
                    }
                    moneyStart=-1;
                }
                if(walletOnly)continue;
                if(id && cards && ink.isCard(id)){group[i]=Hidden;++cardsHidden;continue;}
                if(id && ink.isInfo(id)){
                    info=true;infoStart=b.layer;infoClip=b.clip;checkStart=-1;
                }else if(id && id==ink.check){
                    check=true;checkStart=b.layer;checkClip=b.clip;infoStart=-1;
                }
                // StatusCheckButton paints a fill, a normal/hover border and
                // its label. The help glyph is the last description batch.
                if(checkStart>=0 && b.layer>=checkStart && b.layer-checkStart<=14 && !sf_disjoint(checkClip,b.clip))group[i]=Check;
                else if(infoStart>=0 && b.layer>=infoStart && b.layer-infoStart<=135 && !sf_disjoint(infoClip,b.clip)){
                    group[i]=Info;
                    if(id && id==ink.help)infoStart=-1;
                }else if((id && id==ink.help) || sf_text_batch(b)){
                    // Text can be submitted without its background in the
                    // same pass. Preserve the HUD copy outside the crop.
                    group[i]=Readout;++readouts;
                }
            }
            return true;
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    bool show(int i,Group surface)const{
        if(group[i]==Hidden)return false;
        if(group[i]==Wallet)return surface==Wallet;
        if(walletOnly)return true;
        if(surface==Wallet || surface==Counter){
            if(isolateCoin)return group[i]==Readout;
            surface=Hud;
        }
        if(surface==Challenge)surface=Info;
        if(isolateCoin)return (surface==Info || surface==Check) && group[i]==surface;
        if(surface==Info && !info){
            // Only glyph runs and the original help icon can cross into a
            // missing panel. Never replay a leftover card, fee or coin quad.
            return !discard && (strict ? group[i]==Readout : group[i]!=Check);
        }
        if(surface==Check && !check)
            return strict ? group[i]==Readout : group[i]!=Info;
        if(surface==Hud && group[i]==Readout)return true;
        return group[i]==surface;
    }
};

static bool sf_use_hands()
{
    static const bool on =
        GetPrivateProfileIntW(L"table",L"Enabled",1,pvr_path_w(L"frame.ini"))!=0;
    return on;
}

static bool sf_deck_discard(const UiLayout& ui,SpatialControl* room,ULONGLONG now)
{
    if(!room || !ui.cardPage)return false;
    auto skills=deckSkills(room);
    for(unsigned i=0;i<ui.count;++i)
        if(ui.card[i] && (skills->get(ui.buttons[i].id,now)&32u))return true;
    return false;
}

static bool sf_ui_discard(const UiLayout& ui,SpatialControl* room,ULONGLONG now)
{
    return ui.handInfo().discard || sf_deck_discard(ui,room,now);
}

static uintptr_t sf_batch_identity(const SF_Batch& b)
{
    if(b.shaderType || !b.resource || b.custom || b.instance)return 0;
    uintptr_t id=0;
    memcpy(&id,(const BYTE*)b.resource+sizeof(void*),sizeof(id));
    return id;
}

static slate_mask::Role sf_batch_role(const SF_Batch& b,const ChoiceInk& ink)
{
    const uintptr_t id=sf_batch_identity(b);
    if(!id)return slate_mask::Other;
    if(ink.isCard(id))return slate_mask::Card;
    if(id==ink.fee)return slate_mask::Fee;
    if(ink.has(id))return slate_mask::HandArt;
    for(unsigned i=0;i<ink.playerCount;++i)
        if(ink.player[i]==id)return slate_mask::Player;
    if(id==ink.check)return slate_mask::Check;
    if(ink.isInfo(id))return slate_mask::Info;
    if(id==ink.help)return slate_mask::Help;
    if(id==ink.wallet)return slate_mask::Wallet;
    return ink.extraRole(id);
}

struct SF_RoleList {
    int order[SF_MAX_BATCH];
    BYTE role[SF_MAX_BATCH];
    int n;
};

static bool sf_collect_roles(const void* batchView,int first,const ChoiceInk& ink,
                             SF_RoleList& out)
{
    out.n=0;
    if(!batchView || first<0)return false;
    __try
    {
        auto src=(const SF_View*)batchView;
        if(!src->data || src->num<=0 || src->num>SF_MAX_BATCH)return false;
        int i=first,visited=0;
        while(i>=0)
        {
            if(i>=src->num || ++visited>src->num)return false;
            out.order[out.n]=i;
            out.role[out.n]=BYTE(sf_batch_role(src->data[i],ink));
            ++out.n;
            i=src->data[i].next;
        }
        return true;
    }
    __except(EXCEPTION_EXECUTE_HANDLER) { out.n=0; return false; }
}

static int sf_filter_masked_batches(const void*& batchView,int& firstBatch,
                                    const ChoiceInk& ink,
                                    const slate_mask::Plan& plan,bool discard)
{
    if(!plan.active || firstBatch<0)return 0;
    SF_RoleList list{};
    if(!sf_collect_roles(batchView,firstBatch,ink,list) || !list.n)return 0;
    const auto src=(const SF_View*)batchView;
    bool drop[SF_MAX_BATCH]={};
    bool infoSeen=false;
    int infoStart=-1,checkStart=-1;
    bool artOpen=false,discardOpen=false;
    const SF_Clip *artClip=nullptr,*discardClip=nullptr,*checkClip=nullptr;
    int artLast=-1,artFrom=-1;
    int discardFrom=0,discardLast=0;
    for(int k=0;k<list.n;++k)
    {
        const int index=list.order[k];
        const SF_Batch& b=src->data[index];
        const slate_mask::Role role=slate_mask::Role(list.role[k]);
        const bool previewInfo=role==slate_mask::Info && !infoSeen;
        if(role==slate_mask::Wallet)infoStart=checkStart=-1;
        if(role==slate_mask::Info && !infoSeen)
        {
            infoSeen=true;
            infoStart=b.layer;
            checkStart=-1;
        }
        else if(role==slate_mask::Check)
        {
            checkStart=b.layer;checkClip=b.clip;
            infoStart=-1;
        }
        BYTE group=0;
        if(checkStart>=0 && b.layer>=checkStart && b.layer-checkStart<=14 && !sf_disjoint(checkClip,b.clip))group=2;
        else if(infoStart>=0 && b.layer-infoStart<=135)
        {
            group=1;
            if(role==slate_mask::Help)infoStart=-1;
        }
        bool hide=false;
        if(role==slate_mask::Card && plan.stripCards)hide=true;
        if(role==slate_mask::Player && (plan.stripHandArt || plan.stripCoin))hide=true;
        if(role==slate_mask::Backdrop && plan.stripBackdrop)hide=true;
        if(role==slate_mask::DiscardCheck && plan.stripDiscardCheck)hide=true;
        if(role==slate_mask::Coin && plan.stripCoin)hide=true;
        if(group==2 && plan.stripHandCheck)hide=true;
        const bool handBrush=role==slate_mask::HandArt || (role==slate_mask::Fee && group!=1);
        if(handBrush && plan.stripHandArt)
        {
            hide=true;
            if(!artOpen)artFrom=b.layer;
            artOpen=true;artClip=b.clip;
            artLast=b.layer;
        }
        if(plan.stripHandArt && artOpen && !handBrush)
        {
            const bool barrier=role==slate_mask::Fee || role==slate_mask::Wallet ||
                role==slate_mask::Info || role==slate_mask::Help ||
                role==slate_mask::Check || role==slate_mask::Backdrop ||
                role==slate_mask::Card || role==slate_mask::DiscardCheck ||
                role==slate_mask::Coin;
            if(barrier || b.layer-artLast>32 || b.layer-artFrom>96)artOpen=false;
            else if(sf_text_batch(b) && b.layer>=artLast && !sf_disjoint(artClip,b.clip))
            {
                hide=true;
                artLast=b.layer;
            }
        }
        if(plan.stripDiscardInfo && discard)
        {
            const bool barrier=role==slate_mask::Check || role==slate_mask::Help ||
                role==slate_mask::Backdrop || role==slate_mask::Card ||
                role==slate_mask::Wallet || role==slate_mask::DiscardCheck || role==slate_mask::Coin;
            if(discardOpen && (barrier || b.layer-discardLast>32 ||
                               b.layer-discardFrom>64))discardOpen=false;
            if(role==slate_mask::Info && !previewInfo)
            {
                hide=true;
                discardOpen=true;discardClip=b.clip;
                discardFrom=b.layer;
                discardLast=b.layer;
            }
            else if(discardOpen && sf_text_batch(b) && b.layer>=discardLast && !sf_disjoint(discardClip,b.clip))
            {
                hide=true;
                discardLast=b.layer;
            }
        }
        if(hide){drop[k]=true;}
    }
    int removed=0;
    for(int k=0;k<list.n;++k)if(drop[k])++removed;
    if(!removed)return 0;
    auto view=(SF_View*)sf_slot_begin();
    if(!view)return 0;
    auto copy=(SF_Batch*)(view+1);
    memcpy(copy,src->data,sizeof(SF_Batch)*src->num);
    int previous=-1,head=-1;
    for(int k=0;k<list.n;++k)
    {
        if(drop[k])continue;
        const int index=list.order[k];
        if(previous<0)head=index;
        else copy[previous].next=index;
        previous=index;
    }
    if(previous>=0)copy[previous].next=-1;
    *view={copy,src->num,0};
    batchView=view;
    firstBatch=head;
    return removed;
}

static bool sf_prepare_hand_mask(const void*& batchView,int& firstBatch,ULONGLONG now,
                                 bool& choiceHandled,bool& choiceDetached,
                                 slate_mask::Plan& plan)
{
    choiceHandled=false;
    choiceDetached=false;
    if(!sf_use_hands() || !g_stereoOn)return false;
    auto room=active_room();
    if(!room || firstBatch<0)return false;
    AcquireSRWLockShared(&g_choiceLock);
    const auto ink=g_choiceInk;
    ReleaseSRWLockShared(&g_choiceLock);
    UiLayout ui{};
    ULONGLONG stamp=0;
    const bool uiReady=gameUI(room)->get(ui,now,&stamp);
    const bool excluded=uiReady &&
        (ui.skill || ui.itemPage || ui.checkPage || ui.story || ui.exploring);
    SF_RoleList listed{};
    if(!sf_collect_roles(batchView,firstBatch,ink,listed))return false;
    bool hasArt=false,hasCard=false,hasBackdrop=false,hasDiscardCheck=false,hasCoin=false;
    for(int i=0;i<listed.n;++i)
    {
        switch(slate_mask::Role(listed.role[i]))
        {
        case slate_mask::Card:hasCard=true;break;
        case slate_mask::Fee:
        case slate_mask::HandArt:hasArt=true;break;
        case slate_mask::Backdrop:hasBackdrop=true;break;
        case slate_mask::DiscardCheck:hasDiscardCheck=true;break;
        case slate_mask::Coin:hasCoin=true;break;
        default:break;
        }
    }
    const bool evidence=hasArt || hasCard || hasBackdrop || hasDiscardCheck;
    const bool hand=!excluded && (evidence ||
        (uiReady && (ui.cardPage || ui.palmOnly || ui.palmDuel || ui.coveredChoice)));
    // WB_Choise owns HandCheck, while BeforeStart owns StatusCheck and both
    // use T_StatusCheckButton_Fill. If the scan has not published the button
    // id yet, the first painted hand art still identifies the choice page.
    const bool choiceEvidence=hasArt && !hasCard && !hasBackdrop && !hasDiscardCheck;
    bool discard=false;
    if(uiReady && !excluded)discard=sf_ui_discard(ui,room,now);
    discard=discard || hasDiscardCheck;
    bool coinSignal=false,trackedFlip=false;
    if(auto box=coinBus(room))
    {
        const ULONGLONG widget=box->widget;
        const bool phase=CoinBus::phase(widget)!=0 && CoinBus::fresh(widget,now);
        const bool pending=box->pendingCard &&
            DWORD(now-(ULONGLONG)(DWORD)box->pendingCard)<180;
        coinSignal=phase || pending;
        trackedFlip=phase && pending;
    }
    static ULONGLONG lastCoin=0;
    if(coinSignal)lastCoin=now;
    const bool coin=coinSignal ||
        (hasCoin && lastCoin && now>=lastCoin && now-lastCoin<750);
    slate_mask::Input input{};
    input.gesture=true;
    input.hand=hand;
    input.discard=discard;
    input.handCheck=(uiReady && ui.handButton!=0) || choiceEvidence ||
        (uiReady && ui.palmOnly && !ui.cardPage && !ui.statusButton);
    input.status=uiReady && ui.statusButton!=0;
    // During a tracked flip, secondary passes can contain the native
    // result or a backdrop without the coin brush. Isolate those too.
    input.coin=trackedFlip || (coin && hasCoin);
    plan=slate_mask::makePlan(input);
    static LONG lastMaskState=-1;
    const LONG maskState=LONG(plan.active) | (LONG(plan.stripCards)<<1) |
        (LONG(plan.stripHandArt)<<2) | (LONG(plan.stripBackdrop)<<3) |
        (LONG(plan.stripHandCheck)<<4) | (LONG(plan.stripDiscardInfo)<<5) |
        (LONG(plan.stripCoin)<<6);
    if(InterlockedExchange(&lastMaskState,maskState)!=maskState)
        logf("[mask] active=%d hand=%d discard=%d handCheck=%d status=%d coin=%d",
             int(plan.active),int(hand),int(discard),int(input.handCheck),
             int(input.status),int(input.coin));
    if(!plan.active)return false;
    if(hand && uiReady && (ui.palmOnly || ui.palmDuel || ui.coveredChoice))
    {
        choiceHandled=true;
        choiceDetached=sf_remove_choices(batchView,firstBatch,ink,ui.palmDuel);
        if(firstBatch<0)return true;
    }
    sf_filter_masked_batches(batchView,firstBatch,ink,plan,discard);
    return true;
}
static void sf_zone_affine(SF_Zone* z, float sx, float sy, float dx, float dy)
{
    SF_V2* v[4] = { &z->tl, &z->tr, &z->bl, &z->br };
    for (int i = 0; i < 4; ++i)
    {
        v[i]->x = sx * v[i]->x + dx;
        v[i]->y = sy * v[i]->y + dy;
    }
}

static void board_clip(SF_Zone& z, const BoardEye& eye,int w,int h,int side,bool rect)
{
    float left=side*w*.5f,right=left+w*.5f;
    float x0=right,x1=left,y0=(float)h,y1=0;
    SF_V2* verts[]={&z.tl,&z.tr,&z.br,&z.bl};
    RoomPoint corners[4];
    for(int i=0;i<4;i++){
        auto v=verts[i];
        corners[i]=eye.a*(2*v->x/w-1)+eye.b*(1-2*v->y/h)+eye.t;
    }
    auto include=[&](RoomPoint r){
        float x=fmaxf(left,fminf(right,(1+r.x/r.z)*w*.5f));
        float y=fmaxf(0,fminf((float)h,(1-r.y/r.z)*h*.5f));
        x0=fminf(x0,x);x1=fmaxf(x1,x);y0=fminf(y0,y);y1=fmaxf(y1,y);
        return SF_V2{x,y};
    };
    // Clip the perimeter at the near plane. A hidden corner cannot promote
    // an empty or partially visible region to a full-eye scissor.
    constexpr float nearZ=.001f;
    for(int i=0;i<4;i++){
        auto a=corners[i],b=corners[(i+1)%4];
        if(a.z>=nearZ)*verts[i]=include(a);
        else rect=true;
        if((a.z>=nearZ)!=(b.z>=nearZ)){
            float k=(nearZ-a.z)/(b.z-a.z);
            include({a.x+(b.x-a.x)*k,a.y+(b.y-a.y)*k,nearZ});
        }
    }
    if(rect) {
        if(!(x0<x1 && y0<y1)){z={{left,0},{left,0},{left,0},{left,0},1};return;}
        x0=floorf(x0);x1=ceilf(x1);y0=floorf(y0);y1=ceilf(y1);
        z.tl={x0,y0}; z.tr={x1,y0}; z.bl={x0,y1}; z.br={x1,y1};
    }
}

// Splits require one owner per source batch, including the dialogue strip.
// A shared or missing scissor may contain a frame, currency or a full dimmer.
static bool independent_panels(const SF_View* view,int first,const UiLayout& ui,int w,int h)
{
    if(!view || !view->data || view->num<1 || view->num>SF_MAX_BATCH)return false;
    int visited=0;
    for(int i=first;i>=0;i=view->data[i].next){
        if(i>=view->num || ++visited>view->num)return false;
        auto clip=view->data[i].clip;
        if(!clip || clip->scissor.set!=1 || clip->stencil.num)return false;
        auto& z=clip->scissor.value;
        if(!(z.tl.x<z.br.x && z.tl.y<z.br.y && z.tl.x==z.bl.x && z.tr.x==z.br.x &&
            z.tl.y==z.tr.y && z.bl.y==z.br.y))return false;
        int owners=0;
        for(auto& tile:ui.panels)
            if(tile.active() && z.tl.x>=tile.l*w && z.tl.y>=tile.t*h && z.br.x<=tile.r*w && z.br.y<=tile.b*h)
                ++owners;
        if(owners!=1)return false;
    }
    return visited>0;
}

static void fit_panels(UiLayout& ui,const SF_View* view,int first,int w,int h)
{
    if(ui.skill || ui.activeCount()<=1)return;
    if(!ui.grouped){
        if(independent_panels(view,first,ui,w,h))return;
        ui.groupBody();
    }
    // Recheck even when the game already requested two panels. Decide from
    // this frame's draw list so opening a popup between UI scans is safe.
    if(ui.activeCount()>1 && !independent_panels(view,first,ui,w,h)){
        ui.fullPage=true;
        ui.groupBody();
    }
}

// in        : the per-eye FSlateDrawElementsPassInputs copy (matrix already scaled)
// sx/sy/tx/ty: the same NDC affine the matrix got, used to move the clip zones
static int sf_build_eye(const void* in, const void* viewPtr, int firstBatch,
                        float sx, float sy, float tx, float ty,
                        int w, int h, int secondEye, void** outIn, void** outView,const BoardEye* board,const Tile* tile=nullptr,int* start=nullptr,bool keyOnly=false,
                        const SF_PalmLayers* layers=nullptr,SF_PalmLayers::Group surface=SF_PalmLayers::Hud,
                        const sf_dialogue::Plan* speech=nullptr,bool speechOnly=false)
{
    if (!in || !viewPtr || !outIn || !outView || (keyOnly && (!tile || !board || !start))) return 0;
    SF_View view;
    memcpy(&view, viewPtr, sizeof(view));
    if (!view.data || view.num < 1 || view.num > SF_MAX_BATCH) return 0;
    if (firstBatch < 0 || firstBatch >= view.num) return 0;

    const float dx = (1.0f - sx + tx) * (float)w * 0.5f;
    const float dy = (1.0f - sy - ty) * (float)h * 0.5f;

    unsigned char* slot = sf_slot_begin();
    if (!slot) return 0;
    unsigned char* p = slot;
    unsigned char* end = slot + SF_SLOT_BYTES;

    SF_Batch* batches = (SF_Batch*)sf_take(&p, end, (size_t)view.num * sizeof(SF_Batch));
    if (!batches) return 0;
    memcpy(batches, view.data, (size_t)view.num * sizeof(SF_Batch));

    const SF_Clip* oldClip[SF_MAX_CLIPS];
    SF_Clip* newClip[SF_MAX_CLIPS];
    int nClip = 0;
    unsigned char seen[SF_MAX_BATCH];
    memset(seen, 0, sizeof(seen));

    SF_Clip* boundary=nullptr;
    if(board) {
        boundary=(SF_Clip*)sf_take(&p,end,sizeof(SF_Clip));
        if(!boundary) return 0;
        memset(boundary,0,sizeof(*boundary));
        boundary->scissor.set=1;
        float l=secondEye*w*.5f,r=l+w*.5f;
        boundary->scissor.value={{l,0},{r,0},{l,(float)h},{r,(float)h},1};
    }
    if(tile && board){
        float l=tile->l*w,r=tile->r*w,t=tile->t*h,b=tile->b*h;
        auto& z=boundary->scissor.value;
        z={{l,t},{r,t},{l,b},{r,b},1};
        board_clip(z,*board,w,h,secondEye,true);
    }
    int count = 0;
    int previous=-1;
    if(start)*start=-1;
    for (int i = firstBatch; i >= 0;)
    {
        if (i >= view.num || seen[i]) return 0;
        seen[i] = 1;
        SF_Batch& b = batches[i];
        if(speech && bool(speech->upper[i])!=speechOnly){i=b.next;continue;}
        if(!speechOnly && layers && !layers->show(i,surface)){i=b.next;continue;}
        // A blur is a post-process, not an ordinary quad constrained by our
        // scissor. Neither native key uses a custom drawer or stencil mask.
        if(keyOnly && (b.custom || b.instance || b.shaderType==5 || b.shaderType==6 ||
                       b.shaderType>10 || (b.clip && b.clip->stencil.num))){i=b.next;continue;}
        if (b.nv < 0 || b.ni < 0 || b.nv > 1000000 || b.ni > 1000000) return 0;
        if (b.custom || b.instance || b.shaderType > 10)
        {
            InterlockedIncrement(&g_sfFallbacks);
            return 0;
        }

        if (b.clip)
        {
            int k = 0;
            for (; k < nClip; ++k) if (oldClip[k] == b.clip) break;
            if (k == nClip)
            {
                if (nClip >= SF_MAX_CLIPS) return 0;
                SF_Clip* c = (SF_Clip*)sf_take(&p, end, sizeof(SF_Clip));
                if (!c) return 0;
                memcpy(c, b.clip, sizeof(SF_Clip));
                if (c->scissor.set > 1 || c->flags > 1) return 0;
                if (c->stencil.num < 0 || c->stencil.num > SF_MAX_ZONES) return 0;
                if (c->stencil.num > 0)
                {
                    // Slate uses either scissor or stencil. Setting scissor on
                    // a masked batch would turn off its original stencil.
                    // Intersect the private stencil stack with the source tile
                    // before projecting every quad into this eye.
                    const int n=c->stencil.num;
                    if(!c->stencil.data || c->stencil.max<n)return 0;
                    const bool partial=board && tile && !c->scissor.set &&
                        (tile->l>0 || tile->t>0 || tile->r<1 || tile->b<1);
                    const int total=n+int(partial);
                    if(total>SF_MAX_ZONES)return 0;
                    auto z=(SF_Zone*)sf_take(&p,end,size_t(total)*sizeof(SF_Zone));
                    if(!z)return 0;
                    memcpy(z,c->stencil.data,size_t(n)*sizeof(SF_Zone));
                    if(partial){
                        float x=tile->l*w,y=tile->t*h,r=tile->r*w,d=tile->b*h;
                        z[n]={{x,y},{r,y},{x,d},{r,d},2};
                    }
                    c->stencil={z,total,total};
                }
                if(board) {
                    if(c->scissor.set){
                        auto& z=c->scissor.value;
                        if(tile){
                            float x=fmaxf(z.tl.x,tile->l*w),y=fmaxf(z.tl.y,tile->t*h);
                            float r=fminf(z.br.x,tile->r*w),b=fminf(z.br.y,tile->b*h);
                            if(x>=r || y>=b) z={{0,0},{0,0},{0,0},{0,0},1};
                            else z={{x,y},{r,y},{x,b},{r,b},1};
                        }
                        board_clip(z,*board,w,h,secondEye,true);
                    }
                    else if(!c->stencil.num) c->scissor=boundary->scissor;
                    for(int j=0;j<c->stencil.num;++j)
                        board_clip(c->stencil.data[j],*board,w,h,secondEye,false);
                } else {
                if (c->scissor.set) sf_zone_affine(&c->scissor.value, sx, sy, dx, dy);
                for (int j = 0; j < c->stencil.num; ++j)
                    sf_zone_affine(&c->stencil.data[j], sx, sy, dx, dy);
                }
                oldClip[k] = b.clip;
                newClip[k] = c;
                ++nClip;
            }
            b.clip = newClip[k];
        } else if(board) b.clip=boundary;
        if(start && b.clip && b.clip->scissor.set){
            auto& z=b.clip->scissor.value;
            if(!(z.tl.x<z.br.x && z.tl.y<z.br.y)){i=b.next;continue;}
        }
        if(start){
            if(previous<0)*start=i;
            else batches[previous].next=i;
            previous=i;
        }
        ++count;
        i = b.next;
    }
    if (count == 0) return start!=nullptr;
    if(previous>=0)batches[previous].next=-1;

    BYTE* sfIn = (BYTE*)sf_take(&p, end, SPI_SIZE);
    SF_View* sfView = (SF_View*)sf_take(&p, end, sizeof(SF_View));
    if (!sfIn || !sfView) return 0;
    memcpy(sfIn, in, SPI_SIZE);
    // The two eyes share one render target: the second draw must LOAD, never clear.
    if (secondEye) sfIn[SPI_LOADACTION] = 1;      // ERenderTargetLoadAction::ELoad
    sfView->data = batches;
    sfView->num = view.num;
    sfView->pad = 0;

    *outIn = sfIn;
    *outView = sfView;
    return 1;
}

// The HUD stays on the original sheet, with two edge notches. Change the
// sub-rect's pivot and width together so glyphs never reflow or change size.
struct SlateTiles {
    static constexpr int capacity=sfTileLimit;
    Tile part[capacity]={};
    int count=0;
    void make(const UiLayout& ui,float aspect,bool detached=false){
        count=0;
        bool crop=ui.palmOnly && !detached;
        // The split assumes panel 3 is the upright page. An already flat
        // layout is complete and must not be expanded a second time.
        if(ui.skill || ui.panels[3].flat() || (!crop && !ui.panels[0].flat() && !ui.panels[1].flat() && !ui.panels[2].flat() && !ui.panels[4].flat())){
            for(auto s:ui.panels)if(s.active())part[count++]=s;
            return;
        }
        auto main=ui.panels[3];
        auto emit=[&](float l,float t,float r,float b){
            if(t>=b || l>=r)return;
            part[count++]={l,t,r,b,main.x+(l+r-1)*main.width*.5f,
                main.y+(1-t-b)*main.width*.5f/aspect,main.z,main.width*(r-l),0};
        };
        auto strip=[&](float l,float t,float r,float b){
            const auto& key=ui.panels[0];
            if(!key.flat() || r<=key.l || t>=key.b || b<=key.t){emit(l,t,r,b);return;}
            emit(l,t,r,fminf(b,key.t));
            emit(l,fmaxf(t,key.t),key.l,fminf(b,key.b));
            emit(l,fmaxf(t,key.b),r,b);
        };
        float next=0;
        for(int i:{2,1}){
            auto s=ui.panels[i];
            if(!s.flat())continue;
            strip(0,next,1,s.t);
            strip(i==1?s.r:0,s.t,i==1?1:s.l,s.b);
            next=s.b;
        }
        if(ui.panels[4].flat() && ui.standaloneBack && !ui.palmOnly && !ui.palmDuel){
            // Back sits below the two readouts. Cut only its own source
            // rectangle, leaving the other rows of the HUD intact.
            auto& back=ui.panels[4];
            strip(0,next,1,back.t);
            strip(0,back.t,back.l,back.b);
            strip(0,back.b,1,1);
        }else if(ui.panels[4].flat()){
            strip(0,next,1,.526f);
        }else if(crop){
            // Retain the hand-check button (bottom .5241), the bonus and
            // its help icon. The native nav widgets still service grip taps.
            float cut=fmaxf(next,.526f);
            strip(0,next,1,cut);
            strip(.275f,cut,.688f,1);
        }else strip(0,next,1,1);
        for(auto s:ui.panels)if(s.flat())part[count++]=s;
    }
};

static void detour_SlatePass(void* gb, const void* policy, const void* inputs,
                             const void* batchView, int firstBatch, TIntervalI32 layerRange)
{
    if (!g_origSlatePass)
        return;

    const SF_View* nativeView=(const SF_View*)batchView;
    long n = InterlockedIncrement(&g_slateCalls);
    const BYTE* in = (const BYTE*)inputs;

    if (n <= 6 && in)
    {
        const float* m = (const float*)(in + SPI_MATRIX);
        logf("[slate] #%ld gb=%p in=%p stencil=%p elem=%p scene=%p load=%d rect=%d,%d,%d,%d scale=%.3f off=%.1f,%.1f batch=%d",
             n, gb, in, *(void**)(in + SPI_STENCIL), *(void**)(in + SPI_ELEMENTS),
             *(void**)(in + SPI_SCENE), (int)*(BYTE*)(in + SPI_LOADACTION),
             *(const int*)(in + SPI_SCENEVIEWRECT + 0), *(const int*)(in + SPI_SCENEVIEWRECT + 4),
             *(const int*)(in + SPI_SCENEVIEWRECT + 8), *(const int*)(in + SPI_SCENEVIEWRECT + 12),
             *(const float*)(in + SPI_SCALEUI),
             *(const float*)(in + SPI_OFFSET), *(const float*)(in + SPI_OFFSET + 4), firstBatch);
        logf("[slate]   M0=%.3f %.3f %.3f %.3f  M3=%.3f %.3f %.3f %.3f",
             m[0], m[1], m[2], m[3], m[12], m[13], m[14], m[15]);
    }

    if (g_headView)
    {
        uint32_t gm = 0;
        if (pvr_mode_read(g_headView, &gm) && gm != 0)
            g_hudDup = 1;
    }

    read_dup_experiments();

    auto room=active_room();
    if(in && room && g_stereoOn && !storyScreen((ScreenKind)room->screen)){
        if((room->screen==Match || room->screen==PlayerAnimation) && GetTickCount64()<g_drinkUntil.load()){
            AcquireSRWLockShared(&g_choiceLock);
            const auto ink=g_choiceInk;
            ReleaseSRWLockShared(&g_choiceLock);
            int filtered=0;
            for(unsigned j=0;j<ink.playerCount && firstBatch>=0;++j)
                filtered+=sf_remove_frame(batchView,firstBatch,ink.player[j]);
            if(filtered){
                static ULONGLONG previous=0;
                if(GetTickCount64()-previous>450){
                    previous=GetTickCount64();logf("[drink] removed %d native player batches",filtered);
                }
                if(firstBatch<0)return;
            }
        }
        int removed=sf_remove_frame(batchView,firstBatch,g_frameTexture.load());
        if(removed){
            static LONG previous=-1;
            const LONG screen=room->screen;
            if(InterlockedExchange(&previous,screen)!=screen)
                logf("[frame] suppressed=%d screen=%ld skill=%ld",removed,screen,g_skill);
            if(firstBatch<0)return;
        }
    }

    bool maskChoiceHandled=false,maskChoiceDetached=false;
    slate_mask::Plan maskPlan{};
    if(in && room && g_stereoOn && (room->screen==Normal || room->screen==Match || room->screen==PlayerAnimation)){
        if(sf_prepare_hand_mask(batchView,firstBatch,GetTickCount64(),
                               maskChoiceHandled,maskChoiceDetached,maskPlan) &&
           firstBatch<0)return;
    }

    if (g_dupOnce)                    // experiment: no duplication at all
    {
        g_origSlatePass(gb, policy, inputs, batchView, firstBatch, layerRange);
        return;
    }

    if (!g_stereoOn || !g_hudDup || !in)
    {
        g_origSlatePass(gb, policy, inputs, batchView, firstBatch, layerRange);
        return;
    }

    // A world widget is already seen through both scene cameras. Splitting its
    // texture here would bake two miniature copies onto the same physical board.
    const int* rect = (const int*)(in + SPI_SCENEVIEWRECT);
    const void* elements = *(const void* const*)(in + SPI_ELEMENTS);
    const void* scene = *(const void* const*)(in + SPI_SCENE);
    const LONG viewportW = g_fullW, viewportH = g_fullH;
    const bool viewportHud = scene && scene == elements && in[SPI_LOADACTION] == 1 &&
        rect[0] == 0 && rect[1] == 0 && rect[2] == viewportW && rect[3] == viewportH;
    if (!viewportHud)
    {
        static volatile LONG nativePasses = 0;
        const LONG count = InterlockedIncrement(&nativePasses);
        if (count <= 8 || count % 3600 == 0)
            logf("[slate] native single #%ld rect=%d,%d,%d,%d viewport=%ldx%ld same=%d load=%d",
                 count, rect[0], rect[1], rect[2], rect[3], viewportW, viewportH,
                 elements == scene, (int)in[SPI_LOADACTION]);
        g_origSlatePass(gb, policy, inputs, batchView, firstBatch, layerRange);
        return;
    }

    // Split: two draws, one per eye half of the SBS frame, projected onto a virtual
    // 16:9 plane at g_hudDepthM straight ahead in the headset's *actual* asymmetric
    // frustum (M00, M11, M20, M21).  Using a symmetric centre (M20=0, M21=0) left the
    // two eyes ~22 deg apart when asymmetric OpenXR frustums were active, causing severe
    // double vision and blur.  Sizing to tanHalfW=0.80 (~77 deg horizontal) keeps the
    // HUD readable without plastering corners across the peripheral edges.
    BYTE bvBefore[sizeof(SF_View)];
    const bool probeBatch = (batchView != NULL) && (InterlockedCompareExchange(&g_slateProbe, 1, 0) == 0);
    if (probeBatch) memcpy(bvBefore, batchView, sizeof(bvBefore));

    BYTE copy[SPI_SIZE];
    memcpy(copy, in, SPI_SIZE);
    float* m = (float*)(copy + SPI_MATRIX);
    const float orig_m00 = m[0], orig_m01 = m[1];
    const float orig_m10 = m[4], orig_m11 = m[5];
    const float orig_m30 = m[12], orig_m31 = m[13];

    double fullW = (double)viewportW, fullH = (double)viewportH;
    if (fullW < 2.0 || fullH < 2.0) { fullW = 3840.0; fullH = 2160.0; }
    const double aspect = fullW / fullH;
    const float tanHalfW = 0.80f;
    const float tanHalfH = (float)(tanHalfW / aspect);

    static RoomBoard panel,home;
    static RoomPoint shift={};
    static BoardAngles angles={};
    static LONG lastCenter=-1;
    PvrAppliedPose pose={};
    bool film=g_film!=0;
    LONG serial=room?room->center:0;
    if(film || serial!=lastCenter) {panel.valid=false;lastCenter=serial;}
    bool spatial=!film && g_hudDepthM>.05 && g_ap && pvr_ap_read(g_ap,&pose) &&
        pvr_ap_ok(&pose) && GetTickCount64()-pose.t_ms<400;
    if(!spatial && room){
        auto bus=touchBus(room);
        if(bus->layoutTime){
            InterlockedIncrement(&bus->layoutSeq);
            bus->layoutTime=0;
            InterlockedIncrement(&bus->layoutSeq);
        }
    }
    if(spatial && !panel.valid) {
        panel.place(pose.q,pose.p,(float)g_hudDepthM,(float)aspect);
        home=panel;home.center={pose.p[0],pose.p[1],pose.p[2]};shift={};angles={};
        logf("[board] placed at %.2f %.2f %.2f",panel.center.x,panel.center.y,panel.center.z);
    }
    UiLayout ui={};
    // A concurrent scan can leave the mailbox briefly odd. Keep the last
    // geometry on screen without extending the lifetime of its input targets.
    static UiLayout previousUI={};
    static PanelHold hold;
    static ULONGLONG previousTick=0;
    static LONG previousCenter=-1;
    const ULONGLONG uiNow=GetTickCount64();
    const bool playingUI=spatial && room && room->screen==Match;
    RoomBoard anchor=home;
    if(!playingUI || previousCenter!=serial){previousTick=0;hold={};}
    const bool fresh=playingUI && gameUI(room)->get(ui,uiNow,&previousTick);
    if(fresh){previousUI=ui;previousCenter=serial;}
    else if(previousTick && uiNow>=previousTick && uiNow-previousTick<250)ui=previousUI;
    else previousTick=0;
    const bool matchFrame=previousTick!=0;
    sf_dialogue::Plan speech;
    // WB_Choise can keep painting the large hands and bonus after Slate has
    // already removed the buttons. Keep the last genuine pair through exit.
    static ULONGLONG lastChoice=0,withdraw=0;
    static DWORD choiceIds[2]={};
    static LONG choiceCenter=-1;
    if(!playingUI || choiceCenter!=serial || film || (matchFrame &&
       (ui.checkPage || ui.story || ui.itemPage || ui.coveredChoice || ui.exploring ||
        ui.palmDuel || ui.cardPage || ui.skill))){
        lastChoice=withdraw=0;choiceCenter=serial;
    }else{
        if(matchFrame && ui.palmOnly && ui.choice[0] && ui.choice[1]){
            choiceIds[0]=ui.choice[0];choiceIds[1]=ui.choice[1];lastChoice=uiNow;
        }
        auto bus=touchBus(room);
        DWORD tap=bus->tapId & 0xffffff;
        auto when=bus->tapTime;
        if(lastChoice && uiNow-lastChoice<1450 && uiNow-when<1450 &&
           tap && (tap==choiceIds[0] || tap==choiceIds[1]))withdraw=when;
        bool closing=lastChoice && uiNow-lastChoice<740 && (!matchFrame ||
            (!ui.palmOnly && !ui.choice[0] && !ui.choice[1] && (ui.count<=1 || (withdraw && uiNow-withdraw<2100))));
        if(closing){
            if(bus->layoutTime){
                InterlockedIncrement(&bus->layoutSeq);
                bus->layoutTime=0;
                InterlockedIncrement(&bus->layoutSeq);
            }
            return;
        }
    }
    const bool useHands=sf_use_hands();
    if(useHands && playingUI && !ui.palmOnly && !ui.palmDuel && !ui.coveredChoice &&
       !ui.story && !ui.exploring && !ui.itemPage && !ui.checkPage && !ui.skill &&
       !ui.choice[0] && !ui.choice[1] && ui.count<=1 &&
       sf_pending_hands(batchView,firstBatch))return;
    // No full HUD fallback during skill fades or lost tracking.
    if(!film && g_skill && (!matchFrame || !ui.skill))return;
    if(matchFrame){
        if(ui.battle){
            touchBus(room)->offset(serial,shift,&angles);
            anchor.center=home.center+shift;
            anchor.orient(atan2f(-home.right.z,home.right.x)+angles.yaw,angles.pitch);
        }
        const int menuPage=vrPageAt(room)->read(DWORD(uiNow));
        if(menuPage<2 && ui.dialogueBottom>0 && !ui.skill && !ui.itemPage && !ui.checkPage && !ui.story){
            const int removed=sf_dialogue::filter(nativeView,batchView,firstBatch,layerRange,viewportW,viewportH,speech,ui);
            // Record structural evidence only. Never log dialogue content.
            static ULONGLONG lastSpeechLog=0,lastCollapseLog=0;
            static int lastSpeechState=-1;
            int state=speech.verified?(speech.count?2:1):0;
            if((removed && uiNow-lastCollapseLog>1200) ||
               (state!=lastSpeechState && uiNow-lastSpeechLog>3000)){
                lastSpeechLog=uiNow;lastSpeechState=state;
                if(removed)lastCollapseLog=uiNow;
                logf("[dialogue] geometry=%d runs=%d collapsed=%d screen=%ld",
                    speech.verified,speech.count,removed,room->screen);
            }
        }
        if(menuPage<2)
            fit_panels(ui,(const SF_View*)batchView,firstBatch,viewportW,viewportH);
        hold.apply(ui,uiNow);
        if(ui.battle || ui.skill){
            auto seat=seatHome();
            if(seat.valid)ui.onFelt(anchor,seat);
        }
    }
    // Only the live Heaven/Hell flip is replaced by a tracked coin. Leave
    // the opening toss, world-space widgets and inactive sessions untouched.
    auto flip=room?coinBus(room):nullptr;
    auto nativeFlip=flip?flip->widget:0;
    bool palmFlip=spatial && flip && flip->pendingCard && DWORD(uiNow-flip->pendingCard)<180 &&
                  CoinBus::phase(nativeFlip) && CoinBus::fresh(nativeFlip,uiNow);
    SlateTiles surfaces;
    SF_PalmLayers palmLayers={};
    const SF_PalmLayers* isolated=nullptr;
    if(palmFlip){
        if(matchFrame)for(auto tile:ui.panels)if(tile.flat())surfaces.part[surfaces.count++]=tile;
        if(!surfaces.count){
            auto bus=touchBus(room);
            InterlockedIncrement(&bus->layoutSeq);
            bus->layoutTime=0;
            InterlockedIncrement(&bus->layoutSeq);
            return;
        }
        // The native coin flipbook/result can live in a different widget than
        // the hand art. Once the tracked coin owns play, keep only the status
        // and description groups plus the flat balance and round readouts.
        if(!isolated && maskPlan.stripCoin){
            AcquireSRWLockShared(&g_choiceLock);
            auto ink=g_choiceInk;
            ReleaseSRWLockShared(&g_choiceLock);
            if(palmLayers.read(batchView,firstBatch,ink,true)){
                palmLayers.isolateCoin=true;
                palmLayers.strict=true;
                isolated=&palmLayers;
            }
        }
    }else if(matchFrame){
        bool detached=maskChoiceHandled ? maskChoiceDetached : false;
        if(ui.palmOnly || ui.palmDuel || ui.coveredChoice){
            AcquireSRWLockShared(&g_choiceLock);
            auto ink=g_choiceInk;
            ReleaseSRWLockShared(&g_choiceLock);
            if(!maskChoiceHandled)
                detached=sf_remove_choices(batchView,firstBatch,ink,ui.palmDuel);
            if((ui.palmDuel || ui.palmOnly) && (ui.panels[4].flat() || ui.palmDuel) &&
               palmLayers.read(batchView,firstBatch,ink,ui.palmDuel)){
                palmLayers.strict=maskPlan.active;
                palmLayers.discard=maskPlan.stripDiscardInfo;
                // The seat can be unavailable for a few frames on entry.
                // Hide legacy cards immediately, keeping all other art at
                // its original location until the corresponding tile exists.
                if(!ui.panels[4].flat() || !ui.panels[0].flat())
                    for(auto& grp:palmLayers.group)
                        if((grp==SF_PalmLayers::Check && !ui.panels[0].flat()) ||
                           (grp==SF_PalmLayers::Info && !ui.panels[4].flat() && !ui.palmDuel))grp=SF_PalmLayers::Hud;
                isolated=&palmLayers;
            }
            static LONG last=-1;
            LONG state=LONG(detached) | (ui.palmDuel<<1) | (palmLayers.info<<2) |
                       (palmLayers.check<<3) | (ui.panels[4].flat()<<4) | (palmLayers.cardsHidden<<5);
            if(InterlockedExchange(&last,state)!=state)
                logf("[palms] detached=%d sources=%u cost=%d duel=%u cardsHidden=%u info=%d check=%d felt=%d backgrounds=%u readouts=%u balance=%d round=%d",
                     int(detached),ink.n,ui.palmOptions().fee[0],ui.palmDuel,palmLayers.cardsHidden,
                     int(palmLayers.info),int(palmLayers.check),int(ui.panels[4].flat()),
                     ink.infoCount,palmLayers.readouts,int(ui.panels[1].flat()),int(ui.panels[2].flat()));
            if(firstBatch<0)return;
        }
        if(ui.palmOnly && !detached && withdraw && uiNow-withdraw<1450)return;
        surfaces.make(ui,(float)aspect,detached);
    }
    if(!isolated && useHands && matchFrame && ui.battle && !ui.checkPage &&
       !ui.story && !ui.itemPage && !ui.exploring && !ui.skill){
        AcquireSRWLockShared(&g_choiceLock);
        auto ink=g_choiceInk;
        ReleaseSRWLockShared(&g_choiceLock);
        if(ink.wallet){
            palmLayers.walletOnly=true;
            if(palmLayers.read(batchView,firstBatch,ink,false))isolated=&palmLayers;
        }
    }
    // Several notched HUD pieces share the same projection. Their screen
    // scissors overlap under roll. Give verified speech a single continuous
    // surface, in the original HUD pose, rather than replaying it into every
    // rectangle and every readout. Coins and menus keep their own isolation.
    int speechTile=-1;
    if(!palmFlip && speech.count && surfaces.count>1 && surfaces.count<SlateTiles::capacity){
        const auto& main=ui.panels[3];
        if(main.active() && !main.flat() && !main.l && !main.t && main.r==1 && main.b==1){
            speechTile=surfaces.count;
            surfaces.part[surfaces.count++]=main;
        }
    }
    RoomBoard previewPlane={};
    if(matchFrame && ui.palmDuel && ui.panels[4].flat() && isolated)
        cardPreview(room)->plane(previewPlane,ui.raised,uiNow,serial,ui.panels[4],float(aspect),pose.q,pose.p);
    float cx_eyes[2] = { 0.0f, 0.0f };
    float sx_eyes[2] = { 0.5f, 0.5f };

    bool visibleEye[2]={};
    for (int e = 0; e < 2; ++e)
    {
        const float m00_e = g_haveProjEye[e] ? (float)g_projEye[e][0] : g_lastM00;
        const float m11_e = g_haveProjEye[e] ? (float)g_projEye[e][5] : (float)(g_lastM00 * 0.8889);
        const float m20_e = g_haveProjEye[e] ? (float)g_projEye[e][8] : 0.0f;
        const float m21_e = g_haveProjEye[e] ? (float)g_projEye[e][9] : 0.0f;

        const float eyeX_e = (g_ipdSrc == 1) ? g_eye[e][0] : ((e == 0 ? -0.5f : 0.5f) * (float)g_ipdMeters);
        const float eyeY_e = (g_ipdSrc == 1) ? g_eye[e][1] : 0.0f;

        float cx_eye = m20_e;
        float cy_eye = m21_e;
        if (g_hudDepthM > 0.05)
        {
            cx_eye -= (eyeX_e / (float)g_hudDepthM) * m00_e;
            cy_eye -= (eyeY_e / (float)g_hudDepthM) * m11_e;
        }

        float sx_scale = tanHalfW * m00_e;
        float sy_scale = tanHalfH * m11_e;

        const float maxHalfX = 0.98f - (cx_eye < 0.0f ? -cx_eye : cx_eye);
        const float maxHalfY = 0.98f - (cy_eye < 0.0f ? -cy_eye : cy_eye);
        if (maxHalfX > 0.05f && sx_scale > maxHalfX)
        {
            const float k = maxHalfX / sx_scale;
            sx_scale *= k;
            sy_scale *= k;
        }
        if (maxHalfY > 0.05f && sy_scale > maxHalfY)
        {
            const float k = maxHalfY / sy_scale;
            sx_scale *= k;
            sy_scale *= k;
        }

        if (g_dupNoDraw)
        {
            // Measurement, done right: the FIRST call uses the scaled left-eye matrix, so the
            // whole UI lands inside the left eye; the SECOND call records a pass with an
            // empty layer range, i.e. it draws nothing.  If the glyphs survive, drawing the
            // UI twice is what kills them -- and one transformed draw plus a mirrored copy is
            // the fix.  If the glyphs still vanish, merely RECORDING a second pass destroys
            // them (font atlas / resource rebuild), and no amount of extra draws can work.
            const float eyeCenterSbs = (e == 0) ? -0.5f : 0.5f;
            if (e == 0) {
                m[0]  = orig_m00 * (0.5f * sx_scale);
                m[4]  = orig_m10 * (0.5f * sx_scale);
                m[12] = orig_m30 * (0.5f * sx_scale) + eyeCenterSbs + 0.5f * cx_eye;
                m[1]  = orig_m01 * sy_scale;
                m[5]  = orig_m11 * sy_scale;
                m[13] = orig_m31 * sy_scale + cy_eye;
                g_origSlatePass(gb, policy, copy, batchView, firstBatch, layerRange);
            } else {
                TIntervalI32 empty = { 0, 0 };
                g_origSlatePass(gb, policy, copy, batchView, firstBatch, empty);
            }
            continue;
        }

        if (g_dupNoScale)
        {
            // second call with the untouched matrix: if the glyphs still vanish this is not
            // the transform, it is the second AddSlateDrawElementsPass losing the font atlas
            g_origSlatePass(gb, policy, inputs, batchView, firstBatch, layerRange);
            continue;
        }
        const float eyeCenterSbs = (e == 0) ? -0.5f : 0.5f;
        m[0]  = orig_m00 * (0.5f * sx_scale);
        m[4]  = orig_m10 * (0.5f * sx_scale);
        m[12] = orig_m30 * (0.5f * sx_scale) + eyeCenterSbs + 0.5f * cx_eye;
        m[1]  = orig_m01 * sy_scale;
        m[5]  = orig_m11 * sy_scale;
        m[13] = orig_m31 * sy_scale + cy_eye;

        cx_eyes[e] = cx_eye;
        sx_eyes[e] = sx_scale;

        BoardEye board;
        if(film) {
            sx_scale=sy_scale=1;cx_eye=cy_eye=0;
            memcpy(copy,in,SPI_SIZE);
            for(int i=0;i<16;i+=4) m[i]=.5f*m[i]+eyeCenterSbs*m[i+3];
        } else if(spatial) {
            void *passes[SlateTiles::capacity]={},*lists[SlateTiles::capacity]={};
            int starts[SlateTiles::capacity]={};
            bool split=matchFrame;
            for(int j=0;split && j<surfaces.count;j++){
                auto& piece=surfaces.part[j];
                const bool description=ui.palmDuel && piece.flat() && piece.l==ui.panels[4].l && piece.t==ui.panels[4].t;
                if(description && !previewPlane.valid)continue;
                auto region=description?previewPlane:piece.plane(anchor,(float)aspect);
                board.setup(region,pose.q,pose.p,e,eyeX_e,eyeY_e,g_ipdSrc==1?g_eye[e][2]:0,
                           m00_e,m11_e,m20_e,m21_e);
                memcpy(copy,in,SPI_SIZE);
                piece.project(board,m);
                const auto surface=description ? SF_PalmLayers::Info :
                    ui.palmOnly && piece.flat() && piece.l==ui.panels[4].l && piece.t==ui.panels[4].t ? SF_PalmLayers::Challenge :
                    piece.flat() && piece.l==ui.panels[0].l && piece.t==ui.panels[0].t ? SF_PalmLayers::Check :
                    piece.flat() && piece.l==ui.panels[1].l && piece.t==ui.panels[1].t ? SF_PalmLayers::Wallet :
                    piece.flat() && piece.l==ui.panels[2].l && piece.t==ui.panels[2].t ? SF_PalmLayers::Counter : SF_PalmLayers::Hud;
                split=sf_build_eye(copy,batchView,firstBatch,0,0,0,0,(int)fullW,(int)fullH,
                    e,&passes[j],&lists[j],&board,&piece,&starts[j],ui.skill!=0,isolated,surface,
                    speechTile>=0?&speech:nullptr,j==speechTile)!=0;
                if(passes[j])visibleEye[e]=true;
            }
            visibleEye[e]=visibleEye[e] && split;
            if(room && e==1){
                auto bus=touchBus(room);
                const bool interactive=fresh && !palmFlip && ((visibleEye[0] && visibleEye[1]) ||
                    (anchor.valid && ui.battle && (ui.palmOnly || ui.palmDuel)));
                InterlockedIncrement(&bus->layoutSeq);
                if(interactive){
                    auto shown=shownUI(room);
                    if(!bus->layoutTime || bus->aspect!=(float)aspect ||
                       memcmp(&bus->anchor,&anchor,sizeof(anchor)) ||
                       shown->layout.checkPage!=ui.checkPage || shown->layout.palmOnly!=ui.palmOnly ||
                       shown->layout.palmDuel!=ui.palmDuel ||
                       memcmp(shown->layout.panels,ui.panels,sizeof(ui.panels)))++bus->geometry;
                    shown->send(ui,GetTickCount64());
                }
                bus->anchor=anchor;bus->aspect=(float)aspect;bus->layoutCenter=serial;
                bus->layoutTime=interactive?GetTickCount64():0;
                InterlockedIncrement(&bus->layoutSeq);
            }
            if((ui.skill || palmFlip || ui.palmOnly || ui.palmDuel) && !split)continue;
            if(split){
                sx_eyes[e]=sx_scale;
                static LONG reported=0;
                int panels=ui.activeCount();
                if(InterlockedExchange(&reported,panels)!=panels)
                    logf("[board] %d panels, dialogue boundary %.3f",panels,ui.panels[0].b);
                for(int j=0;j<surfaces.count;j++)
                    if(passes[j])g_origSlatePass(gb,policy,passes[j],lists[j],starts[j],layerRange);
                continue;
            }
            board.setup(panel,pose.q,pose.p,e,eyeX_e,eyeY_e,g_ipdSrc==1?g_eye[e][2]:0,
                        m00_e,m11_e,m20_e,m21_e);
            memcpy(copy,in,SPI_SIZE);
            board.transform(m);
        }
        // Matrix AND clip zones must move together -- see sf_build_eye().
        void* sfIn = NULL;
        void* sfView = NULL;
        if (sf_build_eye(copy, batchView, firstBatch,
                         0.5f * sx_scale, sy_scale,
                         eyeCenterSbs + 0.5f * cx_eye, cy_eye,
                         (int)fullW, (int)fullH, (e == 1), &sfIn, &sfView,spatial?&board:nullptr))
        {
            g_origSlatePass(gb, policy, sfIn, sfView, firstBatch, layerRange);
        }
        else
        {
            // Without a private scissor, never let one eye spill into its neighbour.
            if(spatial) {
                static LONG failures=0;
                LONG num=InterlockedIncrement(&failures);
                if(num<=3 || num%1800==0) logf("[board] unsupported clip/batch, legacy draw count=%ld",num);
                memcpy(copy,in,SPI_SIZE);
                m[0]=orig_m00*.5f*sx_scale; m[4]=orig_m10*.5f*sx_scale;
                m[12]=orig_m30*.5f*sx_scale+eyeCenterSbs+.5f*cx_eye;
                m[1]=orig_m01*sy_scale;m[5]=orig_m11*sy_scale;m[13]=orig_m31*sy_scale+cy_eye;
            }
            g_origSlatePass(gb, policy, copy, batchView, firstBatch, layerRange);
        }
    }

    if (probeBatch)
    {
        const BYTE* bv = (const BYTE*)batchView;
        int diffs = 0;
        for (int i = 0; i < sizeof(SF_View); ++i) if (bv[i] != bvBefore[i]) ++diffs;
        unsigned long long q0a, q0b, q1a, q1b;
        memcpy(&q0b, bvBefore, 8); memcpy(&q0a, bv, 8);
        memcpy(&q1b, bvBefore + 8, 8); memcpy(&q1a, bv + 8, 8);
        logf("[slate] batchView %p across two calls: %d/16 bytes differ | q0 %llX -> %llX | q1 %llX -> %llX",
             batchView, diffs, q0b, q0a, q1b, q1a);
    }

    // Store per-eye IPD convergence shift (in half-width NDC) for the [hud] log
    float convShift = 0.0f;
    if (g_hudDepthM > 0.05 && g_ipdMeters > 0.01 && g_lastM00 > 0.05f)
        convShift = (float)(g_ipdMeters * (double)g_lastM00 / (2.0 * g_hudDepthM));
    g_hudShift = convShift;

    long dupCount = InterlockedIncrement(&g_slateDup);
    if (dupCount <= 3 || (orig_m00 > 0.0001f && g_slateDup < 8))
        logf("[slate] hud_dup #%ld: sx=(%.3f,%.3f) center_eye=(%+.4f,%+.4f) "
             "hud depth %.2f m -> conv %.4f ndc (ipd %.4f m)",
             dupCount, sx_eyes[0], sx_eyes[1], cx_eyes[0], cx_eyes[1],
             g_hudDepthM, (double)convShift, g_ipdMeters);
}

static int install_slate_hook(void)
{
    BYTE* fn = (BYTE*)g_base + g_build->slate;
    if (memcmp(fn, EXPECTED_PROLOGUE_SLATE, 5) != 0)
    {
        logf("[slate] prologue mismatch at %p: %02X %02X %02X %02X %02X",
             fn, fn[0], fn[1], fn[2], fn[3], fn[4]);
        return 0;
    }
    BYTE* relay = alloc_near(fn, ABS_JMP_LEN);
    if (!relay)
    {
        logf("[slate] no relay page near %p", fn);
        return 0;
    }
    emit_abs_jmp(relay, (void*)&detour_SlatePass);

    g_slateTramp = alloc_near(fn, 5 + ABS_JMP_LEN);
    if (!g_slateTramp)
    {
        logf("[slate] no trampoline page near %p", fn);
        return 0;
    }
    memcpy(g_slateTramp, fn, 5);
    emit_abs_jmp((BYTE*)g_slateTramp + 5, (void*)(fn + 5));
    g_origSlatePass = (PFN_SlatePass)g_slateTramp;

    LONG_PTR delta = (LONG_PTR)relay - (LONG_PTR)(fn + 5);
    if (delta > 0x7FFF0000LL || delta < -0x7FFF0000LL)
    {
        logf("[slate] relay out of rel32 range (delta=%lld)", (long long)delta);
        return 0;
    }
    DWORD oldProt = 0;
    if (!VirtualProtect(fn, 16, PAGE_EXECUTE_READWRITE, &oldProt))
    {
        logf("[slate] VirtualProtect failed %lu", GetLastError());
        return 0;
    }
    BYTE patch[5];
    patch[0] = 0xE9;
    *(INT32*)(patch + 1) = (INT32)delta;
    memcpy(fn, patch, 5);
    FlushInstructionCache(GetCurrentProcess(), fn, 5);
    VirtualProtect(fn, 16, oldProt, &oldProt);
    g_slateHooked = 1;
    logf("[slate] hooked AddSlateDrawElementsPass (rva 0x%X) at %p", g_build->slate, fn);
    logf("[slate]   relay %p, trampoline %p, INPUTS sizeof=%d (ElementsTexture@+%d)",
         relay, g_slateTramp, SPI_SIZE, SPI_ELEMENTS);
    return 1;
}

// ---- gate --------------------------------------------------------------------
static int stereo_flag_present(void)
{
    DWORD a = PvrGetFileAttributes(PVR_STEREO_FLAG);
    return (a != INVALID_FILE_ATTRIBUTES) && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

// ---- periodic report ---------------------------------------------------------
static void report(long* prev, long* perSec)
{
    long frames = g_frames;
    char line[1200];
    int n = 0;
    n += snprintf(line + n, sizeof(line) - n, "[t] frames=%ld stereo=%ld", frames, (long)g_stereoOn);

    for (int i = 0; i < VT_COUNT; i++)
    {
        long c = g_calls[i];
        if (c != 0 || prev[i] != 0)
        {
            double rate = (perSec[0] > 0) ? ((double)(c - prev[i]) / (double)perSec[0]) : 0.0;
            n += snprintf(line + n, sizeof(line) - n, " %s=%ld(%.2f/f)", SLOT_NAME[i], c, rate);
        }
    }
    logf("%s", line);

    if (g_lastAdjustView != -999)
        logf("[arg] AdjustViewRect in WxH=%ldx%ld at (%ld,%ld) -> view=%ld X=%ld Y=%ld SizeX=%ld SizeY=%ld",
             (long)g_inFullW, (long)g_inFullH, (long)g_inX, (long)g_inY,
             (long)g_lastAdjustView, (long)g_lastAdjustX, (long)g_lastAdjustY,
             (long)g_lastAdjustSX, (long)g_lastAdjustSY);
    else
        logf("[arg] AdjustViewRect: not called yet");

    if (g_haveOffset)
        logf("[arg] CalcStereoViewOffset view=%ld  before=(%.4f, %.4f, %.4f)  after=(%.4f, %.4f, %.4f)  d=(%.4f, %.4f, %.4f)",
             (long)g_lastOffsetView, g_offBeforeX, g_offBeforeY, g_offBeforeZ,
             g_offAfterX, g_offAfterY, g_offAfterZ,
             g_offAfterX - g_offBeforeX, g_offAfterY - g_offBeforeY, g_offAfterZ - g_offBeforeZ);
    else
        logf("[arg] CalcStereoViewOffset: not called yet");

    if (g_haveProj)
        logf("[arg] StereoProjection view=%ld  M00=%.6f M11=%.6f  M20=%.6f M21=%.6f  M22=%.8f M23=%.1f  M32=%.4f M33=%.1f  (full %ldx%ld)",
             (long)g_lastProjView, g_projM00, g_projM11, g_projM20, g_projM21,
             g_projM22, g_projM23, g_projM32, g_projM33, (long)g_fullW, (long)g_fullH);
    else
        logf("[arg] StereoProjection: not called yet");

    // ---- the frustum in, and the matrix per eye that came out of it -----------
    char ageStr[32];
    if (g_fovAgeMs >= 1.0e8)
        snprintf(ageStr, sizeof(ageStr), "none");
    else
        snprintf(ageStr, sizeof(ageStr), "%.0fms", g_fovAgeMs);

    logf("[fov] valid=%d age=%s  published L=(%.6f, %.6f, %.6f, %.6f)  R=(%.6f, %.6f, %.6f, %.6f) rad | "
         "eye L=(%+.4f, %+.4f, %+.4f) R=(%+.4f, %+.4f, %+.4f) m | changes=%ld rejects=%ld bad=%ld reads=%ld | "
         "ipd=%s %.4f uu | sign=%s",
         g_fovValid, ageStr,
         (double)g_fov[0][0], (double)g_fov[0][1], (double)g_fov[0][2], (double)g_fov[0][3],
         (double)g_fov[1][0], (double)g_fov[1][1], (double)g_fov[1][2], (double)g_fov[1][3],
         (double)g_eye[0][0], (double)g_eye[0][1], (double)g_eye[0][2],
         (double)g_eye[1][0], (double)g_eye[1][1], (double)g_eye[1][2],
         (long)g_fovPublishes, (long)g_fovRejects, (long)g_fovBad, (long)g_fovReads,
         (g_ipdSrc == 1) ? "headToEye" : "constant", g_ipdUnits,
         g_projSpecSign ? "spec(+)" : "edge(-)");

    for (int e = 0; e < 2; ++e)
    {
        if (!g_haveProjEye[e])
            continue;

        const double* v = g_projEye[e];
        logf("[proj] eye=%d src=%s  M00=%.9f M11=%.9f M20=%.9f M21=%.9f M22=%.9f M23=%.1f M32=%.6f M33=%.1f",
             e, g_projEyeSrc[e] ? "fov" : "sym(fallback)",
             v[0], v[5], v[8], v[9], v[10], v[11], v[14], v[15]);
        logf("[proj] eye=%d rows  M[0]=(%.9f, %.9f, %.9f, %.9f)  M[1]=(%.9f, %.9f, %.9f, %.9f)",
             e, v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7]);
        logf("[proj] eye=%d rows  M[2]=(%.9f, %.9f, %.9f, %.9f)  M[3]=(%.9f, %.9f, %.9f, %.9f)",
             e, v[8], v[9], v[10], v[11], v[12], v[13], v[14], v[15]);
        if (g_projEyeSrc[e])
        {
            logf("[proj] eye=%d fov_in  =(%.6f, %.6f, %.6f, %.6f)  fov_back=(%.6f, %.6f, %.6f, %.6f)  "
                 "err=(%+.2e, %+.2e, %+.2e, %+.2e)",
                 e,
                 (double)g_projEyeIn[e][0], (double)g_projEyeIn[e][1],
                 (double)g_projEyeIn[e][2], (double)g_projEyeIn[e][3],
                 (double)g_projEyeBack[e][0], (double)g_projEyeBack[e][1],
                 (double)g_projEyeBack[e][2], (double)g_projEyeBack[e][3],
                 (double)g_projEyeBack[e][0] - (double)g_projEyeIn[e][0],
                 (double)g_projEyeBack[e][1] - (double)g_projEyeIn[e][1],
                 (double)g_projEyeBack[e][2] - (double)g_projEyeIn[e][2],
                 (double)g_projEyeBack[e][3] - (double)g_projEyeIn[e][3]);
        }
        else
        {
            // no published frustum: what the symmetric matrix itself implies, so the
            // "before" number is in the same units as the "after" one
            logf("[proj] eye=%d fallback implies full FOV H=%.4f V=%.4f deg "
                 "(no frustum published: this is the ~53 deg view the compositor stretched)",
                 e,
                 ((double)g_projEyeBack[e][1] - (double)g_projEyeBack[e][0]) * (180.0 / 3.14159265358979323846),
                 ((double)g_projEyeBack[e][2] - (double)g_projEyeBack[e][3]) * (180.0 / 3.14159265358979323846));
        }

        // A/B: what the brief's literal "+" off-centre sign would give.  Kept in the
        // same line group so both conventions are visible in one second of log.
        double ms[4][4];
        if (g_fovValid && pvr_proj_from_fov(g_fov[e], kNearZ, kFarZ, ms, PVR_PROJ_OFFCENTRE_SPEC))
        {
            float bs[4];
            pvr_proj_implied_fov(ms, bs);
            logf("[proj] eye=%d brief-sign(+): M20=%+.9f M21=%+.9f  implied L=%+.6f R=%+.6f "
                 "(published %+.6f, %+.6f -> swapped)",
                 e, ms[2][0], ms[2][1], (double)bs[0], (double)bs[1],
                 (double)g_fov[e][0], (double)g_fov[e][1]);
        }
    }

    logf("[head] reads=%ld applied=%ld stale=%ld missing=%ld seqlockBusy=%ld  "
         "lastSeq=%ld lastValid=%ld age=%ldms  head_pos=%d",
         (long)g_headReads, (long)g_headApplied, (long)g_headStale,
         (long)g_headMissing, (long)g_headSeqChurn,
         (long)g_headLastSeq, (long)g_headLastValid, (long)g_headLastAgeMs, g_headPos);

    logf("[hud] UI at %.2f m: %.4f ndc per eye -> %.1f px apart on screen (ipd %.4f m, "
         "M00 %.4f, dup=%ld)", g_hudDepthM, (double)g_hudShift,
         (double)g_hudShift * 3840.0, g_ipdMeters, (double)g_lastM00,
         (long)g_slateDup);

    logf("[reproj] pose publishes=%ld  last pose age at publish=%ldms  block=%p  q=(%.4f %.4f %.4f %.4f)%s",
         (long)g_apPublishes, (long)g_apLastAgeMs, (void*)g_ap,
         (double)g_apQ[0], (double)g_apQ[1], (double)g_apQ[2], (double)g_apQ[3],
         g_ap ? "" : "  (no block: the presenter is not running, so nothing can be reprojected)");

    if (g_diag)
    {
        // dump the last 40 stereo events in call order (frame-grouped) so the per-frame
        // view setup sequence is visible
        LONG idx = g_evIdx;
        LONG start = (idx > 40) ? idx - 40 : 0;
        logf("[ev] ---- last %ld stereo events (idx=%ld, projTest=%d projSplit=%d) ----",
             idx - start, idx, g_projTest, g_projSplit);
        for (LONG i = start; i < idx; i++)
        {
            Ev* e = &g_ev[i & (EV_N - 1)];
            const char* nm = (e->slot >= 0 && e->slot < VT_COUNT) ? SLOT_NAME[e->slot] : "?";
            if (e->slot == VT_ADJUST_VIEW_RECT)
                logf("[ev] f=%ld %-28s view=%ld inX=%ld inSizeX=%ld -> outX=%ld outSizeX=%ld",
                     e->frame, nm, e->a0, e->a1 >> 16, e->a1 & 0xFFFF, e->a2 >> 16, e->a2 & 0xFFFF);
            else
                logf("[ev] f=%ld %-28s a0=%ld a1=%ld a2=%ld", e->frame, nm, e->a0, e->a1, e->a2);
        }
    }
}

// ---- init --------------------------------------------------------------------
static DWORD WINAPI init_thread(LPVOID)
{
    log_init();
    logf("=== pukevr sbs stereo (UE 5.8.4) ===");
    logf("pid=%lu", GetCurrentProcessId());

    HMODULE mod = GetModuleHandleA(NULL);
    g_base = (void*)mod;
    logf("main module base = %p", g_base);

    g_build=verifiedBuild((BYTE*)g_base);
    if(!g_build){logf("[compat] unsupported executable or modified interfaces, stereo disabled");return 0;}
    logf("[compat] verified Steam build %lu",g_build->steam);
    logf("[vr] native UMG controller profile support=%d",NativePrompts::adapter.init((BYTE*)g_base,g_build->steam));
    g_gengineSlot = (void**)((BYTE*)g_base + g_build->engine);
    logf("GEngine slot = %p (rva 0x%X)", g_gengineSlot, g_build->engine);

    int on = stereo_flag_present();
    g_stereoOn = on ? 1 : 0;
    logf("[gate] %s present=%d  => stereo %s", PVR_STEREO_FLAG, on, on ? "ON" : "OFF (mono pass-through)");

    build_vtable();
    g_object = VirtualAlloc(NULL, 64, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    *(void**)g_object = g_vtable;
    logf("vtable=%p object=%p slots=%d", g_vtable, g_object, (int)VT_COUNT);
    logf("abi: FMatrix=128B(mem-ret) FVector2D=16B(mem-ret) FVector=24B(ref) FRotator=24B(ref)");
    logf("head: contract %s, frame=%d bytes, stale>%.0fms, pos flag %s",
         PVR_HEAD_SHM_NAME, (int)sizeof(PvrHeadFrame), PVR_HEAD_STALE_S * 1000.0, PVR_HEAD_POS_FLAG);

    if (!install_hook())
    {
        logf("[hook] failed - exiting");
        return 0;
    }
    if(install_player_view_hook()) g_cupSupport=installGlassCursor((BYTE*)g_base);
    logf("[glass] native cursor available=%d",g_cupSupport);

    // non-fatal: the stereo path must keep working even if the Slate pass hook fails
    g_hudDup = file_present(PVR_HUD_DUP_FLAG) ? 1 : 0;
    g_padMode = file_present(pvr_path("pad_on")) ? 1 : 0;
    // g_yawWrite stays 0: declaring the view absolutely made the picture rotate on its
    // own (the engine keeps recomputing its camera at a different time than we set it).
    // The additive composition is the stable one, so it is the only one in use.
    g_yawWrite = 0;
    g_hudDepthM = read_hud_depth();
    logf("[slate] %s present=%d => hud_dup %s", PVR_HUD_DUP_FLAG, g_hudDup,
         g_hudDup ? "ON (UI drawn twice, half width each)" : "OFF (probe only)");
    logf("[slate] %s -> UI placed at %.2f m (0 = zero parallax, the old behaviour)",
         PVR_HUD_DEPTH_FLAG, g_hudDepthM);
    // Escape hatch for bisecting a startup crash: B:\vr demon\no_slatehook keeps the
    // Slate pass entirely untouched (no chaining with uipipe.dll).
    if (PvrGetFileAttributes(pvr_path("no_slatehook")) != INVALID_FILE_ATTRIBUTES)
        logf("[slate] no_slatehook present - Slate hook SKIPPED (stereo only)");
    else if (!install_slate_hook())
        logf("[slate] hook not installed - HUD work unavailable, stereo unaffected");

    long prev[VT_COUNT];
    for (int i = 0; i < VT_COUNT; i++) prev[i] = 0;
    long prevFrames = 0;
    int tick = 0;

    for (;;)
    {
        Sleep(1000);
        tick++;

        int onNow = stereo_flag_present();
        if (onNow != (int)g_stereoOn)
        {
            logf("[gate] %s -> stereo %s", PVR_STEREO_FLAG, onNow ? "ON" : "OFF");
            g_stereoOn = onNow ? 1 : 0;
        }
        g_diag      = file_present(PVR_DIAG_FLAG);
        g_projTest  = file_present(PVR_PROJ_TEST);
        g_projSplit = file_present(PVR_PROJ_SPLIT);
        g_projSpecSign = file_present(PVR_PROJ_SPEC_SIGN);
        g_headPos   = file_present(PVR_HEAD_POS_FLAG);
        {
            uint32_t gm = 0;
            int shmDup = (g_headView && pvr_mode_read(g_headView, &gm) && gm != 0) ? 1 : 0;
            // "no_hud_dup" forces the duplication off, so its effect on the UI can be
            // A/B tested from a screenshot instead of argued about.  The choice bars
            // render but their glyphs do not, which points at this path.
            const int forceOff = file_present(pvr_path("no_hud_dup")) ? 1 : 0;
            g_hudDup = (!forceOff && (file_present(PVR_HUD_DUP_FLAG) || shmDup)) ? 1 : 0;
        }
        {
            const double dep = read_hud_depth();
            if (dep > g_hudDepthM + 1e-6 || dep < g_hudDepthM - 1e-6)
            {
                logf("[slate] UI distance %.2f m -> %.2f m", g_hudDepthM, dep);
                g_hudDepthM = dep;
            }
        }

        long perSec[1];
        perSec[0] = g_frames - prevFrames;
        prevFrames = g_frames;

        report(prev, perSec);
        for (int i = 0; i < VT_COUNT; i++) prev[i] = g_calls[i];

        if (tick == 1)
        {
            // one-shot: which slots got called at all, and from where
            for (int i = 0; i < VT_COUNT; i++)
            {
                if (g_calls[i])
                    logf("[site] slot %2d %-32s first-call return RVA=0x%llX", i, SLOT_NAME[i],
                         (unsigned long long)(ULONG_PTR)g_retRva[i]);
            }
        }
        if (g_frames > 1000000)
            break;
    }
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(hModule);
        HANDLE t = CreateThread(NULL, 0, init_thread, NULL, 0, NULL);
        if (t)
            CloseHandle(t);
    }
    return TRUE;
}
