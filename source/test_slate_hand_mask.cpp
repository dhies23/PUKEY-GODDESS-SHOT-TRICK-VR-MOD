// Offline regression for the Slate hand/coin mask. No game or device is used.
#define PVR_HEAD_SHM_NAME "Local\\pukevr_slate_hand_mask_test"
#include "pukevr.cpp"
#include <assert.h>

struct MaskFixture {
    alignas(8) BYTE base[128]={};
    alignas(8) BYTE pool[4096]={};
    alignas(8) BYTE objects[8][32]={};
    GameBuild build={};
    DWORD next=4;
    MaskFixture(){
        build.names=32;
        *(BYTE**)(base+32)=pool;
        g_base=base;g_build=&build;
    }
    void scan(ChoiceInk& ink){
        for(auto& o:objects)if(*(DWORD*)(o+24))ink.add((BYTE**)(base+32),o);
    }
    uintptr_t object(int i,const char* name){
        BYTE* o=objects[i];
        *(DWORD*)(o+24)=next;
        DWORD n=DWORD(strlen(name));
        *(WORD*)(pool+next*2)=WORD(n<<6);
        memcpy(pool+next*2+2,name,n);
        next+=48;
        return uintptr_t(o);
    }
};

struct MaskList {
    SF_Batch batch[24]={};
    uintptr_t resource[24][2]={};
    int count=0;
    int add(uintptr_t identity,int layer,
            unsigned char shaderType=0){
        assert(count<int(_countof(batch)));
        auto& b=batch[count];
        resource[count][1]=identity;
        b.resource=resource[count];
        b.layer=layer;
        b.nv=4;
        b.ni=6;
        b.shaderType=shaderType;
        b.next=count+1;
        return count++;
    }
    SF_View view(){assert(count>0);batch[count-1].next=-1;return {batch,count,0};}
};

static int retained(const SF_View* view,int first,int out[24]){
    int n=0;
    for(int i=first;i>=0;i=view->data[i].next){
        assert(n<24);
        out[n++]=view->data[i].layer;
    }
    return n;
}

static void testPurePolicy(){
    using namespace slate_mask;
    assert(roleFromName("T_MainGame_BeforeStart_V2_Obi")==Backdrop);
    assert(roleFromName("T_CardCheck")==DiscardCheck);
    assert(roleFromName("T_COINFLIP_A_0001_Sprite")==Coin);
    assert(roleFromName("T_COINFLIP_I_TYPEA")==Coin);
    assert(roleFromName("Bacchus_GUI_10_CoinFlip_coin_back")==Coin);
    assert(roleFromName("MID_M_SkillCard_3")==Card);
    assert(roleFromName("daialgue_0316")==Info);
    assert(roleFromName("HELP_ICON")==Help);
    assert(roleFromName("T_StatusCheckButton_Fill")==Check);
    assert(roleFromName("Bacchus_GUI_06_HandUI_OK-Cancel-01_normal_HandUI")==HandArt);
    assert(roleFromName("MID_BaseM_T2DArrayAnimation_Hand")==HandArt);
    assert(roleFromName("T_MainGame_BeforeStart_V2")==Other);
    Input in{};
    in.hand=true;in.handCheck=true;in.status=true;in.coin=true;
    assert(!makePlan(in).active);                 // gestures disabled
    in.gesture=true;
    Plan p=makePlan(in);
    assert(p.active && p.stripCards && p.stripHandArt && p.stripBackdrop);
    assert(p.stripDiscardCheck && p.stripCoin && !p.stripHandCheck);
    assert(!p.stripDiscardInfo && p.keepInfo && p.keepCheck);
    in.status=false;in.discard=true;
    p=makePlan(in);
    assert(p.stripHandCheck && p.stripDiscardInfo && !p.keepCheck);
    Input onlyCoin{};onlyCoin.gesture=true;onlyCoin.coin=true;
    p=makePlan(onlyCoin);
    assert(p.active && p.stripCoin && !p.stripCards && !p.stripHandArt);
    puts("PASS pure mask policy: native names, shared check button, gesture gating, discard and coin-only");
}

