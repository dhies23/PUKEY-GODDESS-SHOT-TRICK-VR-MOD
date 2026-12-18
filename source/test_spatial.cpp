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

int main(int argc,char** argv){
    SetErrorMode(SEM_NOGPFAULTERRORBOX);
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
    buttonSlate[0x31]=0x19;
    screen[0x31]=2;
    collectControl(widget,observed,25,3840,2160);
    assert(observed.count==1);
    puts("PASS visible and collapsed Slate controls");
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
    // Model the shipping UObject chunk and the weak Slate references.
    BYTE* base=(BYTE*)VirtualAlloc(nullptr,0x8920000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    assert(base);
    for(const auto& build:gameBuilds){
    BYTE entry[64]={},obj[512]={},cls[64]={},slate[64]={},refs[16]={},chunk[24]={};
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
    assert(scanScreens(base,build)==Match);
    *(unsigned short*)entry=20<<6;memcpy(entry+2,"WB_PlayerAnimation_C",20);
    assert(!useTheatre(scanScreens(base,build)));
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
    assert(gloves.count<448);
    gloves.draw(device,ctx,target,800,480,fov,eye);
    assert(gloves.depth);
    td.BindFlags=0;td.Usage=D3D11_USAGE_STAGING;td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    assert(SUCCEEDED(device->CreateTexture2D(&td,nullptr,&cpu)));
    ctx->CopyResource(cpu,tex);
    D3D11_MAPPED_SUBRESOURCE map;
    assert(SUCCEEDED(ctx->Map(cpu,0,D3D11_MAP_READ,0,&map)));
    FILE* file=fopen(live?"tracked.ppm":preview?"dress.ppm":"hands.ppm","wb");assert(file);fprintf(file,"P6\n800 480\n255\n");
    int pixels[2]={},green=0;
    for(int y=0;y<480;y++)for(int x=0;x<800;x++){
        BYTE* pixel=(BYTE*)map.pData+y*map.RowPitch+4*x;
        if(pixel[0]>100)pixels[x/400]++;
        if(pixel[1]>245 && pixel[0]<100)green++;
        fwrite(pixel,1,3,file);
    }
    fclose(file);
    assert(pixels[0]>1000 && pixels[1]>1000 && (preview||green>10));
    ctx->Unmap(cpu,0);cpu->Release();target->Release();tex->Release();gloves.release();
    ctx->Release();device->Release();
    puts("PASS D3D11 WARP rendered both gloves and highlighted pointer");
}
