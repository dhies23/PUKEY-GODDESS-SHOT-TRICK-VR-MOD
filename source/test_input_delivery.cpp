#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cassert>
#include <cstdio>
#define PVR_FRAME_NAME L"Local\\PukeVRMockInputTest"
#define PVR_SELECTION_NAME L"Local\\PukeVRMockDeliverySelection"
// Only post to this test's message window. Never type in a running game.
#define SendInput(...) 0
#include "pvr_controller.h"
#undef SendInput
#include "uipipe_head.h"
static WPARAM received=0;
static int downs=0, ups=0;
static ULONGLONG downAt=0, duration=0;
static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l) {
 if(m==WM_KEYDOWN){received=w;++downs; downAt=GetTickCount64();}
 if(m==WM_KEYUP){++ups; duration=GetTickCount64()-downAt;}
 return DefWindowProcW(h,m,w,l);
}
static void pump(unsigned ms) {
 auto end=GetTickCount64()+ms;
 for(;;){
     // A preempted Sleep can straddle both the key-up deadline and end.
     auto now=GetTickCount64();PvrPumpKeys(now);
     MSG m;while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageW(&m);}
     if(now>=end)break;
     Sleep(1);
 }
}
static float trigger=0; static bool active=true, a=false; static XrResult syncResult=XR_SUCCESS;
static XrVector2f stick={};
static XrResult XRAPI_PTR Sync(XrSession,const XrActionsSyncInfo*){return syncResult;}
static XrResult XRAPI_PTR Float(XrSession,const XrActionStateGetInfo*,XrActionStateFloat* s){s->isActive=active; s->currentState=trigger; return XR_SUCCESS;}
static XrResult XRAPI_PTR Bool(XrSession,const XrActionStateGetInfo* i,XrActionStateBoolean* s){s->isActive=active; s->currentState=(i->action==g_pvrCtrl.buttonAAction)&&a; return XR_SUCCESS;}
static XrResult XRAPI_PTR Vec(XrSession,const XrActionStateGetInfo* i,XrActionStateVector2f* s){s->isActive=active; s->currentState=i->subactionPath==2 ? stick : XrVector2f{}; return XR_SUCCESS;}
static XrResult XRAPI_PTR Locate(XrSpace,XrSpace,XrTime,XrSpaceLocation*){return XR_SUCCESS;}
static void poll(HWND h,bool gameplay=false){PvrPollControllers((XrSession)1,(XrSpace)1,1,Locate,gameplay,h);}
int main(){
 alignas(8) unsigned char section[1024] = {};
 float yaw = 0, pitch = 0;
 assert(!pvr_turn_read(section, &yaw, &pitch));
 pvr_turn_write(section, 123.0f, 1.0, -45.0f);
 assert(pvr_turn_read(section, &yaw, &pitch) && yaw == 123.0f && pitch == -45.0f);
 pvr_turn_write(section, -30.0f, 2.0);
 assert(pvr_turn_read(section, &yaw, &pitch) && yaw == -30.0f && pitch == 0.0f);
 auto* turn = reinterpret_cast<PvrTurnState*>(section + PVR_TURN_OFFSET);
 ++turn->seq;
 assert(!pvr_turn_read(section, &yaw, &pitch));
 puts("PASS turn channel pitch, legacy default, incomplete write rejection");
 setvbuf(stdout,nullptr,_IONBF,0);
 WNDCLASSW c={}; c.lpfnWndProc=Proc;c.lpszClassName=L"PvrInputTest";c.hInstance=GetModuleHandleW(nullptr);RegisterClassW(&c);
 HWND h=CreateWindowW(c.lpszClassName,L"input test",0,0,0,0,0,HWND_MESSAGE,nullptr,c.hInstance,nullptr);
 assert(h);
 PvrQueueKey(VK_RETURN,h);pump(20);assert(downs==1&&ups==0);pump(110);assert(ups==1&&duration>=100);
 PvrQueueKey(VK_RETURN,h);PvrQueueKey(VK_RETURN,h);pump(310);assert(downs==3&&ups==3);
 assert(GetForegroundWindow()!=h);puts("PASS bounded key holds, rapid taps, test window stays in background");
 g_pvrCtrl.ready=true;g_pvrCtrl.handPath[0]=1;g_pvrCtrl.handPath[1]=2;g_pvrCtrl.buttonAAction=(XrAction)1;g_pvrCtrl.buttonBAction=(XrAction)2;
 p_xrSyncActions=Sync;p_xrGetActionStateFloat=Float;p_xrGetActionStateBoolean=Bool;p_xrGetActionStateVector2f=Vec;
 trigger=.6f;poll(h);assert(g_pvrCtrl.triggerClicked[1]);trigger=.44f;poll(h);assert(!g_pvrCtrl.triggerClicked[1]&&g_pvrCtrl.triggerDown[1]);
 trigger=.54f;poll(h);assert(!g_pvrCtrl.triggerClicked[1]);trigger=.2f;poll(h);assert(!g_pvrCtrl.triggerDown[1]);trigger=.6f;poll(h);assert(g_pvrCtrl.triggerClicked[1]);puts("PASS trigger hysteresis");
 a=true;poll(h);assert(g_pvrCtrl.buttonAClicked[1]);poll(h);assert(!g_pvrCtrl.buttonAClicked[1]);active=false;poll(h);assert(!g_pvrCtrl.buttonADown[1]&&g_pvrCtrl.triggerValue[1]==0);active=true;poll(h);assert(g_pvrCtrl.buttonAClicked[1]);
 syncResult=XR_ERROR_RUNTIME_FAILURE;poll(h);assert(!g_pvrCtrl.buttonAClicked[1]&&!g_pvrCtrl.buttonADown[1]&&g_pvrCtrl.triggerValue[1]==0);syncResult=XR_SESSION_NOT_FOCUSED;poll(h);assert(!g_pvrCtrl.triggerClicked[1]);puts("PASS inactive actions and failed/unfocused sync neutralized");
 syncResult=XR_SUCCESS;trigger=0;a=false;stick={0,.8f};int before=downs;const int step=(PvrPadMode() && GetFileAttributesA("B:\\vr demon\\buttons_only")!=INVALID_FILE_ATTRIBUTES)?0:1;poll(h);pump(120);assert(downs==before+step);assert(g_pvrCtrl.stickUpPressed[1]);poll(h);pump(120);assert(downs==before+step);stick={0,0};poll(h);assert(!g_pvrCtrl.stickUpPressed[1]);stick={0,.8f};poll(h);pump(150);assert(downs==before+2*step);assert(g_pvrCtrl.stickUpPressed[1]);puts("PASS right-stick selection re-arms on release without repeat");
 stick={0,0};poll(h,true);pump(150);before=downs;
 if(GetFileAttributesA("B:\\vr demon\\right_stick_nav")==INVALID_FILE_ATTRIBUTES){
  stick={0,.8f};poll(h,true);pump(150);assert(downs==before);
  stick={0,-.8f};poll(h,true);pump(150);assert(downs==before);
  puts("PASS gameplay pitch does not emit navigation keys");
 }
 PvrReleaseKeys();
 HANDLE mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,48,PVR_FRAME_NAME);
 auto* mock=(PvrFrameInput*)MapViewOfFile(mapping,FILE_MAP_WRITE,0,0,48);
 assert(mock);mock->magic=0x4652414d;mock->tick=GetTickCount64();
 mock->active=(1<<2)|(1<<16)|(1<<19);mock->buttons=4;mock->axes[0]=.2f;mock->axes[5]=.9f;
 before=downs;poll(h);assert(g_pvrCtrl.thumbstick[0].x==0 && g_pvrCtrl.triggerDown[1]);
 pump(140);assert(downs==before+1 && received=='Q' && ups==downs);
 stick={0,0};mock->tick=GetTickCount64()-200;poll(h);assert(!frameControls.active && !g_pvrCtrl.triggerDown[1]);
 UnmapViewOfFile(mock);CloseHandle(mapping);
 puts("PASS SteamVR partial bindings, key delivery, axes and stale sample release");
 FrameControls test;PvrFrameInput sample{};
 WORD expected[]={0,VK_ESCAPE,'Q','E','W','S','A','D',VK_ESCAPE,'O','Q','E',VK_ESCAPE,VK_RETURN,VK_ESCAPE,VK_RETURN};
 for(int i=1;i<16;i++){
    before=downs;sample.buttons=1u<<i;
    test.apply(sample,h,false,false);pump(120);test.apply(sample,h,false,false);pump(45);
    assert(downs==before+1 && received==expected[i] && ups==downs);
    sample.buttons=0;test.apply(sample,h,false,false);
 }
 assert(test.navigation);sample.buttons=1;test.apply(sample,h,false,false);pump(160);assert(received==VK_RETURN);
 sample.buttons=0;test.apply(sample,h,false,true);assert(!test.navigation);
 before=downs;
 for(int i=4;i<8;i++){
    sample.buttons=1u<<i;test.apply(sample,h,true,false);assert(test.worldPad==(1u<<(i+4)));
    sample.buttons=0;test.apply(sample,h,true,false);assert(!test.worldPad);
 }
 pump(20);assert(downs==before);assert(GetForegroundWindow()!=h);
 before=downs;
 sample.buttons=3u<<14;test.apply(sample,h,true,false,true);test.apply(sample,h,true,false,false);
 test.apply(sample,h,false,false,false);pump(140);assert(downs==before);
 sample.buttons=0;test.apply(sample,h,true,false);sample.buttons=1u<<15;
 test.apply(sample,h,true,false);pump(140);assert(downs==before+1 && received==VK_RETURN);
 sample.buttons=0;test.apply(sample,h,true,false);
 puts("PASS reserved table grips and no leaked Enter or Esc on leaving the table");
 before=downs;
 sample.buttons=(1u<<12)|(1u<<13);
 test.apply(sample,h,true,false,true,true);assert(test.cancelTable);
 test.apply(sample,h,true,false,false,false);assert(!test.cancelTable);
 sample.buttons=0;test.apply(sample,h,true,false);
 test.keys[13]=VK_SPACE;sample.buttons=(1u<<13)|(1u<<15);
 test.apply(sample,h,true,false,true);pump(150);assert(downs==before && ups==downs);
 sample.buttons=0;test.apply(sample,h,true,false);
 test.keys[13]=VK_RETURN;
 puts("PASS no Esc, Enter or Space from shortcuts during table use or cancellation");
 puts("PASS Frame D-pad menu, hold/release, A and ray switch, shoulders, grips, world D-pad isolation");
 PvrReleaseKeys();
 before=downs;
 sample.buttons=(1u<<2)|(1u<<10);test.apply(sample,h,false,false);pump(320);
 int duplicate=downs-before;
 sample.buttons=0;test.apply(sample,h,false,false);before=downs;
 sample.buttons=16;test.apply(sample,h,false,false);pump(150);
 sample.buttons=16|64;test.apply(sample,h,false,false);pump(150);
 int diagonal=downs-before;
 sample.buttons=0;test.apply(sample,h,false,false);
 sample.axes[2]=.9f;test.apply(sample,h,false,false);
 test.apply(sample,h,false,true);test.apply(sample,h,false,false);
 printf("same-key count=%d diagonal count=%d ray restored=%d\n",duplicate,diagonal,!test.navigation);
 assert(duplicate==1 && diagonal==1 && !test.navigation && ups==downs);
 sample.axes[2]=0;test.apply(sample,h,false,false);
 sample.axes[2]=.8f;test.apply(sample,h,false,false);assert(test.navigation);
 puts("PASS shared shortcut, D-pad roll, ray recovery and stick re-arm");
 PvrReleaseKeys();sample={};test.reset();
 before=downs;
 sample.buttons=16;test.apply(sample,h,false,false);pump(125);
 sample.buttons=32;test.apply(sample,h,false,false);pump(125);
 assert(received=='S' && downs==before+2 && ups==downs);
 sample.buttons=0;test.apply(sample,h,false,false);pump(50);
 before=downs;
 for(int n=0;n<3;n++){
     sample.buttons=16;test.apply(sample,h,false,false);
     sample.buttons=0;test.apply(sample,h,false,false);
 }
 pump(15);test.apply(sample,h,true,false);pump(450);
 printf("menu presses leaking into world=%d\n",downs-before-1);
 assert(downs==before+1 && downs==ups);
 puts("PASS reversal and menu queue cancellation on gameplay transition");
 PvrReleaseKeys();DestroyWindow(h); puts("ALL INPUT DELIVERY CHECKS PASSED"); return 0;
}