static void testFilterAndGroups(){
    MaskFixture f;
    const uintptr_t backdrop=f.object(0,"T_MainGame_BeforeStart_V2_Obi");
    const uintptr_t discardCheck=f.object(1,"T_CardCheck");
    const uintptr_t coin=f.object(2,"T_COINFLIP_A_0001_Sprite");
    const uintptr_t extraHand=f.object(3,"Bacchus_GUI_06_HandUI_OK-Cancel-02_Focus_Hand_focus");
    const uintptr_t animation=f.object(4,"NativeHandAnimationMaterial");
    ChoiceInk ink={};f.scan(ink);
    ink.check=0x1001;ink.addInfo(0x1002);ink.help=0x1003;
    for(int i=0;i<3;i++)ink.item[ink.n++]=0x1100+i;
    ink.cards[ink.cardCount++]=0x1200;
    ink.player[ink.playerCount++]=animation;
    MaskList l;
    l.add(0x1200,10);                           // native card material
    l.add(0x1100,20);                           // active HandUI animation
    l.add(0x1101,25,9);                         // its label
    l.add(extraHand,30);                        // unmatched/extra HandUI art
    l.add(animation,35);                        // native T2DArray animation material
    l.add(0x1002,100);                          // first Info = readable preview box
    l.add(backdrop,104);                        // hand original-art backdrop
    l.add(0x1004,108,9);                        // preview text (Other)
    l.add(0x1003,114);                          // help ends the preview group
    l.add(0x1102,300);                          // second native choice/button art
    l.add(discardCheck,305);                    // native discard check mark
    l.add(0x1002,310);                          // second Info = discard message bg
    l.add(0x1005,318,9);                        // discard message text (Other)
    l.add(0x1001,400);                          // StatusCheckButton fill
    l.add(0x1006,407,9);                        // status label (Other)
    l.add(coin,500);
    SF_View original=l.view();
    const uintptr_t originalAddress=(uintptr_t)original.data;
    slate_mask::Input in{};
    in.gesture=true;in.hand=true;in.status=true;in.discard=true;in.coin=true;
    slate_mask::Plan plan=slate_mask::makePlan(in);
    const void* ptr=&original;int first=0;
    int removed=sf_filter_masked_batches(ptr,first,ink,plan,in.discard);
    assert(removed==11);
    auto out=(const SF_View*)ptr;
    int layers[24];
    const int n=retained(out,first,layers);
    const int want[]={100,108,114,400,407};
    assert(n==int(_countof(want)));
    for(int i=0;i<n;i++)assert(layers[i]==want[i]);
    assert(original.data[0].next==1 && originalAddress==(uintptr_t)original.data);
    assert(original.data[2].next==3 && original.data[11].next==12);
    // Source list must remain intact; masked links live in a private slot.
    SF_View clean=l.view();
    slate_mask::Input off=in;off.gesture=false;
    ptr=&clean;first=0;
    assert(!sf_filter_masked_batches(ptr,first,ink,slate_mask::makePlan(off),true));
    assert(ptr==(const void*)&clean && first==0);
    // Choice page: hand check must disappear, unlike the status button above.
    slate_mask::Input choice{};
    choice.gesture=true;choice.hand=true;choice.handCheck=true;
    plan=slate_mask::makePlan(choice);
    MaskList c;
    c.add(0x1100,20);
    c.add(0x1001,40);
    c.add(0x1007,48,9);
    c.add(0x1002,100);
    SF_View cv=c.view();
    ptr=&cv;first=0;
    removed=sf_filter_masked_batches(ptr,first,ink,plan,false);
    assert(removed==3);
    const int cn=retained((const SF_View*)ptr,first,layers);
    assert(cn==1 && layers[0]==100);
    // The same resource identity can belong to status on the card page and
    // hand-check on the choice page; keep status groups intact and drop only
    // the groups marked by the scanned button roles.
    c.batch[1].layer=400;c.batch[2].layer=408;
    slate_mask::Input statusChoice=choice;statusChoice.status=true;
    ptr=&cv;first=0;
    removed=sf_filter_masked_batches(ptr,first,ink,
                                     slate_mask::makePlan(statusChoice),false);
    assert(removed==1);
    const int sn=retained((const SF_View*)ptr,first,layers);
    assert(sn==3 && layers[0]==400 && layers[1]==408 && layers[2]==100);
    puts("PASS ordered filtering: cards, HandUI/art, backdrop, discard box/check and coin removed; preview, help and status kept");
}

