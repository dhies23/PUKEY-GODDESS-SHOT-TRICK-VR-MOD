#pragma once
#include "pvr_paths.h"
#include "vr_comfort.h"
#include "vr_calibration.h"
#include <cmath>
#include <cwchar>

// Numeric options are persisted in their displayed units. The first five keys
// and the legacy marker keep existing launcher and user configurations working.
struct VrPreferences {
    enum Field { Hands, Head, Guide, Explore, MatchClips, EyeHeight, SeatHeight, SeatDistance, MenuScale,
                 TurnMode, TurnSpeed, SnapAngle, Pitch, Deadzone, Vibration, Beam, Trigger, Grip, Pointer,
                 Count, Recenter=Count };
    struct Spec { const wchar_t *key,*title,*tip; int lo,hi,step,initial; };
    static const Spec& spec(int i){
        static const Spec table[]={
            {L"HandSmoothing",L"手部防抖",L"同时稳定手和射线，快速动作保持跟手",0,3,1,2},
            {L"HeadSmoothing",L"头部防抖",L"减轻静止时的轻微抖动",0,3,1,2},
            {L"ShowGuide",L"主菜单手柄指南",L"按当前手柄显示操作图解",0,1,1,1},
            {L"Explore3D",L"探索女主 3D",L"下次启动生效，支持摸头、击掌",0,1,1,0},
            {L"Match3D",L"对局女主 3D",L"下次启动生效，使用 3D 预渲染动作",0,1,1,0},
            {L"ExploreHeightCm",L"探索视点高度",L"正值抬高探索视点，不影响对局",-40,40,2,0},
            {L"SeatHeightCm",L"对局座高",L"正值抬高视点，杯子和桌面触点同步调整",-24,24,2,0},
            {L"SeatDistanceCm",L"座位前后",L"正值后移，负值靠近桌子",-12,24,2,0},
            {L"MenuScale",L"菜单大小",L"调整主菜单和场景内设置窗口的大小",80,120,5,100},
            {L"TurnMode",L"摇杆转向",L"分段转向每次拨动只转一次，回中后可再转",0,2,1,1},
            {L"TurnSpeed",L"平滑转速",L"平滑转向时的水平速度",40,180,10,100},
            {L"SnapAngle",L"分段角度",L"分段转向时每次拨动的角度",15,90,15,30},
            {L"VerticalLook",L"摇杆俯仰",L"仅控制探索中的上下视角，头部仍可自由转动",0,2,1,1},
            {L"TurnDeadzone",L"转向死区",L"调高可减少摇杆回中时的漂移",5,40,5,15},
            {L"HapticStrength",L"手柄震动",L"调整按键、碰杯和动作确认的震动强度",0,100,10,100},
            {L"RayWidth",L"射线粗细",L"调整射线和落点标记，不改变命中范围",50,180,10,100},
            {L"TriggerThreshold",L"扳机触发力度",L"数值越小，模拟扳机越容易按下",35,85,5,55},
            {L"GripThreshold",L"握把触发力度",L"仅作用于支持模拟握力的手柄",42,92,5,82},
            {L"PointerHand",L"射线优先手",L"轻扣另一侧扳机可临时切换，不改变持牌手",0,2,1,0},
            {L"",L"视角回正",L"面向正前方后点选，重设菜单和座位中心",0,0,1,0}
        };
        static_assert(_countof(table)==Count+1,"VR settings list");
        return table[i];
    }
    VrFit fit;
    int values[Count]={};
    DWORD lastRead=0;
    bool loaded=false;
    VrPreferences(){defaults(false);}
    void defaults(bool legacy){
        for(int i=0;i<Count;++i)values[i]=spec(i).initial;
        if(legacy)values[Explore]=values[MatchClips]=1;
    }
    static const wchar_t* key(int i){return spec(i).key;}
    VrComfort comfort()const{return {values[EyeHeight],values[SeatHeight],values[SeatDistance],values[MenuScale]};}
    float threshold(bool grip=false)const{return values[grip?Grip:Trigger]*.01f;}
    float haptic(float amplitude)const{return fminf(1.f,amplitude*(values[Vibration]*.01f));}
    void read(const wchar_t* file,bool legacy){
        defaults(legacy);
        fit=VrFit::read(file);
        for(int i=0;i<Count;++i){
            wchar_t raw[32]={};wchar_t* end=nullptr;
            DWORD length=GetPrivateProfileStringW(L"VR",key(i),L"",raw,_countof(raw),file);
            if(!length || length>=_countof(raw)-1)continue;
            long n=wcstol(raw,&end,10);
            const auto& s=spec(i);
            if(end!=raw && !*end && n>=s.lo && n<=s.hi)values[i]=int(n);
        }
        loaded=true;
    }
    void refresh(DWORD now){
        if(loaded && now-lastRead<1200)return;
        lastRead=now;
        read(pvr_path_w(L"vr_settings.ini"),GetFileAttributesW(pvr_path_w(L"fam\\disabled"))==INVALID_FILE_ATTRIBUTES);
    }
    bool write(int i,int v,const wchar_t* file)const{
        if(i<0 || i>=Count || v<spec(i).lo || v>spec(i).hi)return false;
        wchar_t buf[16];swprintf_s(buf,L"%d",v);
        return WritePrivateProfileStringW(L"VR",key(i),buf,file)!=0;
    }
    bool cycle(int row,const wchar_t* file,int chosen=-1){
        if(row<0 || row>=Count)return false;
        auto& s=spec(row);
        int next=chosen==-1?(values[row]+s.step>s.hi?s.lo:values[row]+s.step):chosen;
        if(!write(row,next,file))return false;
        values[row]=next;return true;
    }
};
static VrPreferences vrSettings;

