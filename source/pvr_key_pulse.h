#pragma once
#include <windows.h>

// Window-local pulses: no global SendInput, focus change, or render-thread sleep.
// Keep down/up on separate engine frames, and serialize rapid presses per key.
static const ULONGLONG PVR_KEY_HOLD_MS = 100;
static const ULONGLONG PVR_KEY_GAP_MS = 40;
struct PvrKeyPulse { HWND target; ULONGLONG due; unsigned pending; bool down; };
static PvrKeyPulse g_pvrKeys[256] = {};
inline bool PvrPostKey(HWND target, WORD vk, bool down)
{
    if (!target || !IsWindow(target)) return false;
    LPARAM lp = 1 | (static_cast<LPARAM>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC)) << 16);
    if (!down) lp |= (1LL << 30) | (1LL << 31);
    return PostMessageW(target, down ? WM_KEYDOWN : WM_KEYUP, vk, lp) != 0;
}
inline void PvrPumpKeys(ULONGLONG now = GetTickCount64())
{
    for (unsigned vk = 0; vk < 256; ++vk) {
        PvrKeyPulse& p = g_pvrKeys[vk];
        if (!p.target) continue;
        if (!IsWindow(p.target)) { p = {}; continue; }
        if (now < p.due) continue;
        if (p.down) {
            PvrPostKey(p.target, (WORD)vk, false);
            p.down = false;
            p.due = now + PVR_KEY_GAP_MS;
        } else if (p.pending) {
            --p.pending;
            p.down = PvrPostKey(p.target, (WORD)vk, true);
            p.due = now + PVR_KEY_HOLD_MS;
        }
    }
}
inline void PvrQueueKey(WORD vk, HWND target)
{
    if (vk >= 256 || !target || !IsWindow(target)) return;
    PvrKeyPulse& p = g_pvrKeys[vk];
    if (p.target != target) {
        if (p.down) PvrPostKey(p.target, vk, false);
        p = {}; p.target = target;
    }
    if (p.pending < 4) ++p.pending;
    PvrPumpKeys();
}
inline void PvrReleaseKeys()
{
    for (unsigned vk = 0; vk < 256; ++vk) {
        if (g_pvrKeys[vk].down) PvrPostKey(g_pvrKeys[vk].target, (WORD)vk, false);
        g_pvrKeys[vk] = {};
    }
}