static void testReadouts(){
    MaskFixture f; ChoiceInk ink={};
    auto live=f.object(0,"daialgue_0316");
    auto other=f.object(1,"daialgue_0316");
    auto help=f.object(2,"HELP_ICON");
    auto fee=f.object(3,"Bacchus_GUI_06_HandUI_OK-Cancel-01_normal_Hand_money_coin");
    auto wallet=f.object(4,"Bacchus_GUI_08_Money_Money_obi");
    f.scan(ink);
    assert(ink.infoCount==2 && ink.isInfo(live) && ink.isInfo(other) && !ink.isInfo(help));
    assert(ink.fee==fee && ink.wallet==wallet);
    slate_mask::Input input{};input.gesture=input.hand=true;
    auto plan=slate_mask::makePlan(input);
    using L=SF_PalmLayers;
    for(auto bg:{live,other}){
        MaskList src;
        src.add(fee,2);src.add(81,4,9);
        src.add(wallet,6);src.add(82,10,9);
        src.add(bg,30);src.add(fee,36);src.add(83,40,9);src.add(help,80);
        auto v=src.view();const void* ptr=&v;int first=0;
        assert(sf_filter_masked_batches(ptr,first,ink,plan,false)==2 && first==2);
        L l={};l.strict=true;assert(l.read(ptr,first,ink,true) && l.info);
        for(int i=first;i<src.count;++i){
            assert(l.show(i,L::Wallet)==(i<4));
            assert(l.show(i,L::Info)==(i>=4) && l.show(i,L::Challenge)==(i>=4));
            assert(!l.show(i,L::Hud));
        }
    }
    MaskList split;
    split.add(99,1);split.add(98,7,2);split.add(97,10,8);split.add(96,12,9);
    split.add(help,15);split.add(wallet,20);split.add(95,24,9);
    auto v=split.view();L l={};l.strict=true;assert(l.read(&v,0,ink,true));
    assert(!l.info && l.readouts==4);
    for(int i=0;i<split.count;++i){
        assert(l.show(i,L::Info)==(i>=1 && i<=4));
        assert(l.show(i,L::Challenge)==(i>=1 && i<=4));
        assert(l.show(i,L::Hud)==(i<=4));
    }
    l.discard=true;assert(!l.show(2,L::Info));
    l.discard=false;l.isolateCoin=true;
    assert(!l.show(3,L::Info) && !l.show(4,L::Challenge));
    puts("PASS both daialgue backgrounds, shared fee icon, separate glyph and help pass, no wallet/coin/discard spill");
}

static void testWallet(){
    MaskFixture f;ChoiceInk ink={};
    auto coin=f.object(0,"Bacchus_GUI_08_Money_Money_obi");f.scan(ink);assert(ink.wallet==coin);
    MaskList list;list.add(coin,12);list.add(0x3100,15,9);list.add(0x3101,19,9);
    list.add(0x3102,36,9);list.add(0x3103,51);
    auto view=list.view();
    for(bool only:{true,false}){
        SF_PalmLayers l={};l.walletOnly=only;l.strict=true;assert(l.read(&view,0,ink,true));
        for(int i=0;i<3;i++){
            assert(l.show(i,SF_PalmLayers::Wallet) && !l.show(i,SF_PalmLayers::Hud));
            assert(!l.show(i,SF_PalmLayers::Check) && !l.show(i,SF_PalmLayers::Info));
        }
        assert(l.show(3,SF_PalmLayers::Hud) && l.show(4,SF_PalmLayers::Hud));
    }
    puts("PASS currency background and both values confined to the felt, adjacent HUD preserved");
}

