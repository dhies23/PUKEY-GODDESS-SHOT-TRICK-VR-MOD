#define PVR_HEAD_SHM_NAME "Local\\pukevr_test_board"
#include "pukevr.cpp"
#include <assert.h>
#include "test_board_raster.h"
#include "test_match_camera.h"
#include "test_dialogue.h"
static int draws;
static float widths[2*SlateTiles::capacity], heights[2*SlateTiles::capacity];
static RasterProbe* probe=nullptr;
static int expectedLayers=-1;
static void record(void*, const void*, const void* input, const void* batches, int first, TIntervalI32)
{
    assert(draws < 2*SlateTiles::capacity);
    if(dialogueProbe)dialogueProbe->observe(input,(const SF_View*)batches,first);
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
    if(expected<0)return;
    if(draws!=expected)fprintf(stderr,"submitted=%d expected=%d\n",draws,expected);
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
static void check_challenge_tile(){
    constexpr float aspect=16.f/9, u=.728f, v=.68f;
    RoomBoard seat={true,{.12f,1.62f,.09f}};
    seat.orient(-.31f,0);
    RoomPoint reference={};
    for(int moved:{0,1})for(int counters:{0,1}){
        RoomBoard anchor=seat;
        if(moved){
            anchor.center=anchor.center+RoomPoint{.11f,.07f,-.02f};
            anchor.orient(.26f,.13f);
        }
        UiLayout ui={};
        ui.battle=true;
        if(counters){
            ui.moneyBounds({0,.34f,.22f,.46f,0});
            ui.counter={.714f,.167f,.974f,.254f,ui.counter.id};
        }
        ui.add(.001f,.5926f,.2592f,1,10,0);
        ui.add(.7504f,.5375f,.9988f,.9931f,11,1);
        ui.add(.701458f,.632222f,.754792f,.727037f,12);
        ui.add(.8125f,.4444f,1,.5241f,13);ui.handButton=13;
        ui.setPalms({{17,-1},{L"更改",L"就是它了"}});
        ui.arrange();
        auto overlay=ui;overlay.checkPage=CheckHand;
        assert(!overlay.onFelt(anchor,seat) && !overlay.panels[4].flat());
        assert(!ui.onFelt(anchor,{}) && ui.onFelt(anchor,seat));
        const auto& tile=ui.panels[4];
        assert(tile.flat() && ui.owns(tile,u,v) && !ui.owns(ui.panels[3],u,v));
        assert(ui.hit(u,v) && ui.hit(u,v)->id==12 && ui.hit(.9f,.48f)->id==13);
        assert(!ui.hit(.12f,.75f) && !ui.hit(.85f,.76f));
        for(bool detached:{false,true}){
            SlateTiles tiles;
            tiles.make(ui,aspect,detached);
            auto copies=[&](float x,float y){
                int count=0;
                for(int j=0;j<tiles.count;j++)count+=tiles.part[j].contains(x,y);
                return count;
            };
            assert(copies(.5f,.73f)==1 && copies(u,v)==1 && copies(.9f,.48f)==1);
            assert(!copies(.12f,.75f) && !copies(.85f,.76f));
        }
        auto plane=tile.plane(anchor,aspect);
        assert(fabsf(plane.up.y)+fabsf(plane.right.y)<.00001f);
        auto pos=plane.center+plane.right*(2*u-1)+plane.up*(1-2*v);
        if(!moved && !counters)reference=pos;
        auto delta=pos+reference*(-1);
        assert(dotRoom(delta,delta)<1.e-8f);
        UiHit hit;
        assert(hit.cast(ui,anchor,aspect,pos+RoomPoint{0,.14f,0},{0,-1,0}) && hit.id==12);
        Finger finger;bool range=false;
        float x=0,y=0;
        auto touch=[&](float height,ULONGLONG now){
            return finger.sample(anchor,aspect,pos+RoomPoint{0,height,0},now,x,y,range,ui.panels,&ui);
        };
        assert(!touch(.035f,1000) && range && touch(.002f,1016));
        assert(ui.hit(x,y) && ui.hit(x,y)->id==12);
    }
    for(int sides=0;sides<4;++sides)for(bool withBack:{false,true}){
        UiLayout hud={};hud.battle=true;
        if(sides&1)hud.moneyBounds({0,.34f,.22f,.46f,0});
        if(sides&2)hud.counter={.714f,.167f,.974f,.254f,hud.counter.id};
        hud.add(.19f,.35f,.22f,.395f,71);
        hud.add(.925f,.17f,.97f,.251f,72);
        hud.add(.812f,.530f,1,.609f,73);hud.statusButton=73;
        if(withBack){hud.add(.795f,.794f,.914f,.851f,74);hud.standaloneBack=4;}
        hud.arrange();assert(hud.onFelt(seat,seat));
        assert(hud.panels[0].flat() && hud.panels[1].flat()==bool(sides&1));
        assert(hud.panels[2].flat()==bool(sides&2) && hud.panels[4].flat()==withBack);
        SlateTiles tiles;tiles.make(hud,aspect);
        assert(tiles.count<=tiles.capacity);
        for(int x=0;x<139;++x)for(int y=0;y<97;++y){
            int n=0;
            for(auto& tile:tiles.part)n+=tile.contains((x+.5f)/139,(y+.5f)/97);
            assert(n==1);
        }
        if(sides==3 && withBack){
            assert(tiles.count==tiles.capacity);
            auto unexpected=hud;
            unexpected.panels[3].yaw=12.566371f;
            tiles.make(unexpected,aspect);assert(tiles.count==5);
        }
    }
    puts("PASS balance, round, status and optional Back with no overlapping or missing source area");
    puts("PASS single felt challenge, anchored help by finger and ray with and without readouts, no legacy palm hits");
}
static void check_card_tiles(){
    constexpr float aspect=16.f/9;
    RoomBoard seat={true,{0,1.65f,0}};
    seat.orient(.30f,0);
    auto anchor=seat;
    anchor.center=anchor.center+RoomPoint{-.08f,.06f,-.09f};
    anchor.orient(-.14f,.19f);
    UiLayout ui={};
    ui.battle=ui.cardPage=ui.palmDuel=true;
    ui.addCard(.704f,.779f,.118f,.417f,-.04f,aspect,17,true);
    ui.add(.750f,.444f,.979f,.524f,18);ui.statusButton=18;
    ui.add(.778f,.755f,1,.870f,19);ui.duel=19;
    ui.add(.7015f,.7674f,.7548f,.8622f,20);
    ui.arrange();
    assert(ui.onFelt(anchor,seat) && ui.panels[0].flat() && ui.panels[4].flat());
    assert(!ui.hit(.7f,.70f) && !ui.hit(.88f,.83f) && ui.raised==17);
    SlateTiles tiles;
    tiles.make(ui,aspect,true);
    for(int i:{0,4}){
        auto b=ui.buttons[i?3:1];
        auto u=.5f*(b.l+b.r),v=.5f*(b.t+b.b);
        assert(ui.hit(u,v) && ui.hit(u,v)->id==b.id);
        int hits=0;
        for(int j=0;j<tiles.count;j++)hits+=tiles.part[j].contains(u,v);
        assert(hits==1 && !ui.owns(ui.panels[3],u,v));
        if(i==4){
            CardPreview v={};
            float q[4]={0,0,0,1},p[3]={};
            v.send(17,{-.10f,-.05f,-.45f},100,3);
            RoomBoard card={};
            auto& crop=ui.panels[4];
            assert(!v.plane(card,18,100,3,crop,aspect,q,p));
            assert(!v.plane(card,17,100,4,crop,aspect,q,p));
            assert(!v.plane(card,17,198,3,crop,aspect,q,p));
            assert(v.plane(card,17,120,3,crop,aspect,q,p));
            auto lower=card.center+card.right*(crop.l+crop.r-1)+card.up*(1-2*crop.b);
            assert(fabsf(lower.x+.10f)<.001f && lower.y>-.05f && fabsf(lower.z+.45f)<.001f);
            continue;
        }
        auto plane=ui.panels[i].plane(anchor,aspect);
        auto at=plane.center+plane.right*(2*u-1)+plane.up*(1-2*v);
        assert(fabsf(at.y-seat.center.y+.442f)<.0001f);
        UiHit ray;
        assert(ray.cast(ui,anchor,aspect,at+RoomPoint{0,.1f,0},{0,-1,0}) && ray.id==b.id);
    }
    // Observed BeforeStart ordering, including overlapping card and subtitle.
    SF_Batch batches[13]={};
    SF_View view={batches,13};
    uintptr_t res[13][2]={};
    int levels[]={56,120,131,134,169,183,204,227,340,351,354,458,482};
    ChoiceInk ink={};
    ink.check=2;ink.cards[ink.cardCount++]=5;ink.item[ink.n++]=7;ink.addInfo(9);ink.help=12;
    for(int i=0;i<13;i++){
        auto& b=batches[i];
        b.layer=levels[i];b.next=i<12?i+1:-1;b.nv=4;
        res[i][1]=i+1;b.resource=res[i];
        if(i==3 || i==7 || i==10 || i==12)b.shaderType=9;
    }
    const void* src=&view;int start=0;
    assert(sf_remove_choices(src,start,ink,true));
    SF_PalmLayers layers={};
    assert(layers.read(src,start,ink,true) && layers.info && layers.check);
    int mask[3]={};
    auto copy=(const SF_View*)src;
    for(int i=start;i>=0;i=copy->data[i].next)
        for(int k=0;k<3;k++)if(layers.show(i,SF_PalmLayers::Group(k)))mask[k]|=1<<i;
    assert(mask[0]==0x1001 && mask[1]==0xf00 && mask[2]==0xe);
    assert(batches[4].next==5 && batches[5].next==6);
    puts("PASS card page: one felt description and check ribbon, no 2D card, duel hand or legacy taps");
}
static void check_native_hints(SpatialControl* room,float* q,float* p){
    // Run both source crops through the actual detour with a live mask.
    auto before=g_choiceInk;
    g_choiceInk={};g_choiceInk.addInfo(10);g_choiceInk.addInfo(11);
    g_choiceInk.help=12;g_choiceInk.cards[g_choiceInk.cardCount++]=13;
    uintptr_t res[][2]={{1,13},{1,10},{1,55},{1,12}};
    SF_Batch b[4]={};SF_View v={b,4};
    for(int i=0;i<4;++i){
        b[i].resource=res[i];b[i].layer=i;b[i].next=i==3?-1:i+1;
        b[i].nv=4;b[i].ni=6;
    }
    b[2].shaderType=9;
    RasterProbe raster;raster.resize(2560,1440);
    probe=&raster;
    for(bool hand:{false,true})for(int bg:{10,11}){
        raster.begin(hand?4.f:3.f);
        UiLayout ui={};ui.battle=true;
        if(hand){
            ui.palmDuel=ui.cardPage=true;
            ui.addCard(.44f,.71f,.116f,.418f,0,16.f/9,87,true);
        }else{
            ui.add(.001f,.5926f,.2592f,1,10,0);
            ui.add(.7504f,.5375f,.9988f,.9931f,11,1);
            ui.setPalms({{200,-1},{L"更改",L"就是它了"}});
        }
        ui.arrange();res[1][1]=bg;
        auto now=GetTickCount64();
        gameUI(room)->send(ui,now);
        pvr_ap_publish(g_ap,1,now,q,p,0);
        auto card=cardPreview(room);
        card->send(0,{},now,room->center);
        expectedLayers=123;
        check(2560,1440,true,1,hand?0:2,&v);
        if(hand){
            card->send(88,{-.1f,1.45f,-.45f},now,room->center);
            check(2560,1440,true,1,0,&v);
            card->send(87,{-.1f,1.45f,-.45f},now,room->center);
            check(2560,1440,true,1,2,&v);
            card->send(0,{},now,room->center);
        }
        raster.verify(false);
        assert(b[0].next==1 && b[1].next==2 && b[2].next==3);
    }
    probe=nullptr;
    expectedLayers=-1;g_choiceInk=before;
    puts("PASS WARP text and help pixel coverage on the felt and above the hand in both eyes");
    puts("PASS native challenge and card tooltip in both eyes with either backdrop, no stale or mismatched card");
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
    check_match_camera(base);
    check_challenge_tile();
    check_card_tiles();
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
    {
        UiLayout desk={};desk.battle=true;
        desk.moneyBounds({0,.356f,.22f,.465f,0});
        desk.counter={.714f,.167f,.974f,.254f,desk.counter.id};
        desk.add(.19f,.35f,.22f,.395f,71);
        desk.add(.925f,.17f,.97f,.251f,72);
        desk.arrange();
        publishSeatHome({true,home,{1,0,0},{0,1,0}});
        const auto stamp=GetTickCount64();
        gameUI(room)->send(desk,stamp);
        pvr_ap_publish(g_ap,1,stamp,q,p,0);
        for(int pass=0;pass<2;pass++){
            if(pass)bus->move(room->center,{.063f,.065f,-.012f},{.21f,.15f});
            check(2560,1440,true,1,14,view);
            assert(bus->layoutTime && shownUI(room)->get(shown,GetTickCount64()));
            SlateTiles split;split.make(shown,bus->aspect);
            assert(split.count==7);
            for(int col=0;col<121;col++)for(int row=0;row<79;row++){
                int pieces=0;float u=(col+.5f)/121,v=(row+.5f)/79;
                for(auto& s:split.part)pieces+=s.contains(u,v);
                assert(pieces==1);
            }
            for(int i:{1,2}){
                auto tile=shown.panels[i];assert(tile.flat());
                auto plane=tile.plane(bus->anchor,bus->aspect);
                auto centre=plane.center+plane.right*(tile.l+tile.r-1)+plane.up*(1-tile.t-tile.b);
                assert(fabsf(centre.x-home.x-(i==1?-.367f:.367f))<.0001f);
                assert(fabsf(centre.y-home.y+.445f)<.0001f && fabsf(centre.z-home.z+.413f)<.0001f);
                assert(fabsf(plane.up.y)+fabsf(plane.right.y)<.00001f);
                auto a=desk.buttons[i-1];float u=(a.l+a.r)/2,v=(a.t+a.b)/2;
                assert(!shown.owns(shown.panels[3],u,v));
                auto pos=plane.center+plane.right*(2*u-1)+plane.up*(1-2*v);
                UiHit hit;
                assert(hit.cast(shown,bus->anchor,bus->aspect,pos+RoomPoint{0,.15f,0},{0,-1,0}) && hit.id==a.id);
                Finger finger;bool range=false;
                auto press=[&](float height,int ms){
                    return finger.sample(bus->anchor,bus->aspect,pos+RoomPoint{0,height,0},stamp+ms,
                                         u,v,range,shown.panels,&shown);
                };
                assert(!press(.035f,0) && range && press(.002f,10));
                assert(shown.hit(u,v) && shown.hit(u,v)->id==a.id);
            }
        }
        auto box=coinBus(room);
        box->publish(1,GetTickCount64());box->pendingCard=GetTickCount();
        // Unknown full-screen result/backdrop batches must not leak into
        // the balance and round tiles. Separate glyphs still reach both.
        check(2560,1440,true,1,0,view);assert(!bus->layoutTime);
        SF_Batch glyph={};glyph.next=-1;glyph.shaderType=9;
        SF_View values={&glyph,1};
        check(2560,1440,true,1,4,&values);assert(!bus->layoutTime);
        box->pendingCard=0;check(2560,1440,true,1,14,view);
        box->publish(0,GetTickCount64());
        bus->move(room->center,{},{});
        check_native_hints(room,q,p);
        publishSeatHome({});
        gameUI(room)->send(ui,GetTickCount64());
        puts("PASS live desk split: unique UV coverage, 14 eye passes, stationary help, ray and fingertip hits, coin overlay isolation");
    }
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
    replayDialogue(room,q,p,[](SF_View* view){check(2560,1440,true,1,2,view);});
    publishSeatHome({true,home,{1,0,0},{0,1,0}});
    dialogueAngles(room,p,[](SF_View* view){check(2560,1440,true,1,-1,view);});
    publishSeatHome({});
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
static void testHandSelection(){
    GameBuild b={};b.names=32;
    alignas(8) BYTE base[64]={},pool[2048]={},slots[24*8]={},page[512]={},v2[128]={},widget[128]={},
        selection[144]={},type[128]={},progress[128]={},subsystem[128]={},field[5][96]={},types[3][48]={},
        assetType[128]={},data[3][128]={};
    BYTE* chunks[]={slots};*(BYTE***)base=chunks;*(DWORD*)(base+8)=8;*(BYTE**)(base+b.names)=pool;
    unsigned next=8;
    auto name=[&](BYTE* p,const char* text){
        *(DWORD*)p=next;auto n=strlen(text);*(WORD*)(pool+next*2)=WORD(n<<6);
        memcpy(pool+next*2+2,text,n);next+=32;
    };
    auto live=[&](int i,BYTE* o,BYTE* c){
        *(BYTE**)(slots+24*i+8)=o;*(DWORD*)(o+12)=i;*(BYTE**)(o+16)=c;
    };
    live(1,page,v2);live(2,selection,type);live(3,progress,subsystem);
    *(BYTE**)(v2+0x40)=widget;
    name(widget+24,"BCS_HandCardsWidget");name(type+24,"BCS_HandDiscardSelection");
    name(assetType+24,"BCS_SkillItemDataAsset");
    name(types[0]+8,"ArrayProperty");name(types[1]+8,"ObjectProperty");name(types[2]+8,"IntProperty");
    auto prop=[&](int i,BYTE* owner,int size,const char* key,DWORD offset,int kind){
        auto f=field[i];*(DWORD*)(owner+0x58)=size;
        *(BYTE**)(f+0x18)=*(BYTE**)(owner+0x50);*(BYTE**)(owner+0x50)=f;
        *(uintptr_t*)(f+16)=uintptr_t(owner)|1;*(BYTE**)(f+8)=types[kind];
        name(f+32,key);*(DWORD*)(f+0x30)=1;*(DWORD*)(f+0x34)=16>>kind;*(DWORD*)(f+0x44)=offset;
    };
    prop(0,widget,sizeof(page),"DiscardSelection",0x180,1);
    prop(1,type,sizeof(selection),"AvailableItems",0x38,0);
    prop(2,type,sizeof(selection),"SelectedItems",0x48,0);
    prop(3,subsystem,sizeof(progress),"CurrentSkillItems",0x40,0);
    prop(4,assetType,sizeof(data[0]),"SkillItemID",0x34,2);
    *(BYTE**)(page+0x180)=selection;
    BYTE* items[]={data[0],data[1],data[2]},*picks[]={items[2],items[0]};
    for(int i=0;i<3;i++){live(i+4,items[i],assetType);*(DWORD*)(items[i]+0x34)=i==0?4:i==1?103:204;}
    *(HandScan::Items*)(progress+0x40)=*(HandScan::Items*)(selection+0x38)={items,3,4};
    *(HandScan::Items*)(selection+0x48)={picks,1,2};*(int*)(selection+0x58)=2;
    HandScan::DiscardMarks marks{};
    auto read=[&](){return HandScan::read(base,b,progress,page,&marks);};
    auto h=read();assert(h.count==3 && h.faces[0]==4 && h.faces[1]==13 && h.faces[2]==18);
    assert(h.required==2 && h.selected==1 && h.marked==4);
    UiLayout fan={};
    fan.addCard(.7f,.50f,.11f,.21f,0,16.f/9,103,false);
    fan.addCard(.3f,.50f,.11f,.21f,0,16.f/9,101,false);
    fan.addCard(.5f,.50f,.11f,.21f,0,16.f/9,102,false);
    marks.observe(103,items[1]);marks.observe(101,items[2]);marks.observe(102,items[0]);
    assert(marks.inFan(fan)==1);
    marks.observe(102,items[2]);assert(!marks.inFan(fan));
    *(int*)(selection+0x50)=2;h=read();assert(h.marked==5 && h.selected==2);
    marks.observe(101,items[2]);marks.observe(102,items[0]);marks.observe(103,items[1]);
    assert(marks.inFan(fan)==3);
    puts("PASS discard marks follow each live card across native inventory, widget and fan reorder");
    picks[1]=items[2];assert(!read().required);picks[1]=items[0];
    *(int*)(selection+0x58)=7;assert(!read().selected);
    *(int*)(progress+0x48)=13;assert(!read().count);
    assert(!HandScan::read(base,b,nullptr,nullptr).required);
    puts("PASS deal faces and inherited discard selection, required count, marked order and stale arrays");
}
int wmain(int argc, wchar_t** argv)
{
    SetErrorMode(SEM_NOGPFAULTERRORBOX);
    testHandSelection();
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
    // Even if the engine supplies only a stencil, a tile still owns just
    // its own part of that stencil. Setting scissor would bypass the mask.
    for(const Tile tile: {Tile{0,.26f,1,.59f,0,0,1,.72f,0},Tile{.66f,.4f,1,.55f,0,0,1,.22f,0}}){
        for(int side=0;side<2;side++){
            BoardEye map;map.setup(tile.plane(panel,16.f/9),q,p,side,0,0,0,1,1,0,0);
            SF_Zone original={{200,50},{2000,70},{205,1070},{2010,1080},2};
            SF_Clip mask{};mask.stencil={&original,1,1};
            SF_Batch glyph[2]={};glyph[0].shaderType=glyph[1].shaderType=9;
            glyph[0].clip=glyph[1].clip=&mask;glyph[0].next=1;glyph[1].next=-1;
            SF_View list={glyph,2};
            void *out=nullptr,*ov=nullptr;int start=-1;
            assert(sf_build_eye(input,&list,0,0,0,0,0,2560,1440,side,&out,&ov,&map,&tile,&start));
            assert(ov && start==0);
            auto copies=((SF_View*)ov)->data;
            auto c=copies[0].clip;
            assert(c==copies[1].clip && c!=&mask && !c->scissor.set && c->stencil.num==2 && c->stencil.max==2);
            auto& z=c->stencil.data[1];
            assert(z.tl.x>=1280*side && z.br.x<=1280*(1+side) && z.tl.x<z.br.x && z.tl.y<z.br.y);
            SF_Zone expected={{tile.l*2560,tile.t*1440},{tile.r*2560,tile.t*1440},
                              {tile.l*2560,tile.b*1440},{tile.r*2560,tile.b*1440},2};
            board_clip(expected,map,2560,1440,side,false);
            assert(!memcmp(&z,&expected,4*sizeof(SF_V2)));
            assert(mask.stencil.num==1 && mask.stencil.data==&original && original.tl.x==200 && original.br.y==1080);
            mask.stencil.data=nullptr;
            assert(!sf_build_eye(input,&list,0,0,0,0,0,2560,1440,side,&out,&ov,&map,&tile,&start));
        }
    }
    puts("PASS stereo masked text stays clipped to its own strip or side tile, one private intersection per shared clip");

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
