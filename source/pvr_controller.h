#include "pvr_paths.h"
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <stdio.h>
#include <math.h>
#include <openxr/openxr.h>
#include "pvr_key_pulse.h"
#include "frame_controls.h"
#include "vr_tracking.h"

struct PvrControllerManager
{
    XrActionSet actionSet;
    XrAction    aimPoseAction;
    XrAction    triggerAction;
    XrAction    thumbstickAction;
    XrAction    buttonAAction;   // A / X
    XrAction    buttonBAction;   // B / Y
    XrAction    navUpAction;     // Y (right) / dpad up (left, mirrored)
    XrAction    navDownAction;   // X (right) / dpad down (left, mirrored)
    XrAction    hapticAction, gripAnalog, gripClick, padTouch, stickClick, settings;

    // one-shot button navigation edges, refreshed by every PvrPollControllers call
    bool        navUpClicked[2];
    bool        navDownClicked[2];
    bool        lastNavUp[2];
    bool        lastNavDown[2];

    XrPath      handPath[2];       // 0: left, 1: right
    XrSpace     aimSpace[2];       // 0: left, 1: right
    bool        ready;

    // Per-frame polled state
    bool        hasAim;
    int         activeHand;        // 1 = right, 0 = left, -1 = none
    bool        aimValid[2];
    bool        aimTracked[2];
    XrPosef     aimPose[2];
    float       triggerValue[2];
    bool handGrip[2];
    bool        triggerDown[2];
    bool        triggerClicked[2];
    bool        lastTriggerDown[2];

    XrVector2f  thumbstick[2];     // 0: left (WASD), 1: right (Nav/Turn)

    bool        buttonADown[2];
    bool        buttonAClicked[2];
    bool        lastButtonADown[2];

    bool        buttonBDown[2];
    bool        buttonBClicked[2];
    bool        lastButtonBDown[2];

    // Thumbstick D-pad / Nav tracking for discrete menu selection
    bool        stickUpPressed[2];
    bool        stickDownPressed[2];
    bool        stickLeftPressed[2];
    bool        stickRightPressed[2];

    // Ray in world (STAGE) space
    double      rayOrigin[3];
    double      rayDir[3];

    // Current WASD state being held down
    bool        keyHoldingW;
    bool        keyHoldingA;
    bool        keyHoldingS;
    bool        keyHoldingD;

    // ---- diagnostics: did the runtime actually bind anything to us? ----------
    // Without these two it is impossible to tell "the player did not push the stick"
    // from "no interaction profile matched, so every action is inactive".
    uint32_t    actMask;        // bit0..1 trigger L/R, 2..3 stick L/R, 4..5 A, 6..7 B, 8..9 pose
    int         lastSyncResult; // XrResult of the last xrSyncActions
    int         suggestCount;
    char        suggestLog[256];// "index=0, touch=0, simple=-14" style summary
};

static PvrControllerManager g_pvrCtrl = {};

// Helper to simulate keyboard key press / release.  When a target window is given the
// key is ALSO posted straight to it: SendInput follows the OS focus, and while the VR
// presenter owns the foreground the game would never see the keystroke.
inline void PvrSetKey(WORD vk, bool down, bool& currentState, HWND targetHwnd = nullptr)
{
    if (down == currentState) return;
    currentState = down;

    const UINT sc = static_cast<UINT>(MapVirtualKeyA(vk, MAPVK_VK_TO_VSC));
    if (targetHwnd && IsWindow(targetHwnd)) {
        LPARAM lp = 1 | (static_cast<LPARAM>(sc) << 16);
        if (!down) lp |= (1LL << 30) | (1LL << 31);
        PostMessageA(targetHwnd, down ? WM_KEYDOWN : WM_KEYUP, vk, lp);
    }

    INPUT inp;
    memset(&inp, 0, sizeof(inp));
    inp.type = INPUT_KEYBOARD;
    inp.ki.wVk = vk;
    inp.ki.wScan = static_cast<WORD>(sc);
    inp.ki.dwFlags = down ? 0 : KEYEVENTF_KEYUP;
    SendInput(1, &inp, sizeof(inp));
}

inline void PvrSendKeyPress(WORD vk, HWND targetHwnd = nullptr)
{
    // The keyboard helper owns confirm when buttons_only is enabled.
    if ((vk == VK_RETURN || vk == VK_UP || vk == VK_DOWN || vk == VK_LEFT || vk == VK_RIGHT) &&
        PvrGetFileAttributes(pvr_path("pad_on")) != INVALID_FILE_ATTRIBUTES &&
        PvrGetFileAttributes(pvr_path("buttons_only")) != INVALID_FILE_ATTRIBUTES) return;
    PvrQueueKey(vk, targetHwnd);
}