static void testChoiceHelperAndPalmLayers(){
    ChoiceInk ink={};
    ink.check=0x2001;ink.addInfo(0x2002);ink.help=0x2003;
    for(int i=0;i<3;i++)ink.item[ink.n++]=0x2100+i;
    ink.cards[ink.cardCount++]=0x2200;
    MaskList l;
    l.add(0x2090,1);                            // WB_Choise hand framing
    l.add(0x2091,14);
    l.add(0x2100,25);
    l.add(0x2101,30);
    l.add(0x2005,35,9);
    l.add(0x2002,60);
    l.add(0x2006,65,9);
    l.add(0x2003,70);
    l.add(0x2001,100);
    l.add(0x2007,106,9);
    SF_View view=l.view();
    const void* ptr=&view;int first=0;
    assert(sf_remove_choices(ptr,first,ink,false));
    auto direct=(const SF_View*)ptr;
    int saved[24];int count=retained(direct,first,saved);
    assert(count==5 && saved[0]==60 && saved[1]==65 && saved[2]==70 && saved[3]==100 && saved[4]==106);
    SF_PalmLayers layers={};
    assert(layers.read(ptr,first,ink,true));
    assert(layers.info && layers.check && !layers.isolateCoin && !layers.strict);
    int ids[24], idCount=0;
    for(int i=first;i>=0;i=direct->data[i].next)ids[idCount++]=i;
    assert(idCount==count);
    for(int i=0;i<count;i++){
        assert(!layers.show(ids[i],SF_PalmLayers::Hud));
        assert(layers.show(ids[i],SF_PalmLayers::Info)==(i<3));
        assert(layers.show(ids[i],SF_PalmLayers::Check)==(i>=3));
    }
    // Apply the gesture plan to the filtered list and use strict grouping.
    slate_mask::Input in{};in.gesture=true;in.hand=true;in.status=true;
    auto plan=slate_mask::makePlan(in);
    const uintptr_t backdrop=0; // not needed here
    (void)backdrop;
    int removed=sf_filter_masked_batches(ptr,first,ink,plan,false);
    assert(removed==0);
    layers={};assert(layers.read(ptr,first,ink,true));
    layers.strict=true;
    for(int i=0;i<count;i++){
        int layer=saved[i];
        if(layer==100 || layer==106)assert(layers.show(ids[i],SF_PalmLayers::Check));
        else assert(!layers.show(ids[i],SF_PalmLayers::Check));
        if(layer==60 || layer==65 || layer==70)assert(layers.show(ids[i],SF_PalmLayers::Info));
        else assert(!layers.show(ids[i],SF_PalmLayers::Info));
    }
    // A strict tile with no matching group must remain empty, not fall back
    // to rendering every unmasked batch.
    MaskList raw;
    raw.add(0x2001,100);
    raw.add(0x2007,106,9);
    SF_View rv=raw.view();ptr=&rv;first=0;
    assert(layers.read(ptr,first,ink,true));
    layers.info=false;layers.check=false;layers.strict=true;
    assert(layers.show(0,SF_PalmLayers::Info)==false);
    assert(layers.show(0,SF_PalmLayers::Check)==false);
    puts("PASS real choice removal + palm layer isolation: strict info/check tiles never resurrect leftover native batches");
}

static SpatialControl* prepareRoom(BYTE* memory,size_t bytes){
    memset(memory,0,bytes);
    g_worldView.store(memory,std::memory_order_release);
    auto room=spatialControl(memory);
    room->screen=Match;
    room->center=7;
    return room;
}