// One draft covers both subpages. Native dialogs and tracking interruptions
// must never turn an unfinished edit into a write to disk.
struct VrOptions {
    bool open=false,error=false,back=false;
    int group=0,tab=0;
    VrPreferences original;
    struct Setup {
        bool active=false,first=false;
        int step=0;
        VrPreferences entry;
        VrFit fit;
        VrEyeSample eyes;
    } setup;
    bool offered=false,pendingCenter=false;
    bool onboarding()const{return setup.active && setup.first;}
    bool firstDue()const{return !offered && !open && vrSettings.loaded && !vrSettings.fit.valid();}
    void calibrate(bool first){
        if(setup.active || (first && !firstDue()) || (!first && !open))return;
        if(first){offered=true;enter();}
        setup={};setup.active=true;setup.first=first;
        setup.entry=vrSettings;setup.fit=vrSettings.fit;
        if(!setup.fit.valid())setup.fit.posture=VrFit::Seated;
        setup.fit.eyeCm=0;
        back=error=false;
    }
    void suggest(){
        auto v=setup.fit.propose();
        vrSettings.values[VrPreferences::EyeHeight]=v.view;
        vrSettings.values[VrPreferences::SeatHeight]=v.seat;
        vrSettings.values[VrPreferences::SeatDistance]=v.reach;
    }
    void estimate(VrEyeSample::Phase phase=VrEyeSample::Manual){
        setup.eyes.clearWindow(phase);
        setup.fit.eyeCm=0;suggest();
    }
    void measure(ULONGLONG now){
        setup.eyes.restart(now);
    }
    void track(ULONGLONG now,bool floor,bool tracked,bool level,const float* point){
        if(!setup.active || setup.step!=1 || !setup.eyes.busy())return;
        int height=setup.eyes.sample(now,floor,tracked,level,point,setup.fit);
        if(height){setup.fit.eyeCm=height;suggest();}
        else if(!setup.eyes.busy())estimate(setup.eyes.phase);
    }
    void abortSetup(){
        if(!setup.active)return;
        if(setup.first){cancel();return;}
        vrSettings=setup.entry;setup={};back=error=false;
    }
    void previous(){
        back=error=false;
        if(!setup.active){cancel();return;}
        if(!setup.step){abortSetup();return;}
        if(--setup.step==0 && setup.eyes.busy())setup.eyes={};
    }
    void setBody(int posture,int cm){
        cm=cm<120?120:cm>220?220:cm;
        if(setup.fit.posture==posture && setup.fit.bodyCm==cm)return;
        setup.eyes={};setup.fit={posture,cm,0};
    }
    // First run has its own commit. Relaunching the guide from VR settings
    // applies to the existing draft, retaining the Settings Back contract.
    bool next(ULONGLONG now,const wchar_t* file){
        if(!setup.active)return false;
        if(setup.step==0){
            setup.step=1;
            if(setup.eyes.phase==VrEyeSample::Idle)measure(now);
        }else if(setup.step==1){
            if(!setup.eyes.busy())setup.step=2;
        }else{
            vrSettings.fit=setup.fit;
            if(setup.first)return save(file);
            setup={};pendingCenter=true;error=false;
        }
        return false;
    }
    void enter(){
        if(!open){original=vrSettings;group=0;error=false;open=true;}
    }
    void cancel(){
        if(open)vrSettings=original;
        open=error=back=pendingCenter=false;setup={};
    }
    bool save(const wchar_t* file){
        if(!open)return false;
        for(int i=0;i<VrPreferences::Count;++i)
            if(original.values[i]!=vrSettings.values[i] && !vrSettings.write(i,vrSettings.values[i],file)){
                for(int j=0;j<i;++j)if(original.values[j]!=vrSettings.values[j])original.write(j,original.values[j],file);
                error=true;return false;
            }
        // Write the completion record last. A failed first run must prompt
        // again and a failed recalibration must keep the old record.
        if(!(vrSettings.fit==original.fit) && !vrSettings.fit.write(file)){
            for(int i=0;i<VrPreferences::Count;++i)if(original.values[i]!=vrSettings.values[i])original.write(i,original.values[i],file);
            error=true;return false;
        }
        open=error=back=pendingCenter=false;setup={};
        return true;
    }
    static int field(int page,int slot){
        using V=VrPreferences;
        static const int fields[2][10]={
            {V::EyeHeight,V::SeatHeight,V::SeatDistance,V::MenuScale,V::Recenter,
             V::TurnMode,V::TurnSpeed,V::SnapAngle,V::Pitch,V::Deadzone},
            {V::Hands,V::Head,V::Vibration,V::Beam,V::Pointer,
             V::Trigger,V::Grip,V::Guide,V::Explore,V::MatchClips}};
        return fields[page][slot];
    }
};
static VrOptions vrOptions;