// OpenXR function pointers for controllers (selectany allows safe header-only inclusion)
__declspec(selectany) PFN_xrStringToPath                           p_xrStringToPath                           = nullptr;
__declspec(selectany) PFN_xrCreateActionSet                        p_xrCreateActionSet                        = nullptr;
__declspec(selectany) PFN_xrCreateAction                           p_xrCreateAction                           = nullptr;
__declspec(selectany) PFN_xrSuggestInteractionProfileBindings      p_xrSuggestInteractionProfileBindings      = nullptr;
__declspec(selectany) PFN_xrAttachSessionActionSets                p_xrAttachSessionActionSets                = nullptr;
__declspec(selectany) PFN_xrCreateActionSpace                      p_xrCreateActionSpace                      = nullptr;
__declspec(selectany) PFN_xrSyncActions                            p_xrSyncActions                            = nullptr;
__declspec(selectany) PFN_xrGetActionStateBoolean                  p_xrGetActionStateBoolean                  = nullptr;
__declspec(selectany) PFN_xrGetActionStateFloat                    p_xrGetActionStateFloat                    = nullptr;
__declspec(selectany) PFN_xrGetActionStateVector2f                 p_xrGetActionStateVector2f                 = nullptr;
__declspec(selectany) PFN_xrGetActionStatePose                     p_xrGetActionStatePose                     = nullptr;
__declspec(selectany) PFN_xrApplyHapticFeedback                    p_xrApplyHapticFeedback                    = nullptr;
__declspec(selectany) PFN_xrGetCurrentInteractionProfile           p_xrGetCurrentInteractionProfile           = nullptr;
__declspec(selectany) PFN_xrPathToString                           p_xrPathToString                           = nullptr;

inline void PvrTriggerHaptic(XrSession session, int hand, float durationSeconds = 0.035f, float amplitude = 0.6f)
{
    if (!g_pvrCtrl.ready || !session || !p_xrApplyHapticFeedback || hand < 0 || hand > 1) return;

    XrHapticVibration vib = { XR_TYPE_HAPTIC_VIBRATION };
    vib.duration = static_cast<XrDuration>(durationSeconds * 1e9);
    vib.frequency = XR_FREQUENCY_UNSPECIFIED;
    vib.amplitude = vrSettings.haptic(amplitude);
    if(vib.amplitude<=0.f)return;

    XrHapticActionInfo hai = { XR_TYPE_HAPTIC_ACTION_INFO };
    hai.action = g_pvrCtrl.hapticAction;
    hai.subactionPath = g_pvrCtrl.handPath[hand];

    p_xrApplyHapticFeedback(session, &hai, reinterpret_cast<const XrHapticBaseHeader*>(&vib));
}

inline XrResult PvrRecordSuggest(XrInstance inst, XrInteractionProfileSuggestedBinding* ipsb)
{
    if (!p_xrSuggestInteractionProfileBindings) return XR_ERROR_FUNCTION_UNSUPPORTED;
    const XrResult r = p_xrSuggestInteractionProfileBindings(inst, ipsb);
    char tmp[48];
    _snprintf_s(tmp, sizeof(tmp), _TRUNCATE, "%s%d",
                g_pvrCtrl.suggestCount ? "," : "", static_cast<int>(r));
    strncat_s(g_pvrCtrl.suggestLog, sizeof(g_pvrCtrl.suggestLog), tmp, _TRUNCATE);
    g_pvrCtrl.suggestCount++;
    return r;
}

// When the keyboard helper owns movement, the keyboard fallback must stay silent:
// both at once would double the movement and fight over the facing.
static __inline int PvrPadMode(void)
{
    static int cached = -1;
    static ULONGLONG at = 0;
    const ULONGLONG now = GetTickCount64();
    if (cached < 0 || (now - at) > 1000ULL)
    {
        at = now;
        cached = (PvrGetFileAttributes(pvr_path("pad_on")) != INVALID_FILE_ATTRIBUTES) ? 1 : 0;
    }
    return cached;
}