static void testPrepareTransitions(){
    static alignas(16) BYTE roomMemory[8192]={};
    auto room=prepareRoom(roomMemory,sizeof(roomMemory));
    MaskFixture f;
    const uintptr_t backdrop=f.object(0,"T_MainGame_BeforeStart_V2_Obi");
    const uintptr_t discardCheck=f.object(1,"T_CardCheck");
    const uintptr_t coin=f.object(2,"T_COINFLIP_A_0001_Sprite");
    ChoiceInk ink={};
    ink.check=0x3001;ink.addInfo(0x3002);ink.help=0x3003;
    ink.cards[ink.cardCount++]=0x3200;
    f.scan(ink);g_choiceInk=ink;
    g_stereoOn=1;g_hudDup=1;
    const ULONGLONG now=GetTickCount64();
    // First paint can precede the next 45ms widget scan: drawing evidence
    // alone must activate the mask and leave no native card/backdrop.
    MaskList firstPaint;
    firstPaint.add(0x3200,10);
    firstPaint.add(backdrop,20);
    firstPaint.add(0x3002,30);
    firstPaint.add(0x3003,40);
    SF_View fv=firstPaint.view();const void* ptr=&fv;int first=0;
    bool choiceHandled=false,choiceDetached=false;slate_mask::Plan plan{};
    assert(sf_prepare_hand_mask(ptr,first,now,choiceHandled,choiceDetached,plan));
    int layers[24];int n=retained((const SF_View*)ptr,first,layers);
    assert(n==2 && layers[0]==30 && layers[1]==40 && plan.stripBackdrop && !plan.keepCheck);
    // Stale/no-match frame: native evidence still hides, while absent evidence
    // restores the original pass instead of holding the mask forever.
    MaskList stale;
    stale.add(0x3001,80);
    stale.add(0x3007,86,9);
    SF_View sv=stale.view();ptr=&sv;first=0;
    assert(!sf_prepare_hand_mask(ptr,first,now+1000,choiceHandled,choiceDetached,plan));
    assert(ptr==(const void*)&sv && first==0);
    // Real card page UI: keep status check and first Info preview; remove the
    // extra native discard message even when only the discard check proves it.
    UiLayout ui{};ui.battle=ui.cardPage=ui.palmDuel=true;
    ui.statusButton=0x3001;ui.raised=0x3300;
    gameUI(room)->send(ui,now);
    MaskList card;
    card.add(0x3200,10);
    card.add(0x3002,100);
    card.add(0x3009,110,9);
    card.add(discardCheck,150);
    card.add(0x3002,160);
    card.add(0x300A,168,9);
    card.add(0x3001,300);
    card.add(0x300B,308,9);
    SF_View cv=card.view();ptr=&cv;first=0;
    assert(sf_prepare_hand_mask(ptr,first,now,choiceHandled,choiceDetached,plan));
    n=retained((const SF_View*)ptr,first,layers);
    const int cardWant[]={100,110,300,308};
    assert(n==4);for(int i=0;i<n;i++)assert(layers[i]==cardWant[i]);
    assert(plan.stripDiscardInfo);
    // UiLayout::handInfo().discard is the primary signal; it must filter the
    // discard message even when no T_CardCheck icon is currently painted.
    UiLayout handInfoUI{};handInfoUI.battle=handInfoUI.cardPage=handInfoUI.palmDuel=true;
    HandInfo hand{};
    hand.count=2;hand.discard=1;hand.required=1;hand.selected=1;
    handInfoUI.setHand(hand);
    assert(handInfoUI.handInfo().discard==1);
    gameUI(room)->send(handInfoUI,now);
    MaskList discardOnly;
    discardOnly.add(0x3002,100);
    discardOnly.add(0x300D,110,9);
    discardOnly.add(0x3002,160);
    discardOnly.add(0x300E,168,9);
    SF_View dv=discardOnly.view();ptr=&dv;first=0;
    assert(sf_prepare_hand_mask(ptr,first,now,choiceHandled,choiceDetached,plan));
    n=retained((const SF_View*)ptr,first,layers);
    assert(n==2 && layers[0]==100 && layers[1]==110 && plan.stripDiscardInfo);
    // Choice page with HandCheck: its shared check texture is removed.
    UiLayout choice{};choice.battle=true;choice.palmOnly=true;choice.handButton=0x3001;
    choice.choice[0]=0x3401;choice.choice[1]=0x3402;
    gameUI(room)->send(choice,now);
    MaskList choiceList;
    choiceList.add(0x3001,80);
    choiceList.add(0x300C,87,9);
    choiceList.add(0x3002,120);
    SF_View chv=choiceList.view();ptr=&chv;first=0;
    {
        bool ok=sf_prepare_hand_mask(ptr,first,now,choiceHandled,choiceDetached,plan);
        assert(ok);
    }
    n=retained((const SF_View*)ptr,first,layers);
    assert(n==1 && layers[0]==120 && plan.stripHandCheck);
    // An unrelated player animation alone is never a hand-page signal.
    g_choiceInk.player[0]=0x3344;g_choiceInk.playerCount=1;
    gameUI(room)->send({},now);
    MaskList movie;movie.add(0x3344,45);
    SF_View mv=movie.view();ptr=&mv;first=0;
    assert(!sf_prepare_hand_mask(ptr,first,now,choiceHandled,choiceDetached,plan));
    // Opening toss: no pendingCard and no skill-owned coin phase, so the
    // native coin texture and surrounding native UI are untouched.
    auto box=coinBus(room);*box=CoinBus{};
    UiLayout neutral{};neutral.battle=true;
    gameUI(room)->send(neutral,now);
    MaskList opening;opening.add(coin,10);opening.add(0x3001,20);
    SF_View ov=opening.view();ptr=&ov;first=0;
    assert(!sf_prepare_hand_mask(ptr,first,now,choiceHandled,choiceDetached,plan));
    assert(ptr==(const void*)&ov && first==0);
    // Skill-owned first appearance: pendingCard is enough before the native
    // widget is scanned; the original coin disappears immediately.
    box->pendingCard=LONG(DWORD(now));
    ui={};ui.cardPage=true;ui.battle=true;ui.palmDuel=true;ui.statusButton=0x3001;
    gameUI(room)->send(ui,now);
    ptr=&ov;first=0;
    assert(sf_prepare_hand_mask(ptr,first,now,choiceHandled,choiceDetached,plan));
    assert(plan.stripCoin);
    n=retained((const SF_View*)ptr,first,layers);
    assert(n==1 && layers[0]==20);
    // Phase freshness holds the mask even if pendingCard has been cleared;
    // a short tail also covers the fade result. Opening toss stays clean once
    // that tail expires.
    box->widget=(ULONGLONG(1)<<62)|ULONGLONG(now);
    // Native coin and status can be emitted in separate Slate passes.
    // The latter must keep its strict isolated mode without the coin brush.
    MaskList spill;spill.add(0x3104,50);spill.add(0x3001,60);
    SF_View spillView=spill.view();ptr=&spillView;first=0;
    assert(sf_prepare_hand_mask(ptr,first,now,choiceHandled,choiceDetached,plan) && plan.stripCoin);
    box->pendingCard=0;
    MaskList result;result.add(coin,12);
    SF_View rv=result.view();ptr=&rv;first=0;
    assert(sf_prepare_hand_mask(ptr,first,now,choiceHandled,choiceDetached,plan));
    assert(plan.stripCoin && first<0);
    *box=CoinBus{};
    MaskList duringTail;duringTail.add(coin,12);
    SF_View tv=duringTail.view();ptr=&tv;first=0;
    assert(sf_prepare_hand_mask(ptr,first,now+100,choiceHandled,choiceDetached,plan));
    assert(first<0);
    MaskList afterTail;afterTail.add(coin,12);
    SF_View av=afterTail.view();ptr=&av;first=0;
    assert(!sf_prepare_hand_mask(ptr,first,now+1000,choiceHandled,choiceDetached,plan));
    assert(first==0);
    // Pause/other UI: with no hand or coin evidence no batch is touched even
    // when the retained mailbox has expired.
    MaskList pause;pause.add(0x3500,50);pause.add(0x3501,57,9);
    SF_View pv=pause.view();ptr=&pv;first=0;
    assert(!sf_prepare_hand_mask(ptr,first,now+2000,choiceHandled,choiceDetached,plan));
    assert(ptr==(const void*)&pv && first==0);
    puts("PASS first appearance, stale/no-match, tail release, discard and opening/skill coin transitions");
}