struct VrTurning {
    bool held=false;
    struct Step {float yaw,pitch;};
    Step sample(float x,float y,float dt,bool active,bool seated,const VrPreferences& prefs){
        using V=VrPreferences;
        const auto& v=prefs.values;
        const float dz=v[V::Deadzone]*.01f;
        if(!std::isfinite(x) || !std::isfinite(y) || !active || !(dt>0.f && dt<.25f)){
            held=true;return {};
        }
        auto shape=[&](float a){
            float m=fminf(1.f,fmaxf(0.f,(fabsf(a)-dz)/(1-dz)));
            return (a<0?-1.f:1.f)*m*m;
        };
        float yaw=0;
        if(fabsf(x)<=fmaxf(.25f,dz))held=false;
        if(v[V::TurnMode]==1)yaw=shape(x)*v[V::TurnSpeed]*dt;
        if(v[V::TurnMode]==2 && !held && fabsf(x)>=.66f){
            yaw=(x>0?1.f:-1.f)*v[V::SnapAngle];held=true;
        }
        if(v[V::TurnMode]!=2 && fabsf(x)>=.66f)held=true;
        float pitch=(!seated && v[V::Pitch])?shape(y)*65.f*dt*(v[V::Pitch]==2?-1.f:1.f):0;
        return {yaw,pitch};
    }
};