#include "universal.h"
inline bool PvrInitControllers(XrInstance inst, XrSession session)
{
    if (!inst || !session || !p_xrStringToPath || !p_xrCreateActionSet || !p_xrCreateAction ||
        !p_xrSuggestInteractionProfileBindings || !p_xrAttachSessionActionSets || !p_xrCreateActionSpace) {
        return false;
    }

    memset(&g_pvrCtrl, 0, sizeof(g_pvrCtrl));
    g_pvrCtrl.activeHand = -1;

    XrResult r;
    r = p_xrStringToPath(inst, "/user/hand/left",  &g_pvrCtrl.handPath[0]);
    if (XR_FAILED(r)) return false;
    r = p_xrStringToPath(inst, "/user/hand/right", &g_pvrCtrl.handPath[1]);
    if (XR_FAILED(r)) return false;

    // 1. Create ActionSet
    XrActionSetCreateInfo asci = { XR_TYPE_ACTION_SET_CREATE_INFO };
    strcpy_s(asci.actionSetName, sizeof(asci.actionSetName), "pukevr_gameplay");
    strcpy_s(asci.localizedActionSetName, sizeof(asci.localizedActionSetName), "PUKEY VR Gameplay");
    asci.priority = 0;
    r = p_xrCreateActionSet(inst, &asci, &g_pvrCtrl.actionSet);
    if (XR_FAILED(r)) return false;

    // 2. Create Actions
    // Pose
    XrActionCreateInfo aci = { XR_TYPE_ACTION_CREATE_INFO };
    aci.actionType = XR_ACTION_TYPE_POSE_INPUT;
    strcpy_s(aci.actionName, sizeof(aci.actionName), "aim_pose");
    strcpy_s(aci.localizedActionName, sizeof(aci.localizedActionName), "Aim Pose");
    aci.countSubactionPaths = 2;
    aci.subactionPaths = g_pvrCtrl.handPath;
    r = p_xrCreateAction(g_pvrCtrl.actionSet, &aci, &g_pvrCtrl.aimPoseAction);
    if (XR_FAILED(r)) return false;

    // Trigger
    memset(&aci, 0, sizeof(aci));
    aci.type = XR_TYPE_ACTION_CREATE_INFO;
    aci.actionType = XR_ACTION_TYPE_FLOAT_INPUT;
    strcpy_s(aci.actionName, sizeof(aci.actionName), "trigger");
    strcpy_s(aci.localizedActionName, sizeof(aci.localizedActionName), "Trigger");
    aci.countSubactionPaths = 2;
    aci.subactionPaths = g_pvrCtrl.handPath;
    r = p_xrCreateAction(g_pvrCtrl.actionSet, &aci, &g_pvrCtrl.triggerAction);
    if (XR_FAILED(r)) return false;

    // Thumbstick (Vector2f)
    memset(&aci, 0, sizeof(aci));
    aci.type = XR_TYPE_ACTION_CREATE_INFO;
    aci.actionType = XR_ACTION_TYPE_VECTOR2F_INPUT;
    strcpy_s(aci.actionName, sizeof(aci.actionName), "thumbstick");
    strcpy_s(aci.localizedActionName, sizeof(aci.localizedActionName), "Thumbstick");
    aci.countSubactionPaths = 2;
    aci.subactionPaths = g_pvrCtrl.handPath;
    r = p_xrCreateAction(g_pvrCtrl.actionSet, &aci, &g_pvrCtrl.thumbstickAction);
    if (XR_FAILED(r)) return false;

    // Button A / X
    memset(&aci, 0, sizeof(aci));
    aci.type = XR_TYPE_ACTION_CREATE_INFO;
    aci.actionType = XR_ACTION_TYPE_BOOLEAN_INPUT;
    strcpy_s(aci.actionName, sizeof(aci.actionName), "button_a");
    strcpy_s(aci.localizedActionName, sizeof(aci.localizedActionName), "Button A or X");
    aci.countSubactionPaths = 2;
    aci.subactionPaths = g_pvrCtrl.handPath;
    r = p_xrCreateAction(g_pvrCtrl.actionSet, &aci, &g_pvrCtrl.buttonAAction);
    if (XR_FAILED(r)) return false;

    // Button B / Y
    memset(&aci, 0, sizeof(aci));
    aci.type = XR_TYPE_ACTION_CREATE_INFO;
    aci.actionType = XR_ACTION_TYPE_BOOLEAN_INPUT;
    strcpy_s(aci.actionName, sizeof(aci.actionName), "button_b");
    strcpy_s(aci.localizedActionName, sizeof(aci.localizedActionName), "Button B or Y");
    aci.countSubactionPaths = 2;
    aci.subactionPaths = g_pvrCtrl.handPath;
    r = p_xrCreateAction(g_pvrCtrl.actionSet, &aci, &g_pvrCtrl.buttonBAction);
    if (XR_FAILED(r)) return false;

    // Button navigation (X/Y on the right controller; the Steam Frame left dpad is
    // mirrored onto these by SteamVR, so this also covers the dpad).
    strcpy_s(aci.actionName, sizeof(aci.actionName), "nav_up");
    strcpy_s(aci.localizedActionName, sizeof(aci.localizedActionName), "Navigate Up");
    aci.countSubactionPaths = 2;
    aci.subactionPaths = g_pvrCtrl.handPath;
    r = p_xrCreateAction(g_pvrCtrl.actionSet, &aci, &g_pvrCtrl.navUpAction);
    if (XR_FAILED(r)) return false;

    strcpy_s(aci.actionName, sizeof(aci.actionName), "nav_down");
    strcpy_s(aci.localizedActionName, sizeof(aci.localizedActionName), "Navigate Down");
    r = p_xrCreateAction(g_pvrCtrl.actionSet, &aci, &g_pvrCtrl.navDownAction);
    if (XR_FAILED(r)) return false;

    // Haptics
    memset(&aci, 0, sizeof(aci));
    aci.type = XR_TYPE_ACTION_CREATE_INFO;
    aci.actionType = XR_ACTION_TYPE_VIBRATION_OUTPUT;
    strcpy_s(aci.actionName, sizeof(aci.actionName), "haptic");
    strcpy_s(aci.localizedActionName, sizeof(aci.localizedActionName), "Haptic Feedback");
    aci.countSubactionPaths = 2;
    aci.subactionPaths = g_pvrCtrl.handPath;
    r = p_xrCreateAction(g_pvrCtrl.actionSet, &aci, &g_pvrCtrl.hapticAction);
    if (XR_FAILED(r)) return false;

    auto extra=[&](XrAction& a,const char* name,XrActionType type=XR_ACTION_TYPE_BOOLEAN_INPUT){
        aci.actionType=type;
        strcpy_s(aci.actionName,name);
        strcpy_s(aci.localizedActionName,name);
        return XR_SUCCEEDED(p_xrCreateAction(g_pvrCtrl.actionSet,&aci,&a));
    };
    universal={};
    if(!extra(g_pvrCtrl.gripAnalog,"grip_value",XR_ACTION_TYPE_FLOAT_INPUT) ||
       !extra(g_pvrCtrl.gripClick,"grip_click") || !extra(g_pvrCtrl.padTouch,"trackpad_touch") ||
       !extra(g_pvrCtrl.stickClick,"stick_press") || !extra(g_pvrCtrl.settings,"settings") ||
       !UniversalBindings(inst)) return false;

    // 4. Attach ActionSet
    XrSessionActionSetsAttachInfo asai = { XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO };
    asai.countActionSets = 1;
    asai.actionSets = &g_pvrCtrl.actionSet;
    r = p_xrAttachSessionActionSets(session, &asai);
    if (XR_FAILED(r)) return false;

    // 5. Create ActionSpaces
    for (int h = 0; h < 2; ++h) {
        XrActionSpaceCreateInfo asci2 = { XR_TYPE_ACTION_SPACE_CREATE_INFO };
        asci2.action = g_pvrCtrl.aimPoseAction;
        asci2.subactionPath = g_pvrCtrl.handPath[h];
        asci2.poseInActionSpace.orientation.w = 1.0f;
        r = p_xrCreateActionSpace(session, &asci2, &g_pvrCtrl.aimSpace[h]);
        if (XR_FAILED(r)) g_pvrCtrl.aimSpace[h] = XR_NULL_HANDLE;
    }

    g_pvrCtrl.ready = true;
    return true;
}