static int nativeCalls=0;
static const void* nativeView=nullptr;
static int nativeFirst=-1;
static void nativeCapture(void*,const void*,const void*,const void* batches,int first,TIntervalI32){
    ++nativeCalls;
    nativeView=batches;
    nativeFirst=first;
}

static void testDetourNativeScreen(){
    static alignas(16) BYTE roomMemory[8192]={};
    auto room=prepareRoom(roomMemory,sizeof(roomMemory));
    MaskFixture f;
    const uintptr_t backdrop=f.object(0,"T_MainGame_BeforeStart_V2_Obi");
    ChoiceInk ink={};ink.cards[ink.cardCount++]=0x4200;
    f.scan(ink);g_choiceInk=ink;
    g_stereoOn=1;g_hudDup=0;g_origSlatePass=nativeCapture;
    UiLayout ui{};ui.cardPage=ui.battle=true;ui.palmDuel=true;
    gameUI(room)->send(ui,GetTickCount64());
    MaskList l;l.add(0x4200,10);l.add(backdrop,20);l.add(0x9999,50);
    SF_View view=l.view();
    BYTE in[SPI_SIZE]={};*(void**)(in+SPI_ELEMENTS)=in;*(void**)(in+SPI_SCENE)=in;
    nativeCalls=0;
    detour_SlatePass(nullptr,nullptr,in,&view,0,{0,100});
    assert(nativeCalls==1);
    auto captured=(const SF_View*)nativeView;
    int layers[24];
    int n=retained(captured,nativeFirst,layers);
    assert(n==1 && layers[0]==50);
    // Gesture off: no mask at all. g_stereoOn=0 makes the existing native
    // pass explicit (the table switch is covered by the pure policy test).
    g_stereoOn=0;nativeCalls=0;
    detour_SlatePass(nullptr,nullptr,in,&view,0,{0,100});
    assert(nativeCalls==1 && nativeFirst==0);
    captured=(const SF_View*)nativeView;
    n=retained(captured,nativeFirst,layers);
    assert(n==3 && layers[0]==10 && layers[1]==20 && layers[2]==50);
    g_stereoOn=1;
    puts("PASS native single-screen detour filters before the original pass and stays inactive when stereo is off");
}


