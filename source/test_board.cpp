#define PVR_HEAD_SHM_NAME "Local\\pukevr_test_board"
#include "pukevr.cpp"
#include <assert.h>
#include "test_board_raster.h"
static int draws;
static float widths[2*tileCount], heights[2*tileCount];
static RasterProbe* probe=nullptr;
static int expectedLayers=-1;
static void record(void*, const void*, const void* input, const void* batches, int first, TIntervalI32)
{
    assert(draws < 2*tileCount);
    if(expectedLayers>=0){
        auto view=(const SF_View*)batches;
        int layers=0;
        for(int i=first;i>=0;i=view->data[i].next){
            assert(i<view->num && layers<100000);
            layers=layers*10+view->data[i].layer;
        }
        assert(layers==expectedLayers);
    }
    const float* matrix = (const float*)((const BYTE*)input + SPI_MATRIX);
    if(probe)probe->draw(matrix,((const SF_View*)batches)->data[first].clip->scissor.value,draws);
    widths[draws] = matrix[0];
    heights[draws++] = matrix[5];
}
static void check(int w, int h, bool same, int load, int expected, SF_View* view=nullptr)
{
    alignas(16) BYTE in[SPI_SIZE] = {};
    *(void**)(in + SPI_ELEMENTS) = in;
    *(void**)(in + SPI_SCENE) = same ? in : nullptr;
    in[SPI_LOADACTION] = (BYTE)load;
    int* rect = (int*)(in + SPI_SCENEVIEWRECT);
    rect[2] = w; rect[3] = h;
    float* matrix = (float*)(in + SPI_MATRIX);
    matrix[0] = 2.f / w; matrix[5] = -2.f / h;
    matrix[12]=-1; matrix[13]=matrix[15]=1;
    draws = 0;
    detour_SlatePass(nullptr, nullptr, in, view, 0, {0, 100});
    assert(draws == expected);
    if (expected == 1) assert(widths[0] == 2.f/w && heights[0] == -2.f/h);
    else if(!view) assert(widths[0] < 2.f/w && widths[1] < 2.f/w);
}
static void check_common_frame(SpatialControl* room){
    uintptr_t frame[]={1,0x456789},other[]={1,0x567890};
    SF_Batch layers[5]={};SF_View view={layers,5};
    for(int i=0;i<5;i++){
        layers[i].layer=i+1;layers[i].next=i==4?-1:i+1;
        layers[i].resource=i%2?other:frame;
    }
    layers[3].shaderType=2;
    g_frameTexture=frame[1];g_skill=0;
    for(auto k:{Normal,Match,Credits,Opening,PlayerAnimation,Comic,StoryImage,Ending}){
        room->screen=k;
        expectedLayers=storyScreen(k)?12345:24;
        check(2560,1440,true,1,2,&view);
        check(1024,1024,false,1,1,&view);
        assert(layers[1].next==2 && layers[3].next==4);
    }
    room->screen=Match;
    expectedLayers=24;
    layers[1].custom=other;check(2560,1440,true,1,2,&view);layers[1].custom=nullptr;
    layers[0].next=-1;check(2560,1440,true,1,0,&view);
    layers[0].next=1;layers[4].next=0;
    const void* intact=&view;int first=0;
    assert(!sf_remove_frame(intact,first,frame[1]) && intact==&view && !first);
    layers[4].next=-1;
    g_frameTexture=0;expectedLayers=12345;check(2560,1440,true,1,2,&view);
    expectedLayers=-1;
    puts("PASS frame removal at head, middle and tail in both eyes, fallback and native pass; preserve story, ending, labels and source list");
}
static void check_scene_entry(SF_View* view)
{
    HANDLE section=CreateFileMappingA(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,
                                      PVR_HEAD_SHM_SIZE,PVR_HEAD_SHM_NAME);
    assert(section && GetLastError()!=ERROR_ALREADY_EXISTS);
    auto base=world_view();
    assert(base);
    auto room=spatialControl(base);
    head_attach_slow();
    assert(g_headView && g_ap);
    MEMORY_BASIC_INFORMATION info={};
    assert(VirtualQuery(g_headView,&info,sizeof(info)) && info.Protect==PAGE_READONLY);
    float q[]={0,0,0,1},p[]={0,1.5f,0};
    pvr_mode_write(world_view(),1);
    g_lastM00=.695f;
    auto bus=touchBus(room);
    UiLayout ui={},shown={};ui.battle=true;
    ui.add(.4f,.4f,.6f,.6f,7);
    ui.arrange();
    for(int i=0;i<100;i++){
        auto now=GetTickCount64();
        pvr_ap_publish(g_ap,1,now,q,p,0);
        room->screen=Match;
        gameUI(room)->send(ui,now);
        check(2560,1440,true,1,2,view);
        assert(bus->layoutTime && bus->anchor.valid && !(bus->layoutSeq&1));
        assert(shownUI(room)->get(shown,GetTickCount64()) && shown.buttons[0].id==7);
        assert(shown.activeCount()==1 && shown.fullPage && shown.panels[3].t==0);
        room->screen=Normal;
        check(2560,1440,true,1,2,view);
        assert(!bus->layoutTime && bus->layoutSeq==4*(i+1));
    }
    puts("PASS 100 scene entries, shared full page and layout reset with read-only head pose");
    room->screen=Match;
    gameUI(room)->send(ui,GetTickCount64());
    check(2560,1440,true,1,2,view);
    // Simulate the producer being halfway through publishing the next UI scan.
    InterlockedIncrement(&gameUI(room)->seq);
    check(2560,1440,true,1,2,view);
    assert(!bus->layoutTime);
    InterlockedIncrement(&gameUI(room)->seq);
    check(2560,1440,true,1,2,view);
    assert(bus->layoutTime);
    puts("PASS stable display and suppressed touch during a concurrent layout write");
    auto before=bus->geometry;
    check(2560,1440,true,1,2,view);
    assert(bus->geometry==before);
    float away[]={0,1,0,0};
    pvr_ap_publish(g_ap,1,GetTickCount64(),away,p,0);
    check(2560,1440,true,1,0,view);
    assert(!bus->layoutTime);
    pvr_ap_publish(g_ap,1,GetTickCount64(),q,p,0);
    check(2560,1440,true,1,2,view);
    assert(bus->layoutTime && bus->geometry!=before);
    puts("PASS hidden panel invalidates touch, unchanged geometry stays stable");
    auto home=bus->anchor.center;
    before=bus->geometry;
    bus->move(room->center,{.125f,.03f,-.08f},{.22f,.15f});
    check(2560,1440,true,1,2,view);
    assert(bus->geometry!=before && fabsf(bus->anchor.center.x-home.x-.125f)<.0001f);
    assert(fabsf(bus->anchor.right.z+sinf(.22f))<.0001f && fabsf(bus->anchor.up.y-cosf(.15f))<.0001f);
    ui.battle=false;gameUI(room)->send(ui,GetTickCount64());check(2560,1440,true,1,2,view);
    assert(fabsf(bus->anchor.center.x-home.x)<.0001f && bus->anchor.right.z==0);
    ui.battle=true;gameUI(room)->send(ui,GetTickCount64());check(2560,1440,true,1,2,view);
    before=bus->geometry;
    InterlockedIncrement(&bus->moveSeq);
    check(2560,1440,true,1,2,view);
    assert(bus->geometry==before);
    InterlockedIncrement(&bus->moveSeq);
    InterlockedIncrement(&room->center);
    check(2560,1440,true,1,2,view);
    assert(bus->geometry!=before && bus->layoutCenter==room->center);
    assert(fabsf(bus->anchor.center.x-home.x)<.0001f && bus->anchor.right.z==0 && bus->anchor.up.z==0);
    puts("PASS stereo anchor translation, concurrent movement and recenter without stale offsets");
    for(int film=0;film<2;film++){
        g_film=film;
        if(!film)pvr_ap_publish(g_ap,1,GetTickCount64()-500,q,p,0);
        check(2560,1440,true,1,2,view);
        assert(!bus->layoutTime && !(bus->layoutSeq&1));
        g_film=0;
        auto now=GetTickCount64();
        pvr_ap_publish(g_ap,1,now,q,p,0);
        gameUI(room)->send(ui,now);
        check(2560,1440,true,1,2,view);
        assert(bus->layoutTime);
    }
    puts("PASS touch invalidation and recovery after pose loss and cinema");
    SF_Zone mask={{800,100},{1660,100},{810,960},{1670,960},0};
    SF_Clip masked={};masked.stencil={&mask,1,1};
    SF_Batch batch={};batch.clip=&masked;batch.next=-1;
    SF_View popup={&batch,1};
    check(2560,1440,true,1,2,&popup);
    assert(bus->layoutTime && mask.tl.x==800 && masked.stencil.data==&mask);
    ui.fullPage=true;ui.arrange();gameUI(room)->send(ui,GetTickCount64());
    check(2560,1440,true,1,2,&popup);
    assert(shownUI(room)->get(shown,GetTickCount64()) && shown.activeCount()==1);
    ui.fullPage=false;ui.grouped=false;ui.arrange();
    gameUI(room)->send(ui,GetTickCount64());
    check(2560,1440,true,1,2,view);
    gameUI(room)->send(ui,GetTickCount64()-260);
    check(2560,1440,true,1,2,view);
    assert(!bus->layoutTime);
    puts("PASS masked popup, full menu, expired layout and unmodified game stencil");
    check_common_frame(room);
    {
        // The reported screenshot was taken during selection, not RunSkill.
        uintptr_t frame[]={7,0x1234},key[]={7,0x9876};
        SF_Batch list[2]={};list[0].layer=1;list[0].resource=frame;list[0].next=1;
        list[1].layer=2;list[1].resource=key;list[1].next=-1;SF_View page={list,2};
        UiLayout cancel={};cancel.battle=cancel.fullPage=true;
        cancel.add(.795f,.794f,.914f,.851f,91);cancel.arrange();
        g_frameTexture=frame[1];expectedLayers=2;room->supported=RayGlass;
        auto now=GetTickCount64();gameUI(room)->send(cancel,now);pvr_ap_publish(g_ap,1,now,q,p,0);
        check(2560,1440,true,1,2,&page);
        assert(shownUI(room)->get(shown,GetTickCount64()) && !shown.skill && room->supported==RayGlass);
        assert(bus->layoutTime && shown.count==1 && shown.hit(.85f,.82f)->id==91);
        g_frameTexture=0;expectedLayers=-1;
        puts("PASS glass selection with standalone Back, no RunSkill: frame removed and button still hit-testable");
    }
    {
        UiLayout keys={};keys.fullPage=keys.grouped=true;
        keys.add(.03f,.89f,.145f,.945f,8);keys.add(.85f,.89f,.965f,.945f,9);
        SF_Batch mixed[3]={};mixed[0].shaderType=6;mixed[0].next=1;
        mixed[1].custom=&mixed[1];mixed[1].next=2;mixed[2].shaderType=7;mixed[2].next=-1;
        SF_View btns={mixed,3};
        auto render=[&](BYTE flags,int n){
            g_skill=keys.skill=flags;keys.arrange();auto now=GetTickCount64();gameUI(room)->send(keys,now);
            pvr_ap_publish(g_ap,1,now,q,p,0);check(2560,1440,true,1,n*2,&btns);
            assert(!!bus->layoutTime==!!n);
            if(n)assert(shownUI(room)->get(shown,GetTickCount64()) && shown.skill==flags && shown.activeCount()==n);
        };
        render(7,2);render(3,1);render(7,2);
        pvr_ap_publish(g_ap,1,GetTickCount64()-500,q,p,0);
        check(2560,1440,true,1,0,&btns);assert(!bus->layoutTime);
        render(1,0);render(7,2);
        mixed[2].next=2;check(2560,1440,true,1,0,&btns);assert(!bus->layoutTime);
        g_skill=0;
        gameUI(room)->send(ui,GetTickCount64());check(2560,1440,true,1,2,view);
        puts("PASS skill-only stereo crops, blur/custom rejection, no fallback on fades, bad batch or lost pose, HUD restored");
    }
    g_origPlayerView=[](void*,FVec3*,FRot*){};
    nativeProject=[](void*,const void*,FVec3*,FVec3*){return false;};
    room->supported=room->enabled=1;
    room->dir[2]=-1;
    room->time=GetTickCount64();
    FVec3 source={},direction={};
    assert(glassProject(room,nullptr,&source,&direction));
    assert(direction.X==1 && bus->rayTime>=room->time);
    for(float handX:{-.16f,.16f})for(float cupX:{-.24f,0.f,.24f}){
        room->hand[0]=handX;room->hand[1]=-.10f;room->hand[2]=-.28f;
        RoomPoint d={cupX-handX,-.12f,-.72f};
        d=d*(1/sqrtf(dotRoom(d,d)));
        memcpy(room->dir,&d,sizeof(d));room->time=GetTickCount64();
        assert(glassProject(room,nullptr,&source,&direction));
        double distance=(100-source.X)/direction.X;
        assert(distance>0 && fabs(source.Y+distance*direction.Y-100*cupX)<.01);
        assert(fabs(source.Z+distance*direction.Z+22)<.01);
    }
    puts("PASS both controller origins, native world rays intersect left/center/right glass fixtures");
    room->supported=RayInspect;
    assert(!glassProject(room,nullptr,&source,&direction));
    room->enabled=RayInspect;
    for(float origin:{-.15f,.15f})for(float x:{-.22f,0.f,.22f}){
        room->hand[0]=origin;
        auto d=unitRoom({x-origin,.25f,-.92f});
        memcpy(room->dir,&d,sizeof(d));room->time=GetTickCount64();
        assert(glassProject(room,nullptr,&source,&direction));
        double distance=(120-source.X)/direction.X;
        assert(distance>0 && fabs(source.Y+distance*direction.Y-100*x)<.01);
        assert(fabs(source.Z+distance*direction.Z-15)<.01);
    }
    room->supported=RayGlass;assert(!glassProject(room,nullptr,&source,&direction));
    puts("PASS both hands aim at three status bottle fixtures; stale glass/inspection rays rejected");
    room->enabled=0;
    assert(!glassProject(room,nullptr,&source,&direction));
    puts("PASS controller glass ray and native fallback with read-only head pose");
    RasterProbe raster;
    probe=&raster;
    for(int e=0;e<2;e++){
        g_haveProjEye[e]=1;
        g_projEye[e][0]=e?.695405:.694679;g_projEye[e][5]=e?.690674:.690297;
        g_projEye[e][8]=e?-.156352:.154837;g_projEye[e][9]=e?.188194:.183891;
    }
    int frames=0;
    for(int width:{1280,2560,3840}){
        g_fullW=width;g_fullH=width*9/16;
        raster.resize(width,g_fullH);
        {
            UiLayout keys={};keys.fullPage=keys.grouped=true;g_skill=keys.skill=7;
            keys.add(.025f,.893f,.135f,.947f,801);keys.add(.865f,.893f,.975f,.947f,802);keys.arrange();
            auto now=GetTickCount64();gameUI(room)->send(keys,now);pvr_ap_publish(g_ap,1,now,q,p,0);
            raster.begin(2);check(width,g_fullH,true,1,4,view);raster.verify(true);
            g_skill=0;
        }
        for(float bottom:{200.f/2160,450.f/2160}){
            ui.dialogueBottom=bottom;ui.arrange();
            float edge=ui.panels[0].b,cut=edge*g_fullH,w=(float)width,h=(float)g_fullH;
            SF_Clip strip={},body={};
            strip.scissor={{{0,0},{w,0},{0,cut},{w,cut},1},1};
            body.scissor={{{0,cut},{w,cut},{0,h},{w,h},1},1};
            SF_Batch pair[2]={};pair[0].clip=&strip;pair[0].next=1;pair[1].clip=&body;pair[1].next=-1;
            SF_View independent={pair,2};
            Sleep(180);
            for(int phase=0;phase<2;phase++)for(int turn=-3;turn<=3;turn++){
                float a=turn*.081f,b=turn*.096f;
                float head[]={sinf(a)*sinf(b),sinf(a)*cosf(b),cosf(a)*sinf(b),cosf(a)*cosf(b)};
                float pos[]={turn*.017f,1.5f+turn*.012f,turn*.015f};
                auto now=GetTickCount64();
                gameUI(room)->send(ui,now);
                pvr_ap_publish(g_ap,1,now,head,pos,0);
                if(!phase){
                    raster.begin(edge);
                    check(width,g_fullH,true,1,4,&independent);
                    assert(shownUI(room)->get(shown,GetTickCount64()) && shown.activeCount()==2);
                    raster.verify(turn==0);frames++;
                    continue;
                }
                raster.begin(-edge);
                check(width,g_fullH,true,1,2,view);
                assert(shownUI(room)->get(shown,GetTickCount64()) && shown.activeCount()==1 && shown.fullPage);
                raster.verify(turn==0);frames++;
                // A clipped draw slips in while the popup fades. Without a hold
                // this would reintroduce the seam for one frame.
                if(turn==0){
                    probe=nullptr;
                    auto id=bus->geometry;
                    now=GetTickCount64();gameUI(room)->send(ui,now);pvr_ap_publish(g_ap,1,now,head,pos,0);
                    check(width,g_fullH,true,1,2,view);
                    check(width,g_fullH,true,1,2,&independent);
                    assert(bus->geometry==id && shownUI(room)->get(shown,GetTickCount64()) && shown.fullPage);
                    probe=&raster;
                }
            }
        }
    }
    probe=nullptr;
    puts("PASS WARP full-screen dimmer limited to two small independent button rectangles per eye at 720p/1440p/2160p");
    printf("PASS D3D11 WARP stereo clipping, continuous coin and frame, %d frames at 720p/1440p/2160p\n",frames);
    CloseHandle(section);
}
int wmain(int argc, wchar_t** argv)
{
    SetErrorMode(SEM_NOGPFAULTERRORBOX);
    assert(monitorMode(true,false,false,false,Normal,false)==1);
    assert(monitorMode(true,false,false,false,Opening,true)==1);
    assert(monitorMode(true,false,false,false,Match,false)==2);
    assert(monitorMode(true,false,false,false,Normal,true)==2);
    assert(monitorMode(true,false,true,false,Normal,false)==2);
    assert(monitorMode(true,true,true,true,Ending,true)==3);
    assert(monitorMode(false,true,true,false,Match,true)==1);
    puts("PASS desktop single-view policy for menu, early match, camera, movie and mono");
    assert(!gameBuildFor(0) && gameBuildFor(0x8ed99cff)->steam==27430232 && gameBuildFor(0xe5534ab5)->steam==27263398);
    if(argc==2){
        HANDLE file=CreateFileW(argv[1],GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr);
        assert(file!=INVALID_HANDLE_VALUE);
        HANDLE image=CreateFileMappingW(file,nullptr,PAGE_READONLY|SEC_IMAGE_NO_EXECUTE,0,0,nullptr);
        assert(image);
        auto base=(const BYTE*)MapViewOfFile(image,FILE_MAP_READ,0,0,0);
        assert(base);
        auto build=verifiedBuild(base);
        assert(build);
        printf("PASS read-only game image, Steam build %lu\n",build->steam);
        UnmapViewOfFile(base);
        CloseHandle(image);
        CloseHandle(file);
    }
    g_origSlatePass = record; g_hudDup = 1;
    g_fullW = 3840; g_fullH = 2160;
    g_stereoOn = 0;
    check(3840,2160,true,1,1);
    g_stereoOn = 1;
    check(3840,2160,true,1,2);
    check(1024,1024,true,1,1);
    check(3840,2160,false,1,1);
    check(3840,2160,true,2,1);
    g_fullW = 2560; g_fullH = 1440;
    check(2560,1440,true,1,2);
    puts("PASS viewport stereo, native widget size and draw count");
    FVec3 v=toGame({0,0,-1},{0,90,0});
    assert(fabs(v.X)<1e-6 && fabs(v.Y-1)<1e-6);
    FVec3 h=toGame({.2f,-.15f,-.35f},{0,0,0});
    assert(fabs(h.X-.35)<1e-6 && fabs(h.Y-.2)<1e-6 && fabs(h.Z+.15)<1e-6);
    // Unclipped batches must acquire an eye-specific scissor. Existing clips
    // are copied before transformation and must stay inside the same eye.
    SF_Batch batches[2]={};
    SF_Clip clip={};clip.scissor.set=1;
    clip.scissor.value={{0,0},{2560,0},{0,1440},{2560,1440},1};
    batches[0].next=1;batches[1].clip=&clip;batches[1].next=-1;
    SF_View view={batches,2};
    RoomBoard panel;float q[]={0,0,0,1},p[]={0,0,0};
    panel.place(q,p,1.6f,16.f/9);
    float turned[]={0,.3826834f,0,.9238795f};
    BYTE input[SPI_SIZE]={};
    for(int i=0;i<2;++i){
        BoardEye e;e.setup(panel,turned,p,i,0,0,0,1,1,0,0);
        void *out,*ov;
        assert(sf_build_eye(input,&view,0,0,0,0,0,2560,1440,i,&out,&ov,&e));
        auto data=((SF_View*)ov)->data;
        for(int j=0;j<2;++j){
            auto z=data[j].clip->scissor;
            assert(z.set && z.value.tl.x>=i*1280 && z.value.br.x<=(i+1)*1280);
        }
    }
    panel.center={0,0,0};
    for(auto tile:tiles)for(int i=0;i<2;i++){
        auto region=tile.plane(panel,16.f/9);
        BoardEye map;
        map.setup(region,q,p,i,0,0,0,1,1,0,0);
        void *out,*ov;
        assert(sf_build_eye(input,&view,0,0,0,0,0,2560,1440,i,&out,&ov,&map,&tile));
        for(int k=0;k<2;k++){
            auto z=((SF_View*)ov)->data[k].clip->scissor.value;
            assert(z.tl.x>=1280*i && z.br.x<=1280*(i+1));
            assert(z.br.x>z.tl.x && z.br.y>z.tl.y);
            if(tile.t==0)
                assert(fabsf(z.br.x-z.tl.x-640.f*tile.width/tile.z)<2.1f);
            else assert(z.br.x-z.tl.x<1100);
        }
    }
    puts("PASS split tile clip bounds in both eyes");
    UiLayout sparse={};
    sparse.arrange();
    assert(!independent_panels(&view,0,sparse,2560,1440));
    SF_Clip top=clip,body=clip;
    top.scissor.value={{900,30},{1650,30},{900,160},{1650,160},1};
    body.scissor.value={{900,600},{1650,600},{900,850},{1650,850},1};
    SF_Batch separate[2]={batches[0],batches[1]};
    separate[0].clip=&body;separate[1].clip=&top;
    SF_View isolated={separate,2};
    assert(independent_panels(&isolated,0,sparse,2560,1440));
    {
        auto layout=sparse;
        fit_panels(layout,&isolated,0,2560,1440);assert(layout.activeCount()==5);
        layout.groupBody();fit_panels(layout,&isolated,0,2560,1440);assert(layout.activeCount()==2);
        SF_Clip coin=top;
        coin.scissor.value={{290,175},{480,175},{290,300},{480,300},1};
        separate[1].clip=&coin;
        fit_panels(layout,&isolated,0,2560,1440);
        assert(layout.activeCount()==1 && layout.fullPage && layout.panels[3].t==0);
        separate[1].clip=&top;
        layout=sparse;layout.fullPage=true;layout.arrange();fit_panels(layout,&isolated,0,2560,1440);
        assert(layout.activeCount()==1 && !layout.panels[0].active());
        puts("PASS clipped coin and forced full page stay intact, separate HUD regions still split");
    }
    for(int side=0;side<2;side++){
        int hits[]={0,0};
        for(auto tile:sparse.panels){
            BoardEye eye;
            eye.setup(tile.plane(panel,16.f/9),q,p,side,0,0,0,.69f,.69f,0,0);
            void *out=nullptr,*ov=nullptr;
            int start;
            assert(sf_build_eye(input,&isolated,0,0,0,0,0,2560,1440,side,&out,&ov,&eye,&tile,&start));
            if(!out){assert(start<0);continue;}
            for(int k=start;k>=0;k=((SF_View*)ov)->data[k].next)++hits[k];
        }
        assert(hits[0]==1 && hits[1]==1);
    }
    assert(separate[0].next==1 && separate[1].next==-1);
    BoardEye hidden={};
    hidden.t.z=-1;
    SF_Zone behind=clip.scissor.value;
    board_clip(behind,hidden,2560,1440,1,true);
    assert(behind.tl.x==behind.br.x && behind.tl.y==behind.br.y);
    puts("PASS each bounded batch submitted once per eye, no behind-camera scissor");
    assert(!batches[0].clip && clip.scissor.value.br.x==2560);
    puts("PASS native glass vector and stereo clip isolation");
    check_scene_entry(&view);
}
