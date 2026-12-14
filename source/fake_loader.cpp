// fake_loader.cpp -- fault-injection OpenXR loader used only to prove the
// "no runtime reachable" path of xr_present on a machine where a runtime IS
// running.  It behaves exactly like the real loader with a registered runtime
// that is not running: extension enumeration succeeds (44 extensions), and
// xrCreateInstance returns XR_ERROR_RUNTIME_FAILURE (-2).
//
// It is never used by the product binaries.  Build it into a directory next to a
// copy of xrpresent_test.exe so that xr_present's "loader next to the executable"
// lookup picks it up:
//     cl /nologo /O2 /MT /LD fake_loader.cpp /link /OUT:out\openxr_loader.dll
//
// Nothing here touches the machine configuration; deleting the DLL undoes it.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cstdint>
#include <cstring>

namespace {

typedef int32_t XrResult;

// Same calling convention tag the OpenXR headers use on Windows (x64 ignores it).
#define XRAPI_CALL __stdcall

const XrResult kSuccess            = 0;
const XrResult kRuntimeFailure     = -2;
const XrResult kFunctionUnsupported = -7;

// Layout-compatible with XrExtensionProperties (type, next, name[128], version).
struct ExtProps {
    int32_t type;
    void*   next;
    char    extensionName[128];
    uint32_t extensionVersion;
};

const char* kExtensions[] = {
    "XR_KHR_D3D11_enable",
    "XR_KHR_D3D12_enable",
    "XR_KHR_composition_layer_depth",
    "XR_KHR_win32_convert_performance_counter_time",
};
const uint32_t kExtensionCount = sizeof(kExtensions) / sizeof(kExtensions[0]);

XrResult XRAPI_CALL FakeEnumExtensions(const char* layerName, uint32_t count,
                                       uint32_t* outCount, ExtProps* props)
{
    (void)layerName;
    if (!outCount) return -1;
    if (!props) {
        *outCount = kExtensionCount;
        return kSuccess;
    }
    if (count < kExtensionCount) return -11;   // XR_ERROR_SIZE_INSUFFICIENT
    for (uint32_t i = 0; i < kExtensionCount; ++i) {
        props[i].type = 2;                     // XR_TYPE_EXTENSION_PROPERTIES
        props[i].next = nullptr;
        memset(props[i].extensionName, 0, sizeof(props[i].extensionName));
        strncpy_s(props[i].extensionName, sizeof(props[i].extensionName), kExtensions[i], _TRUNCATE);
        props[i].extensionVersion = 1;
    }
    *outCount = kExtensionCount;
    return kSuccess;
}

XrResult XRAPI_CALL FakeCreateInstance(const void* createInfo, void** instance)
{
    (void)createInfo;
    if (instance) *instance = nullptr;
    // Exactly what the real loader returned on this machine before SteamVR was up.
    return kRuntimeFailure;
}

XrResult XRAPI_CALL FakeGetInstanceProcAddr(void* instance, const char* name, void** fn)
{
    (void)instance;
    if (!name || !fn) return -1;
    *fn = nullptr;
    if (strcmp(name, "xrEnumerateInstanceExtensionProperties") == 0) {
        *fn = reinterpret_cast<void*>(&FakeEnumExtensions);
        return kSuccess;
    }
    if (strcmp(name, "xrCreateInstance") == 0) {
        *fn = reinterpret_cast<void*>(&FakeCreateInstance);
        return kSuccess;
    }
    return kFunctionUnsupported;
}

} // anonymous namespace

// The exported symbol itself must have the real xrGetInstanceProcAddr ABI: the
// caller does GetProcAddress("xrGetInstanceProcAddr") and calls the result.
extern "C" __declspec(dllexport) XrResult XRAPI_CALL
xrGetInstanceProcAddr(void* instance, const char* name, void** fn)
{
    return FakeGetInstanceProcAddr(instance, name, fn);
}
