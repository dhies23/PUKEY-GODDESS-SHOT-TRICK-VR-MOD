// xrprobe.exe - OpenXR runtime probe for this machine.
//
// Answers, without touching the game:
//   * can a plain process reach an OpenXR runtime here?
//   * which system / form factor / eye resolution / blend modes are reported?
//   * do the D3D11 and D3D12 graphics bindings work (this decides how we feed the HMD)?
//   * can we create a session, submit a real projection-layer frame, and shut down?
//
// The submitted frame is left=red / right=green at the runtime's recommended eye
// resolution, so "it works" is also directly visible in the headset.

#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_D3D11
#define XR_USE_GRAPHICS_API_D3D12
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <d3d11.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")

#define XR_FUNCS(X)                          \
    X(xrGetSystem)                           \
    X(xrGetSystemProperties)                 \
    X(xrEnumerateViewConfigurationViews)     \
    X(xrEnumerateEnvironmentBlendModes)      \
    X(xrEnumerateSwapchainFormats)           \
    X(xrCreateSession)                       \
    X(xrDestroySession)                      \
    X(xrBeginSession)                        \
    X(xrCreateReferenceSpace)                \
    X(xrCreateSwapchain)                     \
    X(xrDestroySwapchain)                    \
    X(xrEnumerateSwapchainImages)            \
    X(xrAcquireSwapchainImage)               \
    X(xrWaitSwapchainImage)                  \
    X(xrReleaseSwapchainImage)               \
    X(xrLocateViews)                         \
    X(xrBeginFrame)                          \
    X(xrWaitFrame)                           \
    X(xrEndFrame)                            \
    X(xrPollEvent)                           \
    X(xrGetD3D11GraphicsRequirementsKHR)     \
    X(xrGetD3D12GraphicsRequirementsKHR)

#define XR_DECL(name) static PFN_##name p_##name;
XR_FUNCS(XR_DECL)
#undef XR_DECL

typedef XrResult(XRAPI_PTR* PFN_getproc)(XrInstance, const char*, PFN_xrVoidFunction*);

static int bail(const char* what, XrResult r)
{
    printf("  !! %s -> %d %s\n", what, (int)r, r == XR_ERROR_RUNTIME_UNAVAILABLE
                                                  ? "(runtime not running)"
                                                  : "");
    return 1;
}

static const char* fmt_str(int64_t f)
{
    switch (f)
    {
    case DXGI_FORMAT_R8G8B8A8_UNORM: return "R8G8B8A8_UNORM";
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return "R8G8B8A8_UNORM_SRGB";
    case DXGI_FORMAT_B8G8R8A8_UNORM: return "B8G8R8A8_UNORM";
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: return "B8G8R8A8_UNORM_SRGB";
    case DXGI_FORMAT_R16G16B16A16_FLOAT: return "R16G16B16A16_FLOAT";
    case DXGI_FORMAT_R10G10B10A2_UNORM: return "R10G10B10A2_UNORM";
    case DXGI_FORMAT_D32_FLOAT: return "D32_FLOAT";
    case DXGI_FORMAT_D24_UNORM_S8_UINT: return "D24_UNORM_S8_UINT";
    case DXGI_FORMAT_D16_UNORM: return "D16_UNORM";
    default: return "(other)";
    }
}

static void print_state(int32_t s)
{
    const char* n = "?";
    switch (s)
    {
    case XR_SESSION_STATE_UNKNOWN: n = "UNKNOWN"; break;
    case XR_SESSION_STATE_IDLE: n = "IDLE"; break;
    case XR_SESSION_STATE_READY: n = "READY"; break;
    case XR_SESSION_STATE_SYNCHRONIZED: n = "SYNCHRONIZED"; break;
    case XR_SESSION_STATE_VISIBLE: n = "VISIBLE"; break;
    case XR_SESSION_STATE_FOCUSED: n = "FOCUSED"; break;
    case XR_SESSION_STATE_STOPPING: n = "STOPPING"; break;
    case XR_SESSION_STATE_LOSS_PENDING: n = "LOSS_PENDING"; break;
    case XR_SESSION_STATE_EXITING: n = "EXITING"; break;
    }
    printf("  session state -> %s\n", n);
}

