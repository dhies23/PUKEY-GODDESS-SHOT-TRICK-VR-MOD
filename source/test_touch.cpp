// Offline controller replay. No OpenXR runtime, game mapping or live input.
#include <cassert>
#include <vector>
#include "finger_input.h"
#define PVR_SELECTION_NAME L"Local\\PukeVROfflineTouchTest"
static bool simulated(FingerPacket& out,ULONGLONG now){
    out.valid=3;out.tick=now;
    for(auto& hand:out.hand)hand=basicFingers(.54f,false);
    return true;
}
#define readFingers simulated
#include "xr_present.cpp"
#undef readFingers
int main(){
    SetErrorMode(SEM_NOGPFAULTERRORBOX);
    alignas(8) BYTE bytes[4096]={};
    g.headView=(PvrHeadFrame*)bytes;
    g.headQNowValid=g.headPosValid=g.fovKnown=g_windowPanel=true;
    g.headQNow[3]=1;
    g_pvrCtrl.ready=true;
    auto room=spatialControl(bytes);
    auto bus=touchBus(room);
    room->screen=Match;room->supported=1;
    auto event=CreateEventW(nullptr,TRUE,TRUE,PVR_SELECTION_NAME);
    assert(event && GetLastError()!=ERROR_ALREADY_EXISTS);
    UiLayout ui={};
    ui.add(.701458f,.632222f,.754792f,.727037f,44792);
    ui.add(.923542f,.168704f,.970208f,.251667f,43605);
    ui.add(.181250f,.329630f,.231250f,.418519f,43600);
    ui.add(.812500f,.444444f,1,.524074f,43576);
    ui.add(.020833f,.027778f,.085938f,.074074f,35930);
    ui.arrange();
    bus->aspect=16.f/9;
    bus->anchor={true,{-.0204f,1.0882f,.1593f},{1.00109f,0,.11782f},{0,.567f,0}};
    for(int scenario=0;scenario<4;scenario++){
        const bool menu=scenario==3;
        RoomBoard anchor=bus->anchor;
        if(scenario==1){ui.groupBody();ResetEvent(event);}
        if(scenario==2){ui.fullPage=true;ui.arrange();assert(ui.activeCount()==1);}
        if(menu){
            room->screen=Normal;
            g.panel.anchorValid=true;g.panel.anchor.position={0,-.085f,-.49f};
            anchor={true,{0,-.085f,-.49f},{1,0,0},{0,1,0}};
            memset(ui.panels,0,sizeof(ui.panels));
            ui.panels[0]={0,0,1,1,0,0,0,menuWidth(),0};
        }
        for(int h=0;h<2;h++){
            g_pvrCtrl.activeHand=h;
            g_pvrCtrl.aimValid[h]=true;g_pvrCtrl.aimValid[1-h]=false;
            g_pvrCtrl.triggerValue[h]=.20f;
            auto& pose=g_pvrCtrl.aimPose[h];pose.orientation.w=1;
            auto tip=GloveDraw::fingertip(basicFingers(.54f,false),h);
            for(unsigned i=0;i<ui.count;i++){
                Sleep(315);
                const auto& button=ui.buttons[i];
                float u=(button.l+button.r)/2,v=(button.t+button.b)/2;
                int hits=0;
                for(auto tile:ui.panels){
                    if(!tile.active() || u<tile.l || u>=tile.r || v<tile.t || v>=tile.b)continue;
                    auto plane=tile.plane(anchor,bus->aspect);
                    auto normal=plane.right.cross(plane.up);normal=normal*(1/sqrtf(dotRoom(normal,normal)));
                    auto pt=plane.center+plane.right*(2*u-1)+plane.up*(1-2*v);
                    auto frame=[&](float dz){
                        auto point=pt+normal*dz+tip*(-1);
                        pose.position={point.x,point.y,point.z};
                        bus->geometry=41+scenario;
                        bus->layoutTime=GetTickCount64();
                        gameUI(room)->send(ui,bus->layoutTime);shownUI(room)->send(ui,bus->layoutTime);
                        prepareHands(room,!menu,menu);
                        assert(gloves.count>0 && gloves.count<448);
                        if(menu){float reticle[4];assert(UpdatePanelGaze(g.panel,reticle));}
                    };
                    auto seq=bus->tapSeq;auto clicks=g.panel.clickCount;
                    frame(.055f);frame(.022f);
                    assert(!room->enabled && bus->tapSeq==seq && g.panel.clickCount==clicks);
                    frame(h?-.044f:.009f);frame(0);frame(.012f);frame(.004f);
                    if(menu){
                        PvrAimState aim={};assert(pvr_aim_read(pvr_aim_at(bytes),&aim));
                        assert(aim.touchId==button.id && aim.clickPending==clicks+1 && bus->tapSeq==seq);
                    }else {
                        assert(bus->tapSeq==seq+2 && bus->tapId==button.id && button.contains(bus->u,bus->v));
                        assert(bus->geometry==bus->tapGeometry && bus->geometry==bus->pointerGeometry);
                    }
                    hits++;
                }
                assert(hits==1);
            }
        }
        printf("PASS both hands, five button locations, scenario %d\n",scenario);
    }
    CloseHandle(event);
}
