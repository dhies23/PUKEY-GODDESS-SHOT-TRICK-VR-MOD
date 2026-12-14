// layout_probe.cpp -- exact MSVC x64 offsets for FSlateDrawElementsPassInputs and
// FMatrix44f, replicated by hand from the 5.8 headers (no UE headers needed).
//
// Built with clang-cl (MSVC ABI).  This is a *modelling* check, not a claim about
// the shipped binary; the shipped layout is verified at runtime by the hook probe
// (SceneViewRect must read 0,0,3840,2160 and ViewportScaleUI ~= 1.0).
#include <cstdio>
#include <cstdint>
#include <cstddef>

// ---- replicated UE types (5.8) ----
struct FMatrix44f_ { alignas(16) float M[4][4]; };            // TMatrix<float>, alignas(16)
struct FVector2f_  { float X, Y; };
struct FIntPoint_  { int32_t X, Y; };
struct FIntRect_   { int32_t MinX, MinY, MaxX, MaxY; };       // TIntRect<int32>
struct FGameTime_  { double RealTimeSeconds, WorldTimeSeconds; float DeltaRealTimeSeconds, DeltaWorldTimeSeconds; };
enum class ERenderTargetLoadAction_ : uint8_t { NoAction, Clear, Load };
enum class ESlatePostRT_ : uint8_t { None, RT0 };
enum class EDisplayColorGamut_ { sRGB_D65 };                  // no underlying type -> int

struct FSlateElementsBuffers_ { void* VertexBuffer; void* IndexBuffer; };

struct FSlateDrawElementsPassInputs_ {
    void* StencilTexture;
    void* ElementsTexture;
    void* SceneViewportTexture;
    ERenderTargetLoadAction_ ElementsLoadAction;
    FSlateElementsBuffers_ ElementsBuffers;
    FMatrix44f_ ElementsMatrix;
    FVector2f_ ElementsOffset;
    FIntRect_ SceneViewRect;
    FIntPoint_ CursorPosition;
    FGameTime_ Time;
    EDisplayColorGamut_ HDRDisplayColorGamut;
    float HDRPaperWhiteInNits;
    ESlatePostRT_ UsedSlatePostBuffers;
    float ViewportScaleUI;
    bool bWireframe;
    bool bElementsTextureIsHDRDisplay;
    bool bAllowGammaCorrection;
    bool bAllowColorDeficiencyCorrection;
};

#define P(s, m) std::printf("  %-38s +%-4zu\n", #s "." #m, offsetof(s, m))
int main() {
    std::printf("sizeof(FSlateDrawElementsPassInputs) = %zu  alignof = %zu\n",
                sizeof(FSlateDrawElementsPassInputs_), alignof(FSlateDrawElementsPassInputs_));
    P(FSlateDrawElementsPassInputs_, StencilTexture);
    P(FSlateDrawElementsPassInputs_, ElementsTexture);
    P(FSlateDrawElementsPassInputs_, SceneViewportTexture);
    P(FSlateDrawElementsPassInputs_, ElementsLoadAction);
    P(FSlateDrawElementsPassInputs_, ElementsBuffers);
    P(FSlateDrawElementsPassInputs_, ElementsMatrix);
    P(FSlateDrawElementsPassInputs_, ElementsOffset);
    P(FSlateDrawElementsPassInputs_, SceneViewRect);
    P(FSlateDrawElementsPassInputs_, CursorPosition);
    P(FSlateDrawElementsPassInputs_, Time);
    P(FSlateDrawElementsPassInputs_, HDRDisplayColorGamut);
    P(FSlateDrawElementsPassInputs_, HDRPaperWhiteInNits);
    P(FSlateDrawElementsPassInputs_, UsedSlatePostBuffers);
    P(FSlateDrawElementsPassInputs_, ViewportScaleUI);
    P(FSlateDrawElementsPassInputs_, bWireframe);
    P(FSlateDrawElementsPassInputs_, bAllowColorDeficiencyCorrection);
    return 0;
}
