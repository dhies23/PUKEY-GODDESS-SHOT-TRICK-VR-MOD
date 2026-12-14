// xrloop.exe - continuous OpenXR frame loop with full session-state tracing.
//
// Why this exists: xrprobe submitted exactly one frame and then destroyed the
// session, so the compositor had ~0 ms to display it. "xrEndFrame == 0" means
// the frame was accepted, not that anything reached the panels. This tool keeps
// submitting for N seconds and prints every state transition, so we can tell the
// difference between "submitted" and "the headset is actually showing it".

#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_D3D11
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <d3d11.h>
#include <dxgi1_6.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

#define XR_FUNCS(X)                          \
    X(xrGetSystem)                           \
    X(xrGetSystemProperties)                 \
    X(xrEnumerateViewConfigurationViews)     \
    X(xrEnumerateEnvironmentBlendModes)      \
    X(xrEnumerateSwapchainFormats)           \
    X(xrCreateSession)                       \
    X(xrBeginSession)                        \
    X(xrEndSession)                          \
    X(xrDestroySession)                      \
    X(xrCreateReferenceSpace)                \
    X(xrCreateSwapchain)                     \
    X(xrEnumerateSwapchainImages)            \
    X(xrAcquireSwapchainImage)               \
    X(xrWaitSwapchainImage)                  \
    X(xrReleaseSwapchainImage)               \
    X(xrLocateViews)                         \
    X(xrBeginFrame)                          \
    X(xrWaitFrame)                           \
    X(xrEndFrame)                            \
    X(xrPollEvent)                           \
    X(xrGetD3D11GraphicsRequirementsKHR)

#define XR_DECL(name) static PFN_##name p_##name;
XR_FUNCS(XR_DECL)
#undef XR_DECL

typedef XrResult(XRAPI_PTR* PFN_getproc)(XrInstance, const char*, PFN_xrVoidFunction*);

static const char* st_name(int32_t s)
{
    switch (s)
    {
    case XR_SESSION_STATE_UNKNOWN: return "UNKNOWN";
    case XR_SESSION_STATE_IDLE: return "IDLE";
    case XR_SESSION_STATE_READY: return "READY";
    case XR_SESSION_STATE_SYNCHRONIZED: return "SYNCHRONIZED";
    case XR_SESSION_STATE_VISIBLE: return "VISIBLE";
    case XR_SESSION_STATE_FOCUSED: return "FOCUSED";
    case XR_SESSION_STATE_STOPPING: return "STOPPING";
    case XR_SESSION_STATE_LOSS_PENDING: return "LOSS_PENDING";
    case XR_SESSION_STATE_EXITING: return "EXITING";
    default: return "?";
    }
}

static LARGE_INTEGER g_freq;
static double now_ms()
{
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)g_freq.QuadPart;
}

