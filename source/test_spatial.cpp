#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <cassert>
#include <cstdio>
#include <cmath>
#include <initializer_list>
#include "cinema_widgets.h"
#include "spatial_ui.h"
#define LogLine printf
#include "white_gloves.h"
#include "test_tailor.h"
#include "test_cards.h"
#include "test_desk_hits.h"
#include "test_coin_native.h"
#include "test_native_prompts.h"

int main(int argc,char** argv){
    SetErrorMode(SEM_NOGPFAULTERRORBOX);
    testDeskHits();
    testNativeCoin();
    testNativePrompts();
    bool live=argc>1 && !strcmp(argv[1],"--live");
    bool preview=argc>1;
    FingerPacket steam={};
    if(live){
        for(int i=0;i<120;i++){
            if(readFingers(steam,GetTickCount64()) && steam.valid==3)break;
            Sleep(20);
        }
        if(steam.valid!=3){puts("No live SteamVR finger sample");return 2;}
        printf("PASS SteamVR joint input L/R levels %d %d\n",steam.hand[0].level,steam.hand[1].level);
    }
    assert(!useTheatre(PlayerAnimation) && !useTheatre(Match) && !useTheatre(Normal));
    assert(useTheatre(Ending) && useTheatre(Opening) && useTheatre(Comic));
    assert(classifyWidget("WB_MainGame_C",13)==Match);
    testCards();
    RoomBoard anchor={true,{0,0,0},{1,0,0},{0,1,0}};
    UiLayout ui={};
    // Measured button bounds on the 3840 x 2160 choice screen.
    ui.add(3546.4f/3840,364.4f/2160,3725.6f/3840,543.6f/2160,11);
    ui.add(2693.6f/3840,1365.6f/2160,2898.4f/3840,1570.4f/2160,12);
    ui.add(.4f,.41f,.6f,.49f,13);
    ui.arrange();
    assert(ui.panels[0].b<.169f && ui.panels[3].r>.755f);
    assert(!ui.hit(.38f,.3f));
    UiMailbox mb={};UiLayout copied={};
    mb.send(ui,100);
    assert(mb.get(copied,130) && copied.count==3 && !mb.get(copied,420));
    UiHit testHit;
    for(unsigned j=0;j<ui.count;j++){
        auto button=ui.buttons[j];
        float u=.5f*(button.l+button.r),v=.5f*(button.t+button.b);
        int hits=0;
        for(auto& tile:ui.panels){
            if(u<tile.l || u>=tile.r || v<tile.t || v>=tile.b)continue;
            auto p=tile.plane(anchor,16.f/9);
            auto pos=p.center+p.right*(2*u-1)+p.up*(1-2*v);
            auto n=p.right.cross(p.up); n=n*(1/sqrtf(dotRoom(n,n)));
            UiHit a;
            assert(a.cast(ui,anchor,16.f/9,pos+n*.25f,n*(-1)));
            assert(a.id==button.id && fabsf(a.u-u)<.0001f && fabsf(a.v-v)<.0001f);
            testHit=a;hits++;
        }
        assert(hits==1);
    }
    puts("PASS auto cuts, ray hits and layout expiry");
    {
        PanelHold hold;
        for(int round=0;round<500;round++){
            ULONGLONG start=1000*round;
            auto page=ui;page.fullPage=true;page.arrange();hold.apply(page,start);
            assert(page.activeCount()==1);
            for(int dt:{1,20,85,120,159,160,200}){
                auto live=ui;live.buttons[0].id=200+dt;
                hold.apply(live,start+dt);
                assert(live.activeCount()==(dt<160?1:5) && live.buttons[0].id==200+dt);
            }
            auto group=ui;group.groupBody();hold.apply(group,start+250);
            auto live=ui;hold.apply(live,start+390);assert(live.activeCount()==2);
            live=ui;hold.apply(live,start+410);assert(live.activeCount()==5);
        }
        puts("PASS 500 popup transitions, no stale control replay, immediate merge and delayed split");
    }
    {
        UiLayout page={};page.fullPage=true;page.add(.40f,.4f,.45f,.5f,79);page.arrange();
        auto& tile=page.panels[3];auto p=tile.plane(anchor,16.f/9);
        Finger pad;
        auto probe=[&](float left,float z,ULONGLONG now){
            auto tip=p.center+p.right*(-.2f)+p.up*.10f+RoomPoint{-left,0,z};
            float u=0,v=0;bool close=false;
            bool tap=pad.sample(anchor,16.f/9,tip,now,u,v,close,page.panels,&page);
            auto a=close?page.hit(u,v):nullptr;
            assert(!close || a);
            return pad.onButton(a?a->id:0,tap,page.panels);
        };
        assert(!probe(.012f,.04f,100) && !probe(.012f,0,115));
        assert(!probe(.006f,.022f,130) && probe(.006f,-.045f,146));
        assert(!probe(.006f,.025f,160) && !probe(.006f,0,175));
        assert(!probe(.004f,.04f,190) && probe(.004f,.009f,210));
        assert(pointingFinger(.59f,.21f) && !pointingFinger(.94f,.1f) && !pointingFinger(.15f,.60f));
        puts("PASS small icon margin, fast crossing, release distance, partial curl and closed hand");
    }
    for(float bottom:{200.f/2160,450.f/2160}){
        UiLayout cards={};
        cards.dialogueBottom=bottom;
        cards.add(.30f,.62f,.425f,.99f,21);
        cards.add(.7f,.76f,.76f,.87f,22);
        cards.arrange();
        assert(cards.grouped && cards.activeCount()==2);
        auto& title=cards.panels[0];
        auto& body=cards.panels[3];
        assert(title.b>bottom && title.b==body.t && title.width/title.z>1.8f);
        auto plane=body.plane(anchor,16.f/9);
        auto pt=plane.center+plane.right*(-.28f)+plane.up*(-.6f);
        UiHit pick;
        assert(pick.cast(cards,anchor,16.f/9,pt+RoomPoint{0,0,.1f},{0,0,-1}) && pick.id==21);
        Finger finger;
        float u,v;bool close;
        assert(!finger.sample(anchor,16.f/9,pt+RoomPoint{0,0,.04f},10,u,v,close,cards.panels));
        assert(finger.sample(anchor,16.f/9,pt,30,u,v,close,cards.panels) && cards.hit(u,v)->id==21);
        auto touch=[&](float dz,ULONGLONG now,unsigned id){
            bool tap=finger.sample(anchor,16.f/9,pt+RoomPoint{0,0,dz},now,u,v,close,cards.panels);
            return finger.onButton(id,tap,cards.panels);
        };
        assert(!touch(.04f,40,21) && !touch(0,50,22));
        assert(!touch(.04f,60,22));
        body.y+=.01f;
        assert(!touch(0,70,22));
        assert(!touch(.04f,80,22) && touch(0,90,22) && !touch(0,100,22));
        assert(!touch(.04f,110,22) && !touch(.016f,120,23) && !touch(0,130,23));
        float tilt[]={.11f,-.18f,.17f,.962f},pos[]={.03f,.02f,0};
        for(int side=0;side<2;side++){
            for(int row=0;row<2160;row++){
                int copies=0;
                for(auto tile:cards.panels){
                    if(!tile.active())continue;
                    BoardEye eye;
                    eye.setup(tile.plane(anchor,16.f/9),tilt,pos,side,side?.034f:-.034f,0,0,.69f,.69f,.15f,.18f);
                    float m[16]={2.f/3840,0,0,0,0,-2.f/2160,0,0,0,0,1,0,-1,1,.5f,1};
                    tile.project(eye,m);
                    float z=m[6]*(row+.5f)+m[14],w=m[3]*1920+m[7]*(row+.5f)+m[15];
                    copies+=z>=0 && z<=w;
                }
                assert(copies==1);
            }
        }
    }
    puts("PASS dialogue scale, one copy per eye under tilt, grouped card touch and aim");
    BYTE widget[512]={},buttonSlate[512]={},ref[16]={},screen[512]={};
    *(BYTE**)(widget+0xf8)=buttonSlate;*(BYTE**)(widget+0x100)=ref;
    *(BYTE**)(widget+0x118)=screen;*(BYTE**)(widget+0x120)=ref;
    *(int*)(ref+8)=1;widget[0xd9]=0x20;buttonSlate[0x31]=0x19;screen[0x31]=0x11;
    *(float*)(buttonSlate+0x11c)=1;
    *(float*)(buttonSlate+0x90)=125;*(float*)(buttonSlate+0x94)=50;
    *(float*)(buttonSlate+0xac)=2;*(float*)(buttonSlate+0xb8)=2;
    *(float*)(buttonSlate+0xbc)=80;*(float*)(buttonSlate+0xc0)=60;
    UiLayout observed={};
    collectControl(widget,observed,24,3840,2160);
    assert(observed.count==1 && observed.hit(.05f,.05f)->id==24);
    buttonSlate[0x31]=0x11;
    collectControl(widget,observed,0,3840,2160,WidgetRole::Dialogue);
    assert(observed.count==1 && fabsf(observed.dialogueBottom-160.f/2160)<1e-6f);
    // Subtitles are deliberately HitTestInvisible, including their parent.
    buttonSlate[0x31]=screen[0x31]=1;
    observed.dialogueBottom=0;
    collectControl(widget,observed,0,3840,2160,WidgetRole::Dialogue);
    assert(fabsf(observed.dialogueBottom-160.f/2160)<1e-6f);
    screen[0x31]=2;observed.dialogueBottom=0;
    collectControl(widget,observed,0,3840,2160,WidgetRole::Dialogue);
    assert(!observed.dialogueBottom);
    buttonSlate[0x31]=0x19;
    screen[0x31]=2;
    collectControl(widget,observed,25,3840,2160);
    assert(observed.count==1);
    puts("PASS visible and collapsed Slate controls");
    {
        BYTE pool[512]={},owner[512]={},container[512]={},slot[64]={},outer[64]={},cls[64]={};
        BYTE* blocks[]={pool};
        auto setName=[&](BYTE* o,DWORD id,const char* s){
            *(DWORD*)(o+24)=id;
            *(WORD*)(pool+2*id)=WORD(strlen(s)<<6);
            memcpy(pool+2*id+2,s,strlen(s));
        };
        setName(cls,12,"WB_Choise_C");
        memcpy(container,widget,512);memcpy(owner,widget,512);
        *(BYTE**)(owner+16)=cls;
        container[0xd9]=0;widget[0xd9]=0;screen[0x31]=0x11;
        *(BYTE**)(widget+0x30)=slot;*(BYTE**)(slot+0x30)=widget;*(BYTE**)(slot+0x28)=container;
        *(BYTE**)(container+0x30)=outer;*(BYTE**)(outer+0x30)=container;*(BYTE**)(outer+0x28)=owner;
        // WB_Choise left hand is 525 by 770 with -20/100/50 padding.
        for(int scale:{1,2}){
            UiLayout choices={};
            auto read=[&](unsigned id){
                collectControl(widget,choices,id,1920.f*scale,1080.f*scale,WidgetRole::Button,blocks);
            };
            auto f=(float*)buttonSlate;
            f[0x90/4]=495;f[0x94/4]=670;f[0xac/4]=f[0xb8/4]=float(scale);
            f[0xbc/4]=0;f[0xc0/4]=550.f*scale;
            setName(container,32,"HelpNav_Coin");read(41);
            assert(!choices.count);
            setName(container,32,"NavButtonLeft");
            screen[0x31]=2;read(42);assert(!choices.count);
            screen[0x31]=0x11;read(43);
            assert(choices.count==1 && choices.choice[0]==43 && choices.hit(.115f,.73f)->id==43);
            f[0x90/4]=437.23734f;f[0x94/4]=437.57794f;
            f[0xbc/4]=1490.f*scale;f[0xc0/4]=640.54f*scale;
            f[0xb0/4]=-.09f*scale;f[0xb4/4]=.09f*scale;
            setName(container,48,"NavButtonRight");read(44);
            assert(choices.count==2 && choices.choice[1]==44 && choices.hit(.907f,.804f)->id==44);
            assert(!choices.hit(.5f,.78f) && !choices.hit(1491.f/1920,.60f));
            choices.arrange();assert(choices.activeCount()==1 && choices.fullPage);
            f[0xb0/4]=f[0xb4/4]=0;
        }
        BYTE parentSlate[512]={};memcpy(parentSlate,buttonSlate,sizeof(parentSlate));
        *(BYTE**)(container+0xf8)=parentSlate;*(BYTE**)(owner+0xf8)=parentSlate;
        setName(container,48,"Root_Hand_Right");setName(widget,72,"NavButtonRight");
        buttonSlate[0x31]=0x11;
        *(float*)(buttonSlate+0x11c)=0;
        *(float*)(buttonSlate+0x90)=0;
        auto f=(float*)parentSlate;
        f[0x90/4]=505;f[0x94/4]=749;f[0xbc/4]=2790;f[0xc0/4]=1081;
        UiLayout viaParent={};
        auto wrapper=[&](){collectControl(widget,viaParent,49,3840,2160,WidgetRole::Choice,blocks);};
        buttonSlate[0x31]=1;wrapper();assert(!viaParent.count);
        buttonSlate[0x31]=0x11;parentSlate[0x31]=2;wrapper();assert(!viaParent.count);
        parentSlate[0x31]=0x11;wrapper();
        assert(viaParent.count==1 && viaParent.choice[1]==49 && viaParent.hit(.907f,.804f));
        viaParent.add(0,.963f,.258f,1,45,0);assert(!viaParent.choice[0]);
        viaParent.add(0,.593f,.258f,1,45,0);viaParent.arrange();
        auto plane=viaParent.panels[3].plane(anchor,16.f/9);
        auto pt=plane.center+plane.right*(-.77f)+plane.up*(-.46f);
        Finger finger;
        auto sample=[&](ULONGLONG time,float dz){
            bool contact=false;float u,v;
            bool tapped=finger.sample(anchor,16.f/9,pt+RoomPoint{0,0,dz},time,u,v,contact,viaParent.panels,&viaParent);
            assert(contact && viaParent.hit(u,v)->id==45);
            return finger.onButton(45,tapped,viaParent.panels);
        };
        assert(!sample(200,0) && !sample(235,0) && sample(265,0));
        assert(!sample(300,0) && !sample(315,.034f) && !sample(335,0));
        assert(!sample(360,.055f) && sample(380,.019f));
        puts("PASS live transparent wrapper, disabled side, hidden hand, clipped entrance and stationary contact");
        BYTE label[512]={},labelSlate[512]={},labelSlot[64]={},labelCls[64]={};
        memcpy(label,widget,512);
        *(BYTE**)(label+0xf8)=labelSlate;*(BYTE**)(label+0x30)=labelSlot;
        *(BYTE**)(labelSlot+0x30)=label;*(BYTE**)(labelSlot+0x28)=widget;
        setName(widget,72,"Root_Hand_text_Right");setName(label,90,"WidgetSwitcher_Text_Right");
        setName(labelCls,110,"WidgetSwitcher");*(BYTE**)(label+16)=labelCls;
        buttonSlate[0x31]=labelSlate[0x31]=1;
        *(float*)(buttonSlate+0x11c)=1;
        GameBuild fixture={};fixture.names=32;
        BYTE fakeBase[128]={},chunk[24*3]={};BYTE* chunks[]={chunk};
        *(BYTE***)fakeBase=chunks;*(int*)(fakeBase+8)=1;
        *(BYTE**)(fakeBase+32)=pool;*(BYTE**)(chunk+8)=label;
        UiLayout fallback={};
        *(float*)(labelSlate+0x11c)=.7f;
        scanScreens(fakeBase,fixture,&fallback,3840,2160);
        assert(!fallback.count);
        *(float*)(labelSlate+0x11c)=1;
        screen[0x31]=2;scanScreens(fakeBase,fixture,&fallback,3840,2160);
        assert(!fallback.count);
        screen[0x31]=0x11;scanScreens(fakeBase,fixture,&fallback,3840,2160);
        assert(fallback.count==1 && fallback.choice[1]==1 && fallback.hit(.907f,.804f));
        puts("PASS scanScreens right label without nav, dimmed label and hidden viewport");
        BYTE popup[512]={},popupClass[64]={},paint[512]={},ok[512]={},okClass[64]={},okPaint[512]={},okSlot[64]={};
        memcpy(popup,owner,512);memcpy(ok,widget,512);
        *(BYTE**)(popup+16)=popupClass;*(BYTE**)(popup+0xf8)=*(BYTE**)(popup+0x118)=paint;
        paint[0x31]=0x11;*(float*)(paint+0x11c)=1;
        setName(okClass,180,"UINavButtonBase");setName(ok,200,"NavButton");
        *(BYTE**)(ok+16)=okClass;*(BYTE**)(ok+0xf8)=okPaint;*(BYTE**)(ok+0x30)=okSlot;
        *(BYTE**)(okSlot+0x30)=ok;*(BYTE**)(okSlot+0x28)=popup;
        *(float*)(okPaint+0x11c)=1;okPaint[0x31]=0x19;
        *(float*)(okPaint+0x90)=240;*(float*)(okPaint+0x94)=100;
        *(float*)(okPaint+0xac)=*(float*)(okPaint+0xb8)=2;
        *(float*)(okPaint+0xbc)=1680;*(float*)(okPaint+0xc0)=1340;
        *(BYTE**)(chunk+32)=popup;*(BYTE**)(chunk+56)=ok;*(int*)(fakeBase+8)=3;
        for(auto dialog:{"WB_TutorialDialog_C","WB_MainGame_FamTrickHelpDialog_C"}){
            setName(popupClass,140,dialog);
            for(int i=0;i<10;i++){
                UiLayout opened={},closed={};
                paint[0x31]=0x11;scanScreens(fakeBase,fixture,&opened,3840,2160);
                assert(opened.count==1 && !opened.choice[1] && !opened.hit(.907f,.804f) && opened.hit(.511f,.673f)->id==3);
                paint[0x31]=2;scanScreens(fakeBase,fixture,&closed,3840,2160);
                assert(closed.count==1 && closed.choice[1]==1 && closed.hit(.907f,.804f) && !closed.hit(.511f,.673f));
            }
        }
        puts("PASS 20 help dialog cycles: OK remains interactive, underlying hand hidden then restored");
        widget[0xd9]=0x20;*(BYTE**)(widget+0x30)=nullptr;
        *(float*)(buttonSlate+0x11c)=1;
        puts("PASS WB_Choise live parent chain, left/right, clipped tall area, rotation, hidden and unrelated controls at 1080p/2160p");
    }
    // The visible turn counter spans y=360..548. It is not a button.
    screen[0x31]=0x11;buttonSlate[0x31]=0x11;
    *(float*)(buttonSlate+0xc0)=360;*(float*)(buttonSlate+0x94)=94;
    *(float*)(buttonSlate+0xbc)=2740;*(float*)(buttonSlate+0x90)=500;
    UiLayout pre={};pre.dialogueBottom=450.f/2160;
    collectControl(widget,pre,0,3840,2160,WidgetRole::Counter);
    pre.arrange();
    assert(pre.panels[0].b>548.f/2160 && pre.count==0);
    pre.fullPage=true;pre.arrange();
    assert(pre.activeCount()==1 && pre.panels[3].t==0);
    puts("PASS pre-round dialogue and complete non-interactive turn counter");
    for(auto tile:tiles){
        auto plane=tile.plane(anchor,16.f/9);
        auto mid=plane.center+plane.right*(tile.r+tile.l-1)+plane.up*(1-tile.t-tile.b);
        auto n=plane.right.cross(plane.up);
        n=n*(1/sqrtf(dotRoom(n,n)));
        Finger f;float u,v;bool close;
        assert(!f.sample(anchor,16.f/9,mid,100,u,v,close));
        assert(!f.sample(anchor,16.f/9,mid+n*.04f,115,u,v,close));
        assert(f.sample(anchor,16.f/9,mid,130,u,v,close));
        assert(fabsf(u-(tile.l+tile.r)*.5f)<.0001f && fabsf(v-(tile.t+tile.b)*.5f)<.0001f);
        assert(!f.sample(anchor,16.f/9,mid,145,u,v,close));
        assert(!f.sample(anchor,16.f/9,mid+n*.04f,160,u,v,close));
        assert(!f.sample(anchor,16.f/9,mid,300,u,v,close));
    }
    puts("PASS match cinema exclusion and all five fingertip planes");
    FingerPacket packet={},sample={};packet.tick=500;packet.valid=3;
    assert(sampleFingers(&packet,sample,515) && sample.valid==3);
    packet.seq=1;assert(!sampleFingers(&packet,sample,515));
    packet.seq=2;assert(!sampleFingers(&packet,sample,650));
    packet.hand[0].curl[0]=NAN;
    assert(sampleFingers(&packet,sample,515) && sample.valid==2);
    auto opened=basicFingers(0,false),closed=basicFingers(1,true);
    for(int i=0;i<4;i++){
        auto a=GloveDraw::digit(opened,i,12),b=GloveDraw::digit(closed,i,12);
        assert(b.center.z>a.center.z+.04f);
    }
    assert(GloveDraw::fingertip(opened,0).x==-GloveDraw::fingertip(opened,1).x);
    puts("PASS per-hand validity, stale data, mirror and finger articulation");
    FilmGate gate;
    assert(!gate.update(true,true,0));
    assert(!gate.update(true,false,100));
    assert(!gate.update(true,true,120));
    assert(gate.update(true,true,270));
    assert(gate.update(true,false,290));
    assert(!gate.update(true,false,640));
    for(auto next:{Match,PlayerAnimation}){
        FilmGate transition;
        assert(!updateCinema(transition,true,Comic,100));
        assert(updateCinema(transition,true,Comic,260));
        assert(updateCinema(transition,true,Normal,280));
        assert(!updateCinema(transition,true,next,290));
        assert(!updateCinema(transition,true,Ending,300));
        assert(updateCinema(transition,true,Ending,460));
        assert(!updateCinema(transition,false,Ending,470));
    }
    puts("PASS immediate stereo return on match and player animation after cinema");
    assert(classifyWidget("WB_ComicEvent_C",15)==Comic);
    assert(classifyWidget("WB_Ending_C",11)==Ending);
    assert(classifyWidget("WB_Title_C",10)==Normal);
    assert(classifyWidget("WB_PlayerAnimation_C",20)==PlayerAnimation);
    assert(classifyWidget("WB_SharedDialogue_C",19)==Normal);
    assert(classifyWidget("WB_Choise_C",11)==Normal);
    for(auto name:{"WB_TutorialDialog_C","WB_ItemGet_C","WB_SoulResult_C","WB_SoulTrickResult_C",
                   "WB_Setting_C","WB_Setting_Confirm_C","WB_GameOver_C","WB_MainGame_FamTrickHelpDialog_C"}){
        assert(pageWidget(name,(unsigned)strlen(name)));
    }
    assert(!pageWidget("WB_MainGame_C",13));
    UiLayout modal={};modal.grouped=true;
    assert(screenForControls(Normal,modal,true)==Normal);
    modal.add(.1f,.1f,.2f,.2f,33);
    assert(screenForControls(Normal,modal,true)==Match);
    assert(screenForControls(Normal,modal,false)==Normal);
    assert(screenForControls(Comic,modal,true)==Comic);
    puts("PASS exploration dialogs and theater priority");
    // Model the shipping UObject chunk and the weak Slate references.
    BYTE* base=(BYTE*)VirtualAlloc(nullptr,0x8b00000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    assert(base);
    for(const auto& build:gameBuilds){
    BYTE entry[64]={},obj[512]={},cls[64]={},slate[512]={},refs[16]={},chunk[24*6]={};
    BYTE* chunks[]={chunk};
    *(BYTE***)(base+build.objects)=chunks; *(int*)(base+build.objects+8)=1;
    *(BYTE**)(chunk+8)=obj; *(BYTE**)(obj+16)=cls; *(BYTE**)(base+build.names)=entry;
    *(unsigned short*)entry=11<<6;memcpy(entry+2,"WB_Ending_C",11);
    *(BYTE**)(obj+0x118)=slate; *(BYTE**)(obj+0x120)=refs;
    *(int*)(refs+8)=1;slate[0x31]=0x11;
    assert(scanScreens(base,build)==Normal);
    obj[0xd9]=0x20; assert(scanScreens(base,build)==Ending);
    slate[0x31]=2;assert(scanScreens(base,build)==Normal);
    slate[0x31]=0x11;*(int*)(refs+8)=0;assert(scanScreens(base,build)==Normal);
    *(int*)(refs+8)=1;
    *(unsigned short*)entry=13<<6;memcpy(entry+2,"WB_MainGame_C",13);
    assert(scanScreens(base,build)==Normal);
    *(float*)(slate+0x11c)=1;
    assert(scanScreens(base,build)==Match);
    BYTE hidden[512]={};hidden[0x31]=2;*(float*)(hidden+0x11c)=1;
    *(BYTE**)(obj+0xf8)=hidden;*(BYTE**)(obj+0x100)=refs;
    assert(scanScreens(base,build)==Normal);
    *(unsigned short*)entry=20<<6;memcpy(entry+2,"WB_PlayerAnimation_C",20);
    assert(!useTheatre(scanScreens(base,build)));
    BYTE slots[3*56]={},glass[0x310]={};
    *(BYTE**)obj=base+build.selector;
    *(BYTE**)(base+build.selectorClass)=cls;
    *(BYTE**)(obj+0x68)=slots;
    *(int*)(obj+0x70)=*(int*)(obj+0x90)=3;
    *(DWORD*)(obj+0x78)=4;
    *(BYTE**)(slots+2*56)=glass;
    *(BYTE**)glass=base+build.glass;
    *(DWORD*)(glass+12)=70;
    *(BYTE**)(obj+0xb8)=glass;
    obj[0xfa]=1;
    int idx=-1;
    scanScreens(base,build,nullptr,0,0,&idx);
    assert(idx==0);
    auto sample=sampleSelector(base,build,idx);
    assert(sample.count==1 && sample.mode==0 && sample.selected==71);
    obj[0xd0]=1;assert(sampleSelector(base,build,idx).mode==1);
    obj[0xfa]=0;assert(!sampleSelector(base,build,idx).count);
    // Replay a new selection with the first glass still registered but taken.
    BYTE pc[0x600]={},component[0xc0]={},second[0x310]={},key[64]={};
    *(int*)(base+build.objects+8)=6;
    auto install=[&](int slot,BYTE* ptr){
        *(DWORD*)(ptr+12)=slot;
        *(BYTE**)(chunk+24*slot+8)=ptr;
        *(DWORD*)(chunk+24*slot+16)=1001+slot;
    };
    install(1,pc);install(2,component);install(3,glass);install(4,second);install(5,key);
    *(DWORD*)(pc+0x5a0)=2;*(DWORD*)(pc+0x5a4)=1003;pc[0x54c]=8;
    *(BYTE**)(component+0xa8)=second;
    CursorOwner controller={};controller.observe(base,build,pc);
    auto cursor=[&](){return controller.actor(base,build);};
    assert(cursor()==second);
    pc[0x54c]=0;assert(!cursor());pc[0x54c]=8;
    ++*(DWORD*)(pc+0x5a4);assert(!cursor());--*(DWORD*)(pc+0x5a4);
    chunk[2*24+7]=0x10;assert(!cursor());chunk[2*24+7]=0;
    ++*(DWORD*)(chunk+24+16);assert(!cursor());--*(DWORD*)(chunk+24+16);
    *(BYTE**)second=base+build.glass;*(BYTE**)(glass+0x2f0)=pc;
    {
        TouchBus input={};LiftRequest request={};
        auto check=[&](){return readGlassReceipt(base,build,&request,1530);};
        assert(!check().serial);
        request.send(4,1500,900,input,RayGlass);
        assert(check().serial==request.seq && check().taken);
        request.send(5,1510,900,input,RayGlass);
        assert(check().serial==request.seq && !check().taken);
        GlassMailbox response={};
        response.send({},1530,check());
        assert(!response.value.count && response.receipt.serial==request.seq && !response.receipt.taken);
        ++request.seq;assert(!check().serial);++request.seq;
        chunk[4*24+7]=0x10;assert(!check().serial);chunk[4*24+7]=0;
        assert(!readGlassReceipt(base,build,&request,11511).serial);
        request.send(6,1520,900,input,RayGlass);assert(!check().serial);
        request.send(4,1520,900,input,RayPickup);assert(!check().serial);
        puts("PASS native selection receipt distinguishes taken, eligible, inactive, stale, invalid and pickup");
    }
    obj[0xfa]=1;obj[0xd0]=0;obj[0x78]=5;
    *(BYTE**)slots=second;*(BYTE**)(obj+0xb8)=nullptr;
    assert(!sampleSelector(base,build,idx).selected);
    auto next=sampleSelector(base,build,idx,cursor());
    assert(next.ray()==RayGlass && next.count==1 && next.selected==5 && next.componentHit);
    *(BYTE**)(obj+0xb8)=glass;assert(!sampleSelector(base,build,idx,glass).selected);
    obj[0xd0]=1;assert(!sampleSelector(base,build,idx,cursor()).selected);obj[0xd0]=0;
    GlassMailbox bus={};bus.send(sample,1500);bus.send({},1700);bus.send(next,1730);
    assert(bus.since==1730);bus.send(next,1750);assert(bus.since==1730);
    puts("PASS second glass via live clickable primitive, first excluded, recycled slots, 30ms reopen");
    *(BYTE**)(key+16)=cls;*(BYTE**)slots=key;*(BYTE**)(component+0xa8)=key;
    for(auto name:{"BP_EVE110_Key_Gold_C","BP_EVE110_Key_Silver_C","BP_EVE_GoddessFragment_C","BP_InteractObjectReward_C"}){
        *(WORD*)entry=WORD(strlen(name)<<6);memcpy(entry+2,name,strlen(name));
        auto drop=sampleSelector(base,build,idx,cursor());
        if(!strcmp(name,"BP_InteractObjectReward_C")){assert(!drop.count);continue;}
        assert(drop.ray()==RayPickup && drop.count==1 && drop.selected==6);
        *(BYTE**)(glass+0x2f0)=nullptr;assert(!sampleSelector(base,build,idx,cursor()).count);
        *(BYTE**)(glass+0x2f0)=pc;
        key[8]=16;assert(!sampleSelector(base,build,idx,cursor()).count);key[8]=0;
        obj[0xfa]=0;assert(!sampleSelector(base,build,idx,cursor()).count);obj[0xfa]=1;
    }
    *(BYTE**)slots=nullptr;
    puts("PASS registered gold/silver key and goddess fragment only, no scenery, mixed or inactive pickup");
    obj[0xfa]=1;obj[0x78]=3;assert(!sampleSelector(base,build,idx).count);
    obj[0x78]=4;obj[8]=16;assert(!sampleSelector(base,build,idx).count);
    obj[8]=0;*(BYTE**)obj=nullptr;assert(!sampleSelector(base,build,idx).count);
    printf("PASS native glass slot, focus modes and disabled/reused selector build %u\n",build.steam);
    *(BYTE***)(base+build.objects)=nullptr;
    *(BYTE**)(base+build.names)=nullptr;
    }
    VirtualFree(base,0,MEM_RELEASE);
    assert(classifyWidget("WB_Boot_C",9)==Opening);
    assert(classifyWidget("WB_Credits_C",12)==Credits);
    float q[]={0,0,0,1},p[]={0,1.6f,0};
    RoomBoard b; b.place(q,p,1.6f,16.f/9);
    BoardEye l,r;
    l.setup(b,q,p,0,-.032f,0,0,1,1,0,0);
    r.setup(b,q,p,1,.032f,0,0,1,1,0,0);
    assert(fabs(l.t.x/l.t.z+.49f)<.001f && fabs(r.t.x/r.t.z-.49f)<.001f);
    float yaw[]={0,.258819f,0,.965926f};
    l.setup(b,yaw,p,0,0,0,0,1,1,0,0);
    assert(fabs(l.t.x/l.t.z+.211325f)<.001f && fabs(l.a.z)>.45f);
    p[0]=.16f;
    r.setup(b,q,p,1,0,0,0,1,1,0,0);
    assert(fabs(r.t.x/r.t.z-.45f)<.001f);
    SpatialControl c={}; RoomPoint h,d;
    c.supported=c.enabled=1;c.time=100;c.dir[2]=-1;
    assert(readHand(&c,h,d,110) && !readHand(&c,h,d,221));
    c.seq=1;assert(!readHand(&c,h,d,120));
    puts("PASS room anchor, asymmetric eye placement, yaw, translation, film transitions and stale aim");
    ID3D11Device* device=nullptr;ID3D11DeviceContext* ctx=nullptr;
    assert(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&ctx)));
    D3D11_TEXTURE2D_DESC td={};td.Width=800;td.Height=480;td.ArraySize=td.MipLevels=td.SampleDesc.Count=1;
    td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;td.BindFlags=D3D11_BIND_RENDER_TARGET;
    ID3D11Texture2D *tex,*cpu;ID3D11RenderTargetView* target;
    assert(SUCCEEDED(device->CreateTexture2D(&td,nullptr,&tex)));
    assert(SUCCEEDED(device->CreateRenderTargetView(tex,nullptr,&target)));
    D3D11_VIEWPORT vp={0,0,800,480,0,1};
    ctx->RSSetViewports(1,&vp);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    float color[]={.07f,.10f,.15f,1};ctx->ClearRenderTargetView(target,color);
    float fov[]={-.59f,.59f,.38f,-.38f},eye[]={0,0,0};
    for(int i=0;i<2;++i){
        float s=i?1.f:-1.f;
        if(preview){
            auto neutral=FingerPose{{.20f,.16f,.20f,.23f,.28f},{.14f,.07f,.09f,.12f},1};
            if(live)neutral=steam.hand[i];
            float a=-.25f;
            gloves.hand({.086f*s,i?.039f:-.039f,-.355f},{0,0,s},
                {s*sinf(a),cosf(a),0},{s*cosf(a),-sinf(a),0},i,neutral,false,false);
        }else gloves.hand({.112f*s,.025f,-.37f},{.94f,.0f,-.342f*s},{.12f*s,.94f,.32f},{.32f*s,-.342f,.883f},i,i?opened:closed,i,i);
    }
    if(!preview){
        float identity[]={0,0,0,1};
        gloves.cornerMarks(ui,anchor,16.f/9,testHit,{},identity);
        gloves.beam({.06f,.04f,-.34f},testHit.point);
    }
    assert(gloves.suit.tracked==3 && gloves.count<96);
    gloves.draw(device,ctx,target,800,480,fov,eye);
    assert(gloves.depth);
    td.BindFlags=0;td.Usage=D3D11_USAGE_STAGING;td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    assert(SUCCEEDED(device->CreateTexture2D(&td,nullptr,&cpu)));
    ctx->CopyResource(cpu,tex);
    D3D11_MAPPED_SUBRESOURCE map;
    assert(SUCCEEDED(ctx->Map(cpu,0,D3D11_MAP_READ,0,&map)));
    FILE* file=fopen(live?"tracked.ppm":preview?"dress.ppm":"hands.ppm","wb");assert(file);fprintf(file,"P6\n800 480\n255\n");
    int pixels[2]={},pink=0;
    for(int y=0;y<480;y++)for(int x=0;x<800;x++){
        BYTE* pixel=(BYTE*)map.pData+y*map.RowPitch+4*x;
        if(pixel[0]>100)pixels[x/400]++;
        if(pixel[0]==255 && pixel[1]==0 && pixel[2]==90)pink++;
        fwrite(pixel,1,3,file);
    }
    fclose(file);
    assert(pixels[0]>1000 && pixels[1]>1000 && (preview||pink>10));
    ctx->Unmap(cpu,0);
    if(!preview){
        float identity[]={0,0,0,1};
        MoveBar bar={{0,0,-.50f},{1,0,0},{0,1,0},{0,0,1}};
        gloves.begin();gloves.handle(bar,{},identity,false,false);
        gloves.beam({0,.05f,-.25f},{.07f,.05f,-.54f},true,true);
        ctx->ClearRenderTargetView(target,color);
        gloves.draw(device,ctx,target,800,480,fov,eye);
        ctx->CopyResource(cpu,tex);
        assert(SUCCEEDED(ctx->Map(cpu,0,D3D11_MAP_READ,0,&map)));
        int white=0,edge=0,rose=0,glint=0;
        for(int y=0;y<480;y++)for(int x=0;x<800;x++){
            BYTE* pixel=(BYTE*)map.pData+y*map.RowPitch+4*x;
            if(pixel[0]>245 && pixel[1]>245 && pixel[2]>245)white++;
            if(pixel[0]==35 && pixel[1]==31 && pixel[2]==32)edge++;
            if(pixel[0]==255 && !pixel[1] && pixel[2]==90)rose++;
            if(pixel[0]==255 && pixel[1]==245 && pixel[2]==247)glint++;
        }
        ctx->Unmap(cpu,0);
        printf("drag white=%d ink=%d glass pink=%d glint=%d focus pink=%d\n",white,edge,rose,glint,pink);
        assert(white>600 && edge>200 && rose>30 && glint>10);
    }
    cpu->Release();target->Release();tex->Release();gloves.release();
    testTailor(device,ctx);
    ctx->Release();device->Release();
    puts("PASS D3D11 WARP rendered both gloves and highlighted pointer");
}
