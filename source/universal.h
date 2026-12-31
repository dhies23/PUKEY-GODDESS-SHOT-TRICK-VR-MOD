#pragma once
// Common logical inputs for OpenXR controllers. Keep physical paths separate
// from game-specific actions so simulated and real devices use the same code.
enum class Layout { Index, Touch, Vive, Motion, Simple };
inline bool UniversalBindings(XrInstance inst) {
    auto& c=g_pvrCtrl;
    struct Profile { Layout layout; const char* path; };
    const Profile profiles[]={
        {Layout::Index,"/interaction_profiles/valve/index_controller"},
        {Layout::Touch,"/interaction_profiles/oculus/touch_controller"},
        {Layout::Vive,"/interaction_profiles/htc/vive_controller"},
        {Layout::Motion,"/interaction_profiles/microsoft/motion_controller"},
        {Layout::Simple,"/interaction_profiles/khr/simple_controller"}
    };
    bool accepted=false;
    for(auto profile:profiles){
        XrInteractionProfileSuggestedBinding info={XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
        if(XR_FAILED(p_xrStringToPath(inst,profile.path,&info.interactionProfile))) continue;
        XrActionSuggestedBinding entries[32]={};
        bool valid=true;
        auto layout=profile.layout;
        for(int hand=0;hand<2;hand++){
            auto bind=[&](XrAction action,const char* component){
                char path[160];
                sprintf_s(path,"/user/hand/%s/%s",hand?"right":"left",component);
                XrPath id{};
                if(XR_FAILED(p_xrStringToPath(inst,path,&id))) valid=false;
                else entries[info.countSuggestedBindings++]={action,id};
            };
            bind(c.aimPoseAction,"input/aim/pose");
            bind(c.hapticAction,"output/haptic");
            if(layout==Layout::Simple){
                bind(c.buttonAAction,"input/select/click");
                bind(c.buttonBAction,"input/menu/click");
                continue;
            }
            bind(c.triggerAction,"input/trigger/value");
            bind(c.thumbstickAction,layout==Layout::Vive?"input/trackpad":"input/thumbstick");
            if(layout==Layout::Vive) bind(c.padTouch,"input/trackpad/touch");
            else bind(c.stickClick,"input/thumbstick/click");
            if(layout==Layout::Vive || layout==Layout::Motion){
                bind(c.gripClick,"input/squeeze/click");
                bind(hand?c.buttonBAction:c.settings,"input/menu/click");
            }else{
                bind(c.gripAnalog,layout==Layout::Index?"input/squeeze/force":"input/squeeze/value");
                bool xy=!hand && layout==Layout::Touch;
                bind(hand?c.buttonAAction:c.navDownAction,xy?"input/x/click":"input/a/click");
                bind(hand?c.buttonBAction:c.navUpAction,xy?"input/y/click":"input/b/click");
                if(xy) bind(c.settings,"input/menu/click");
            }
        }
        info.suggestedBindings=entries;
        if(valid && XR_SUCCEEDED(PvrRecordSuggest(inst,&info))) accepted=true;
    }
    return accepted;
}

struct UniversalState {
    bool grip[2]={}, blockTurn=false;
    int pointer=1;
    unsigned direction=0, previousPad=0, blockedPad=0;
    int previousMode=-1;
    int source=-1;
    void chooseSource(bool frame){
        if(source>=0 && source!=int(frame)){
            onFocusLost();
            frameControls.reset();
        }
        source=int(frame);
    }
    bool wasDeflected=false;
    bool refocusing=false;
    unsigned blockedButtons=0;
    bool blockedAxis[2]={},blockedTrigger[2]={};
    bool previousSelect[2]={};
    // A missing OpenXR action is not proof of a physical release. Keep
    // this independent for every control, including each hand's Select.
    struct LiveControl {
        bool held=false,awaitRelease=false;
        bool accept(bool live,bool neutral,bool resuming){
            if(!live){
                if(held || resuming)awaitRelease=true;
                return false;
            }
            held=!neutral;
            if(neutral)awaitRelease=false;
            return !awaitRelease;
        }
    };
    enum Channel { SelectKey, BackKey, DownKey, UpKey, SettingsKey, StickKey,
                   GripKey, GripPressure, TriggerPressure, PadContact, StickMotion, ChannelCount };
    LiveControl controls[2][ChannelCount]={};
    void onFocusLost(){
        *this=UniversalState{};
        refocusing=true;
    }
    void rearm(PvrFrameInput& f){
        // On resume only quarantine inputs already held, independently per control.
        if(refocusing) blockedButtons=f.buttons;
        blockedButtons&=f.buttons;
        f.buttons&=~blockedButtons;
        for(int h=0;h<2;h++){
            float &x=f.axes[2*h], &y=f.axes[2*h+1], &t=f.axes[4+h];
            if(refocusing) blockedAxis[h]=blockedTrigger[h]=true;
            if(fmaxf(fabsf(x),fabsf(y))<=.15f) blockedAxis[h]=false;
            if(t<.25f) blockedTrigger[h]=false;
            if(blockedAxis[h]) x=y=0;
            if(blockedTrigger[h]) t=0;
        }
        refocusing=false;
    }
    void sample(XrSession session,PvrFrameInput& f,bool world,bool selection){
        auto& c=g_pvrCtrl;
        f={};
        bool select[2]={};
        for(int h=0;h<2;h++){
            XrActionStateGetInfo gi={XR_TYPE_ACTION_STATE_GET_INFO};
            gi.subactionPath=c.handPath[h];
            auto& gate=controls[h];
            auto button=[&](XrAction a,Channel key,bool* active=nullptr){
                gi.action=a;
                XrActionStateBoolean b={XR_TYPE_ACTION_STATE_BOOLEAN};
                bool live=p_xrGetActionStateBoolean && XR_SUCCEEDED(p_xrGetActionStateBoolean(session,&gi,&b)) && b.isActive;
                if(active) *active=live;
                return gate[key].accept(live,!b.currentState,refocusing) && b.currentState;
            };
            auto value=[&](XrAction a,Channel key){
                gi.action=a;
                XrActionStateFloat v={XR_TYPE_ACTION_STATE_FLOAT};
                bool live=p_xrGetActionStateFloat && XR_SUCCEEDED(p_xrGetActionStateFloat(session,&gi,&v)) && v.isActive && std::isfinite(v.currentState);
                if(!gate[key].accept(live,v.currentState<.25f,refocusing))return 0.f;
                return fminf(1.f,fmaxf(0.f,v.currentState));
            };
            select[h]=button(c.buttonAAction,SelectKey);
            const bool simple=vrTracking.profiles[h]==6;
            if(select[h] && !simple) f.buttons|=1;
            if(button(c.buttonBAction,BackKey)) f.buttons|=2;
            if(button(c.navDownAction,DownKey)) f.buttons|=4;
            if(button(c.navUpAction,UpKey)) f.buttons|=8;
            if(button(c.settings,SettingsKey)) f.buttons|=1<<9;
            if(button(c.stickClick,StickKey)) f.buttons|=1<<(12+h);
            const float pressure=value(c.gripAnalog,GripPressure);
            grip[h]=button(c.gripClick,GripKey)||pressure>=(grip[h]?fminf(.45f,vrSettings.threshold(true)*.65f):vrSettings.threshold(true));
            if(grip[h]) f.buttons|=1<<(14+h);
            f.axes[4+h]=simple?(select[h]?1.f:0.f):value(c.triggerAction,TriggerPressure);
            bool pad=false,touched=button(c.padTouch,PadContact,&pad);
            gi.action=c.thumbstickAction;
            XrActionStateVector2f v={XR_TYPE_ACTION_STATE_VECTOR2F};
            bool live=p_xrGetActionStateVector2f && XR_SUCCEEDED(p_xrGetActionStateVector2f(session,&gi,&v)) && v.isActive;
            float x=v.currentState.x,y=v.currentState.y;
            live=live && std::isfinite(x) && std::isfinite(y) && fabsf(x)<=1.01f && fabsf(y)<=1.01f;
            const bool neutral=(pad && !touched) || fmaxf(fabsf(x),fabsf(y))<=.15f;
            if(gate[StickMotion].accept(live,neutral,refocusing) && (!pad || touched)){
                f.axes[h*2]=x; f.axes[h*2+1]=y;
            }
        }
        route(f,world,selection,select);
    }
    void route(PvrFrameInput& f,bool world,bool selection,const bool select[2]){
        auto& c=g_pvrCtrl;
        rearm(f);
        for(int h=0;h<2;h++){
            if((select[h] && !previousSelect[h] && (f.buttons&1)) ||
               (f.axes[4+h]>=vrSettings.threshold() && !c.lastTriggerDown[h])) pointer=h;
            previousSelect[h]=select[h];
        }
        if(!world) f.axes[0]=f.axes[1]=0;
        float &x=f.axes[2], &y=f.axes[3];
        const float mag=fmaxf(fabsf(x),fabsf(y));
        const int mode=!world?0:selection?1:2;
        // A gesture belongs to the UI or camera where it began.
        unsigned pad=f.buttons&0xf0;
        if(mode!=previousMode){
            blockedPad|=previousPad;
            direction=0;
            blockTurn=wasDeflected;
            previousMode=mode;
        }
        previousPad=pad;
        blockedPad&=pad;
        f.buttons&=~blockedPad;
        wasDeflected=mag>.15f;
        // A held stick must not become a second step when the D-pad is released.
        if(mode!=2 && pad){
            direction=0;
            blockTurn=wasDeflected;
            x=y=0;
            return;
        }
        if(!wasDeflected) blockTurn=false;
        if(blockTurn){ x=y=0; return; }
        if(mode!=2){
            if(mag<.25f) direction=0;
            if(mag>.55f){
                unsigned next=1u<<(fabsf(x)>fabsf(y)?(x<0?6:7):(y>0?4:5));
                // A fast reversal may skip the neutral sample. Ignore diagonal jitter.
                unsigned opposite=(next&0x50)?next<<1:next>>1;
                if(!direction || direction==opposite) direction=next;
            }
            // Physical D-pad wins if the same hand gesture also moves the stick.
            if(!(f.buttons&0xf0)) f.buttons|=direction;
            x=y=0;
        }
    }
};
static UniversalState universal;

// The helper signals a verified glass selector. Cursor visibility is only
// meaningful while the game owns the foreground.
#ifndef PVR_SELECTION_NAME
#define PVR_SELECTION_NAME L"Local\\PukeVRUniversalSelection"
#endif
static bool SelectionVisible(HWND window){
    static HANDLE event=CreateEventW(nullptr,TRUE,FALSE,PVR_SELECTION_NAME);
    if(event && WaitForSingleObject(event,0)==WAIT_OBJECT_0) return true;
    CURSORINFO ci={sizeof(ci)};
    return (window && GetForegroundWindow()==window && GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING))
        || PvrGetFileAttributes(pvr_path("right_stick_nav"))!=INVALID_FILE_ATTRIBUTES;
}