int main(int argc, char** argv)
{
    SetConsoleOutputCP(65001);
    double seconds = 12.0;
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--seconds") && i + 1 < argc)
            seconds = atof(argv[++i]);

    QueryPerformanceFrequency(&g_freq);
    printf("=== xrloop : %.1f s of continuous submission ===\n", seconds);

    HMODULE loader = LoadLibraryA("B:\\vr demon\\build\\openxr_loader.dll");
    if (!loader)
        loader = LoadLibraryA("openxr_loader.dll");
    if (!loader)
    {
        printf("no loader\n");
        return 1;
    }
    PFN_getproc getproc = (PFN_getproc)GetProcAddress(loader, "xrGetInstanceProcAddr");

    PFN_xrCreateInstance createInstance = NULL;
    getproc(NULL, "xrCreateInstance", (PFN_xrVoidFunction*)&createInstance);

    const char* exts[1] = {XR_KHR_D3D11_ENABLE_EXTENSION_NAME};
    XrApplicationInfo app = {};
    strcpy_s(app.applicationName, sizeof(app.applicationName), "pukevr-loop");
    strcpy_s(app.engineName, sizeof(app.engineName), "pukevr");
    app.apiVersion = XR_API_VERSION_1_0;
    XrInstanceCreateInfo ci = {XR_TYPE_INSTANCE_CREATE_INFO};
    ci.applicationInfo = app;
    ci.enabledExtensionCount = 1;
    ci.enabledExtensionNames = exts;

    XrInstance inst = XR_NULL_HANDLE;
    XrResult r = createInstance(&ci, &inst);
    if (XR_FAILED(r))
    {
        printf("xrCreateInstance failed %d\n", (int)r);
        return 1;
    }

#define XR_LOAD(n)                                                      \
    do {                                                                \
        r = getproc(inst, #n, (PFN_xrVoidFunction*)&p_##n);             \
        if (XR_FAILED(r) || !p_##n) { printf("missing %s\n", #n); return 1; } \
    } while (0);
    XR_FUNCS(XR_LOAD)
#undef XR_LOAD

    XrSystemGetInfo sgi = {XR_TYPE_SYSTEM_GET_INFO};
    sgi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    XrSystemId sys = XR_NULL_SYSTEM_ID;
    if (XR_FAILED(r = p_xrGetSystem(inst, &sgi, &sys)))
    {
        printf("xrGetSystem %d\n", (int)r);
        return 1;
    }

    XrGraphicsRequirementsD3D11KHR gr = {XR_TYPE_GRAPHICS_REQUIREMENTS_D3D11_KHR};
    p_xrGetD3D11GraphicsRequirementsKHR(inst, sys, &gr);

    // device on the required adapter
    ID3D11Device* dev = NULL;
    ID3D11DeviceContext* ctx = NULL;
    IDXGIFactory1* fac = NULL;
    CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void**)&fac);
    IDXGIAdapter1* ad = NULL;
    for (UINT i = 0; fac; i++)
    {
        IDXGIAdapter1* a = NULL;
        if (fac->EnumAdapters1(i, &a) == DXGI_ERROR_NOT_FOUND)
            break;
        DXGI_ADAPTER_DESC1 d = {};
        a->GetDesc1(&d);
        if (d.AdapterLuid.LowPart == gr.adapterLuid.LowPart && d.AdapterLuid.HighPart == gr.adapterLuid.HighPart)
        {
            ad = a;
            break;
        }
        a->Release();
    }
    if (fac)
        fac->Release();
    D3D_FEATURE_LEVEL fl[] = {D3D_FEATURE_LEVEL_12_1, D3D_FEATURE_LEVEL_11_0};
    D3D_FEATURE_LEVEL got;
    D3D11CreateDevice(ad, ad ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, NULL, 0, fl, 2,
                      D3D11_SDK_VERSION, &dev, &got, &ctx);
    if (ad)
        ad->Release();

    XrGraphicsBindingD3D11KHR bind = {XR_TYPE_GRAPHICS_BINDING_D3D11_KHR};
    bind.device = dev;
    XrSessionCreateInfo sci = {XR_TYPE_SESSION_CREATE_INFO};
    sci.next = &bind;
    sci.systemId = sys;
    XrSession session = XR_NULL_HANDLE;
    if (XR_FAILED(r = p_xrCreateSession(inst, &sci, &session)))
    {
        printf("xrCreateSession %d\n", (int)r);
        return 1;
    }
    printf("session created\n");

    XrReferenceSpaceCreateInfo rsci = {XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    rsci.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    rsci.poseInReferenceSpace.orientation.w = 1.0f;
    XrSpace space = XR_NULL_HANDLE;
    if (XR_FAILED(r = p_xrCreateReferenceSpace(session, &rsci, &space)))
    {
        printf("xrCreateReferenceSpace %d\n", (int)r);
        return 1;
    }

    uint32_t vcCount = 0;
    p_xrEnumerateViewConfigurationViews(inst, sys, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 0, &vcCount, NULL);
    XrViewConfigurationView* vcv = (XrViewConfigurationView*)calloc(vcCount, sizeof(*vcv));
    for (uint32_t i = 0; i < vcCount; i++)
        vcv[i].type = XR_TYPE_VIEW_CONFIGURATION_VIEW;
    p_xrEnumerateViewConfigurationViews(inst, sys, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, vcCount, &vcCount, vcv);

    uint32_t fmtCount = 0;
    p_xrEnumerateSwapchainFormats(session, 0, &fmtCount, NULL);
    int64_t* fmts = (int64_t*)calloc(fmtCount, sizeof(int64_t));
    p_xrEnumerateSwapchainFormats(session, fmtCount, &fmtCount, fmts);
    int64_t chosen = 0;
    const int64_t pref[] = {DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, DXGI_FORMAT_B8G8R8A8_UNORM_SRGB,
                            DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_B8G8R8A8_UNORM};
    for (int p = 0; p < 4 && !chosen; p++)
        for (uint32_t i = 0; i < fmtCount; i++)
            if (fmts[i] == pref[p])
            {
                chosen = pref[p];
                break;
            }

    XrSwapchainCreateInfo swci = {XR_TYPE_SWAPCHAIN_CREATE_INFO};
    swci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
    swci.format = chosen;
    swci.sampleCount = 1;
    swci.width = vcv[0].recommendedImageRectWidth;
    swci.height = vcv[0].recommendedImageRectHeight;
    swci.faceCount = 1;
    swci.arraySize = vcCount;
    swci.mipCount = 1;
    XrSwapchain sc = XR_NULL_HANDLE;
    if (XR_FAILED(r = p_xrCreateSwapchain(session, &swci, &sc)))
    {
        printf("xrCreateSwapchain %d\n", (int)r);
        return 1;
    }
    uint32_t imgCount = 0;
    p_xrEnumerateSwapchainImages(sc, 0, &imgCount, NULL);
    XrSwapchainImageD3D11KHR* imgs = (XrSwapchainImageD3D11KHR*)calloc(imgCount, sizeof(*imgs));
    for (uint32_t i = 0; i < imgCount; i++)
        imgs[i].type = XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR;
    p_xrEnumerateSwapchainImages(sc, imgCount, &imgCount, (XrSwapchainImageBaseHeader*)imgs);

    printf("swapchain %ux%u x%u slices, %u images, fmt 0x%llx\n", swci.width, swci.height,
           swci.arraySize, imgCount, (unsigned long long)chosen);

    // ---- loop ------------------------------------------------------------------
    int32_t state = XR_SESSION_STATE_UNKNOWN;
    int begun = 0, frames = 0, endFail = 0, notRender = 0;
    double t0 = now_ms(), tPrev = t0, sumDt = 0;
    int stateSeen[10] = {0};
    double tLastReport = t0;

    for (;;)
    {
        // events
        for (;;)
        {
            XrEventDataBuffer ev = {XR_TYPE_EVENT_DATA_BUFFER};
            XrResult er = p_xrPollEvent(inst, &ev);
            if (er == XR_EVENT_UNAVAILABLE)
                break;
            if (XR_FAILED(er))
                break;
            if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED)
            {
                const XrEventDataSessionStateChanged* c = (const XrEventDataSessionStateChanged*)&ev;
                printf("  [%7.1f ms] state %s -> %s\n", now_ms() - t0, st_name(state), st_name(c->state));
                state = c->state;
                if (state >= 0 && state < 10)
                    stateSeen[state] = 1;
                if (state == XR_SESSION_STATE_READY && !begun)
                {
                    XrSessionBeginInfo sbi = {XR_TYPE_SESSION_BEGIN_INFO};
                    sbi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                    XrResult br = p_xrBeginSession(session, &sbi);
                    printf("  xrBeginSession -> %d\n", (int)br);
                    if (XR_SUCCEEDED(br))
                        begun = 1;
                }
                if (state == XR_SESSION_STATE_EXITING || state == XR_SESSION_STATE_LOSS_PENDING)
                    goto done;
                if (state == XR_SESSION_STATE_STOPPING)
                {
                    p_xrEndSession(session);
                    begun = 0;
                }
            }
        }

        XrFrameWaitInfo fwi = {XR_TYPE_FRAME_WAIT_INFO};
        XrFrameState fs = {XR_TYPE_FRAME_STATE};
        if (XR_FAILED(p_xrWaitFrame(session, &fwi, &fs)))
            break;
        XrFrameBeginInfo fbi = {XR_TYPE_FRAME_BEGIN_INFO};
        p_xrBeginFrame(session, &fbi);

        double now = now_ms();
        double dt = now - tPrev;
        tPrev = now;
        if (frames > 2)
            sumDt += dt;

        if (!fs.shouldRender)
            notRender++;

        int submitted = 0;
        if (fs.shouldRender && begun)
        {
            uint32_t idx = 0;
            XrSwapchainImageAcquireInfo ai = {XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
            if (XR_SUCCEEDED(p_xrAcquireSwapchainImage(sc, &ai, &idx)))
            {
                XrSwapchainImageWaitInfo wi = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
                wi.timeout = 1000000000LL;
                p_xrWaitSwapchainImage(sc, &wi);

                // animated colour so a live feed is obvious: hue sweeps, brightness pulses
                float phase = (float)((now - t0) / 1000.0);
                float pulse = 0.5f + 0.5f * sinf(phase * 3.0f);
                for (uint32_t e = 0; e < vcCount; e++)
                {
                    D3D11_RENDER_TARGET_VIEW_DESC rtvd = {};
                    rtvd.Format = (DXGI_FORMAT)chosen;
                    rtvd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
                    rtvd.Texture2DArray.FirstArraySlice = e;
                    rtvd.Texture2DArray.ArraySize = 1;
                    ID3D11RenderTargetView* rtv = NULL;
                    if (SUCCEEDED(dev->CreateRenderTargetView(imgs[idx].texture, &rtvd, &rtv)))
                    {
                        float col[4] = {e == 0 ? 0.2f + 0.7f * pulse : 0.05f,
                                        e == 0 ? 0.05f : 0.2f + 0.7f * pulse, 0.2f, 1.0f};
                        ctx->ClearRenderTargetView(rtv, col);
                        rtv->Release();
                    }
                }
                ctx->Flush();
                XrSwapchainImageReleaseInfo ri = {XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
                p_xrReleaseSwapchainImage(sc, &ri);

                XrViewLocateInfo vli = {XR_TYPE_VIEW_LOCATE_INFO};
                vli.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                vli.displayTime = fs.predictedDisplayTime;
                vli.space = space;
                XrViewState vs = {XR_TYPE_VIEW_STATE};
                uint32_t nOut = 0;
                XrView views[2] = {};
                views[0].type = XR_TYPE_VIEW;
                views[1].type = XR_TYPE_VIEW;
                p_xrLocateViews(session, &vli, &vs, 2, &nOut, views);

                XrCompositionLayerProjectionView pv[2] = {};
                for (uint32_t e = 0; e < nOut && e < 2; e++)
                {
                    pv[e].type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
                    pv[e].pose = views[e].pose;
                    pv[e].fov = views[e].fov;
                    pv[e].subImage.swapchain = sc;
                    pv[e].subImage.imageArrayIndex = e;
                    pv[e].subImage.imageRect.extent.width = (int32_t)swci.width;
                    pv[e].subImage.imageRect.extent.height = (int32_t)swci.height;
                }
                XrCompositionLayerProjection proj = {XR_TYPE_COMPOSITION_LAYER_PROJECTION};
                proj.space = space;
                proj.viewCount = nOut < 2 ? nOut : 2;
                proj.views = pv;
                const XrCompositionLayerBaseHeader* layers[1] = {(const XrCompositionLayerBaseHeader*)&proj};
                XrFrameEndInfo fei = {XR_TYPE_FRAME_END_INFO};
                fei.displayTime = fs.predictedDisplayTime;
                fei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
                fei.layerCount = 1;
                fei.layers = layers;
                r = p_xrEndFrame(session, &fei);
                if (XR_FAILED(r))
                    endFail++;
                else
                    submitted = 1;
            }
        }
        else
        {
            XrFrameEndInfo fei = {XR_TYPE_FRAME_END_INFO};
            fei.displayTime = fs.predictedDisplayTime;
            fei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
            fei.layerCount = 0;
            fei.layers = NULL;
            p_xrEndFrame(session, &fei);
        }
        frames++;

        if (now - tLastReport >= 1000.0)
        {
            int32_t cur = state;
            printf("  [%7.1f ms] frames=%d submitted=%d endFail=%d !shouldRender=%d state=%s\n",
                   now - t0, frames, frames - notRender, endFail, notRender, st_name(cur));
            tLastReport = now;
        }
        if (now - t0 > seconds * 1000.0)
            break;
    }

done:
    printf("\n--- summary ---\n");
    printf("frames=%d  wall=%.1f s  avg interval=%.2f ms (%.1f fps)\n", frames, (now_ms() - t0) / 1000.0,
           frames > 2 ? sumDt / (frames - 2) : 0.0, frames > 2 ? (frames - 2) * 1000.0 / sumDt : 0.0);
    printf("xrEndFrame failures=%d, frames where shouldRender==0: %d\n", endFail, notRender);
    printf("states seen:");
    for (int i = 0; i < 10; i++)
        if (stateSeen[i])
            printf(" %s", st_name(i));
    printf("\n");
    if (!stateSeen[XR_SESSION_STATE_VISIBLE] && !stateSeen[XR_SESSION_STATE_FOCUSED])
        printf("!! the session never reached VISIBLE/FOCUSED - the compositor is NOT showing us\n");
    return 0;
}
