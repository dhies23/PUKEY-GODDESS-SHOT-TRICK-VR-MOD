#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <map>
#include <string>
#include <vector>
#include <cstdio>
#include <cstdlib>
#define PVR_FRAME_NAME L"Local\\PVRUniversalSimulation"
#define SendInput(...) 0
#define PVR_SELECTION_NAME L"Local\\PVRSimSelection"
#include "pvr_controller.h"
#undef SendInput
#define CHECK(expr) do {if(!(expr)){printf("FAIL line %d: %s\n",__LINE__,#expr);exit(1);}}while(0)
using namespace std;
static vector<string> paths={""};
static map<pair<XrAction,XrPath>,string> bindings;
static map<string,XrVector2f> samples;
static string profile;
static int serial=0;
static map<XrAction,int> types;
static bool dump=false;
static bool focused=true;
static bool tracked=true;
static XrResult XRAPI_PTR path(XrInstance,const char* s,XrPath* id){
    for(size_t i=1;i<paths.size();i++)if(paths[i]==s){*id=i;return XR_SUCCESS;}
    *id=paths.size();paths.push_back(s);return XR_SUCCESS;
}
static XrResult XRAPI_PTR suggest(XrInstance,const XrInteractionProfileSuggestedBinding* info){
    if(paths[info->interactionProfile]!="/interaction_profiles/"+profile)return XR_ERROR_PATH_UNSUPPORTED;
    for(unsigned i=0;i<info->countSuggestedBindings;i++){
        auto b=info->suggestedBindings[i];
        auto s=paths[b.binding];
        if(dump) printf("BIND %s %s %d\n",profile.c_str(),s.c_str(),types[b.action]);
        auto hand=g_pvrCtrl.handPath[s.find("/right/")!=string::npos];
        CHECK(bindings.emplace(make_pair(b.action,hand),s).second);
    }
    return XR_SUCCESS;
}
static XrResult XRAPI_PTR actionSet(XrInstance,const XrActionSetCreateInfo*,XrActionSet* a){*a=(XrActionSet)1;return XR_SUCCESS;}
static XrResult XRAPI_PTR action(XrActionSet,const XrActionCreateInfo* info,XrAction* a){*a=(XrAction)(uintptr_t)++serial;types[*a]=(int)info->actionType;return XR_SUCCESS;}
static XrResult XRAPI_PTR attach(XrSession,const XrSessionActionSetsAttachInfo*){return XR_SUCCESS;}
static XrResult XRAPI_PTR space(XrSession,const XrActionSpaceCreateInfo* i,XrSpace* s){*s=(XrSpace)i->subactionPath;return XR_SUCCESS;}
static XrResult XRAPI_PTR syncActions(XrSession,const XrActionsSyncInfo*){return focused?XR_SUCCESS:XR_SESSION_NOT_FOCUSED;}
static XrPath inactiveHand=XR_NULL_PATH;
static XrVector2f read(const XrActionStateGetInfo* i,XrBool32& active){
    auto k=bindings.find({i->action,i->subactionPath});
    active=k!=bindings.end() && i->subactionPath!=inactiveHand;
    return active?samples[k->second]:XrVector2f{};
}
static XrResult XRAPI_PTR booleanState(XrSession,const XrActionStateGetInfo* i,XrActionStateBoolean* s){s->currentState=read(i,s->isActive).x>.5f;return XR_SUCCESS;}
static XrResult XRAPI_PTR floatState(XrSession,const XrActionStateGetInfo* i,XrActionStateFloat* s){s->currentState=read(i,s->isActive).x;return XR_SUCCESS;}
static XrResult XRAPI_PTR vectorState(XrSession,const XrActionStateGetInfo* i,XrActionStateVector2f* s){s->currentState=read(i,s->isActive);return XR_SUCCESS;}
static XrResult XRAPI_PTR poseState(XrSession,const XrActionStateGetInfo*,XrActionStatePose* s){s->isActive=true;return XR_SUCCESS;}
static XrResult XRAPI_PTR locate(XrSpace,XrSpace,XrTime,XrSpaceLocation* l){
    l->locationFlags=XR_SPACE_LOCATION_POSITION_VALID_BIT|XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    if(tracked)l->locationFlags|=XR_SPACE_LOCATION_POSITION_TRACKED_BIT|XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
    l->pose.orientation.w=1;return XR_SUCCESS;
}
static void poll(bool world=false){PvrPollControllers((XrSession)1,(XrSpace)1,1,locate,world,nullptr);}
static void setInput(string name,float x=1,float y=0){
    string full="/user/hand/"+name;
    bool exists=false;
    for(auto& b:bindings)if(b.second==full)exists=true;
    CHECK(exists);
    samples[full]={x,y};
}
int main(int argc,char**argv){
    dump=argc>1 && !strcmp(argv[1],"--dump");
    p_xrStringToPath=path;p_xrSuggestInteractionProfileBindings=suggest;
    p_xrCreateActionSet=actionSet;p_xrCreateAction=action;p_xrCreateActionSpace=space;
    p_xrAttachSessionActionSets=attach;p_xrSyncActions=syncActions;
    p_xrGetActionStateBoolean=booleanState;p_xrGetActionStateFloat=floatState;
    p_xrGetActionStateVector2f=vectorState;p_xrGetActionStatePose=poseState;
    puts("OpenXR simulation only - no hardware or game required");
    for(auto id:{"valve/index_controller","oculus/touch_controller","htc/vive_controller","microsoft/motion_controller","khr/simple_controller"}){
        bindings.clear();samples.clear();profile=id;frameControls.reset();
        for(int h=0;h<2;h++)vrTracking.profile(h,("/interaction_profiles/"+profile).c_str());
        CHECK(PvrInitControllers((XrInstance)1,(XrSession)1));CHECK(g_pvrCtrl.suggestCount==5);
        auto& c=g_pvrCtrl;
        poll();CHECK(c.activeHand==1 && c.aimTracked[0] && c.aimTracked[1]);
        tracked=false;poll();CHECK(c.aimValid[0] && !c.aimTracked[0] && !c.aimTracked[1]);
        tracked=true;poll();CHECK(c.aimTracked[1]);
        bool simple=profile=="khr/simple_controller",vive=profile=="htc/vive_controller";
        bool touch=profile=="oculus/touch_controller",face=touch||profile=="valve/index_controller";
        setInput(simple?"left/input/select/click":"left/input/trigger/value");
        poll();CHECK(c.activeHand==0);CHECK(c.triggerClicked[0] && !c.buttonAClicked[1] && !c.triggerClicked[1]);
        poll();CHECK(!c.triggerClicked[0]&&!c.buttonAClicked[1]);
        samples.clear();poll();
        setInput(face?"right/input/b/click":"right/input/menu/click");poll(true);CHECK(c.buttonBDown[1]);
        samples.clear();poll();
        vrOptions.enter();
        const char* back=face?"right/input/b/click":"right/input/menu/click";
        setInput(back);poll(true);CHECK(vrOptions.back && !c.buttonBDown[1]);
        samples.clear();poll(true);CHECK(!vrOptions.back);
        setInput(back);
        PvrPollControllers((XrSession)1,(XrSpace)1,1,locate,true,nullptr,false,false,false);
        CHECK(c.buttonBDown[1] && !vrOptions.back && vrOptions.open);
        samples.clear();vrOptions.cancel();poll();
        if(!simple){
            string stick=vive?"trackpad":"thumbstick";
            auto right=[&](float x,float y=0.f){
                setInput("right/input/"+stick,x,y);
                if(vive)setInput("right/input/trackpad/touch");
            };
            right(.42f);poll();poll(true);
            bool partialTurn=c.thumbstick[1].x!=0;
            samples.clear();poll(true);
            right(.85f);poll(true);poll();
            bool ghostStep=(frameControls.previous&240)!=0;
            samples.clear();poll();
            right(.9f);poll();right(-.9f);poll();
            bool reversed=(frameControls.previous&64)!=0;
            samples.clear();poll();poll(true);
            setInput("right/input/trigger/value",.9f);poll(true);
            focused=false;poll(true);focused=true;poll(true);
            bool replay=c.triggerClicked[1]||c.triggerDown[1];
            samples.clear();poll(true);
            printf("partial turn=%d ghost step=%d reversed=%d focus replay=%d\n",partialTurn,ghostStep,reversed,replay);
            CHECK(!partialTurn&&!ghostStep&&reversed&&!replay);
            setInput("left/input/"+stick,0,.9f);
            if(vive){poll(true);CHECK(!c.thumbstick[0].y);setInput("left/input/trackpad/touch");}
            poll(true);CHECK(c.thumbstick[0].y>.8f);
            samples.clear();poll();
            setInput("right/input/"+stick,.85f);
            if(vive)setInput("right/input/trackpad/touch");
            poll(true);CHECK(c.thumbstick[1].x>.8f);
            HANDLE selection=CreateEventW(nullptr,TRUE,FALSE,L"Local\\PVRSimSelection");
            CHECK(selection);SetEvent(selection);
            poll(true);CHECK(!frameControls.worldPad&&!c.thumbstick[1].x);
            samples.clear();poll(true);right(.85f);
            poll(true);CHECK(frameControls.worldPad==2048&&!c.thumbstick[1].x);
            setInput("right/input/"+stick,.42f);
            poll(true);CHECK(frameControls.worldPad==2048);
            ResetEvent(selection);CloseHandle(selection);
            poll(true);CHECK(!frameControls.worldPad&&!c.thumbstick[1].x);
            samples.clear();poll(true);CHECK(!universal.blockTurn);
            setInput("right/input/"+stick,0,.9f);
            if(vive)setInput("right/input/trackpad/touch");
            poll();CHECK(frameControls.navigation && (frameControls.previous&16) && !c.thumbstick[1].y);
            samples.clear();poll();
            setInput(touch?"left/input/squeeze/value":face?"left/input/squeeze/force":"left/input/squeeze/click");
            poll(true);CHECK(frameControls.previous==(1<<14));
            samples.clear();poll(true);
            setInput("right/input/trigger/value",.7f);poll();CHECK(c.activeHand==1&&c.triggerClicked[1]);
            focused=false;poll();CHECK(!c.triggerDown[1]&&!frameControls.active);focused=true;
            samples.clear();poll();
            if(face){
                setInput(touch?"left/input/x/click":"left/input/a/click");
                setInput(touch?"left/input/y/click":"left/input/b/click");
                poll();CHECK(frameControls.previous==12&&!c.buttonAClicked[1]&&!c.buttonBClicked[1]);
                samples.clear();poll();setInput("right/input/a/click");poll();
                CHECK(frameControls.navigation&&!c.buttonAClicked[1]);
                samples.clear();poll();setInput("right/input/trigger/value");poll();CHECK(!frameControls.navigation);
            }
        }
        samples.clear();poll(true);
        const string rt=simple?"right/input/select/click":"right/input/trigger/value";
        const string lt=simple?"left/input/select/click":"left/input/trigger/value";
        setInput(rt);poll(true);CHECK(c.triggerDown[1]);
        inactiveHand=c.handPath[1];poll(true);CHECK(!c.triggerDown[1]);
        setInput(lt);poll(true);CHECK(c.triggerClicked[0]);
        inactiveHand=XR_NULL_PATH;poll(true);
        CHECK(!c.triggerClicked[1] && !c.triggerDown[1] && c.triggerDown[0]);
        poll(true);CHECK(!c.triggerDown[1]);
        samples.clear();poll(true);setInput(rt);poll(true);
        CHECK(c.triggerClicked[1] && c.triggerDown[1]);
        samples.clear();poll(true);
        auto hold=[&](){
            setInput(face?"right/input/b/click":"right/input/menu/click");
            if(face)setInput("right/input/a/click");
            if(!simple){
                setInput(touch?"right/input/squeeze/value":face?"right/input/squeeze/force":"right/input/squeeze/click");
                setInput(vive?"right/input/trackpad":"right/input/thumbstick",.87f,.1f);
                if(vive)setInput("right/input/trackpad/touch");
            }
        };
        hold();poll(true);CHECK(c.buttonBDown[1]);
        if(!simple)CHECK(c.handGrip[1]);
        inactiveHand=c.handPath[1];poll(true);
        inactiveHand=XR_NULL_PATH;poll(true);poll(true);
        CHECK(!c.buttonBDown[1] && !c.buttonAClicked[1] && !c.handGrip[1] && !c.thumbstick[1].x);
        samples.clear();poll(true);hold();poll(true);
        CHECK(c.buttonBDown[1] && (simple || c.handGrip[1]));
        samples.clear();poll(true);
        printf("PASS %s (%zu bindings)\n",id,bindings.size());
    }
    vrTracking=VrTracking{};
    puts("PASS all 5 simulated profiles including held inputs across disconnect and independent other hand");
    {
        FrameControls routes;
        routes.configured=true;routes.keys[12]=VK_ESCAPE;routes.keys[13]=VK_RETURN;
        PvrFrameInput f{};
        f.buttons=(1<<12)|(1<<13);
        routes.apply(f,nullptr,true,false,true,true);CHECK(routes.cancelTable);
        routes.apply(f,nullptr,true,false,true,false);CHECK(!routes.cancelTable);
        f.buttons=0;routes.apply(f,nullptr,true,false,true,false);
        f.buttons=(1<<12)|(1<<15);
        routes.apply(f,nullptr,true,false,true,false);CHECK(routes.cancelTable);
        routes.reset();CHECK(!routes.cancelTable);
        puts("PASS held prop consumes back edge and simultaneous grip shortcuts");
    }
    HANDLE map=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(PvrFrameInput),PVR_FRAME_NAME);
    CHECK(map);
    auto* f=(PvrFrameInput*)MapViewOfFile(map,FILE_MAP_WRITE,0,0,sizeof(PvrFrameInput));
    CHECK(f);
    *f={};f->magic=0x4652414d;f->active=0xfffff;f->tick=GetTickCount64();
    samples.clear();poll();CHECK(universal.source==1);
    f->buttons=16;poll();poll(true);
    bool leak=frameControls.worldPad!=0;
    f->buttons=0;poll();
    f->axes[3]=.9f;f->buttons=32;poll();CHECK(frameControls.previous==32);
    f->buttons=0;poll();
    bool ghost=(frameControls.previous&240)!=0;
    f->axes[3]=0;poll();
    f->buttons=1;poll(true);CHECK(g_pvrCtrl.buttonADown[1]);
    ++f->seq;f->buttons=0;poll(true);
    bool dropped=universal.source!=1||!g_pvrCtrl.buttonADown[1];
    ++f->seq;poll(true);
    f->active=1;f->buttons=4;f->axes[5]=.9f;poll(true);
    bool inactive=frameControls.previous || g_pvrCtrl.triggerDown[1];
    printf("menu leak=%d stick replay=%d partial read drop=%d inactive replay=%d\n",leak,ghost,dropped,inactive);
    CHECK(!leak&&!ghost&&!dropped&&!inactive);
    f->active=0xfffff;f->buttons=0;f->axes[5]=0;poll();
    for(int i=0;i<16;i++){
        f->buttons=1u<<i;poll();
        CHECK(frameControls.previous==f->buttons);
        f->buttons=0;poll();
    }
    f->axes[3]=.85f;poll();CHECK(frameControls.previous==16);
    f->buttons=128;poll();CHECK(frameControls.previous==128);
    f->buttons=0;f->axes[3]=0;poll();
    f->axes[4]=.9f;poll();CHECK(g_pvrCtrl.triggerClicked[0] && g_pvrCtrl.activeHand==0);
    f->axes[4]=0;poll();f->axes[5]=.9f;poll();CHECK(g_pvrCtrl.triggerClicked[1] && g_pvrCtrl.activeHand==1);
    f->axes[5]=0;poll(true);f->axes[0]=.9f;f->axes[2]=.8f;poll(true);
    CHECK(g_pvrCtrl.thumbstick[0].x==.9f && g_pvrCtrl.thumbstick[1].x==.8f);
    f->buttons=1;poll(true);CHECK(g_pvrCtrl.buttonAClicked[1]);
    setInput("right/input/select/click");
    f->tick=GetTickCount64()-200;poll(true);CHECK(universal.source==0 && !g_pvrCtrl.buttonADown[1]);
    samples.clear();poll(true);setInput("right/input/select/click");poll(true);CHECK(g_pvrCtrl.buttonAClicked[1]);
    f->tick=GetTickCount64();poll(true);CHECK(universal.source==1 && !g_pvrCtrl.buttonADown[1]);
    f->buttons=0;poll(true);f->buttons=1;poll(true);CHECK(g_pvrCtrl.buttonAClicked[1]);
    f->buttons=0;f->axes[0]=f->axes[2]=0;poll();
    for(unsigned i=0;i<1000;i++){
        f->tick=GetTickCount64();
        f->axes[2]=(i&1)?.9f:-.9f;
        f->buttons=16u<<(i%4);poll();
        CHECK(frameControls.previous==f->buttons);
        f->buttons=0;poll();CHECK(!(frameControls.previous&240));
        f->axes[2]=0;poll();
        f->buttons=1;poll(true);CHECK(g_pvrCtrl.buttonAClicked[1]);
        ++f->seq;f->buttons=0;poll(true);
        CHECK(universal.source==1 && !g_pvrCtrl.buttonAClicked[1] && g_pvrCtrl.buttonADown[1]);
        ++f->seq;poll(true);CHECK(!g_pvrCtrl.buttonADown[1]);
        f->active=0;poll();CHECK(universal.source==0);
        f->active=0xfffff;f->buttons=1;poll();CHECK(universal.source==1 && !g_pvrCtrl.buttonADown[1]);
        f->buttons=0;poll();
    }
    f->buttons=1;f->tick=GetTickCount64();poll();++f->seq;
    Sleep(70);poll();CHECK(universal.source==0 && !g_pvrCtrl.buttonADown[1]);
    puts("PASS 1000 hot swaps, interrupted writes, D-pad collisions and timeout release");
    UnmapViewOfFile(f);CloseHandle(map);
    puts("PASS Steam Frame 20 actions, D-pad priority, OpenXR fallback and reconnect");
}
