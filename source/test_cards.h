#pragma once
// Small UMG fixture for the hierarchy in WB_MainGame_BeforeStart_V2.
static void testCards(){
    struct Widget {BYTE obj[512],cls[64],slot[64],paint[512],ref[16];};
    Widget page={},card={},button={},row={},sw={},duel={},nav={},status={},open={},dialog={};
    Widget right={},text={},label={},draw={},search={};
    BYTE pool[2048]={},base[128]={},chunk[24*9]={};BYTE* chunks[]={chunk};
    GameBuild fixture={};fixture.names=32;
    *(BYTE***)base=chunks;*(BYTE**)(base+32)=pool;
    unsigned next=10;
    auto name=[&](BYTE* obj,const char* value){
        *(DWORD*)(obj+24)=next;
        *(WORD*)(pool+next*2)=WORD(strlen(value)<<6);
        memcpy(pool+next*2+2,value,strlen(value));next+=24;
    };
    auto init=[&](Widget& o,const char* cls,const char* key,Widget* parent,int idx){
        name(o.obj,key);name(o.cls,cls);
        *(BYTE**)(o.obj+16)=o.cls;*(int*)(o.ref+8)=1;
        for(int k:{0xf8,0x118}){*(BYTE**)(o.obj+k)=o.paint;*(BYTE**)(o.obj+k+8)=o.ref;}
        *(float*)(o.paint+0x11c)=1;o.paint[0x31]=0x19;
        if(parent){
            *(BYTE**)(o.obj+0x30)=o.slot;*(BYTE**)(o.slot+0x30)=o.obj;*(BYTE**)(o.slot+0x28)=parent->obj;
        }else o.obj[0xd9]=0x20;
        if(idx>=0)*(BYTE**)(chunk+idx*24+8)=o.obj;
    };
    init(page,"WB_MainGame_BeforeStart_V2_C","Deal",nullptr,0);
    init(sw,"WidgetSwitcher","WidgetSwitcher",&page,-1);
    init(row,"HorizontalBox","HorizontalBox_3",&sw,-1);
    init(card,"WB_MainGame_SkillCard_C","Card_12",&row,-1);
    init(button,"Button","NavButton",&card,1);
    init(duel,"WB_ChoiseHandItem_Right_C","WB_ChoiseHandItem_Right",&page,-1);
    init(nav,"Button","NavButton",&duel,2);
    init(status,"WB_MainGame_StatusCheckButton_C","StatusCheckButton",&page,3);
    init(open,"Button","OpenButton",&status,4);
    init(right,"Overlay","Root_Hand_Right",&duel,-1);
    init(text,"Overlay","Root_Hand_text_Right",&right,-1);
    init(label,"WidgetSwitcher","WidgetSwitcher_Image_Right",&text,5);
    text.paint[0x31]=label.paint[0x31]=1;
    init(draw,"WB_MainGame_DrawCard_C","Draw",nullptr,6);
    init(dialog,"WB_MainGame_StatusCheck_C","Status",nullptr,7);
    init(search,"WB_SearchMode_C","Search",nullptr,8);
    BYTE* slots[12]={};slots[3]=row.slot;
    *(BYTE***)(sw.obj+0x180)=slots;*(int*)(sw.obj+0x188)=12;*(int*)(sw.obj+0x18c)=12;
    for(int scale:{1,2}){
        auto paint=[&](Widget& o,float x,float y,float w,float h,float angle,float lift){
            auto f=(float*)o.paint;
            f[0x90/4]=w;f[0x94/4]=h;
            f[0xac/4]=cosf(angle)*scale;f[0xb0/4]=sinf(angle)*scale;
            f[0xb4/4]=-sinf(angle)*scale*lift;f[0xb8/4]=cosf(angle)*scale*lift;
            f[0xbc/4]=x*scale-(w*f[0xac/4]+h*f[0xb4/4])*.5f;
            f[0xc0/4]=y*scale-(w*f[0xb0/4]+h*f[0xb8/4])*.5f;
        };
        paint(button,768,756,180,300,-.43633f,1.125f);
        paint(nav,1760,820,12,8,0,1);
        paint(label,1650,695,350,98,0,1);
        paint(status,1660,470,440,86,0,1);paint(open,1660,470,440,86,0,1);
        auto scan=[&](int count){
            *(int*)(base+8)=count;UiLayout ui={};
            scanScreens(base,fixture,&ui,1920.f*scale,1080.f*scale);
            return ui;
        };
        *(int*)(sw.obj+0x198)=1;
        auto hidden=scan(5);assert(hidden.count==2 && !hidden.raised && !hidden.hit(.4f,.7f));
        *(int*)(sw.obj+0x198)=3;
        auto hand=scan(5);assert(hand.count==3 && hand.cardPage && hand.raised==2);
        assert(hand.handPage==4 && battlePanel(Normal,hand,true) && !battlePanel(Normal,hand,false));
        assert(hand.duel==3 && hand.statusButton==5 && !hand.choice[1]);
        assert(hand.hit(.4f,.7f)->id==2 && hand.hit(.917f,.76f)->id==3 && hand.hit(.865f,.435f)->id==5);
        assert(!hand.hit(.44f,.56f) && hand.hit(.46f,.79f)->id==2);
        assert(hand.card[hand.hit(.4f,.7f)-hand.buttons]==65);
        auto ribbon=scan(6);
        assert(ribbon.count==3 && ribbon.duel==3 && ribbon.hit(.86f,.64f)->id==3 && !ribbon.hit(.917f,.76f));
        assert(fabsf(ribbon.duelX-1760.f/1920)<.001f && fabsf(ribbon.duelY-820.f/1080)<.001f);
        auto discard=scan(7);assert(discard.count==3 && discard.duel==3 && discard.raised==2);
        auto blocked=scan(8);assert(!blocked.count && !blocked.raised && !blocked.duel && !blocked.statusButton);
        search.paint[0x31]=1;
        auto exploring=scan(9);assert(exploring.exploring && !battlePanel(Match,exploring,true));
        search.paint[0x31]=2;
        auto resumed=scan(9);assert(!resumed.exploring && battlePanel(Match,resumed,true));
        nav.paint[0x31]=open.paint[0x31]=2;
        auto fallback=scan(6);assert(fallback.duel==6 && fallback.statusButton==4 && fallback.count==3);
        nav.paint[0x31]=open.paint[0x31]=0x19;
        paint(button,768,756,180,300,.523599f,1);
        auto normal=scan(5);assert(!normal.raised && normal.hit(.4f,.7f)->id==2);
        normal.addCard(.455f,.7f,.09f,.23f,.25f,16.f/9,13,false);
        assert(normal.hit(.424f,.7f)->id==2 && normal.hit(.435f,.7f)->id==13);
    }
    puts("PASS active card page, -25/+30 degree fan, overlap, lift, duel, status and blocking popup, 1080p/2160p");
    puts("PASS independent duel ribbon, button centre, status fallback and DrawCard discard page");
    puts("PASS visible SearchMode suppresses handle over a retained match, collapsed SearchMode restores it");
}