inline void PvrPollControllers(XrSession session, XrSpace baseSpace, XrTime displayTime, PFN_xrLocateSpace pLocateSpace, bool isGameplayMode, HWND targetHwnd = nullptr, bool tableGrips=false, bool tableActive=false, bool allowSheet=true)
{
    // An interrupted calibration keeps its draft, while the cinematic
    // receives the controller buttons just like a normal story sequence.
    const bool sheetInput=allowSheet && vrOptions.open;
    if(!sheetInput)vrOptions.back=false;
    // Clear transient outputs before ALL early returns; retain edge history until sampled.
    for (int h = 0; h < 2; ++h) {
        g_pvrCtrl.triggerClicked[h] = g_pvrCtrl.buttonAClicked[h] = false;
        g_pvrCtrl.buttonBClicked[h] = false;
        g_pvrCtrl.navUpClicked[h] = g_pvrCtrl.navDownClicked[h] = false;
        g_pvrCtrl.triggerValue[h] = 0;
        g_pvrCtrl.handGrip[h]=false;
        g_pvrCtrl.triggerDown[h] = g_pvrCtrl.buttonADown[h] = g_pvrCtrl.buttonBDown[h] = false;
        g_pvrCtrl.thumbstick[h] = {};
        g_pvrCtrl.aimValid[h] = g_pvrCtrl.aimTracked[h] = false;
    }
    g_pvrCtrl.hasAim = false;
    g_pvrCtrl.activeHand = -1;
    if (!g_pvrCtrl.ready || !session || !baseSpace || !p_xrSyncActions || !pLocateSpace) {
        vrTracking.reset();
        universal.onFocusLost();
        frameControls.reset();
        return;
    }

    XrActiveActionSet aas = { g_pvrCtrl.actionSet, XR_NULL_PATH };
    XrActionsSyncInfo asi = { XR_TYPE_ACTIONS_SYNC_INFO };
    asi.countActiveActionSets = 1;
    asi.activeActionSets = &aas;
    const XrResult syncRes = p_xrSyncActions(session, &asi);
    g_pvrCtrl.lastSyncResult = static_cast<int>(syncRes);
    if (syncRes != XR_SUCCESS) {
        vrTracking.reset();
        universal.onFocusLost();
        frameControls.reset();
        PvrReleaseKeys();
        for (int h = 0; h < 2; ++h) {
            g_pvrCtrl.lastTriggerDown[h] = g_pvrCtrl.lastButtonADown[h] = false;
            g_pvrCtrl.lastButtonBDown[h] = false;
            g_pvrCtrl.lastNavUp[h] = g_pvrCtrl.lastNavDown[h] = false;
        }
        return;
    }

    g_pvrCtrl.hasAim = false;
    g_pvrCtrl.activeHand = -1;

    PvrFrameInput frame{};
    const bool physical=PvrReadFrame(frame) &&
        std::isfinite(frame.axes[0]) && std::isfinite(frame.axes[1]) &&
        std::isfinite(frame.axes[2]) && std::isfinite(frame.axes[3]) &&
        std::isfinite(frame.axes[4]) && std::isfinite(frame.axes[5]);
    universal.chooseSource(physical);
    if(frameControls.active && frameControls.lastWorld!=isGameplayMode) PvrReleaseKeys();
    else PvrPumpKeys();
    bool useFrame=physical || g_pvrCtrl.gripAnalog!=XR_NULL_HANDLE;
    const bool selection=isGameplayMode && SelectionVisible(targetHwnd);
    if(physical){
        const bool select[2]={false,(frame.buttons&1)!=0};
        universal.route(frame,isGameplayMode,selection,select);
    }else if(useFrame){
        universal.sample(session,frame,isGameplayMode,selection);
    }else{
        universal={};
        frameControls.reset();
    }

    for (int h = 1; h >= 0; --h) {
        g_pvrCtrl.aimValid[h] = false;
        g_pvrCtrl.triggerClicked[h] = false;
        g_pvrCtrl.buttonAClicked[h] = false;
        g_pvrCtrl.buttonBClicked[h] = false;

        g_pvrCtrl.handGrip[h]=useFrame && (frame.buttons & (1u<<(14+h)));
        // 1. Trigger
        if (p_xrGetActionStateFloat) {
            XrActionStateGetInfo asgi = { XR_TYPE_ACTION_STATE_GET_INFO };
            asgi.action = g_pvrCtrl.triggerAction;
            asgi.subactionPath = g_pvrCtrl.handPath[h];
            XrActionStateFloat asf = { XR_TYPE_ACTION_STATE_FLOAT };
            if (useFrame || (XR_SUCCEEDED(p_xrGetActionStateFloat(session, &asgi, &asf)) && asf.isActive)) {
                if(useFrame) asf.currentState=frame.axes[4+h];
                g_pvrCtrl.triggerValue[h] = asf.currentState;
                const bool down = (asf.currentState >= (g_pvrCtrl.lastTriggerDown[h] ? 0.25f : vrSettings.threshold()));
                if (down && !g_pvrCtrl.lastTriggerDown[h]) {
                    g_pvrCtrl.triggerClicked[h] = true;
                    PvrTriggerHaptic(session, h, 0.035f, 0.6f);
                }
                g_pvrCtrl.lastTriggerDown[h] = down;
                g_pvrCtrl.triggerDown[h] = down;
            }
        }

        // 2. Button A / X
        if (p_xrGetActionStateBoolean) {
            XrActionStateGetInfo asgi = { XR_TYPE_ACTION_STATE_GET_INFO };
            asgi.action = g_pvrCtrl.buttonAAction;
            asgi.subactionPath = g_pvrCtrl.handPath[h];
            XrActionStateBoolean asb = { XR_TYPE_ACTION_STATE_BOOLEAN };
            if (useFrame || (XR_SUCCEEDED(p_xrGetActionStateBoolean(session, &asgi, &asb)) && asb.isActive)) {
                if(useFrame) asb.currentState=h==1 && (frame.buttons & 1);
                const bool down = (asb.currentState == XR_TRUE);
                if (down && !g_pvrCtrl.lastButtonADown[h]) {
                    g_pvrCtrl.buttonAClicked[h] = true;
                    PvrTriggerHaptic(session, h, 0.030f, 0.5f);
                }
                g_pvrCtrl.lastButtonADown[h] = down;
                g_pvrCtrl.buttonADown[h] = down;
            }
        }

        // 3. Button B / Y
        if (p_xrGetActionStateBoolean) {
            XrActionStateGetInfo asgi = { XR_TYPE_ACTION_STATE_GET_INFO };
            asgi.action = g_pvrCtrl.buttonBAction;
            asgi.subactionPath = g_pvrCtrl.handPath[h];
            XrActionStateBoolean asb = { XR_TYPE_ACTION_STATE_BOOLEAN };
            if (useFrame || (XR_SUCCEEDED(p_xrGetActionStateBoolean(session, &asgi, &asb)) && asb.isActive)) {
                if(useFrame) asb.currentState=h==1 && (frame.buttons & 2);
                const bool down = (asb.currentState == XR_TRUE);
                if (down && !g_pvrCtrl.lastButtonBDown[h]) {
                    g_pvrCtrl.buttonBClicked[h] = true;
                    PvrTriggerHaptic(session, h, 0.030f, 0.4f);
                    if(!useFrame && sheetInput)vrOptions.back=true;
                    else if (!useFrame && !tableActive && (!PvrPadMode() || !isGameplayMode)) PvrSendKeyPress(VK_ESCAPE, targetHwnd);
                }
                g_pvrCtrl.lastButtonBDown[h] = down;
                g_pvrCtrl.buttonBDown[h] = down;
            }

            // Navigation edges (X/Y on the right controller, which SteamVR also feeds
            // from the Steam Frame left dpad).
            asgi.action = g_pvrCtrl.navUpAction;
            XrActionStateBoolean asn = { XR_TYPE_ACTION_STATE_BOOLEAN };
            g_pvrCtrl.navUpClicked[h] = false;
            if (!useFrame && p_xrGetActionStateBoolean &&
                XR_SUCCEEDED(p_xrGetActionStateBoolean(session, &asgi, &asn)) && asn.isActive) {
                const bool down = (asn.currentState == XR_TRUE);
                g_pvrCtrl.navUpClicked[h] = down && !g_pvrCtrl.lastNavUp[h];
                g_pvrCtrl.lastNavUp[h] = down;
            }
            asgi.action = g_pvrCtrl.navDownAction;
            XrActionStateBoolean asn2 = { XR_TYPE_ACTION_STATE_BOOLEAN };
            g_pvrCtrl.navDownClicked[h] = false;
            if (!useFrame && p_xrGetActionStateBoolean &&
                XR_SUCCEEDED(p_xrGetActionStateBoolean(session, &asgi, &asn2)) && asn2.isActive) {
                const bool down = (asn2.currentState == XR_TRUE);
                g_pvrCtrl.navDownClicked[h] = down && !g_pvrCtrl.lastNavDown[h];
                g_pvrCtrl.lastNavDown[h] = down;
            }
        }

        // 4. Thumbstick
        if (p_xrGetActionStateVector2f) {
            XrActionStateGetInfo asgi = { XR_TYPE_ACTION_STATE_GET_INFO };
            asgi.action = g_pvrCtrl.thumbstickAction;
            asgi.subactionPath = g_pvrCtrl.handPath[h];
            XrActionStateVector2f asv = { XR_TYPE_ACTION_STATE_VECTOR2F };
            if (useFrame || (XR_SUCCEEDED(p_xrGetActionStateVector2f(session, &asgi, &asv)) && asv.isActive)) {
                if(useFrame) asv.currentState={frame.axes[h*2],frame.axes[h*2+1]};
                if(sheetInput)asv.currentState={};
                g_pvrCtrl.thumbstick[h] = asv.currentState;

                if (h == 0) {
                    // Left Stick: ALWAYS handle WASD character movement
                    const float deadzone = 0.28f;
                    const bool wantW = (asv.currentState.y > deadzone);
                    const bool wantS = (asv.currentState.y < -deadzone);
                    const bool wantA = (asv.currentState.x < -deadzone);
                    const bool wantD = (asv.currentState.x > deadzone);

                    if (!PvrPadMode()) {
                        PvrSetKey('W', wantW, g_pvrCtrl.keyHoldingW, targetHwnd);
                        PvrSetKey('S', wantS, g_pvrCtrl.keyHoldingS, targetHwnd);
                        PvrSetKey('A', wantA, g_pvrCtrl.keyHoldingA, targetHwnd);
                        PvrSetKey('D', wantD, g_pvrCtrl.keyHoldingD, targetHwnd);
                    }
                } else if (h == 1) {
                    // Right Stick: Menu Navigation (Up / Down / Left / Right)
                    const float stickThreshold = 0.55f;
                    const float stickReset     = 0.25f;

                    // Up
                    const bool allowVerticalNav = !isGameplayMode ||
                        PvrGetFileAttributes(pvr_path("right_stick_nav")) != INVALID_FILE_ATTRIBUTES;
                    if (allowVerticalNav && asv.currentState.y > stickThreshold) {
                        if (!g_pvrCtrl.stickUpPressed[h]) {
                            g_pvrCtrl.stickUpPressed[h] = true;
                            PvrSendKeyPress(VK_UP, targetHwnd);
                            PvrTriggerHaptic(session, h, 0.02f, 0.3f);
                        }
                    } else if (asv.currentState.y < stickReset) {
                        g_pvrCtrl.stickUpPressed[h] = false;
                    }

                    // Down
                    if (allowVerticalNav && asv.currentState.y < -stickThreshold) {
                        if (!g_pvrCtrl.stickDownPressed[h]) {
                            g_pvrCtrl.stickDownPressed[h] = true;
                            PvrSendKeyPress(VK_DOWN, targetHwnd);
                            PvrTriggerHaptic(session, h, 0.02f, 0.3f);
                        }
                    } else if (asv.currentState.y > -stickReset) {
                        g_pvrCtrl.stickDownPressed[h] = false;
                    }

                    // Left
                    const bool allowHorizontalNav = !isGameplayMode ||
                        PvrGetFileAttributes(pvr_path("right_stick_nav")) != INVALID_FILE_ATTRIBUTES;
                    if (allowHorizontalNav && asv.currentState.x < -stickThreshold) {
                        if (!g_pvrCtrl.stickLeftPressed[h]) {
                            g_pvrCtrl.stickLeftPressed[h] = true;
                            PvrSendKeyPress(VK_LEFT, targetHwnd);
                            PvrTriggerHaptic(session, h, 0.02f, 0.3f);
                        }
                    } else if (asv.currentState.x > -stickReset) {
                        g_pvrCtrl.stickLeftPressed[h] = false;
                    }

                    // Right
                    if (allowHorizontalNav && asv.currentState.x > stickThreshold) {
                        if (!g_pvrCtrl.stickRightPressed[h]) {
                            g_pvrCtrl.stickRightPressed[h] = true;
                            PvrSendKeyPress(VK_RIGHT, targetHwnd);
                            PvrTriggerHaptic(session, h, 0.02f, 0.3f);
                        }
                    } else if (asv.currentState.x < stickReset) {
                        g_pvrCtrl.stickRightPressed[h] = false;
                    }
                }
            }
        }

        // 5. Aim Pose
        if (p_xrGetActionStatePose && g_pvrCtrl.aimSpace[h]) {
            XrActionStateGetInfo asgi = { XR_TYPE_ACTION_STATE_GET_INFO };
            asgi.action = g_pvrCtrl.aimPoseAction;
            asgi.subactionPath = g_pvrCtrl.handPath[h];
            XrActionStatePose asp = { XR_TYPE_ACTION_STATE_POSE };
            if (XR_SUCCEEDED(p_xrGetActionStatePose(session, &asgi, &asp)) && asp.isActive) {
                XrSpaceLocation loc = { XR_TYPE_SPACE_LOCATION };
                if (XR_SUCCEEDED(pLocateSpace(g_pvrCtrl.aimSpace[h], baseSpace, displayTime, &loc))) {
                    if ((loc.locationFlags & (XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_VALID_BIT)) ==
                        (XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_VALID_BIT)) {
                        if(!vrTracking.hand[h].apply(loc.pose,displayTime,vrSettings.values[0]))continue;
                        g_pvrCtrl.aimValid[h] = true;
                        const auto tracked=XR_SPACE_LOCATION_POSITION_TRACKED_BIT|XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
                        g_pvrCtrl.aimTracked[h]=(loc.locationFlags & tracked)==tracked;
                        g_pvrCtrl.aimPose[h] = loc.pose;

                        if (!g_pvrCtrl.hasAim || h==universal.pointer) {
                            g_pvrCtrl.hasAim = true;
                            g_pvrCtrl.activeHand = h;

                            const double ox = static_cast<double>(loc.pose.position.x);
                            const double oy = static_cast<double>(loc.pose.position.y);
                            const double oz = static_cast<double>(loc.pose.position.z);

                            const double qx = static_cast<double>(loc.pose.orientation.x);
                            const double qy = static_cast<double>(loc.pose.orientation.y);
                            const double qz = static_cast<double>(loc.pose.orientation.z);
                            const double qw = static_cast<double>(loc.pose.orientation.w);

                            const double fx = -2.0 * (qy * qw + qz * qx);
                            const double fy =  2.0 * (qx * qw - qz * qy);
                            const double fz = -1.0 + 2.0 * (qx * qx + qy * qy);

                            g_pvrCtrl.rayOrigin[0] = ox;
                            g_pvrCtrl.rayOrigin[1] = oy;
                            g_pvrCtrl.rayOrigin[2] = oz;

                            const double rlen = sqrt(fx * fx + fy * fy + fz * fz);
                            if (rlen > 1e-6) {
                                g_pvrCtrl.rayDir[0] = fx / rlen;
                                g_pvrCtrl.rayDir[1] = fy / rlen;
                                g_pvrCtrl.rayDir[2] = fz / rlen;
                            }
                        }
                    }
                }
            }
        }
    }

    for (int h = 0; h < 2; ++h) {
        if(!g_pvrCtrl.aimValid[h])vrTracking.hand[h].last=0;
        if (!g_pvrCtrl.triggerDown[h]) g_pvrCtrl.lastTriggerDown[h] = false;
        if (!g_pvrCtrl.buttonADown[h]) g_pvrCtrl.lastButtonADown[h] = false;
        if (!g_pvrCtrl.buttonBDown[h]) g_pvrCtrl.lastButtonBDown[h] = false;
        if (g_pvrCtrl.thumbstick[h].x == 0 && g_pvrCtrl.thumbstick[h].y == 0) {
            g_pvrCtrl.stickUpPressed[h] = g_pvrCtrl.stickDownPressed[h] = false;
            g_pvrCtrl.stickLeftPressed[h] = g_pvrCtrl.stickRightPressed[h] = false;
        }
    }

    if(useFrame) {
        static bool holdBack=false;
        holdBack=(frame.buttons&2u) && (holdBack || sheetInput);
        if(sheetInput){
            // Consume navigation before FrameControls can dispatch Q/E, Enter
            // or Escape to a native control hidden by the VR page.
            const unsigned edge=frame.buttons & ~frameControls.previous;
            vrOptions.back=(edge & (2u|(1u<<8)|(1u<<9)|(1u<<12)|(1u<<14)))!=0;
            frameControls.previous=frame.buttons;
            frameControls.worldPad=0;frameControls.navigation=false;
            for(int h=0;h<2;h++){
                g_pvrCtrl.thumbstick[h]={};
                g_pvrCtrl.buttonBDown[h]=g_pvrCtrl.buttonBClicked[h]=false;
            }
        }else frameControls.apply(frame,targetHwnd,isGameplayMode,g_pvrCtrl.triggerClicked[0] || g_pvrCtrl.triggerClicked[1],tableGrips,tableActive);
        for(int h=0;h<2;h++) {
            g_pvrCtrl.lastNavDown[h]=g_pvrCtrl.lastNavUp[h]=false;
            if(!isGameplayMode || holdBack) g_pvrCtrl.buttonBDown[h]=false;
            if(frameControls.navigation) g_pvrCtrl.buttonAClicked[h]=false;
        }
    }
    // ---- which actions the runtime actually gave us --------------------------
    // Re-queried on purpose: the main loop only reads the value when a binding is
    // active, which is exactly the case that cannot be observed from the outside.
    g_pvrCtrl.actMask = 0;
    for (int h = 0; h < 2; ++h)
    {
        XrActionStateGetInfo gi = { XR_TYPE_ACTION_STATE_GET_INFO };
        gi.subactionPath = g_pvrCtrl.handPath[h];

        if (p_xrGetActionStateFloat) {
            gi.action = g_pvrCtrl.triggerAction;
            XrActionStateFloat s = { XR_TYPE_ACTION_STATE_FLOAT };
            if (XR_SUCCEEDED(p_xrGetActionStateFloat(session, &gi, &s)) && s.isActive)
                g_pvrCtrl.actMask |= (1u << h);
        }
        if (p_xrGetActionStateVector2f) {
            gi.action = g_pvrCtrl.thumbstickAction;
            XrActionStateVector2f v = { XR_TYPE_ACTION_STATE_VECTOR2F };
            if (XR_SUCCEEDED(p_xrGetActionStateVector2f(session, &gi, &v)) && v.isActive)
                g_pvrCtrl.actMask |= (1u << (2 + h));
        }
        if (p_xrGetActionStateBoolean) {
            gi.action = g_pvrCtrl.buttonAAction;
            XrActionStateBoolean ba = { XR_TYPE_ACTION_STATE_BOOLEAN };
            if (XR_SUCCEEDED(p_xrGetActionStateBoolean(session, &gi, &ba)) && ba.isActive)
                g_pvrCtrl.actMask |= (1u << (4 + h));
            gi.action = g_pvrCtrl.buttonBAction;
            XrActionStateBoolean bb = { XR_TYPE_ACTION_STATE_BOOLEAN };
            if (XR_SUCCEEDED(p_xrGetActionStateBoolean(session, &gi, &bb)) && bb.isActive)
                g_pvrCtrl.actMask |= (1u << (6 + h));
        }
        if (p_xrGetActionStatePose) {
            gi.action = g_pvrCtrl.aimPoseAction;
            XrActionStatePose ps = { XR_TYPE_ACTION_STATE_POSE };
            if (XR_SUCCEEDED(p_xrGetActionStatePose(session, &gi, &ps)) && ps.isActive)
                g_pvrCtrl.actMask |= (1u << (8 + h));
        }
    }
}