int main()
{
    SetConsoleOutputCP(65001);
    printf("=== OpenXR probe ===\n");

    const char* dllPaths[] = {
        "B:\\vr demon\\build\\openxr_loader.dll",
        "K:\\steam\\steamapps\\common\\SteamVR\\bin\\win64\\openxr_loader.dll",
        "K:\\vr demon\\UE_5.8\\Engine\\Binaries\\ThirdParty\\OpenXR\\win64\\openxr_loader.dll",
    };
    HMODULE loader = NULL;
    for (int i = 0; i < 3 && !loader; i++)
    {
        loader = LoadLibraryA(dllPaths[i]);
        printf("loader %-72s %s\n", dllPaths[i], loader ? "ok" : "no");
    }
    if (!loader)
        return 1;

    PFN_getproc getproc = (PFN_getproc)GetProcAddress(loader, "xrGetInstanceProcAddr");
    if (!getproc)
    {
        printf("loader has no xrGetInstanceProcAddr\n");
        return 1;
    }

    // ---- available extensions --------------------------------------------------
    typedef XrResult(XRAPI_PTR * PFN_enumExt)(const char*, uint32_t, uint32_t*, XrExtensionProperties*);
    PFN_enumExt enumExt = NULL;
    getproc(XR_NULL_HANDLE, "xrEnumerateInstanceExtensionProperties", (PFN_xrVoidFunction*)&enumExt);
    if (!enumExt)
    {
        printf("loader has no xrEnumerateInstanceExtensionProperties\n");
        return 1;
    }

    uint32_t extCount = 0;
    enumExt(NULL, 0, &extCount, NULL);
    XrExtensionProperties* exts = (XrExtensionProperties*)calloc(extCount, sizeof(XrExtensionProperties));
    for (uint32_t i = 0; i < extCount; i++)
        exts[i].type = XR_TYPE_EXTENSION_PROPERTIES;
    enumExt(NULL, extCount, &extCount, exts);

    printf("\nextensions (%u):\n", extCount);
    int haveD3D11 = 0, haveD3D12 = 0;
    for (uint32_t i = 0; i < extCount; i++)
    {
        printf("  %s\n", exts[i].extensionName);
        if (!strcmp(exts[i].extensionName, XR_KHR_D3D11_ENABLE_EXTENSION_NAME)) haveD3D11 = 1;
        if (!strcmp(exts[i].extensionName, XR_KHR_D3D12_ENABLE_EXTENSION_NAME)) haveD3D12 = 1;
    }
    printf("  -> D3D11 %s / D3D12 %s\n", haveD3D11 ? "yes" : "NO", haveD3D12 ? "yes" : "NO");
    free(exts);

    const char* reqExts[2];
    uint32_t nReq = 0;
    if (haveD3D11) reqExts[nReq++] = XR_KHR_D3D11_ENABLE_EXTENSION_NAME;
    if (haveD3D12) reqExts[nReq++] = XR_KHR_D3D12_ENABLE_EXTENSION_NAME;

    XrApplicationInfo app = {};
    strcpy_s(app.applicationName, sizeof(app.applicationName), "pukevr-probe");
    strcpy_s(app.engineName, sizeof(app.engineName), "pukevr-inject");
    app.applicationVersion = 1;
    app.apiVersion = XR_API_VERSION_1_0;

    XrInstanceCreateInfo ci = {XR_TYPE_INSTANCE_CREATE_INFO};
    ci.applicationInfo = app;
    ci.enabledExtensionCount = nReq;
    ci.enabledExtensionNames = reqExts;

    PFN_xrCreateInstance createInstance = NULL;
    getproc(XR_NULL_HANDLE, "xrCreateInstance", (PFN_xrVoidFunction*)&createInstance);
    XrInstance inst = XR_NULL_HANDLE;
    XrResult r = createInstance(&ci, &inst);
    if (XR_FAILED(r))
        return bail("xrCreateInstance", r);

    PFN_xrGetInstanceProperties getProps = NULL;
    getproc(XR_NULL_HANDLE, "xrGetInstanceProperties", (PFN_xrVoidFunction*)&getProps);
    XrInstanceProperties ip = {XR_TYPE_INSTANCE_PROPERTIES};
    if (getProps)
    {
        getProps(inst, &ip);
        printf("\nruntime: %s  %u.%u.%u\n", ip.runtimeName, XR_VERSION_MAJOR(ip.runtimeVersion),
               XR_VERSION_MINOR(ip.runtimeVersion), XR_VERSION_PATCH(ip.runtimeVersion));
    }

    int missing = 0;
#define XR_LOAD(name)                                                   \
    do {                                                                \
        r = getproc(inst, #name, (PFN_xrVoidFunction*)&p_##name);       \
        if (XR_FAILED(r) || !p_##name) {                                \
            printf("  !! missing %s (%d)\n", #name, (int)r);            \
            missing++;                                                  \
        }                                                               \
    } while (0);
    XR_FUNCS(XR_LOAD)
#undef XR_LOAD
    if (missing)
        printf("  (%d entry points missing)\n", missing);

    // ---- system ----------------------------------------------------------------
    XrSystemGetInfo sgi = {XR_TYPE_SYSTEM_GET_INFO};
    sgi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    XrSystemId sys = XR_NULL_SYSTEM_ID;
    r = p_xrGetSystem(inst, &sgi, &sys);
    if (XR_FAILED(r))
        return bail("xrGetSystem", r);

    XrSystemProperties sp = {XR_TYPE_SYSTEM_PROPERTIES};
    p_xrGetSystemProperties(inst, sys, &sp);
    printf("\nsystem 0x%llx  name=%s  vendor=%u\n", (unsigned long long)sys, sp.systemName, sp.vendorId);
    printf("  max swapchain  %ux%u\n", sp.graphicsProperties.maxSwapchainImageWidth,
           sp.graphicsProperties.maxSwapchainImageHeight);
    printf("  tracking       orientation=%d position=%d\n", sp.trackingProperties.orientationTracking,
           sp.trackingProperties.positionTracking);

    uint32_t vcCount = 0;
    p_xrEnumerateViewConfigurationViews(inst, sys, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 0, &vcCount, NULL);
    XrViewConfigurationView* vcv = (XrViewConfigurationView*)calloc(vcCount ? vcCount : 1, sizeof(*vcv));
    for (uint32_t i = 0; i < vcCount; i++)
        vcv[i].type = XR_TYPE_VIEW_CONFIGURATION_VIEW;
    p_xrEnumerateViewConfigurationViews(inst, sys, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, vcCount, &vcCount, vcv);
    printf("\nviews: %u\n", vcCount);
    for (uint32_t i = 0; i < vcCount; i++)
        printf("  eye %u recommended %ux%u  max %ux%u  samples %u\n", i, vcv[i].recommendedImageRectWidth,
               vcv[i].recommendedImageRectHeight, vcv[i].maxImageRectWidth, vcv[i].maxImageRectHeight,
               vcv[i].recommendedSwapchainSampleCount);

    uint32_t blendCount = 0;
    p_xrEnumerateEnvironmentBlendModes(inst, sys, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 0, &blendCount, NULL);
    XrEnvironmentBlendMode* bm = (XrEnvironmentBlendMode*)calloc(blendCount ? blendCount : 1, sizeof(*bm));
    p_xrEnumerateEnvironmentBlendModes(inst, sys, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, blendCount,
                                       &blendCount, bm);
    printf("blend modes:");
    for (uint32_t i = 0; i < blendCount; i++)
        printf(" %d", (int)bm[i]);
    printf("   (1 = opaque)\n");

    // ---- graphics requirements -------------------------------------------------
    XrGraphicsRequirementsD3D11KHR gr11 = {XR_TYPE_GRAPHICS_REQUIREMENTS_D3D11_KHR};
    int ok11 = haveD3D11 && p_xrGetD3D11GraphicsRequirementsKHR &&
               XR_SUCCEEDED(p_xrGetD3D11GraphicsRequirementsKHR(inst, sys, &gr11));
    if (ok11)
        printf("\nD3D11 requirement: luid=%08lx:%08lx minFeatureLevel=0x%x\n",
               (unsigned long)gr11.adapterLuid.HighPart, (unsigned long)gr11.adapterLuid.LowPart,
               (unsigned)gr11.minFeatureLevel);

    XrGraphicsRequirementsD3D12KHR gr12 = {XR_TYPE_GRAPHICS_REQUIREMENTS_D3D12_KHR};
    int ok12 = haveD3D12 && p_xrGetD3D12GraphicsRequirementsKHR &&
               XR_SUCCEEDED(p_xrGetD3D12GraphicsRequirementsKHR(inst, sys, &gr12));
    if (ok12)
        printf("D3D12 requirement: luid=%08lx:%08lx minFeatureLevel=0x%x\n",
               (unsigned long)gr12.adapterLuid.HighPart, (unsigned long)gr12.adapterLuid.LowPart,
               (unsigned)gr12.minFeatureLevel);

    // ---- device (D3D11 first: simplest way to prove the whole pipeline) --------
    ID3D11Device* dev11 = NULL;
    ID3D11DeviceContext* ctx11 = NULL;
    if (ok11)
    {
        IDXGIAdapter1* adapter = NULL;
        IDXGIFactory1* fac = NULL;
        if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void**)&fac)))
        {
            for (UINT i = 0;; i++)
            {
                IDXGIAdapter1* a = NULL;
                if (fac->EnumAdapters1(i, &a) == DXGI_ERROR_NOT_FOUND)
                    break;
                DXGI_ADAPTER_DESC1 d = {};
                a->GetDesc1(&d);
                if (d.AdapterLuid.LowPart == gr11.adapterLuid.LowPart &&
                    d.AdapterLuid.HighPart == gr11.adapterLuid.HighPart)
                {
                    adapter = a;
                    printf("\nadapter: %ls  (%llu MB)\n", d.Description,
                           (unsigned long long)(d.DedicatedVideoMemory >> 20));
                    break;
                }
                a->Release();
            }
            fac->Release();
        }
        D3D_FEATURE_LEVEL fl[] = {D3D_FEATURE_LEVEL_12_1, D3D_FEATURE_LEVEL_12_0, D3D_FEATURE_LEVEL_11_1,
                                  D3D_FEATURE_LEVEL_11_0};
        D3D_FEATURE_LEVEL got = D3D_FEATURE_LEVEL_11_0;
        HRESULT hr = D3D11CreateDevice(adapter, adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE,
                                       NULL, 0, fl, 4, D3D11_SDK_VERSION, &dev11, &got, &ctx11);
        printf("D3D11CreateDevice hr=0x%08lx featureLevel=0x%x\n", (unsigned long)hr, (unsigned)got);
        if (adapter)
            adapter->Release();
        if (FAILED(hr))
            ok11 = 0;
    }
    if (!ok11)
    {
        printf("\nno D3D11 path available - stopping before session.\n");
        return 0;
    }

    // ---- session ---------------------------------------------------------------
    XrGraphicsBindingD3D11KHR bind11 = {XR_TYPE_GRAPHICS_BINDING_D3D11_KHR};
    bind11.device = dev11;
    XrSessionCreateInfo sci = {XR_TYPE_SESSION_CREATE_INFO};
    sci.next = &bind11;
    sci.systemId = sys;
    XrSession session = XR_NULL_HANDLE;
    r = p_xrCreateSession(inst, &sci, &session);
    if (XR_FAILED(r))
        return bail("xrCreateSession(D3D11)", r);
    printf("\nsession created\n");

    // wait for READY, then begin
    int begun = 0;
    ULONGLONG t0 = GetTickCount64();
    while (GetTickCount64() - t0 < 8000 && !begun)
    {
        XrEventDataBuffer ev = {XR_TYPE_EVENT_DATA_BUFFER};
        XrResult er = p_xrPollEvent(inst, &ev);
        if (er == XR_EVENT_UNAVAILABLE)
        {
            Sleep(20);
            continue;
        }
        if (XR_FAILED(er))
            break;
        if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED)
        {
            const XrEventDataSessionStateChanged* sc = (const XrEventDataSessionStateChanged*)&ev;
            print_state(sc->state);
            if ((sc->state == XR_SESSION_STATE_READY || sc->state == XR_SESSION_STATE_SYNCHRONIZED ||
                 sc->state == XR_SESSION_STATE_VISIBLE || sc->state == XR_SESSION_STATE_FOCUSED))
            {
                XrSessionBeginInfo sbi = {XR_TYPE_SESSION_BEGIN_INFO};
                sbi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                r = p_xrBeginSession(session, &sbi);
                printf("  xrBeginSession -> %d\n", (int)r);
                if (XR_SUCCEEDED(r))
                    begun = 1;
            }
        }
    }
    if (!begun)
    {
        printf("\nsession never became READY - is the headset awake and SteamVR running?\n");
        p_xrDestroySession(session);
        return 0;
    }

    // ---- space, swapchain ------------------------------------------------------
    XrReferenceSpaceCreateInfo rsci = {XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    rsci.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    rsci.poseInReferenceSpace.orientation.w = 1.0f;
    XrSpace space = XR_NULL_HANDLE;
    r = p_xrCreateReferenceSpace(session, &rsci, &space);
    if (XR_FAILED(r))
        return bail("xrCreateReferenceSpace", r);

    uint32_t fmtCount = 0;
    p_xrEnumerateSwapchainFormats(session, 0, &fmtCount, NULL);
    int64_t* fmts = (int64_t*)calloc(fmtCount ? fmtCount : 1, sizeof(int64_t));
    p_xrEnumerateSwapchainFormats(session, fmtCount, &fmtCount, fmts);
    printf("\nswapchain formats (%u):", fmtCount);
    for (uint32_t i = 0; i < fmtCount; i++)
        printf(" %s", fmt_str(fmts[i]));
    printf("\n");

    int64_t chosen = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    int found = 0;
    for (uint32_t i = 0; i < fmtCount; i++)
        if (fmts[i] == chosen)
            found = 1;
    if (!found)
        chosen = fmtCount ? fmts[0] : (int64_t)DXGI_FORMAT_R8G8B8A8_UNORM;
    printf("chosen: %s\n", fmt_str(chosen));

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
    r = p_xrCreateSwapchain(session, &swci, &sc);
    if (XR_FAILED(r))
        return bail("xrCreateSwapchain", r);

    uint32_t imgCount = 0;
    p_xrEnumerateSwapchainImages(sc, 0, &imgCount, NULL);
    XrSwapchainImageD3D11KHR* imgs = (XrSwapchainImageD3D11KHR*)calloc(imgCount, sizeof(XrSwapchainImageD3D11KHR));
    for (uint32_t i = 0; i < imgCount; i++)
        imgs[i].type = XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR;
    p_xrEnumerateSwapchainImages(sc, imgCount, &imgCount, (XrSwapchainImageBaseHeader*)imgs);
    printf("swapchain images: %u\n", imgCount);

    // ---- one frame -------------------------------------------------------------
    XrFrameWaitInfo fwi = {XR_TYPE_FRAME_WAIT_INFO};
    XrFrameState fs = {XR_TYPE_FRAME_STATE};
    r = p_xrWaitFrame(session, &fwi, &fs);
    XrFrameBeginInfo fbi = {XR_TYPE_FRAME_BEGIN_INFO};
    p_xrBeginFrame(session, &fbi);
    printf("xrWaitFrame r=%d t=%llu shouldRender=%d\n", (int)r, (unsigned long long)fs.predictedDisplayTime,
           (int)fs.shouldRender);

    uint32_t idx = 0;
    XrSwapchainImageAcquireInfo acqi = {XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    r = p_xrAcquireSwapchainImage(sc, &acqi, &idx);
    XrSwapchainImageWaitInfo waiti = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    waiti.timeout = XR_INFINITE_DURATION;
    p_xrWaitSwapchainImage(sc, &waiti);
    for (uint32_t e = 0; e < vcCount; e++)
    {
        D3D11_RENDER_TARGET_VIEW_DESC rtvd = {};
        rtvd.Format = (DXGI_FORMAT)chosen;
        rtvd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
        rtvd.Texture2DArray.MipSlice = 0;
        rtvd.Texture2DArray.FirstArraySlice = e;
        rtvd.Texture2DArray.ArraySize = 1;
        ID3D11RenderTargetView* rtv = NULL;
        if (SUCCEEDED(dev11->CreateRenderTargetView(imgs[idx].texture, &rtvd, &rtv)))
        {
            float col[4] = {e == 0 ? 0.7f : 0.0f, e == 0 ? 0.0f : 0.7f, 0.1f, 1.0f};
            ctx11->ClearRenderTargetView(rtv, col);
            rtv->Release();
        }
    }
    ctx11->Flush();
    XrSwapchainImageReleaseInfo reli = {XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    r = p_xrReleaseSwapchainImage(sc, &reli);
    printf("image acquire/clear/release: r=%d\n", (int)r);

    XrViewLocateInfo vli = {XR_TYPE_VIEW_LOCATE_INFO};
    vli.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    vli.displayTime = fs.predictedDisplayTime;
    vli.space = space;
    XrViewState vs = {XR_TYPE_VIEW_STATE};
    uint32_t viewCountOut = 0;
    XrView* views = (XrView*)calloc(vcCount ? vcCount : 1, sizeof(XrView));
    for (uint32_t i = 0; i < vcCount; i++)
        views[i].type = XR_TYPE_VIEW;
    r = p_xrLocateViews(session, &vli, &vs, vcCount, &viewCountOut, views);
    printf("xrLocateViews r=%d flags=0x%llx views=%u\n", (int)r, (unsigned long long)vs.viewStateFlags,
           viewCountOut);
    for (uint32_t i = 0; i < viewCountOut; i++)
    {
        const XrPosef* p = &views[i].pose;
        printf("  eye %u pos(%.3f %.3f %.3f) quat(%.3f %.3f %.3f %.3f)\n", i, p->position.x, p->position.y,
               p->position.z, p->orientation.x, p->orientation.y, p->orientation.z, p->orientation.w);
        printf("          fov L%.3f R%.3f U%.3f D%.3f\n", views[i].fov.angleLeft, views[i].fov.angleRight,
               views[i].fov.angleUp, views[i].fov.angleDown);
    }

    XrCompositionLayerProjectionView pv[2] = {};
    for (uint32_t e = 0; e < vcCount && e < 2; e++)
    {
        pv[e].type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
        pv[e].pose = views[e].pose;
        pv[e].fov = views[e].fov;
        pv[e].subImage.swapchain = sc;
        pv[e].subImage.imageArrayIndex = e;
        pv[e].subImage.imageRect.offset.x = 0;
        pv[e].subImage.imageRect.offset.y = 0;
        pv[e].subImage.imageRect.extent.width = (int32_t)swci.width;
        pv[e].subImage.imageRect.extent.height = (int32_t)swci.height;
    }
    XrCompositionLayerProjection proj = {XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    proj.space = space;
    proj.viewCount = vcCount < 2 ? vcCount : 2;
    proj.views = pv;
    const XrCompositionLayerBaseHeader* layers[1] = {(const XrCompositionLayerBaseHeader*)&proj};
    XrFrameEndInfo fei = {XR_TYPE_FRAME_END_INFO};
    fei.displayTime = fs.predictedDisplayTime;
    fei.environmentBlendMode = blendCount ? bm[0] : XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    fei.layerCount = 1;
    fei.layers = layers;
    r = p_xrEndFrame(session, &fei);
    printf("xrEndFrame r=%d%s\n", (int)r, XR_SUCCEEDED(r) ? "   <-- real frame submitted" : "");

    printf("\nshutting down\n");
    p_xrDestroySwapchain(sc);
    p_xrDestroySession(session);
    return 0;
}