static void testSeparatedText(){
    ChoiceInk ink={};
    ink.item[ink.n++]=0x4411;ink.addInfo(0x4422);ink.addInfo(0x4423);
    ink.help=0x4433;ink.check=0x4444;
    slate_mask::Input x{};x.hand=x.gesture=x.discard=x.handCheck=true;
    auto plan=slate_mask::makePlan(x);
    SF_Clip top={},bottom={};
    top.scissor.set=bottom.scissor.set=1;
    top.scissor.value={{50,30},{800,30},{50,240},{800,240},1};
    bottom.scissor.value={{50,800},{1500,800},{50,960},{1500,960},1};
    // Same layers but a separate clipped subtitle must survive both the
    // fast detach path and the general brush/label mask.
    MaskList a;
    a.add(0x4400,1);a.add(0x4401,14);a.add(0x4411,25);a.add(0,26,9);a.add(0,27,9);
    a.batch[2].clip=a.batch[3].clip=&top;a.batch[4].clip=&bottom;
    SF_View v=a.view();const void* ptr=&v;int first=0;
    assert(sf_remove_choices(ptr,first,ink,false) && first==4);
    ptr=&v;first=0;
    sf_filter_masked_batches(ptr,first,ink,plan,true);
    int layers[24];
    int count=retained((const SF_View*)ptr,first,layers);
    assert(count==3 && layers[2]==27);
    MaskList b;
    b.add(0x4422,30);b.add(0,31,9);b.add(0x4433,32);
    b.add(0x4423,40);b.add(0,42,9);b.add(0,43,9);
    b.batch[3].clip=b.batch[4].clip=&top;b.batch[5].clip=&bottom;
    SF_View q=b.view();ptr=&q;first=0;
    sf_filter_masked_batches(ptr,first,ink,plan,true);
    count=retained((const SF_View*)ptr,first,layers);
    assert(count==4 && layers[3]==43);
    using L=SF_PalmLayers;
    L classified={};assert(classified.read(&q,0,ink,true));
    assert(classified.show(4,L::Info) && !classified.show(4,L::Hud));
    assert(!classified.show(5,L::Info) && classified.show(5,L::Hud));
    puts("PASS independent subtitles survive hand and discard masks, separate info runs stay in their assigned tile");
}
int wmain(){
    SetErrorMode(SEM_NOGPFAULTERRORBOX);
    testPurePolicy();
    testFilterAndGroups();
    testSeparatedText();
    testReadouts();
    testWallet();
    testChoiceHelperAndPalmLayers();
    testPrepareTransitions();
    testDetourNativeScreen();
    puts("PASS slate hand mask regression");
    return 0;
}
