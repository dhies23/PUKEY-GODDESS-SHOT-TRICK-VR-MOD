// Offline controller replay. No OpenXR runtime, game mapping or live input.
#include <cassert>
#include <vector>
#include "finger_input.h"
#define PVR_SELECTION_NAME L"Local\\PukeVROfflineTouchTest"
static float trigger=.54f;
static bool simulated(FingerPacket& out,ULONGLONG now){
    out.valid=3;out.tick=now;
    for(auto& hand:out.hand)hand=basicFingers(trigger,false);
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
                        assert(gloves.suit.tracked==(1u<<h) && gloves.count<96);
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
    SetEvent(event);
    {
        room->screen=Match;
        ui={};ui.add(0,.51f,.258f,1,72,0);ui.add(.776f,.593f,1,.998f,73,1);ui.arrange();
        bus->anchor={true,{0,0,0},{1,0,0},{0,1,0}};
        auto pane=ui.panels[3].plane(bus->anchor,bus->aspect);
        for(int h=0;h<2;h++)for(int side=0;side<2;side++){
            Sleep(315);
            float u=side?.907f:.115f,v=side?.804f:.73f;
            RoomPoint point=pane.center+pane.right*(2*u-1)+pane.up*(1-2*v);
            g_pvrCtrl.activeHand=h;
            g_pvrCtrl.aimValid[h]=true;g_pvrCtrl.aimValid[1-h]=false;
            auto frame=[&](float distance,float pull,float shift=0.f){
                trigger=pull;g_pvrCtrl.triggerValue[h]=pull;
                auto pos=point+RoomPoint{shift,0,distance}+GloveDraw::aimOrigin(h)*(-1);
                g_pvrCtrl.aimPose[h].position={pos.x,pos.y,pos.z};
                bus->geometry=50;
                bus->layoutTime=GetTickCount64();
                gameUI(room)->send(ui,bus->layoutTime);shownUI(room)->send(ui,bus->layoutTime);
                prepareHands(room,true,false);
            };
            auto before=bus->tapSeq;
            frame(.20f,0);frame(.20f,.9f);
            assert(!room->enabled && pointerUI(room)->id==72+side && bus->tapSeq==before);
            assert(fabsf(pointerUI(room)->u-u)<.005f && fabsf(pointerUI(room)->v-v)<.005f);
            frame(.20f,0,-point.x);
            assert(!pointerUI(room)->id && room->enabled && bus->rayHand==unsigned(h+1));
            Sleep(115);frame(.05f,0);frame(.008f,0);frame(.003f,0);
            assert(!room->enabled && bus->tapSeq==before+2 && bus->tapId==72+side);
            assert(fabsf(bus->u-u)<.005f && fabsf(bus->v-v)<.005f);
            if(h==1 && side==1){
                Sleep(315);bus->layoutTime=0;prepareHands(room,true,false);
                frame(.003f,0);Sleep(65);frame(.003f,0);
                assert(bus->tapSeq==before+2);
                puts("PASS resting finger cannot confirm twice across a page redraw");
            }
        }
        puts("PASS WB_Choise both hands: touch once, trigger ray over button, clear space restores glass ray");
        ui.battle=true;
        for(int h=0;h<2;h++){
            MoveBar bar;
            bus->anchor={true,{0,0,0},{1,0,0},{0,1,0}};
            bus->move(0,{});
            assert(bar.locate(ui.panels,bus->anchor,bus->aspect));
            assert(bar.center.y<pane.center.y-pane.up.y);
            auto before=bus->tapSeq;
            auto frame=[&](RoomPoint delta,bool down,bool click){
                auto from=bar.center+RoomPoint{0,0,h?.23f:.01f}+delta+GloveDraw::aimOrigin(h)*(-1);
                g_pvrCtrl.activeHand=h;g_pvrCtrl.aimValid[h]=true;g_pvrCtrl.aimValid[1-h]=false;
                g_pvrCtrl.aimPose[h].position={from.x,from.y,from.z};
                g_pvrCtrl.triggerValue[h]=down?.8f:0;
                g_pvrCtrl.triggerDown[h]=down;g_pvrCtrl.triggerClicked[h]=click;
                bus->layoutTime=GetTickCount64();
                shownUI(room)->send(ui,bus->layoutTime);
                prepareHands(room,true,false);
                assert(!room->enabled && bus->tapSeq==before && !pointerUI(room)->id);
            };
            bus->dragTime=0;frame({},false,false);
            assert(bus->dragTime);
            frame({},true,true);
            RoomPoint delta={.10f,.12f,-.085f},offset={};
            frame(delta,true,false);
            assert(bus->offset(0,offset) && fabsf(offset.x-delta.x)<.001f && fabsf(offset.y-delta.y)<.001f && fabsf(offset.z-delta.z)<.001f);
            bus->anchor.center=offset;frame(delta,false,false);
            assert(bus->offset(0,offset) && fabsf(offset.x-.1f)<.001f);
            auto moved=ui.panels[3].plane(bus->anchor,bus->aspect);
            UiHit hit;
            auto pos=moved.center+moved.right*.814f+moved.up*(-.608f);
            assert(hit.cast(ui,bus->anchor,bus->aspect,pos+RoomPoint{0,0,.16f},{0,0,-1}) && hit.id==73);
            frame(delta,true,true);
            float a=.14f,b=.09f;
            g_pvrCtrl.aimPose[h].orientation={cosf(a)*sinf(b),sinf(a)*cosf(b),-sinf(a)*sinf(b),cosf(a)*cosf(b)};
            frame(delta,true,false);
            BoardAngles turn={};assert(bus->offset(0,offset,&turn));
            assert(fabsf(turn.yaw-2*a)<.001f && fabsf(turn.pitch-2*b)<.001f);
            bus->anchor.center=offset;bus->anchor.orient(turn.yaw,turn.pitch);
            frame(delta,false,false);
            moved=ui.panels[3].plane(bus->anchor,bus->aspect);
            pos=moved.center+moved.right*.814f+moved.up*(-.608f);
            auto normal=unitRoom(moved.right.cross(moved.up));hit={};
            assert(hit.cast(ui,bus->anchor,bus->aspect,pos+normal*.16f,normal*(-1)) && hit.id==73);
            Finger finger;float x=0,y=0;bool contact=false;
            for(int j=0;j<2;j++){
                bool tap=finger.sample(bus->anchor,bus->aspect,pos+normal*(j?.01f:.06f),100+j*12,x,y,contact,ui.panels,&ui);
                assert(contact && ui.hit(x,y)->id==73 && finger.onButton(73,tap,ui.panels)==bool(j));
            }
            g_pvrCtrl.aimPose[h].orientation={0,0,0,1};
        }
        puts("PASS close and distant bar drag, 3D movement, no tap or glass confirmation and translated right button");
        puts("PASS both hands yaw and pitch, ray and fingertip coincide after rotation");
        ui.battle=false;ui.count=0;bus->layoutTime=GetTickCount64();
        shownUI(room)->send(ui,bus->layoutTime);ResetEvent(event);prepareHands(room,true,false);
        assert(gloves.count==0 && gloves.suit.tracked);
        SetEvent(event);
        puts("PASS exploration dialog uses spatial panels with no bar");
    }
    {
        ui={};ui.battle=ui.cardPage=true;
        ui.addCard(.42f,.72f,.10f,.20f,-.35f,bus->aspect,81,true);
        ui.add(.82f,.68f,.97f,.89f,82);ui.duel=82;
        ui.add(.73f,.38f,.95f,.46f,83);ui.statusButton=83;ui.arrange();
        bus->anchor={true,{0,0,0},{1,0,0},{0,1,0}};
        auto pane=ui.panels[3].plane(bus->anchor,bus->aspect);
        for(int h=0;h<2;h++)for(unsigned i=0;i<ui.count;i++){
            Sleep(315);
            auto a=ui.buttons[i];
            RoomPoint point=pane.center+pane.right*(a.l+a.r-1)+pane.up*(1-a.t-a.b);
            g_pvrCtrl.aimValid[h]=true;g_pvrCtrl.aimValid[1-h]=false;g_pvrCtrl.activeHand=h;
            auto frame=[&](float d,float pull){
                trigger=g_pvrCtrl.triggerValue[h]=pull;
                auto pos=point+RoomPoint{0,0,d}+GloveDraw::aimOrigin(h)*(-1);
                g_pvrCtrl.aimPose[h].position={pos.x,pos.y,pos.z};
                bus->layoutTime=GetTickCount64();bus->geometry=51;
                gameUI(room)->send(ui,bus->layoutTime);shownUI(room)->send(ui,bus->layoutTime);
                prepareHands(room,true,false);
                assert(!room->enabled && pointerUI(room)->id==a.id);
            };
            auto seq=bus->tapSeq;
            frame(.24f,0);frame(.24f,.91f);assert(bus->tapSeq==seq);
            Sleep(110);frame(.065f,0);frame(.011f,0);frame(.008f,0);
            assert(bus->tapSeq==seq+2 && bus->tapId==a.id);
        }
        puts("PASS both hands: ray and exactly one fingertip tap on tilted card, duel and status");
    }
    room->screen=Normal;
    for(int h=0;h<2;h++){
        g_pvrCtrl.aimValid[h]=true;g_pvrCtrl.aimValid[1-h]=false;
        g_pvrCtrl.activeHand=h;
        trigger=0;Sleep(200);
        prepareHands(room,true,false);
        assert(room->enabled);
        float rest[3];memcpy(rest,room->hand,sizeof(rest));
        trigger=1;Sleep(110);
        prepareHands(room,true,false);
        assert(room->enabled && !memcmp(rest,room->hand,sizeof(rest)));
        g_pvrCtrl.aimValid[h]=false;
        prepareHands(room,true,false);
        assert(!gloves.suit.tracked && gloves.count==0);
        assert(!room->enabled);
    }
    puts("PASS both hands: no trigger-dependent glass drift, tracking loss cancels ray");
    g_pvrCtrl.activeHand=1;
    g_pvrCtrl.aimValid[0]=g_pvrCtrl.aimValid[1]=true;
    g_pvrCtrl.triggerValue[0]=.22f;g_pvrCtrl.triggerValue[1]=0;
    prepareHands(room,true,false);assert(bus->rayHand==1);
    auto started=bus->raySince;
    g_pvrCtrl.triggerValue[0]=0;
    prepareHands(room,true,false);assert(bus->rayHand==1 && bus->raySince==started);
    Sleep(20);g_pvrCtrl.triggerValue[1]=.22f;
    prepareHands(room,true,false);assert(bus->rayHand==2 && bus->raySince>started);
    puts("PASS light trigger switches glass ray; release retains active hand until the next switch");
    CloseHandle(event);
}
