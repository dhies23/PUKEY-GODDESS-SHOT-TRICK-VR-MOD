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
    auto event=CreateEventW(nullptr,TRUE,TRUE,PVR_SELECTION_NAME);
    assert(event && GetLastError()!=ERROR_ALREADY_EXISTS);
    {
        FamHands snapshot={};
        for(int h=0;h<2;h++){
            g_pvrCtrl.aimValid[h]=true;
            g_pvrCtrl.aimPose[h].orientation.w=1;
            g_pvrCtrl.aimPose[h].position={h?.10f:-.10f,.18f,-.50f};
        }
        prepareHands(room,true,false);
        assert(famMailbox(room)->read(snapshot,GetTickCount64()) && snapshot.tracked==3);
        assert(snapshot.tip[0].x<0 && snapshot.tip[1].x>0);
        for(int h=0;h<2;h++){
            assert(fabsf(snapshot.palm[h].z+.484f)<1e-5f);
            g_pvrCtrl.aimValid[h]=false;
        }
        prepareHands(room,true,false);
        assert(famMailbox(room)->read(snapshot,GetTickCount64()) && !snapshot.tracked);
        prepareHands(room,false,true);
        assert(famMailbox(room)->read(snapshot,GetTickCount64()) && !snapshot.tracked);
    }
    room->screen=Match;room->supported=1;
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
            g.panel.anchorValid=false;EnsurePanelAnchor(g.panel);
            auto a=g.panel.anchor.position;
            assert(fabsf(a.z+1.10f)<.0001f && fabsf(menuWidth()-1.28f)<.0001f);
            anchor={true,{a.x,a.y,a.z},{1,0,0},{0,1,0}};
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
    {
        Sleep(315);
        g_pvrCtrl.aimValid[0]=g_pvrCtrl.aimValid[1]=true;
        g_pvrCtrl.aimPose[0].orientation=g_pvrCtrl.aimPose[1].orientation={0,0,0,1};
        for(int h=0;h<2;h++){
            auto a=g.panel.anchor.position;
            g_pvrCtrl.triggerValue[h]=.25f;g_pvrCtrl.triggerValue[1-h]=0;
            for(float u:{.14f,.50f,.91f}){
                const float v=h?.23f:.72f;
                auto from=RoomPoint{a.x+(u-.5f)*menuWidth(),a.y+(.5f-v)*menuHeight(),-.35f};
                auto pos=from+GloveDraw::aimOrigin(h)*(-1);
                g_pvrCtrl.aimPose[h].position={pos.x,pos.y,pos.z};
                g_pvrCtrl.aimPose[1-h].position={0,-.22f,-.28f};
                gameUI(room)->send({},GetTickCount64());
                prepareHands(room,false,true);
                assert(menuRay.active && menuRay.hit && fabsf(menuRay.end.z-a.z)<.0001f);
                assert(gloves.suit.tracked==3 && gloves.count>0 && !menuFinger.id && !room->enabled);
                float reticle[4];auto clicks=g.panel.clickCount;
                g_pvrCtrl.triggerClicked[h]=true;
                assert(UpdatePanelGaze(g.panel,reticle));g_pvrCtrl.triggerClicked[h]=false;
                PvrAimState aim={};assert(pvr_aim_read(pvr_aim_at(bytes),&aim));
                assert(!aim.touchId && aim.clickPending==clicks+1 && !reticle[2]);
                assert(fabsf(aim.normU-u)<.0001f && fabsf(aim.normV-v)<.0001f);
            }
        }
        g_pvrCtrl.aimPose[1].position={1.4f,0,-.28f};prepareHands(room,false,true);
        assert(menuRay.active && !menuRay.hit && !UpdatePanelGaze(g.panel,nullptr));
        g_pvrCtrl.aimValid[0]=g_pvrCtrl.aimValid[1]=false;prepareHands(room,false,true);
        assert(!menuRay.active && !gloves.suit.tracked && !gloves.count);
        introScreen=true;assert(menuWidth()==2.72f);introScreen=false;
        puts("PASS 1.10 m menu, both hands, six ray clicks without widget data and lost tracking");
    }
    {
        room->screen=Match;bus->anchor={true,{0,0,0},{1,0,0},{0,1,0}};
        UiLayout keys={};keys.skill=SkillActive|SkillBack|SkillSkip;
        keys.add(.02f,.90f,.135f,.956f,801);keys.add(.85f,.90f,.965f,.956f,802);keys.arrange();
        for(int h=0;h<2;h++)for(int j=0;j<2;j++){
            Sleep(315);
            auto tile=keys.panels[j];auto a=keys.buttons[j];
            g_pvrCtrl.aimValid[h]=true;g_pvrCtrl.aimValid[1-h]=false;g_pvrCtrl.activeHand=h;
            auto frame=[&](float distance,float pull){
                trigger=g_pvrCtrl.triggerValue[h]=pull;
                auto pos=RoomPoint{tile.x,tile.y,distance-tile.z}+GloveDraw::aimOrigin(h)*(-1);
                g_pvrCtrl.aimPose[h].position={pos.x,pos.y,pos.z};
                bus->geometry=48;bus->layoutTime=GetTickCount64();
                gameUI(room)->send(keys,bus->layoutTime);shownUI(room)->send(keys,bus->layoutTime);
                prepareHands(room,true,false);
                auto cursor=pointerUI(room);
                assert(!room->enabled && cursor->id==a.id && a.contains(cursor->u,cursor->v));
            };
            auto seq=bus->tapSeq;
            frame(.22f,.9f);assert(bus->tapSeq==seq);
            Sleep(115);frame(.065f,0);frame(.015f,0);frame(.006f,0);frame(.003f,0);
            assert(bus->tapSeq==seq+2 && bus->tapId==a.id && a.contains(bus->u,bus->v));
        }
        puts("PASS skill keys: both hands, original UV, ray and exactly one touch each");
        RoomBoard screen={true,{0,-.07f,-storyDepth},{1,0,0},{0,1,0}};
        UiLayout movie={};movie.story=Comic;movie.add(.85f,.90f,.965f,.956f,901);
        room->screen=Comic;room->status=1;room->center=32;
        auto pos=screen.center+RoomPoint{.4075f*storyWidth,-.428f*storyWidth*9/16,1}+GloveDraw::aimOrigin(1)*(-1);
        g_pvrCtrl.aimPose[1].position={pos.x,pos.y,pos.z};g_pvrCtrl.triggerValue[1]=trigger=.85f;
        gameUI(room)->send(movie,GetTickCount64());prepareHands(room,false,false,&screen);
        assert(pointerUI(room)->id==901 && bus->pointerGeometry==32 && !room->enabled && !menuRay.active);
        room->screen=Ending;prepareHands(room,false,false,&screen);
        assert(!pointerUI(room)->id && !gloves.suit.tracked && !gloves.count);
        room->screen=Match;room->status=0;room->center=0;
        puts("PASS Comic skip on story plane, no stale pointer or hands over ending");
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
    {
        ui={};ui.add(.750f,.538f,.999f,.993f,13,1);
        ui.add(.812f,.444f,1,.524f,14);ui.handButton=14;
        ui.add(.812f,.530f,1,.609f,15);ui.statusButton=15;ui.arrange();
        auto pane=ui.panels[3].plane(bus->anchor,bus->aspect);
        for(int h=0;h<2;h++)for(int i:{1,2}){
            Sleep(315);
            auto a=ui.buttons[i];
            auto point=pane.center+pane.right*.76f+pane.up*(1-a.t-a.b);
            g_pvrCtrl.aimValid[h]=true;g_pvrCtrl.aimValid[1-h]=false;g_pvrCtrl.activeHand=h;
            auto frame=[&](float d,float pull){
                trigger=g_pvrCtrl.triggerValue[h]=pull;
                auto pos=point+RoomPoint{0,0,d}+GloveDraw::aimOrigin(h)*(-1);
                g_pvrCtrl.aimPose[h].position={pos.x,pos.y,pos.z};
                bus->layoutTime=GetTickCount64();bus->geometry=52;
                shownUI(room)->send(ui,bus->layoutTime);
                prepareHands(room,true,false);
                assert(pointerUI(room)->id==a.id && !room->enabled);
            };
            auto before=bus->tapSeq;
            frame(.24f,0);frame(.24f,.92f);assert(bus->tapSeq==before);
            Sleep(110);frame(.065f,0);frame(.011f,0);frame(.008f,0);
            assert(bus->tapSeq==before+2 && bus->tapId==a.id);
        }
        puts("PASS both controllers touch and aim at hand/status above large right choice");
        ResetEvent(event);Sleep(215);
        room->supported=RayInspect;
        ui={};ui.fullPage=true;ui.checkPage=CheckStatus;ui.arrange();
        auto frame=[&](){
            bus->layoutTime=GetTickCount64();
            gameUI(room)->send(ui,bus->layoutTime);shownUI(room)->send(ui,bus->layoutTime);
            prepareHands(room,true,false);
        };
        for(int h=0;h<2;h++){
            g_pvrCtrl.aimValid[h]=true;g_pvrCtrl.aimValid[1-h]=false;
            g_pvrCtrl.aimPose[h].position={0,0,0};frame();
            assert(room->enabled==RayInspect && bus->rayHand==h+1 && gloves.count>0 && !pointerUI(room)->id);
            g_pvrCtrl.aimValid[h]=false;frame();assert(!room->enabled);
        }
        g_pvrCtrl.aimValid[1]=true;
        ui.add(.87f,.89f,.99f,.97f,16);
        auto pos=pane.center+pane.right*.86f+pane.up*(-.86f)+RoomPoint{0,0,.26f};
        g_pvrCtrl.aimPose[1].position={pos.x,pos.y,pos.z};frame();
        assert(!room->enabled && pointerUI(room)->id==16);
        g_pvrCtrl.aimPose[1].position={0,0,0};frame();assert(room->enabled==RayInspect);
        room->supported=RayOff;ui.checkPage=CheckHand;frame();assert(!room->enabled);
        ui={};ui.itemPage=ui.fullPage=ui.grouped=true;ui.add(.4f,.82f,.6f,.89f,99);ui.arrange();
        frame();auto withBeam=gloves.count;
        ui.itemPage=false;frame();assert(withBeam>gloves.count && !room->enabled && !pointerUI(room)->id);
        ui.itemPage=true;
        pos=pane.center+pane.up*(-.71f)+RoomPoint{0,0,.26f};
        g_pvrCtrl.aimPose[1].position={pos.x,pos.y,pos.z};frame();
        assert(pointerUI(room)->id==99 && !room->enabled);
        room->screen=Normal;room->supported=RayPickup;SetEvent(event);
        for(int h=0;h<2;h++){
            g_pvrCtrl.aimValid[h]=true;g_pvrCtrl.aimValid[1-h]=false;
            frame();assert(room->enabled==RayPickup && bus->rayHand==h+1 && !pointerUI(room)->id);
            room->status=1;frame();assert(!room->enabled);room->status=0;
        }
        ResetEvent(event);frame();assert(!room->enabled);
        puts("PASS world pickup without HUD, both hands, movie and close, ItemGet idle beam and OK");
        room->supported=RayGlass;SetEvent(event);
        puts("PASS status bottle beam without glass event or HUD, Back priority, hand swap, lost tracking and close");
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
    {
        // Full presenter path. The wrist action resolves the original card
        // even when the controller no longer points at its on-screen button.
        Sleep(320);
        ResetEvent(event);
        room->supported=RayOff;room->screen=Match;room->status=0;
        g_pvrCtrl.aimValid[0]=true;g_pvrCtrl.aimValid[1]=true;
        g_pvrCtrl.aimTracked[0]=true;g_pvrCtrl.aimPose[0].orientation={0,0,0,1};
        g_pvrCtrl.aimPose[0].position={-.072f,-.255f,-.36f};
        auto& a=g_pvrCtrl.aimPose[1];a.orientation={0,0,0,1};
        a.position={0,-.05f,-.36f};
        g_pvrCtrl.triggerValue[1]=0;
        bus->anchor={true,{0,0,0},{1,0,0},{0,1,0}};
        bus->layoutCenter=room->center;bus->geometry=109;
        ui={};ui.battle=ui.cardPage=true;
        ui.addCard(.50f,.50f,.115f,.21f,0,bus->aspect,121,true);ui.arrange();
        unsigned played=3;
        auto replay=[&](){
            auto now=bus->layoutTime=GetTickCount64();
            shownUI(room)->send(ui,now);gameUI(room)->send(ui,now);
            deckSkills(room)->publish(ui,now,[&](unsigned){return played;});
            prepareHands(room,true,false);
        };
        assert(tableEnabled());
        g_pvrCtrl.aimTracked[1]=true;
        {
            auto save=ui;
            ui={};ui.battle=true;ui.fullPage=true;
            ui.add(.05f,.55f,.22f,.73f,81,0);
            ui.add(.76f,.55f,.95f,.73f,82,1);
            ui.setPalms({{27,-1},{L"更改",L"就是它了"}});ui.arrange();
            auto counter=bus->tapSeq;
            auto pull=[&](int held,int click){
                for(int h=0;h<2;h++){
                    g_pvrCtrl.triggerClicked[h]=bool(click&(1<<h));
                    g_pvrCtrl.triggerDown[h]=bool(held&(1<<h));
                    g_pvrCtrl.triggerValue[h]=g_pvrCtrl.triggerDown[h]?.93f:0.f;
                }
                replay();assert(bus->tapSeq==counter);
            };
            pull(0,0);pull(3,3);pull(3,0);
            assert(tablePlay.palmConflict);
            for(int side:{1,2}){
                pull(side,0);pull(3,3-side);pull(3,0);
                assert(tablePlay.palmConflict && !g_pvrCtrl.triggerClicked[0] && !g_pvrCtrl.triggerClicked[1]);
            }
            pull(0,0);assert(!tablePlay.palmConflict);
            for(int h:{0,1}){
                g_pvrCtrl.aimTracked[h]=false;
                pull(1<<h,0);pull(3,1<<(1-h));pull(3,0);
                assert(tablePlay.palmConflict);
                pull(0,0);assert(tablePlay.palmConflict);
                g_pvrCtrl.aimTracked[h]=true;pull(0,0);assert(!tablePlay.palmConflict);
            }
            ui=save;
            puts("PASS untracked trigger blocks conflicting palm action until both hands release");
            puts("PASS presenter: real trigger levels and edges, neither wrist re-press spends a fee");
        }
        replay();replay();assert(ownsTableGrips(room));
        auto seq=bus->tapSeq;
        auto takeCard=[&](){
            // Align the fan with the live right fingertip for the draw, then
            // return the left palm to its original position for the stroke.
            auto& left=g_pvrCtrl.aimPose[0].position;
            auto saved=left;
            left={-.036f,-.124f,-.424f};
            a.position={0,-.05f,-.36f};
            g_pvrCtrl.handGrip[1]=false;replay();
            g_pvrCtrl.handGrip[1]=true;replay();
            left=saved;
        };
        auto draw=[&](){
            takeCard();
            assert(tablePlay.card==121 && tablePlay.actor==1 && pointerUI(room)->id==121);
            Sleep(80);a.position.y+=.10f;replay();
            assert(tablePlay.move.lifted && gloves.labels.count==2 && bus->tapSeq==seq);
        };
        auto stroke=[&](){
            draw();
            Sleep(80);a.position.y=-.08f;replay();
            assert(tablePlay.move.activated && gloves.labels.data.items[0].row==19 && bus->tapSeq==seq);
        };
        stroke();
        g_pvrCtrl.handGrip[1]=false;replay();
        assert(!tablePlay.busy() && !pointerUI(room)->id && bus->tapSeq==seq);
        assert(gloves.labels.count==1 && gloves.labels.data.items[0].row==31);
        draw();
        g_pvrCtrl.triggerValue[1]=.24f;replay();
        assert(!tablePlay.move.activated && !g_pvrCtrl.triggerValue[1]);
        g_pvrCtrl.triggerValue[1]=.87f;g_pvrCtrl.triggerClicked[1]=true;replay();
        assert(!tablePlay.move.activated && !g_pvrCtrl.triggerClicked[1] && !g_pvrCtrl.triggerValue[1]);
        g_pvrCtrl.buttonADown[1]=g_pvrCtrl.buttonAClicked[1]=true;
        g_pvrCtrl.buttonBDown[1]=g_pvrCtrl.buttonBClicked[1]=true;
        replay();
        assert(!tablePlay.busy() && !g_pvrCtrl.buttonADown[1] && !g_pvrCtrl.buttonBDown[1] && bus->tapSeq==seq);
        g_pvrCtrl.buttonADown[1]=g_pvrCtrl.buttonBDown[1]=true;
        replay();
        assert(!g_pvrCtrl.buttonADown[1] && !g_pvrCtrl.buttonBDown[1] && bus->tapSeq==seq);
        replay();
        draw();
        g_pvrCtrl.triggerValue[1]=.83f;g_pvrCtrl.triggerClicked[1]=true;replay();
        assert(!tablePlay.move.activated);
        // Pose is still valid for rendering, but a frozen estimate cannot confirm.
        g_pvrCtrl.aimTracked[1]=false;replay();
        assert(!tablePlay.busy() && bus->tapSeq==seq);
        g_pvrCtrl.aimTracked[1]=true;g_pvrCtrl.triggerValue[1]=.89f;replay();
        assert(!tablePlay.busy() && !g_pvrCtrl.triggerValue[1] && bus->tapSeq==seq);
        replay();
        stroke();
        for(int i=0;i<16 && tablePlay.busy();i++){
            Sleep(45);replay();
            if(tablePlay.busy())assert(bus->tapSeq==seq);
        }
        assert(bus->tapId==(121u|(2u<<24)) && bus->tapSeq==seq+2 && bus->tapGeometry==109);
        replay();assert(bus->tapSeq==seq+2 && !tablePlay.busy());
        g_pvrCtrl.handGrip[1]=false;replay();
        puts("PASS presenter: cancel by release, Back, lost tracking, A and trigger suppression, retry palm stroke, one native tap");

        // From a real deck press to the matching native result. Drive only
        // the presenter and mock the two acknowledgements the game supplies.
        using Flip=TablePlay::CoinPlay;
        auto& flip=tablePlay.coin;
        auto box=coinBus(room);
        auto cups=glassMailbox(bytes);
        {
            // Use the normal hand and panel publishers. Mock only the game
            // cursor sample, target list and delivery acknowledgements.
            using Pair=TablePlay::TwoGlass;
            auto saved=ui;
            auto left=g_pvrCtrl.aimPose[0].position;
            auto& pair=tablePlay.two;
            auto req=liftRequest(room);
            auto before=req->seq;
            played=2;seq=bus->tapSeq;
            Sleep(345);replay();replay();
            a.position={.28f,-.05f,-.36f};
            g_pvrCtrl.handGrip[1]=true;replay();
            assert(!pair.phase && bus->tapSeq==seq);
            takeCard();
            assert(bus->tapSeq==seq+2 && bus->tapId==(121u|(2u<<24)));
            assert(pair.phase==Pair::Opening && tablePlay.actor<0 && !cardPreview(room)->id);
            g_pvrCtrl.handGrip[1]=false;
            ui={};ui.skill=SkillActive|SkillSkip;ui.add(.7f,.8f,.9f,.85f,77);ui.arrange();
            for(int i=0;i<6;i++){Sleep(60);replay();}
            assert(pair.phase==Pair::Opening);
            ui={};ui.skill=SkillActive|SkillBack;ui.add(.1f,.8f,.3f,.85f,76);ui.arrange();
            // Controller positions are absolute. Near targets use head space.
            const float y=g.headPos[1]-.20f;
            g_pvrCtrl.aimPose[0].position={-.216f,y,-.37f};
            a.position={.216f,y,-.37f};
            NearTarget ids[]={{{-.18f,-.216f,-.403f},41},{{.18f,-.216f,-.403f},42},{{0,-.216f,-.403f},43}};
            auto framePair=[&](unsigned index){
                Sleep(38);
                auto t=GetTickCount64();
                room->supported=RayGlass;SetEvent(event);
                cups->send({3u-index,41u+index,0,false,true},t);
                nearMailbox(room)->send(ids+index,3-index,RayGlass,t);
                bus->rayTime=t;room->hovered=1;
                replay();assert(bus->tapSeq==seq+2);
            };
            framePair(0);
            g_pvrCtrl.triggerClicked[1]=true;g_pvrCtrl.triggerValue[1]=1;
            framePair(0);
            assert(pair.phase==Pair::Holding && room->enabled==RayOff && !g_pvrCtrl.triggerClicked[1]);
            g_pvrCtrl.handGrip[1]=true;framePair(0);
            assert(!pair.id[0] && pair.id[1]==42 && req->seq==before);
            g_pvrCtrl.handGrip[0]=true;
            for(int i=0;i<27 && req->seq==before;i++)framePair(0);
            assert(pair.phase==Pair::Sent && req->id==41 && req->hand==1 && bus->rayHand==1);
            auto first=req->seq;*liftAcknowledged(room)=first;
            g_pvrCtrl.handGrip[0]=g_pvrCtrl.handGrip[1]=false;
            framePair(0);assert(pair.phase==Pair::Next);
            room->supported=RayOff;ResetEvent(event);cups->send({},GetTickCount64());
            Sleep(65);replay();
            for(int i=0;i<27 && req->seq==first;i++)framePair(1);
            assert(pair.phase==Pair::Sent && req->seq==first+2 && req->id==42 && req->hand==2 && bus->rayHand==2);
            *liftAcknowledged(room)=req->seq;
            for(int i=0;i<12;i++){
                g_pvrCtrl.triggerClicked[1]=true;g_pvrCtrl.triggerValue[1]=1;
                g_pvrCtrl.handGrip[1]=i>=3 && i<9;
                framePair(1);
                assert(pair.phase==Pair::Finishing && tablePlay.busy());
                assert(!g_pvrCtrl.triggerClicked[1] && room->enabled==RayOff && req->seq==first+2);
                assert(!tablePlay.held[1].state && bus->tapSeq==seq+2);
            }
            room->supported=RayOff;ResetEvent(event);
            for(int i=0;i<7;i++){
                Sleep(38);cups->send({},GetTickCount64());replay();
            }
            assert(!pair.phase && !tablePlay.busy() && req->seq==first+2 && bus->tapSeq==seq+2);
            ui=saved;g_pvrCtrl.aimPose[0].position=left;
            puts("PASS presenter: one double-drink card press, no trigger pick, simultaneous grabs, two game stages and two acknowledgements");
        }
        Sleep(440);replay();
        played=8;seq=bus->tapSeq;draw();
        Sleep(80);a.position.x+=.065f;replay();
        assert(tablePlay.move.activated && !flip.phase);
        for(int i=0;i<17 && !flip.phase;++i){Sleep(40);replay();}
        assert(flip.phase==Flip::Card && bus->tapSeq==seq+2 && bus->tapId==(121u|(2u<<24)));
        ui={};ui.skill=SkillActive|SkillBack;ui.add(.7f,.8f,.9f,.85f,77);ui.arrange();
        room->supported=RayGlass;SetEvent(event);
        DeskGlassFrame onTable={};onTable.count=1;onTable.id[0]=46;onTable.scale=1.9f;
        auto d0=CoinPose::thumbCoinPoint();
        onTable.point[0]={a.position.x+d0.x-g.headPos[0],a.position.y+d0.y-g.headPos[1],a.position.z+d0.z-g.headPos[2]};
        NearTarget candidate={onTable.point[0],46};
        auto aimCup=[&](){
            auto t=GetTickCount64();cups->send({3,46,0,false,true},t);
            nearMailbox(room)->send(&candidate,1,RayGlass,t);deskGlassBus(room)->send(onTable,t);
            bus->rayTime=t;room->hovered=1;replay();
        };
        for(int i=0;i<9;i++){Sleep(40);aimCup();}
        assert(flip.phase==Flip::Aiming && flip.target==46 && bus->rayHand==2);
        a.position.y+=.084f;aimCup();
        assert(flip.phase==Flip::Sent && liftRequest(room)->id==46);
        *liftAcknowledged(room)=flip.serial;room->supported=RayOff;ResetEvent(event);
        ui={};cups->send({},GetTickCount64());g_pvrCtrl.handGrip[1]=false;
        auto widget=[&](int state){box->publish(BYTE(state),GetTickCount64());replay();};
        for(int i=0;i<12;i++){Sleep(40);widget(1);}
        assert(flip.phase==Flip::Flying && !room->enabled && !box->request);
        auto d=flip.settle+CoinPose::palmOffset()*(-1);
        a.position={d.x,d.y,d.z};
        g_pvrCtrl.handGrip[1]=true;widget(1);assert(flip.phase==Flip::Closed);
        g_pvrCtrl.buttonBDown[1]=true;widget(1);
        assert(flip.phase==Flip::Flying && !g_pvrCtrl.buttonBDown[1] && !box->request);
        g_pvrCtrl.handGrip[1]=false;widget(1);
        g_pvrCtrl.handGrip[1]=true;widget(1);assert(flip.phase==Flip::Closed);
        a.orientation={0,0,-.70710678f,.70710678f};g_pvrCtrl.handGrip[1]=false;
        for(int i=0;i<17 && !box->request;i++){Sleep(40);widget(1);}
        assert(flip.phase==Flip::Opening && box->request && bus->tapSeq==seq+2);
        auto request=box->request;widget(3);
        assert(flip.phase==Flip::Face && flip.face==3 && gloves.props.count==1);
        g_pvrCtrl.handGrip[1]=true;widget(3);
        assert(!flip.phase && !box->pendingCard && box->request==request && bus->tapSeq==seq+2);
        puts("PASS presenter: play Heaven/Hell, select, toss, catch, right-B retry, open palm, red face, single submission");
        // Simple has only Select. The glass ray has already gone away by
        // the time a player closes either hand around the airborne coin.
        auto oldSource=universal.source;
        universal.source=0;
        for(int h:{0,1}){
            auto old=vrTracking.profiles[h];
            vrTracking.profiles[h]=6;
            const auto& offset=CoinPose::palmOffset();
            auto& pose=g_pvrCtrl.aimPose[h];
            pose.orientation={0,0,0,1};
            pose.position={.08f+(h?-offset.x:offset.x),g.headPos[1]-.1f-offset.y,-.4f-offset.z};
            flip={};flip.phase=Flip::Flying;flip.hand=1;
            flip.settle={.08f,g.headPos[1]-.1f,-.4f};flip.tossed=GetTickCount64()-650;
            flip.since=flip.tossed;flip.normal={-1,0,0};flip.axis={0,1,0};
            g_pvrCtrl.handGrip[0]=g_pvrCtrl.handGrip[1]=false;
            auto select=[&](bool down,bool clicked){
                g_pvrCtrl.triggerValue[h]=down?1.f:0.f;
                g_pvrCtrl.triggerDown[h]=down;g_pvrCtrl.triggerClicked[h]=clicked;
                widget(1);
                assert(!g_pvrCtrl.triggerDown[h] && !g_pvrCtrl.triggerClicked[h] && !g_pvrCtrl.handGrip[h]);
                assert(!room->enabled && bus->tapSeq==seq+2 && box->request==request);
            };
            select(false,false);select(true,true);
            assert(flip.phase==Flip::Closed && flip.hand==h);
            pose.orientation={0,0,h?-.70710678f:.70710678f,.70710678f};
            select(true,false);assert(!flip.opened);
            select(false,false);assert(flip.opened);
            flip.reset(room);vrTracking.profiles[h]=old;
        }
        universal.source=oldSource;
        puts("PASS presenter: Simple Select catches in either hand with the glass ray off; palm opens only on release");
    }
    // Replay exactly the same four-target menu on the title and on an
    // in-world Slate plane. No native click may escape the local VR tab.
    for(bool menu:{true,false}){
        vrSettings.defaults(false);
        room->screen=menu?Normal:Match;room->status=room->supported=0;
        bus->aspect=16.f/9;bus->anchor={true,{0,1.65f,-1},{1,0,0},{0,1,0}};
        g.headQNow[0]=g.headQNow[1]=g.headQNow[2]=0;g.headQNow[3]=1;
        g.headPos[0]=g.headPos[2]=0;g.headPos[1]=1.65f;
        g.panel.anchorValid=false;EnsurePanelAnchor(g.panel);
        ui={};ui.fullPage=true;ui.groupBody();
        for(int i=0;i<3;i++)ui.add(.0885f+i*.27778f,.2501f,.3559f+i*.27778f,.326f,1700+i);
        ui.add(.26f,.39f,.49f,.54f,1770);
        auto plane=ui.panels[3].plane(bus->anchor,bus->aspect);
        if(menu){
            auto p=g.panel.anchor.position;
            plane={true,{p.x,p.y,p.z},{menuWidth()*.5f,0,0},{0,menuHeight()*.5f,0}};
        }
        g_pvrCtrl.activeHand=1;g_pvrCtrl.aimValid[0]=false;
        g_pvrCtrl.aimValid[1]=g_pvrCtrl.aimTracked[1]=true;g_pvrCtrl.handGrip[1]=false;
        auto seq=bus->tapSeq;
        auto pulse=[&](float u,float v,bool click){
            auto t=GetTickCount64();bus->layoutTime=t;bus->layoutCenter=room->center;
            vrPageAt(room)->publish(2,DWORD(t),3);
            gameUI(room)->send(ui,t);shownUI(room)->send(ui,t);
            auto target=plane.center+plane.right*(2*u-1)+plane.up*(1-2*v);
            auto hand=target+RoomPoint{0,0,.26f}+GloveDraw::aimOrigin(1)*(-1);
            g_pvrCtrl.aimPose[1]={{0,0,0,1},{hand.x,hand.y,hand.z}};
            g_pvrCtrl.triggerValue[1]=click?.9f:0;
            g_pvrCtrl.triggerDown[1]=g_pvrCtrl.triggerClicked[1]=click;
            prepareHands(room,!menu,menu);
            assert(gloves.panel.visible && gloves.panel.settings && vrOptions.tab==2);
            assert(bus->tapSeq==seq && !menuTap && !g_pvrCtrl.triggerDown[1] && !g_pvrCtrl.triggerClicked[1]);
        };
        auto pull=[&](float u,float v){
            pulse(u,v,false);Sleep(161);pulse(u,v,true);pulse(u,v,false);
        };
        pull(.816f,.082f);assert(vrOptions.open);
        pull(.467f,.51f);assert(vrSettings.values[VrPreferences::SeatHeight]==2);
        // Title and paused matches previously lost an entire sheet each
        // time any tab was missing, even though the draft was still open.
        pulse(.2222f,.28f,false);
        Sleep(157);
        auto keepSheet=[&](){
            prepareHands(room,!menu,menu);
            assert(gloves.panel.visible && gloves.panel.settings && vrOptions.open);
            assert(vrTabConsumes && !menuTap && bus->tapSeq==seq);
            assert(vrSettings.values[VrPreferences::SeatHeight]==2 && vrOptions.tab==2);
            const auto& b=gloves.panel.board;
            assert(TablePlay::close(b.center,plane.center,.0001f) && TablePlay::close(b.right,plane.right,.0001f));
        };
        for(int i=0;i<360;i++){
            auto t=GetTickCount64();
            auto frame=ui;
            frame.buttons[i%3].id=0;
            if(i%6==1)frame.count=0;
            if(i%6==2)frame={};
            bus->layoutTime=i%6==3?t-500:t;
            vrPageAt(room)->publish(2,DWORD(t),3);
            gameUI(room)->send(frame,t);shownUI(room)->send(frame,t);
            if(i%6==4)vrPageAt(room)->stamp=0;
            const bool busy=i%6==5;
            auto box=menu?gameUI(room):shownUI(room);
            if(busy)InterlockedIncrement(&box->seq);
            // Missing active tab must not cancel or forward to id zero.
            g_pvrCtrl.triggerDown[1]=g_pvrCtrl.triggerClicked[1]=i==0;
            keepSheet();
            if(busy)InterlockedIncrement(&box->seq);
        }
        g_pvrCtrl.aimValid[1]=false;
        g_pvrCtrl.ready=false;
        keepSheet();
        g_pvrCtrl.ready=g_pvrCtrl.aimValid[1]=true;
        pulse(.2f,.42f,false);
        vrOptions.calibrate(false);
        vrOptions.setBody(VrFit::Seated,183);
        vrPageAt(room)->stamp=0;
        keepSheet();
        assert(vrOptions.setup.active && vrOptions.setup.fit.bodyCm==183);
        vrOptions.abortSetup();
        pull(.315f,.37f);assert(vrOptions.group==1);
        pull(.846f,.83f);assert(!vrOptions.open && !vrSettings.values[VrPreferences::SeatHeight]);
        pull(.816f,.082f);assert(vrOptions.open);
        // After recovery switch to one live native tab, once, at the
        // correct native target. Other tabs can still be animated.
        ui.buttons[0].id=0;
        pulse(.50f,.28f,false);
        Sleep(158);
        g_pvrCtrl.triggerDown[1]=g_pvrCtrl.triggerClicked[1]=true;
        g_pvrCtrl.triggerValue[1]=.9f;
        auto stamp=GetTickCount64();
        bus->layoutTime=stamp;
        vrPageAt(room)->publish(2,DWORD(stamp),3);
        gameUI(room)->send(ui,stamp);shownUI(room)->send(ui,stamp);
        prepareHands(room,!menu,menu);
        assert(!vrOptions.open && vrOptions.tab==1 && !g_pvrCtrl.triggerClicked[1]);
        if(menu)assert(menuTap && menuFinger.id==1701 && bus->tapSeq==seq);
        else assert(!menuTap && bus->tapSeq==seq+2 && bus->tapId==1701);
        seq=bus->tapSeq;
        pull(.816f,.082f);assert(vrOptions.open);
        vrPageAt(room)->publish(menu?1:4,GetTickCount());
        prepareHands(room,!menu,menu);
        assert(!gloves.panel.settings && !vrOptions.open && !vrTabConsumes);
        // No world anchor from the previous settings visit can reappear.
        if(!menu){
            vrPageAt(room)->publish(2,GetTickCount());
            bus->layoutTime=0;
            prepareHands(room,true,false);
            assert(!gloves.panel.visible);
        }
    }
    puts("PASS 720 interrupted layouts, missing and animated tabs, sleeping controllers, calibration, no stale tab clicks");
    puts("PASS VR tab on title and 3D pause screen, live native tab, adjustment, group, rollback and input capture");
    {
        // The first calibration can overlap a resumed story. Preserve its
        // draft while a cinematic owns the controls, then restore it.
        vrSettings.defaults(false);vrSettings.loaded=true;vrSettings.fit={};vrOptions={};
        vrOptions.calibrate(true);vrOptions.setBody(VrFit::Seated,181);
        room->status=0;room->screen=Normal;
        g_pvrCtrl.triggerClicked[1]=g_pvrCtrl.triggerDown[1]=false;g_pvrCtrl.triggerValue[1]=0;
        prepareHands(room,true,false);
        assert(vrOptions.onboarding() && gloves.panel.visible && vrTabConsumes);
        room->status=1;
        g_pvrCtrl.triggerClicked[1]=g_pvrCtrl.triggerDown[1]=true;g_pvrCtrl.triggerValue[1]=.88f;
        prepareHands(room,true,false);
        assert(!gloves.panel.visible && !vrTabConsumes && g_pvrCtrl.triggerClicked[1]);
        assert(vrOptions.onboarding() && vrOptions.setup.fit.bodyCm==181);
        g_pvrCtrl.triggerClicked[1]=false;room->status=0;
        prepareHands(room,true,false);
        assert(gloves.panel.visible && vrTabConsumes && !g_pvrCtrl.triggerDown[1]);
        assert(vrOptions.onboarding() && vrOptions.setup.fit.bodyCm==181);
        g.headQNowValid=false;g_pvrCtrl.triggerDown[1]=g_pvrCtrl.triggerClicked[1]=true;
        prepareHands(room,true,false);
        assert(!gloves.panel.visible && !g_pvrCtrl.triggerClicked[1] && vrOptions.onboarding());
        g.headQNowValid=true;prepareHands(room,true,false);
        assert(gloves.panel.visible && vrTabConsumes && vrOptions.onboarding());
        vrOptions.cancel();
        puts("PASS first calibration yields input to cinematics; tracking gaps keep draft and guard against blind taps");
    }
    CloseHandle(event);
}
