#include <windows.h>
#include <math.h>
#include <float.h>
#include <stdio.h>
#include "pukevr_head.h"
#include "uipipe_head.h"
struct CenterVector { double x, y, z; };
struct CenterPixel { double x, y; };
struct CenterRotator { double pitch, yaw, roll; };
using CenterDeproject = bool (*)(void*, const CenterPixel*, CenterVector*, CenterVector*);
using CenterView = void (*)(void*, CenterVector*, CenterRotator*);
static CenterDeproject centerOriginal = nullptr;
static CenterView centerView = nullptr;
static PvrHeadFrame* centerHead = nullptr;
static HANDLE centerMap = nullptr;
static bool center_query(void* controller, const CenterPixel* pixel, CenterVector* origin, CenterVector* direction)
{
    uint32_t mode = 0;
    PvrHeadFrame head;
    if (!controller || !pixel || !origin || !direction || GetFileAttributesW(L"B:/vr demon/out/scene_gaze_on") == INVALID_FILE_ATTRIBUTES || !centerHead || !pvr_mode_read(centerHead, &mode) || !mode ||
        !pvr_head_read(centerHead, &head) || !head.valid)
        return centerOriginal(controller, pixel, origin, direction);
    const double age = GetTickCount64() / 1000.0 - head.time_s;
    if (!(age >= -0.25 && age <= PVR_HEAD_STALE_S))
        return centerOriginal(controller, pixel, origin, direction);
    CenterRotator rotation = {};
    CenterVector location = {};
    centerView(controller, &location, &rotation);
    if (!_finite(rotation.pitch) || !_finite(rotation.yaw) ||
        !_finite(location.x) || !_finite(location.y) || !_finite(location.z))
        return centerOriginal(controller, pixel, origin, direction);
    const double pitch = rotation.pitch * 0.017453292519943295;
    const double yaw = rotation.yaw * 0.017453292519943295;
    *origin = location;
    *direction = {cos(pitch) * cos(yaw), cos(pitch) * sin(yaw), sin(pitch)};
    static ULONGLONG lastLog = 0;
    const ULONGLONG now = GetTickCount64();
    if (now - lastLog >= 1000) {
        lastLog = now;
        FILE* stream = nullptr;
        fopen_s(&stream, "B:/vr demon/log/scene_gaze.log", "a");
        if (stream) {
            fprintf(stream, "center query P=%.2f Y=%.2f oldPixel=(%.0f,%.0f)\n", rotation.pitch, rotation.yaw, pixel->x, pixel->y);
            fclose(stream);
        }
    }
    return true;
}
static DWORD WINAPI install_center(void*)
{
    BYTE* base = (BYTE*)GetModuleHandleW(nullptr);
    BYTE* callSite = base + 0x2C7B68D;
    const BYTE expected[] = {0xE8,0xDE,0x05,0xC0,0xFF,0x3C,0x01};
    const bool originalCall = memcmp(callSite, expected, sizeof(expected)) == 0;
    if (!originalCall) {
        if (*callSite != 0xE8) return 1;
        BYTE* priorRelay = callSite + 5 + *(INT32*)(callSite + 1);
        if (priorRelay[0] != 0xff || priorRelay[1] != 0x25) return 1;
        HMODULE owner = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            (LPCWSTR)*(void**)(priorRelay + 6), &owner) || owner != GetModuleHandleW(L"scene_gaze.dll")) return 1;
    }
    BYTE* viewEntry = base + 0x2C7CA40;
    if (*viewEntry != 0xE9 || !GetModuleHandleW(L"pukevr.dll")) return 2;
    if (!pvr_head_attach(&centerMap, &centerHead)) return 3;
    centerOriginal = (CenterDeproject)(base + 0x287BC70);
    centerView = (CenterView)viewEntry;
    BYTE* relay = nullptr;
    const uintptr_t start = ((uintptr_t)callSite + 65535) & ~uintptr_t(65535);
    for (uintptr_t offset = 0; offset < 0x70000000; offset += 65536) {
        relay = (BYTE*)VirtualAlloc((void*)(start + offset), 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (relay) break;
    }
    if (!relay) return 4;
    relay[0] = 0xff; relay[1] = 0x25;
    *(DWORD*)(relay + 2) = 0;
    *(void**)(relay + 6) = (void*)&center_query;
    DWORD protection = 0;
    if (!VirtualProtect(callSite, 5, PAGE_EXECUTE_READWRITE, &protection)) return 5;
    BYTE replacement[5] = {0xe8};
    *(INT32*)(replacement + 1) = (INT32)(relay - callSite - 5);
    FlushInstructionCache(GetCurrentProcess(), relay, 14);
    memcpy(callSite, replacement, 5);
    FlushInstructionCache(GetCurrentProcess(), callSite, 5);
    VirtualProtect(callSite, 5, protection, &protection);
    FILE* stream = nullptr;
    fopen_s(&stream, "B:/vr demon/log/scene_gaze.log", "a");
    if (stream) { fputs("installed: screen-hit channel uses corrected camera center in gameplay\n", stream); fclose(stream); }
    return 0;
}
BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(instance);
        HANDLE worker = CreateThread(nullptr, 0, install_center, nullptr, 0, nullptr);
        if (worker) CloseHandle(worker);
    }
    return TRUE;
}

