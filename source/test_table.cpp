// Offline controller replay. No OpenXR session, renderer or game process.
#include <windows.h>
#include <cassert>
#include <cstdio>
#include "table_debug.h"
#include "desk_glass.h"

using namespace TablePlay;
static_assert(ConfirmMs==500,"The player has half a second to cancel an action");

struct Draw {
    struct Caption {RoomPoint centre;wchar_t text[28];int cost;bool hot;};
    Caption palm[2]={};
    int props[43]={}, labels[80]={}, beams=0;
    bool hotBeam=false,hotConfirm=false;
    float progressValue=-1,ripple=0;
    struct Sample {RoomPoint c,x,y,z;float fill;bool hot;};
    Sample sample[43]={},fan[12]={};
    RoomPoint checks[12]={};
    void prop(int kind, RoomPoint c, RoomPoint x, RoomPoint y, RoomPoint z, float fill, bool hot,float wave=0) {
        if(kind==1)ripple=fmaxf(ripple,wave);
        assert(kind>0 && (kind<=11 || kind==42) && fill>=0 && fill<=(kind==2?19:kind==11?2.4f:1));
        assert(close(x.cross(y),z*sqrtf(length2(x)),.0001f));
        sample[kind]={c,x,y,z,fill,hot};
        if(kind==2 && props[kind]<12)fan[props[kind]]=sample[kind];
        ++props[kind];
    }
    void label(RoomPoint p, int id, float width, bool hot, float) {
        if(id==64)hotConfirm=hot;
        assert(id>0 && id<80 && width>0);
        if(id==70 && labels[70]<12)checks[labels[70]]=p;
        ++labels[id];
    }
    void choice(RoomPoint c,int id,float width,bool hot,float angle,const wchar_t* caption,int cost){
        assert(id>=1 && id<=2 && caption && *caption && cost>=-1);
        auto& p=palm[id-1];
        p.centre=c;p.cost=cost;p.hot=hot;
        wcscpy_s(p.text,caption);
        label(c,id,width,hot,angle);
    }
    void revealProgress(RoomPoint c,float ratio){progressValue=ratio;label(c,43,.118f,true,0);}
    void progress(RoomPoint c,float ratio) {
        assert(ratio>=0 && ratio<=1);
        progressValue=ratio;
        label(c,19,.118f,true,0);
    }
    void beam(RoomPoint, RoomPoint, bool, bool hot) { ++beams; hotBeam=hot; }
};

struct Replay {
    alignas(8) BYTE mapping[4096]={};
    SpatialControl* room=spatialControl(mapping);
    TouchBus* bus=touchBus(room);
    GlassMailbox* glasses=glassMailbox(mapping);
    LiftRequest* lift=liftRequest(room);
    Play play;
    UiLayout ui={};
    Draw drawn;
    float q[4]={0,0,0,1};
    Input f={1000,room,true,true,false,RayOff,11,ui,
        {true,{0,0,0},{1,0,0},{0,1,0}},16.f/9,{},q,{}};
    unsigned skill=0;
    bool refresh=true,refreshCards=true;
    Replay() {
        for (int h:{0,1}) {
            f.hands[h].valid=true;
            f.hands[h].p={h?.26f:-.26f,-.22f,-.25f};
        }
    }
    Output step(unsigned ms=16) {
        f.now+=ms;
        drawn={};
        if(refreshCards)deckSkills(room)->publish(ui,f.now,[&](unsigned){return skill;});
        if (refresh && f.selecting) {
            glasses->tick=f.now;
            bus->rayTime=f.now;
        }
        return play.update(f,drawn);
    }
    // Set the actual virtual grasp point independently of controller rotation.
    void place(int h, RoomPoint p) {
        auto& a=f.hands[h];
        a.p=a.p+delta(p,a.grasp(h));
    }
    void aimMiddle(){
        // Point at the physical middle card. Native focus alone is insufficient.
        const auto& a=f.hands[1];
        place(0,a.tip()+RoomPoint{0,-.090f,-.0028f});
    }
    void handCards() {
        ui.handPage=4;
        ui.cardPage=true;
        // Engine enumeration order is deliberately different from visual order.
        for (int n:{2,0,1}) ui.addCard(.3f+n*.2f,.5f,.1f,.25f,0,f.aspect,101+n,false);
        ui.arrange();
    }
    void drawCard(unsigned number, bool triggerOnDraw=false) {
        handCards();
        skill=number;
        auto& a=f.hands[1];
        a.p={0,-.05f,-.38f};
        assert(!step().tap.id);
        a.grip=true;
        auto o=step();
        assert(o.focus.id==102 && !o.tap.id && o.capture && play.actor==1 && play.skill==number);
        a.p.z+=.09f;a.trigger=triggerOnDraw;
        o=step(80);
        assert(!o.tap.id && play.move.lifted && !play.move.activated && drawn.props[Motion::prop(number)]==1);
        a.trigger=false;
    }
    void pending(Output o) {
        assert(o.capture && o.focus.id==102 && !o.tap.id && play.actor==1 && play.move.activated);
        assert(drawn.labels[19] && drawn.labels[9]);
        assert(fabsf(drawn.progressValue-float(f.now-play.move.activated)/ConfirmMs)<.00001f);
    }
    // Exercise the last cancellable millisecond, without skipping a frame
    // long enough to trigger the tracking-gap guard.
    void beforeDeadline() {
        const auto end=play.move.activated+ConfirmMs-1;
        while(f.now<end)pending(step(end-f.now>100?100:unsigned(end-f.now)));
    }
    void cancelled(Output o) {
        assert(o.capture && o.cancelled && !o.focus.id && !o.tap.id && !play.busy() && drawn.labels[31]);
        for(int i=0;i<7;++i)assert(!step(100).tap.id && !play.busy());
    }
    void finish(Output o) {
        unsigned duration=Motion::duration(skill);
        f.hands[1].trigger=false;
        int kind=Motion::prop(skill);
        pending(o);
        auto first=drawn.sample[kind];
        assert(o.buzz[1] && first.hot && play.move.activated==f.now);
        if(skill==8)f.hands[1].p.x+=.15f;
        for(unsigned elapsed=40;elapsed<ConfirmMs;elapsed+=40){
            pending(step(40));
            auto now=drawn.sample[kind];
            assert(now.hot);
            if(skill==1)assert(duration==480);
            if(skill==2)assert(now.fill==3);
            if(skill==10 && elapsed==80)assert(now.y.z>first.y.z+.12f);
            if(skill==7){
                assert(first.fill==1 && now.fill<1);
                if(elapsed<duration*.8f)assert(now.fill>0);
                if(elapsed>=duration*.9f)assert(now.fill==0);
            }
            if(skill==8){
                assert(fabsf(now.c.x-first.c.x-.15f)<.0001f); // still on thumb
                assert(now.z.x<-.99f && !lift->id && !coinBus(room)->request);
            }
            if(skill==6)assert(close(now.c,first.c,.0001f) && now.x.y<-.75f);
            if(skill==3 && elapsed<duration)
                assert(now.c.y>first.c.y && fabsf(now.y.z)>.001f);
            if(skill==9)assert(now.c.z<first.c.z);
        }
        beforeDeadline();
        o=step(1);
        if(skill==8){
            assert(o.tap.id==102 && o.capture && o.buzz[1]>0 && play.coin.phase==CoinPlay::Card);
            for(int i=0;i<8;++i)assert(!step(100).tap.id && play.busy());
            f.hands[1].grip=false;
            assert(step().cancelled && play.coin.returning && !lift->id);
            for(int i=0;i<13;++i)assert(!step(100).tap.id);
            assert(!play.busy() && !lift->id && !coinBus(room)->pendingCard);
            return;
        }
        assert(o.tap.id==102 && o.capture && o.buzz[1]>0 && !play.busy() && drawn.labels[20]);
        for(int i=0;i<8;++i)assert(!step(100).tap.id && !play.busy());
        f.hands[1].grip=false;
        assert(!step().tap.id);
    }
    void select(int h, unsigned id, WorldRay kind=RayGlass) {
        room->enabled=room->supported=f.kind=kind;
        room->hovered=1;
        f.selecting=true;
        bus->rayHand=h+1; bus->raySince=f.now;
        glasses->send({},f.now);
        glasses->send({2,id,0,kind==RayPickup,false},f.now);
    }
    void lock(int h, unsigned id, WorldRay kind=RayGlass) {
        auto& a=f.hands[h];
        select(h,id,kind);
        NearTarget point={a.grasp(h),id};
        nearMailbox(room)->send(&point,1,kind,f.now);
        auto o=step();
        assert(o.hideRay && o.rayHand==h && drawn.beams==1 && drawn.hotBeam);
        a.grip=true;
        o=step();
        assert(o.capture && play.held[h].state==Hold::Seeking);
        o=step(48);
        assert(play.held[h].state==Hold::Locked && o.buzz[h]>0 && o.pose[h]==(kind==RayGlass?1:7));
    }
    void raised(int h, unsigned id, WorldRay kind=RayGlass) {
        lock(h,id,kind);
        auto serial=lift->seq;
        f.hands[h].p.y+=.035f;
        step();
        assert(lift->seq==serial && play.held[h].state==Hold::Locked);
        f.hands[h].p.y+=.04f;
        auto o=step();
        const auto start=f.now;
        const auto end=start+ConfirmMs-1;
        for(;;){
            assert(o.capture && !o.tap.id && play.held[h].state==Hold::Locked && lift->seq==serial);
            assert(drawn.labels[19] && drawn.labels[9]);
            assert(fabsf(drawn.progressValue-float(f.now-start)/ConfirmMs)<.00001f);
            if(f.now==end)break;
            o=step(end-f.now>100?100:unsigned(end-f.now));
        }
    }
    void send(int h, unsigned id, WorldRay kind=RayGlass) {
        raised(h,id,kind);
        auto serial=lift->seq;
        auto o=step(1);
        assert(!o.tap.id && play.held[h].state==Hold::Sent && lift->seq==serial+2);
        assert(lift->id==id && lift->hand==h+1 && lift->kind==kind);
        assert((cardPreview(room)->drinkSerial==lift->seq)==(kind==RayGlass));
        if(kind==RayGlass)assert(drawn.ripple>.33f && o.buzz[h]>0 && play.held[h].fill>0);
        assert(lift->stage==glasses->since && lift->ray==bus->raySince);
    }
    void carry(int h, unsigned id, WorldRay kind=RayGlass) {
        send(h,id,kind);
        auto serial=lift->seq;
        *liftAcknowledged(room)=serial-2;
        step();
        assert(lift->seq==serial && play.held[h].state==Hold::Sent);
        *liftAcknowledged(room)=serial;
        f.selecting=false;
        auto o=step();
        assert(o.buzz[h]>0 && play.held[h].state==Hold::Carried);
    }
};

static void deskGlasses(){
    alignas(8) BYTE mapping[4096]={};
    auto room=spatialControl(mapping);
    auto bus=deskGlassBus(room);
    assert((BYTE*)bus==mapping+800);
    assert(!bus->available(1000));
    bus->ready=1000;
    assert(bus->available(1119) && !bus->available(1120));
    bus->ready=LONG(0xfffffff0u);
    assert(bus->available(32) && !bus->available(104));
    bus->ready=1000;
    // Exercise the renderer directly without creating a held object or
    // a selection. Check every instance, including the hot middle glass.
    DeskGlassFrame f={};
    f.count=3;f.hot=27;f.scale=1.8f;
    f.right={1,0,0};f.up={0,.8f,.6f};
    for(unsigned i=0;i<3;i++){
        f.id[i]=26+i;
        f.point[i]={.26f*(int(i)-1),-.15f,-.55f};
    }
    struct Batch {
        const DeskGlassFrame& src;
        unsigned n;
        void prop(int kind,RoomPoint c,RoomPoint x,RoomPoint y,RoomPoint z,float fill,bool hot){
            assert(kind==1 && n<src.count && close(c,src.point[n],.0001f));
            assert(close(x,src.right*src.scale,.0001f) && close(y,src.up*src.scale,.0001f));
            assert(close(z,src.right.cross(src.up)*src.scale,.0001f));
            assert(fill>0 && fill<=1 && hot==(src.id[n]==src.hot));
            ++n;
        }
    } batch={f,0};
    assert(!drawDeskGlass(nullptr,batch,1000) && !drawDeskGlass(room,batch,1000));
    bus->send(f,1000);
    assert(drawDeskGlass(room,batch,1016)==3 && batch.n==3);
    batch.n=0;
    InterlockedIncrement(&bus->seq);
    assert(!drawDeskGlass(room,batch,1016));
    InterlockedIncrement(&bus->seq);
    assert(!drawDeskGlass(room,batch,1120) && !drawDeskGlass(room,batch,983));
    for(unsigned count:{0u,6u}){
        auto invalid=f;invalid.count=count;
        bus->send(invalid,1000);
        assert(!drawDeskGlass(room,batch,1016));
    }
    for(float scale:{0.f,4.f}){
        auto invalid=f;invalid.scale=scale;
        bus->send(invalid,1000);
        assert(!drawDeskGlass(room,batch,1016));
    }
    assert(!batch.n && !room->enabled && !touchBus(room)->tapSeq && !liftRequest(room)->id);
    f.count=1;f.hot=0;bus->send(f,1040);
    assert(drawDeskGlass(room,batch,1050)==1 && batch.n==1);
    bus->send({},1055);
    assert(!drawDeskGlass(room,batch,1056) && batch.n==1);
    puts("PASS tabletop glass lease, independent scaled draw, hot target, invalid/partial/stale frames and native fallback");
}

static void inputRecovery(){
    int wrongCup=0,wrongPalm=0,wrongDraw=0;
    for(int h:{0,1}){
        Replay r;
        r.select(h,81);r.step();
        r.room->hovered=0;
        auto& hand=r.f.hands[h];
        hand.grip=true;r.step();
        r.room->hovered=1;
        r.glasses->value.selected=82;
        for(int i=0;i<5;i++)r.step(40);
        wrongCup+=r.play.held[h].state!=0 || r.lift->seq;
        hand.grip=false;r.step();
        hand.grip=true;r.step();r.step(60);
        assert(r.play.held[h].state==Hold::Locked && r.play.held[h].id==82);
        Replay p;
        p.ui.add(.06f,.47f,.25f,.7f,10,0);
        p.ui.add(.75f,.47f,.94f,.7f,11,1);
        p.ui.setPalms({{27,-1},{L"更改",L"就是它了"}});
        p.step();
        auto& a=p.f.hands[h];auto& b=p.f.hands[1-h];
        a.trigger=b.trigger=a.triggerHeld=b.triggerHeld=true;
        assert(!p.step().tap.id);
        a.trigger=b.trigger=false;p.step();p.step();
        a.triggerHeld=false;p.step();
        a.triggerHeld=a.trigger=true;
        wrongPalm+=p.step().tap.id!=0;
        a.trigger=b.triggerHeld=a.triggerHeld=false;
        for(int i=0;i<16;i++)p.step(100);
        a.trigger=a.triggerHeld=true;
        assert(p.step().tap.id==10+h);
        Replay d;
        d.handCards();d.ui.battle=d.ui.palmDuel=true;d.ui.raised=102;
        d.aimMiddle();d.step();auto& hand2=d.f.hands[1];
        hand2.grip=true;d.step();auto save=hand2.p;
        if(h)hand2.p.x+=.25f;else hand2.p.x+=.038f;
        d.step(25);d.skill=7;hand2.p=save;d.step(25);
        wrongDraw+=d.play.actor>=0;
    }
    fprintf(stderr,"%s held input: empty grip lock %d, palm re-press %d, stale card resume %d\n",
        wrongCup||wrongPalm||wrongDraw?"FAIL":"PASS",wrongCup,wrongPalm,wrongDraw);
    assert(!wrongCup && !wrongPalm && !wrongDraw);
}
static void palms() {
    for (int h:{0,1}) {
        Replay r;
        r.ui.add(.06f,.47f,.25f,.7f,10,0);
        r.ui.add(.75f,.47f,.94f,.7f,11,1);
        r.ui.setPalms({{0,-1},{L"更改",L"就是它了"}});
        assert(!r.ui.hit(.17f,.6f) && !r.ui.hit(.80f,.6f));
        auto& a=r.f.hands[h];
        r.step();
        auto prompt=r.drawn.palm[h];
        assert(prompt.hot && r.drawn.palm[1-h].text[0]);
        assert(!wcscmp(prompt.text,h?L"就是它了":L"更改") && prompt.cost==(h?-1:0));
        r.ui.setPalms({{27,-1},{L"更改",L"就是它了"}});
        a.p.y+=.06f;a.grip=true;a.x={0,0,h?1.f:-1.f};
        assert(!r.step().tap.id && r.drawn.palm[h].cost==(h?-1:27));
        assert(fabsf(r.drawn.palm[h].centre.y-prompt.centre.y-.06f)<.0001f);
        a.grip=false;a.trigger=true;
        auto o=r.step();
        assert(o.capture && o.tap.id==10+h && o.focusHand==h);
        for(int i=0;i<8;++i) assert(!r.step(100).tap.id);
        a.trigger=false;r.step();
        a.trigger=r.f.hands[1-h].trigger=true;
        assert(!r.step().tap.id);
    }
    Replay duel;
    duel.handCards();duel.skill=1;duel.ui.battle=duel.ui.palmDuel=true;
    duel.ui.duel=75;duel.ui.add(.778f,.755f,1,.87f,75);
    assert(!duel.ui.hit(.88f,.81f));
    assert(!duel.step().tap.id && duel.drawn.labels[3]==1 && duel.drawn.props[2]==3);
    assert(!duel.play.busy());
    duel.f.hands[1].trigger=true;
    assert(duel.step().tap.id==75);
    for(unsigned n=1;n<=10;n++){
        Replay r;
        r.handCards();r.ui.battle=r.ui.palmDuel=true;r.ui.raised=102;r.skill=n;
        r.ui.duel=75;r.ui.add(.778f,.755f,1,.87f,75);
        auto& a=r.f.hands[1];r.aimMiddle();r.step();
        a.grip=true;
        if(n==2){
            assert(r.step().tap.id==102 && r.play.two.phase==TwoGlass::Opening);
            assert(!r.step().tap.id && !r.drawn.labels[3]);continue;
        }
        assert(!r.step().tap.id && r.play.actor==1 && r.play.card==102);
        assert(r.play.move.lifted && r.drawn.props[Motion::prop(n)]);
        a.trigger=true;
        assert(!r.step().tap.id && !r.play.move.activated && !r.drawn.labels[3]);
        a.trigger=false;
        for(int i=0;i<4;++i)assert(!r.step(100).tap.id);
        a.grip=false;
        assert(r.step(100).cancelled && !r.play.busy());
        assert(!r.step().tap.id && r.drawn.props[2]==3);
    }
}

static void fanAndCancel() {
    for (int fan:{0,1}) {
        Replay r;
        r.handCards();
        int h=1-fan;
        auto& a=r.f.hands[h];
        r.step();
        r.f.hands[fan].grip=true;
        auto o=r.step();
        assert(o.capture && r.play.fan==fan && r.drawn.props[2]==3);
        RoomPoint top=r.f.hands[fan].grasp(fan)+RoomPoint{0,.090f,.0028f};
        a.p=top+a.z*.097f;
        o=r.step();
        assert(o.focus.id==102 && o.focusHand==h && !o.tap.id && o.buzz[h]>0);
        a.grip=true;
        o=r.step();
        assert(r.play.actor==h && r.play.card==102 && r.drawn.props[2]==3);
        a.p.y+=.10f;
        assert(!r.step(85).tap.id);
        a.grip=false;
        o=r.step();
        r.cancelled(o);
    }
    Replay cancel;
    cancel.drawCard(0);
    cancel.f.hands[1].p.z-=.08f;
    cancel.step();
    cancel.f.hands[1].grip=false;
    assert(!cancel.step().tap.id && !cancel.play.busy());
    Replay changed;
    changed.drawCard(3);
    ++changed.f.geometry;
    assert(!changed.step().tap.id && !changed.play.busy());
    Replay replaced;
    replaced.drawCard(1);
    replaced.skill=5;
    assert(!replaced.step().tap.id && !replaced.play.busy());
}

static Output gesture(Replay& r, unsigned id) {
    r.drawCard(id);
    auto& a=r.f.hands[1];
    assert(!r.step(75).tap.id && !r.play.move.activated);
    switch (id) {
    case 0: a.p.x+=.13f; break;
    case 1:
        assert(!r.drawn.sample[5].hot && r.drawn.labels[21]);
        a.y={0,.6f,.8f}; a.z={0,-.8f,.6f}; break;
    case 2:
        assert(r.drawn.labels[18]);
        r.f.hands[0].grip=true;
        assert(!r.step().tap.id && r.drawn.props[2]==1 && r.drawn.labels[22]);
        a.p.x+=.05f;
        assert(!r.step(90).tap.id && !r.play.move.activated);
        a.p.x+=.10f;
        break;
    case 3: case 6: a.p.y-=.13f; break;
    case 4:
        r.place(0,a.grasp(1)+RoomPoint{-.06f,0,0});
        assert(!r.step().tap.id && !r.step(125).tap.id);
        assert(r.drawn.props[42]==1);
        break;
    case 5:
        a.p.x+=.075f;
        assert(r.step(75).buzz[1] && r.drawn.sample[4].hot && r.play.busy());
        a.p.x-=.15f;
        break;
    case 7:
        assert(r.drawn.labels[27]);
        a.p.y-=.13f;
        break;
    case 10:
        assert(r.drawn.props[10] && r.drawn.labels[30] && !r.step(105).tap.id);
        a.p.y+=.13f;
        break;
    case 8: a.p.y+=.12f; break;
    case 9: r.place(1,{0,-.075f,-.11f}); break;
    }
    auto o=r.step(125);
    r.pending(o);
    return o;
}

static void motions() {
    for(unsigned id=0;id<=10;++id){
        Replay r;
        r.finish(gesture(r,id));

        Replay cancel;
        gesture(cancel,id);
        cancel.beforeDeadline();
        cancel.f.hands[1].grip=false;
        cancel.cancelled(cancel.step(1));

        Replay interrupted;
        gesture(interrupted,id);
        interrupted.beforeDeadline();
        interrupted.f.hands[1].valid=false;
        auto o=interrupted.step(1);
        assert(o.capture && !o.tap.id && !interrupted.play.busy());
        interrupted.f.hands[1].valid=true;
        for(int i=0;i<6;++i)assert(!interrupted.step(100).tap.id && !interrupted.play.busy());
    }
    Replay face;
    face.handCards();face.skill=9;
    auto& faceHand=face.f.hands[1];
    faceHand.p={0,-.05f,-.201f};
    face.step();faceHand.grip=true;face.step();
    faceHand.p.z+=.09f;face.step(85);
    assert(face.play.move.lifted && !face.step(100).tap.id);
    for(unsigned id=0;id<=10;id++){
        Replay alt;
        alt.drawCard(id,true);
        for(int i=0;i<6;++i)assert(!alt.step(100).tap.id && !alt.play.move.activated);
        alt.f.hands[0].valid=false;
        alt.f.hands[1].trigger=true;
        alt.finish(alt.step());
        Replay drop;
        drop.drawCard(id);
        drop.f.hands[1].grip=false;
        drop.cancelled(drop.step(90));
    }
    Replay delayed;
    delayed.drawCard(3);
    for(int n=0;n<10;++n) assert(!delayed.step(110).tap.id);
    delayed.f.hands[1].p.y-=.13f;
    delayed.finish(delayed.step(80));
}

static void turnAndInterrupt() {
    for(bool fan:{false,true}){
        Replay r;
        r.handCards();r.skill=1;
        auto& a=r.f.hands[1];
        if(!fan)a.p={0,-.05f,-.38f};
        r.step();a.grip=true;r.step();
        assert(r.drawn.sample[2].z.z>.99f);
        a.x={0,1,0};a.y={-1,0,0};
        assert(!r.step(110).tap.id && r.drawn.sample[2].z.z<-.99f && !r.play.move.lifted);
        if(fan){
            auto top=a.grasp(1)+RoomPoint{0,.09f,-.0028f};
            auto& b=r.f.hands[0];b.p=top+b.z*.097f;
            assert(r.step().focus.id==102 && !r.drawn.labels[11]);
        }
        a.grip=false;
        assert(!r.step().tap.id && !r.play.busy());
    }
    for(int reason=0;reason<12;reason++){
        Replay r;
        r.drawCard(1);
        auto& a=r.f.hands[1];
        a.trigger=true;
        assert(r.step().capture && r.drawn.sample[5].hot);
        a.trigger=false;
        r.beforeDeadline();
        if(reason==0)a.valid=false;
        if(reason==1)a.grip=false;
        if(reason==2)r.ui.cardPage=false;
        if(reason==3)++r.f.geometry;
        if(reason==4)++r.ui.handPage;
        if(reason==5)r.skill=7;
        if(reason==7)r.skill=0;
        if(reason==8)r.f.enabled=false;
        if(reason==9)r.f.canTouch=false;
        if(reason==10)a.p=r.play.grabStart+RoomPoint{.02f,0,0};
        if(reason==11)r.f.back=true;
        auto o=r.step(reason==6?190:1);
        assert(o.capture && !o.tap.id && !r.play.busy());
        r.f.back=false;
        for(int i=0;i<6;++i)assert(!r.step(100).tap.id);
    }
    for(unsigned id:{0u,3u}){
        Replay stale;
        gesture(stale,id);
        stale.refreshCards=false;
        for(int i=0;i<7;++i)assert(!stale.step(100).tap.id);
        assert(!stale.play.busy());
    }
    for(unsigned id:{2u,4u}){
        Replay pair;
        gesture(pair,id);
        pair.beforeDeadline();
        if(id==2)pair.f.hands[0].grip=false;
        else pair.place(0,pair.f.hands[1].grasp(1)+RoomPoint{-.20f,0,0});
        auto o=pair.step(1);
        assert(!o.tap.id && o.capture && !pair.play.busy());
        for(int i=0;i<7;++i)assert(!pair.step(100).tap.id);
    }
    Replay lost;
    lost.drawCard(2);
    lost.f.hands[0].grip=true;lost.step();
    lost.f.hands[0].p.x-=.16f;
    assert(!lost.step(80).tap.id && lost.play.move.paired);
    lost.f.hands[0].valid=false;
    assert(!lost.step(85).tap.id && !lost.play.busy());
}

static void objects() {
    Replay r;
    r.carry(1,51);
    r.carry(0,52);
    assert(r.drawn.props[1]==2);
    r.place(0,{-.025f,-.1f,-.32f});
    r.place(1,{.025f,-.1f,-.32f});
    auto o=r.step();
    assert(o.buzz[0]>0 && o.buzz[1]>0 && r.play.clink);
    assert(r.drawn.labels[8]==1 && !r.drawn.labels[7] && !r.drawn.labels[49]);
    assert(r.step().buzz[0]==0);
    r.place(1,{0,-.10f,-.14f});
    for(int n=0;n<4;++n) r.step(50);
    assert(r.play.held[1].fill==1);
    auto& a=r.f.hands[1];
    a.y={0,.6f,.8f}; a.z={0,-.8f,.6f};
    r.place(1,{0,-.10f,-.14f});
    for(int n=0;n<4;++n) r.step(50);
    assert(r.play.held[1].fill>0 && r.play.held[1].fill<1 && r.play.held[0].fill==1);
    for(int n=0;n<12;++n) r.step(50);
    assert(r.play.held[1].fill==0 && r.drawn.props[1]==2);
    a.grip=false;
    r.step();
    assert(!r.play.held[1].state && r.drawn.props[1]==1);
    r.f.hands[0].valid=false;
    r.step();
    assert(!r.play.busy());
    Replay key;
    key.carry(0,85,RayPickup);
    assert(key.drawn.props[7]==1);
    for(int n=0;n<8;++n) key.step(110);
    assert(!key.play.busy());
}

static void invalidation() {
    for(auto kind:{RayGlass,RayPickup}){
        for(int reason=0;reason<6;++reason){
            Replay r;
            r.raised(1,61,kind);
            auto& hand=r.f.hands[1];
            if(reason==0)hand.grip=false;
            if(reason==1)hand.p.y-=.055f; // Return to 2 cm above the start.
            if(reason==2)hand.valid=false;
            if(reason==3)r.glasses->value.selected=62;
            if(reason==4)r.select(1,61,kind);
            if(reason==5)r.f.back=true;
            auto o=r.step(1);
            assert(o.capture && !o.tap.id && !r.lift->seq && !r.play.busy());
            r.f.back=false;hand.valid=true;
            hand.p.y+=.08f;
            for(int i=0;i<7;++i)assert(!r.step(100).tap.id && !r.lift->seq);
        }
    }
    Replay stale;
    stale.select(0,55);
    stale.step();
    stale.refresh=false;
    stale.f.hands[0].grip=true;
    stale.step(140);
    stale.f.hands[0].p.y+=.09f;
    for (int n=0;n<5;++n) stale.step(100);
    assert(!stale.play.busy() && !stale.lift->id);
    Replay mismatch;
    mismatch.lock(1,66);
    mismatch.glasses->value.selected=67;
    mismatch.f.hands[1].p.y+=.09f;
    mismatch.step();
    assert(!mismatch.play.busy() && !mismatch.lift->id);
    Replay stage;
    stage.lock(0,14);
    stage.select(0,14);
    stage.step();
    assert(!stage.play.busy() && !stage.lift->id);
    Replay lost;
    lost.lock(0,71);
    lost.room->hovered=0;
    lost.step();
    lost.step(150);
    assert(!lost.play.busy() && !lost.lift->id);
    for (int reason=0;reason<7;++reason) {
        Replay r;
        r.send(1,32);
        if(reason==0) r.room->status=1;
        if(reason==1) ++r.room->center;
        if(reason==2) r.f.hands[1].valid=false;
        if(reason==3) r.f.hands[1].grip=false;
        if(reason==4) for(int n=0;n<4;++n) r.step(110);
        if(reason==5) r.handCards();
        if(reason==6) r.step(200);
        r.step();
        assert(!r.play.busy() && !r.lift->id);
    }
}

static void printedCards(){
    for(unsigned n=1;n<=18;n++){
        Replay r;
        r.handCards();r.ui.battle=r.ui.palmDuel=true;r.ui.raised=102;r.skill=n;
        auto& h=r.f.hands[1];
        r.step();
        assert(r.drawn.props[2]==3 && r.drawn.labels[71] && !r.drawn.labels[46] && r.drawn.sample[2].fill==1+n);
        r.f.hands[0].x={0,1,0};r.f.hands[0].y={-1,0,0};
        r.aimMiddle();r.step();assert(r.drawn.sample[2].z.z>.99f);
        h.grip=true;
        if(n==2){
            assert(r.step().tap.id==102 && r.play.actor<0 && !r.drawn.props[2]);continue;
        }
        r.step();
        assert(r.play.actor==1 && r.play.card==102 && r.drawn.props[Motion::prop(n)]);
        auto preview=cardPreview(r.room);
        assert(preview->id==(Motion::prop(n)==2?102:0));
        if(preview->id)assert(preview->center.y>h.grasp(1).y+.13f);
        ++r.f.geometry;
        h.x={0,1,0};h.y={-1,0,0};
        assert(!r.step().tap.id && r.play.actor==1);
        if(Motion::prop(n)==2)assert(r.drawn.sample[2].z.z>.99f && r.drawn.sample[2].fill==n+1);
        h.grip=false;assert(r.step().cancelled && !preview->id);
    }
    puts("PASS held flat cards keep their tooltip above the action hint, props and released cards clear it");
    Replay sync;
    sync.handCards();sync.ui.battle=sync.ui.palmDuel=true;sync.ui.raised=102;
    sync.aimMiddle();sync.step();sync.f.hands[1].grip=true;
    assert(!sync.step().tap.id && sync.play.actor<0 && sync.drawn.labels[48]);
    sync.skill=7;
    assert(!sync.step(65).tap.id && sync.play.actor==1 && sync.drawn.props[6]);
    sync.skill=1;
    assert(sync.step().cancelled && !sync.play.busy());
    Replay discard;
    discard.handCards();discard.ui.battle=discard.ui.palmDuel=true;discard.ui.raised=102;discard.skill=32|7;
    HandInfo info={};info.discard=1;info.required=2;discard.ui.setHand(info);
    auto& right=discard.f.hands[1];
    right.p=discard.f.hands[0].grasp(0)+RoomPoint{0,.09f,.0998f};
    discard.step();assert(!discard.drawn.labels[50] && discard.drawn.labels[52] && !discard.drawn.labels[64] && discard.drawn.labels[65]);
    right.grip=true;assert(discard.step().tap.id==102);
    assert(discard.play.actor<0 && !discard.drawn.props[6] && !discard.step(175).tap.id && !discard.step(175).tap.id);
    // Still holding the grip that marked the final required card.
    info.marked=2;info.selected=1;info.required=1;discard.ui.setHand(info);
    discard.ui.duel=75;discard.ui.add(.778f,.755f,1,.87f,75);
    right.trigger=true;
    assert(!discard.step().tap.id && discard.drawn.labels[64] && !discard.drawn.hotConfirm);
    right.grip=false;right.trigger=false;
    assert(!discard.step().tap.id && discard.drawn.hotConfirm);
    info.required=2;discard.ui.setHand(info);
    right.grip=false;right.trigger=true;
    assert(!discard.step().tap.id && discard.drawn.labels[51] && discard.drawn.labels[70]);
    info.marked=3;info.selected=2;discard.ui.setHand(info);
    assert(!discard.step(120).tap.id && discard.drawn.labels[63] && discard.drawn.labels[70]==2 && discard.drawn.labels[64] && !discard.drawn.labels[65]);
    right.trigger=false;discard.f.hands[0].trigger=true;
    assert(!discard.step().tap.id);
    right.trigger=true;
    assert(discard.step().tap.id==75 && !discard.step(150).tap.id);
    Replay remote;
    remote.handCards();remote.ui.battle=remote.ui.palmDuel=true;remote.skill=32|7;
    auto& pointing=remote.f.hands[1];
    pointing.p=remote.f.hands[0].grasp(0)+RoomPoint{0,.09f,.0998f};
    assert(!remote.f.simpleDiscard());
    info={};info.discard=1;info.required=1;remote.ui.setHand(info);
    auto pressSimple=[&](bool left,bool right,unsigned ms=16){
        remote.f.hands[0].trigger=left;pointing.trigger=right;
        assert(remote.f.simpleDiscard());
        return remote.step(ms).tap.id;
    };
    assert(!pressSimple(false,false) && remote.drawn.labels[65]);
    assert(!pressSimple(false,true));
    assert(pressSimple(true,false)==102);
    remote.ui.duel=75;remote.ui.add(.778f,.755f,1,.87f,75);
    info.selected=1;info.marked=2;remote.ui.setHand(info);
    assert(!pressSimple(false,false,170) && !pressSimple(false,false,170));
    assert(remote.drawn.hotConfirm);
    assert(pressSimple(false,true)==75 && !pressSimple(false,true));
    puts("PASS Simple left Select toggles, right Select confirms only once when ready");
    puts("PASS 18 printed faces, grip hint, numbered deals, turn, layout change, late identity, replacement and discard");
}
static void liveDrawTarget(){
    for(int path=0;path<4;path++){
        Replay r;r.ui.battle=r.ui.palmDuel=true;r.skill=2;
        const bool sole=path==1 || path==2;
        if(sole){
            r.ui.cardPage=true;
            r.ui.addCard(.50f,.50f,.115f,.21f,0,r.f.aspect,102,true);
        }else r.handCards();
        auto& hand=r.f.hands[1];
        auto pos=r.f.hands[0].grasp(0)+RoomPoint{0,.09f,.097f};
        hand.p=pos;r.step();assert(r.play.preview==102);
        r.ui.raised=102;
        if(path==2)r.f.hands[0].valid=false;
        else hand.p.x+=.30f;
        if(path==3)r.refreshCards=false;
        r.step(65);assert(!r.play.preview);
        hand.grip=true;
        auto o=r.step();
        if(o.tap.id || r.play.actor>=0 || r.play.two.phase)fprintf(stderr,"unintended draw path %d id %u\n",path,unsigned(o.tap.id));
        assert(!o.tap.id && r.play.actor<0 && !r.play.two.phase);
        hand.p=pos;r.refreshCards=true;r.f.hands[0].valid=true;
        assert(!r.step().tap.id && !r.play.two.phase);
        hand.grip=false;r.step();hand.grip=true;
        assert(r.step().tap.id==102 && r.play.two.phase==TwoGlass::Opening);
    }
    puts("PASS no stale native focus, empty grab, tracking loss or late hover can play Double Drink");
}
static void cardHover(){
    Replay r;
    r.handCards();r.ui.battle=r.ui.palmDuel=true;r.ui.raised=101;r.skill=1;
    r.ui.duel=75;r.ui.add(.778f,.755f,1,.87f,75);
    auto& a=r.f.hands[1];
    auto packet=cardPreview(r.room);
    assert(!r.step().focus.id && !packet->id && !r.play.rise[0]);
    auto tip=r.f.hands[0].grasp(0)+RoomPoint{0,.090f,.0028f};
    a.p=tip+a.z*.097f;
    assert(r.step().focus.id==102 && packet->id==102 && r.play.rise[1]>0);
    assert(!r.drawn.labels[3] && r.drawn.labels[46]);
    a.trigger=true;assert(!r.step().tap.id);a.trigger=false;
    r.step(60);
    assert(r.play.rise[1]==1 && !r.play.rise[0] && !r.play.rise[2]);
    a.p.x+=.038f;
    assert(r.step().focus.id==103 && packet->id==103);
    r.step(60);assert(!r.play.rise[1] && r.play.rise[2]==1);
    a.p.x+=.25f;
    assert(!r.step(50).focus.id && !packet->id && !r.play.rise[2]);
    assert(r.drawn.labels[3]);
    a.p=tip+a.z*.097f;
    r.step();a.grip=true;r.step();
    assert(!packet->id && r.play.card==102);
    puts("PASS card hover: no passive focus, physical touch, switch, release, grip hides original tooltip");
}
static void toolAxes(){
    for(unsigned n=1;n<=10;n++){
        Replay r;r.handCards();r.ui.battle=r.ui.palmDuel=true;r.ui.raised=102;r.skill=n;
        auto& hand=r.f.hands[1];
        hand.x={0,-1,0};hand.y={1,0,0};hand.z=hand.x.cross(hand.y);
        auto left=r.f.hands[0].p;
        r.aimMiddle();r.step();hand.grip=true;
        if(n==2){assert(r.step().tap.id==102 && !r.drawn.props[2]);continue;}
        r.step();
        r.f.hands[0].p=left;r.step();
        unsigned k=Motion::prop(n);
        assert(r.drawn.props[k]);
        auto s=r.drawn.sample[k];
        if(n==3 || n==7){
            assert(unitRoom(s.y).y<-.80f && unitRoom(s.y).x<-.40f);
            assert(close(s.c+s.y*(n==3?.082f:.035f),Motion::shaftTip(hand,r.f.hands[0],1,n),.0001f));
        }else if(n==8){
            assert(close(s.z,CoinPlay::palmNormal(hand,1),.0001f));
        }else{
            if(n!=6)assert(unitRoom(s.y).y>.99f);
            if(n==10)assert(close(s.y.cross(s.z),hand.z,.0001f));
            if(n==6){
                auto p=AimedTool::pose(r.f,1,n);
                assert(close(p.tip,s.c+s.y*.065f+s.x*.052f,.0001f) && s.x.y<-.75f);
                assert(close(s.c+s.y*(-.044f),hand.grasp(1),.0001f));
                assert(s.y.z<-.70f && s.y.y>.18f && fabsf(dotRoom(s.y,s.x))<.0001f);
            }
            if(n==5)assert(AimedTool::pose(r.f,1,n).tip.y<hand.grasp(1).y-.07f);
        }
    }
    Replay key;
    auto& hand=key.f.hands[1];
    hand.x={0,-1,0};hand.y={1,0,0};hand.z=hand.x.cross(hand.y);
    key.lock(1,37,RayPickup);
    assert(unitRoom(key.drawn.sample[7].y).y>.99f);
    puts("PASS ten rolled grip poses, actual shaft endpoints, bell skirt, downward mallet face, muzzle and coin normal");
}
static void toolDelivery(){
    for(int missed=0;missed<6;missed++){
        Replay r;
        r.ui.add(.78f,.75f,.91f,.87f,41);r.ui.standaloneBack=1;
        r.select(1,28);
        auto& t=r.play.tool;t.phase=AimedTool::Aiming;t.hand=1;t.skill=1;
        t.target=28;t.started=t.stage=r.glasses->since;r.play.last=r.f.now;
        NearTarget point={{0,0,-.57f},28};
        auto step=[&](){
            nearMailbox(r.room)->send(&point,1,RayGlass,r.f.now);
            auto out=r.step(80);
            assert(!out.tap.id);
        };
        for(int i=0;i<12;i++)step();
        assert(t.phase==AimedTool::Sent && r.lift->id==28);
        auto sent=t.serial;*liftAcknowledged(r.room)=sent;
        step();
        if(missed==1)r.ui.standaloneBack=0;
        if(missed==2)r.ui.buttons[0].id=72;
        if(missed==3)r.select(1,28);
        if(missed==4)r.glasses->value.selected=29;
        if(missed==5)r.f.back=true;
        for(int i=0;i<38;i++){
            step();
            if(t.phase==AimedTool::Sent)*liftAcknowledged(r.room)=t.serial;
        }
        assert(r.lift->seq==sent+(missed?0:2) && r.lift->id==28 && !t.phase);
        assert(cardPreview(r.room)->drinkSerial!=r.lift->seq);
    }
    puts("PASS one retry on a stuck single-target chooser, none after page, stage, target, or cancel");
}
static void handActions(){
    Replay deal;deal.f.canTouch=false;
    HandInfo cards={};cards.count=3;cards.faces[0]=2;cards.faces[1]=4;cards.faces[2]=18;
    deal.ui.setHand(cards);
    assert(!deal.step().tap.id && deal.drawn.props[2]==3 && deal.drawn.sample[2].fill==19);
    deal.f.canTouch=true;deal.ui.battle=true;deal.ui.add(.1f,.4f,.3f,.8f,51,0);deal.ui.add(.7f,.4f,.9f,.8f,52,1);
    deal.ui.setPalms({{5,-1},{L"更改",L"就是它了"}});
    deal.f.kind=RayInspect;deal.f.selecting=true;
    assert(deal.ui.rerollPage() && !deal.step().tap.id && deal.drawn.props[2]==3 && deal.drawn.labels[1] && deal.drawn.labels[2]);
    deal.ui.coveredChoice=true;assert(!deal.step().tap.id && !deal.drawn.props[2]);
    for(int path=0;path<3;path++){
        Replay r;r.handCards();r.ui.battle=r.ui.palmDuel=true;r.ui.raised=102;r.skill=5;
        auto& h=r.f.hands[1];r.aimMiddle();r.step();h.grip=true;
        assert(!r.step().tap.id && r.drawn.props[4] && r.drawn.labels[25]);
        h.p.x+=.061f;assert(!r.step(65).tap.id);
        if(path==1){h.valid=false;assert(!r.step().tap.id && !r.play.busy());continue;}
        if(path==2){for(int j=0;j<7;j++)assert(!r.step(135).tap.id);continue;}
        h.p.x-=.078f;assert(r.step(65).tap.id==102 && !r.play.busy() && !r.lift->id);
        assert(!r.step().tap.id);
    }
    puts("PASS passive deal, reroll and bell reversal without a glass");
}


static void ambiguousHands(){
    for(int path=0;path<6;path++){
        Replay r;
        NearTarget p[]={{{-.18f,-.20f,-.44f},51},{{.18f,-.20f,-.44f},52}};
        for(int i=0;i<2;i++)r.place(i,p[i].point);
        int h=path%2;
        r.select(h,p[h].id);
        auto step=[&](){
            nearMailbox(r.room)->send(p,2,RayGlass,r.f.now);
            auto o=r.step();
            assert(!r.lift->seq && !o.tap.id);
            return o;
        };
        step();
        r.f.hands[0].grip=r.f.hands[1].grip=true;
        for(int j=0;j<4;j++)assert(step().capture && r.drawn.labels[69] && r.play.singleStage);
        if(path==2)r.select(h,p[h].id);
        if(path==3)r.f.hands[1-h].valid=false;
        if(path==4)r.place(h,{0,.3f,-.38f});
        if(path==5)r.f.hands[h].grip=false;
        r.f.hands[1-h].grip=false;
        step();
        assert(!r.play.singleStage && !r.drawn.labels[69] && !r.play.held[1-h].state);
        if(path<2)assert(r.play.held[h].state==Hold::Seeking && r.play.held[h].id==p[h].id);
        else assert(!r.play.held[h].state);
    }
    // The doll cannot be confirmed by a pose already held before placement.
    Replay r;
    r.handCards();r.ui.battle=r.ui.palmDuel=true;r.ui.raised=102;r.skill=4;
    auto& a=r.f.hands[1];
    r.aimMiddle();r.step();a.grip=true;r.step();
    DeskGlassFrame desk={};desk.count=1;desk.id[0]=45;desk.scale=1.85f;desk.up={0,1,0};
    desk.point[0]=AimedTool::pose(r.f,1,4).tip;
    r.place(0,a.grasp(1)+RoomPoint{-.10f,0,0});
    auto step=[&](){deskGlassBus(r.room)->send(desk,r.f.now);return r.step(75);};
    for(int i=0;i<6;i++)assert(!step().tap.id && r.drawn.labels[68] && !r.drawn.labels[24]);
    a.grip=false;r.place(0,a.grasp(1)+RoomPoint{-.22f,0,0});
    assert(!step().tap.id && r.drawn.labels[24] && !r.drawn.labels[68]);
    r.place(0,a.grasp(1)+RoomPoint{-.11f,0,0});
    for(int i=0;i<4;i++)assert(!step().tap.id);
    assert(step().tap.id==102);
    puts("PASS one-cup dual grip release, both hands, stale stage, tracking, empty reach, doll pre-joined guard and prompt");
}
#include "test_two_glass.h"
#include "test_hand_reach.h"
static void aimedTools(){
    toolAxes();toolDelivery();
    for(unsigned n:{1,4,6}){
        Replay r;r.handCards();r.ui.battle=r.ui.palmDuel=true;
        r.ui.raised=102;r.skill=n;
        auto& h=r.f.hands[1];
        DeskGlassFrame desk={};
        desk.count=2;desk.scale=1.8f;desk.up={0,1,0};desk.id[0]=81;desk.id[1]=80;
        auto step=[&](unsigned ms=16){
            deskGlassBus(r.room)->send(desk,r.f.now);
            return r.step(ms);
        };
        h.p={.22f,-.2f,-.5f};
        desk.point[0]=AimedTool::pose(r.f,1,n).tip;
        desk.point[1]=desk.point[0]+RoomPoint{-.44f,0,0};
        h.p.x=0;
        r.aimMiddle();step();h.grip=true;step();h.trigger=true;
        auto o=step();assert(!o.highlight && !o.tap.id && r.drawn.labels[n==4?66:45]);
        {
            h.p={.22f,-.2f,-.5f};
            DWORD id=81;
            o=step();assert(o.highlight==id && !o.tap.id);
            h.trigger=false;r.f.hands[0].trigger=true;
            o=step();assert(!o.tap.id && r.drawn.labels[n+20]);
            r.f.hands[0].trigger=false;h.trigger=true;
            if(n!=1 && n!=2)assert(!step().tap.id);
            if(n==4){
                assert(r.play.tool.placed && r.drawn.props[42] && r.drawn.sample[42].c.y>desk.point[0].y+.12f);
                h.grip=h.trigger=false;h.p.x+=.21f;
                assert(!step(80).tap.id && r.drawn.props[42] && r.drawn.sample[42].c.x==desk.point[0].x && !r.drawn.props[1]);
                r.place(0,h.grasp(1)+RoomPoint{-.12f,0,0});
                for(int k=0;k<3;k++)assert(!step(80).tap.id);
            }
            
            if(n==6)h.p.y-=.08f;
            o=step(80);
        }
        assert(o.tap.id==102 && r.play.tool.phase==AimedTool::Card && r.play.tool.target==81);
        if(n==6){
            assert(o.broken==81 && !o.highlight && r.drawn.props[11] && !r.drawn.sample[11].fill);
            auto packet=cardPreview(r.room);
            assert(packet->fractured(r.f.now,r.room->center)==81);
            assert(!packet->fractured(r.f.now+130,r.room->center) && !packet->fractured(r.f.now,19));
            assert(drawDeskGlass(r.room,r.drawn,r.f.now,0,0,0,0,true,o.broken)==1);
        }
        h.grip=h.trigger=false;r.ui={};
        NearTarget candidates[2]={{desk.point[0],81},{desk.point[1],80}};
        {
            DWORD id=81;
            r.select(1,id);
            auto prior=r.lift->seq;
            for(int j=0;j<12;j++){
                nearMailbox(r.room)->send(candidates,2,RayGlass,r.f.now);
                assert(r.lift->seq==prior);o=r.step(80);
            }
            assert(r.lift->id==id && r.lift->seq!=prior && r.play.tool.phase==AimedTool::Sent);
            assert(cardPreview(r.room)->drinkSerial!=r.lift->seq);
            *liftAcknowledged(r.room)=r.lift->seq;
            r.step();assert(r.play.tool.phase==AimedTool::Result);
        }
        auto serial=r.lift->seq;r.f.selecting=false;r.f.kind=RayOff;
        for(int i=0;i<7;i++)r.step(100);
        assert(!r.play.busy() && r.lift->seq==serial);
        if(n==6){
            assert(r.play.broken.accepted && r.drawn.props[11]);
            for(int j=0;j<20;j++)r.step(100);
            assert(!r.play.broken.id && !r.drawn.props[11]);
        }
    }
    for(int outcome=0;outcome<=2;++outcome){
        Replay r;r.handCards();r.ui.battle=r.ui.palmDuel=true;r.ui.raised=102;r.skill=6;
        auto& a=r.f.hands[1];
        r.aimMiddle();r.step();a.grip=true;r.step();
        DeskGlassFrame d={};d.count=1;d.id[0]=32;d.scale=1.9f;
        d.point[0]=AimedTool::pose(r.f,1,6).tip+RoomPoint{0,-.145f,0};
        a.p.y-=.101f;deskGlassBus(r.room)->send(d,r.f.now);
        auto o=r.step();assert(o.broken==32 && o.tap.id==102);
        if(!outcome){
            for(int j=0;j<13;j++)o=r.step(100);
            assert(!o.broken && !r.play.broken.id && !r.drawn.props[11]);
        }else{
            r.ui={};r.play.tool.phase=AimedTool::Sent;r.play.tool.serial=64;
            *liftAcknowledged(r.room)=outcome==1?62:64;
            for(int j=0;j<5;j++)o=r.step(100);
            assert((o.broken==32)==(outcome==2));
        }
    }
    puts("PASS mallet rejection, mismatched ack and simultaneous ack/selection close");
    for(unsigned n:{3,7}){
        Replay r;r.handCards();r.ui.battle=r.ui.palmDuel=true;r.ui.raised=102;r.skill=n;
        auto& h=r.f.hands[1];r.aimMiddle();r.step();h.grip=true;r.step();h.trigger=true;
        auto palm=Motion::palmGoal(r.f.hands[0],n);
        auto stroke=[&](float x,float y){
            r.place(1,palm+RoomPoint{x,y,0});auto o=r.step(65);assert(!o.tap.id);
        };
        stroke(.24f,.35f);stroke(.24f,.18f);
        assert(!r.play.move.activated);
        stroke(.0f,.18f);stroke(.0f,.32f);
        assert(!r.play.move.activated);
        stroke(.0f,.176f);
        assert(r.play.move.activated && r.drawn.sample[Motion::prop(n)].hot);
        for(int i=0;i<4;i++)assert(!r.step(100).tap.id);
        assert(r.step(100).tap.id==102);
    }
    for(int reason=0;reason<5;reason++){
        Replay r;r.handCards();r.ui.battle=r.ui.palmDuel=true;r.ui.raised=102;r.skill=1;
        auto& hand=r.f.hands[1];
        r.aimMiddle();r.step();hand.grip=true;r.step();
        DeskGlassFrame desk={};desk.count=1;desk.scale=1.8f;desk.id[0]=79;
        desk.point[0]=AimedTool::pose(r.f,1,1).tip;
        deskGlassBus(r.room)->send(desk,r.f.now);
        assert(r.step().highlight==79);
        if(reason==0 || reason==1){
            r.f.back=reason==0;hand.grip=reason==0;
            auto o=r.step();assert(o.cancelled && !o.tap.id && !r.play.busy());continue;
        }
        hand.trigger=true;assert(r.step().tap.id==102);
        if(reason==2){
            for(int j=0;j<13;++j)assert(!r.step(100).tap.id);
            assert(!r.play.busy() && !r.lift->id);continue;
        }
        r.ui={};r.select(1,reason==3?78:79);
        if(reason==4)r.bus->rayHand=1;
        NearTarget wrong={desk.point[0],79};
        for(int j=0;j<16;j++){
            nearMailbox(r.room)->send(&wrong,1,RayGlass,r.f.now);
            r.step(80);assert(!r.lift->id);
        }
        r.select(1,79);r.step();assert(!r.play.busy() && !r.lift->id);
    }
    {
        Replay r;r.ui.battle=true;
        auto& a=r.f.hands[1];a.grip=true;
        r.play.coin.begin(r.f,1);r.select(1,73);
        DeskGlassFrame d={};d.count=1;d.scale=1.9f;d.id[0]=73;
        d.point[0]=CoinPlay::pin(a,1,false);
        NearTarget t={d.point[0],73};
        auto step=[&](){
            deskGlassBus(r.room)->send(d,r.f.now);
            nearMailbox(r.room)->send(&t,1,RayGlass,r.f.now);
            return r.step(45);
        };
        assert(step().highlight==73);
        a.trigger=true;step();step();assert(!r.lift->id);
        a.trigger=false;a.p.y+=.09f;step();
        assert(r.lift->id==73 && r.play.coin.phase==CoinPlay::Sent);
    }
    {
        Replay r;r.handCards();r.ui.battle=r.ui.palmDuel=true;r.ui.raised=102;r.skill=10;
        auto& a=r.f.hands[1];r.aimMiddle();r.step();a.grip=true;r.step();
        a.trigger=true;r.step();a.p.y+=.13f;
        r.step();assert(!r.play.move.activated);
        a.trigger=false;r.step();a.trigger=true;r.step();
        assert(r.play.move.activated);
    }
    Replay cup;auto& h=cup.f.hands[1];
    h.x={0,0,-1};h.y={1,0,0};h.z={0,-1,0};
    cup.place(0,h.grasp(1));
    DeskGlassFrame desk={};desk.count=1;desk.id[0]=81;desk.scale=1.8f;
    deskGlassBus(cup.room)->send(desk,cup.f.now);
    cup.place(0,h.grasp(1)+RoomPoint{.001f,0,0});cup.lock(1,81);
    assert(close(cup.drawn.sample[1].y,{0,1.8f,0},.0001f));
    puts("PASS tools: touch, lighter, lift, prayer, bell, mallet, palm stroke, locked IDs and native acknowledgements");
}
static void debugDeck(){
    for(int n=1;n<=10;++n){
        Replay r;TableDebug dbg;
        dbg.mode=2;dbg.skill=n;
        auto& h=r.f.hands[1];
        auto step=[&](unsigned ms=30){
            r.f.now+=ms;r.drawn={};
            auto o=dbg.frame(r.f,r.drawn);
            assert(o.capture && !o.tap.id && !o.focus.id && o.rayHand<0);
            assert(!r.bus->tapSeq && !r.lift->id && !coinBus(r.room)->pendingCard && !coinBus(r.room)->request);
            return o;
        };
        step();assert(r.drawn.props[Motion::prop(n)] && !dbg.engaged);
        h.grip=true;step();assert(dbg.engaged);
        if(n==8){
            auto desk=deskGlassBus(spatialControl(dbg.block))->frame;
            h.p=desk.point[1]+CoinPose::thumbCoinPoint()*(-1);
            for(int i=0;i<10;i++)step(85);
            assert(dbg.practice.coin.phase==CoinPlay::Aiming && dbg.target==2);
            h.p.y+=.092f;step();assert(dbg.practice.coin.phase==CoinPlay::Sent);
            h.grip=false;for(int i=0;i<6;i++)step(85);
            auto& c=dbg.practice.coin;
            assert(c.phase==CoinPlay::Flying);
            h.p=c.settle+CoinPose::palmOffset()*(-1);
            h.grip=true;step();assert(c.phase==CoinPlay::Closed);
            h.grip=false;h.x={0,-1,0};h.y={1,0,0};
            for(int i=0;i<9;i++)step(85);
            assert(dbg.done && dbg.target==2);
        }else if(n==2){
            assert(!dbg.done && dbg.practice.two.phase==TwoGlass::Opening);
            auto desk=deskGlassBus(spatialControl(dbg.block))->frame;
            for(int j=0;j<2;j++){r.place(j,desk.point[j]);r.f.hands[j].grip=true;}
            for(int i=0;i<4;i++)step(50);
            assert(dbg.done && dbg.target==1 && dbg.second==2);
            r.f.hands[0].grip=false;
        }else if(n==6){
            auto desk=deskGlassBus(spatialControl(dbg.block))->frame;
            h.p=h.p+delta(desk.point[1],AimedTool::pose(r.f,1,n).tip)+RoomPoint{0,.15f,0};
            step();h.p.y-=.10f;
            auto o=step();assert(dbg.done && dbg.target==2 && o.broken==2 && r.drawn.props[11]);
            assert(!cardPreview(r.room)->fractured(r.f.now,0));
            auto p=r.drawn.sample[11].c;
            r.f.head.x+=.08f;
            assert(step().broken==2 && r.drawn.props[1]==2 && r.drawn.props[11]==1);
            assert(close(p,r.drawn.sample[11].c+RoomPoint{.08f,0,0},.001f));
        }else if(n==1){
            auto desk=deskGlassBus(spatialControl(dbg.block))->frame;
            h.p=h.p+delta(desk.point[0],AimedTool::pose(r.f,1,n).tip);
            assert(step().highlight==1);
            h.trigger=true;step();assert(dbg.done && dbg.target==1);
        }else{
            h.grip=false;step();assert(dbg.cancelled && !dbg.done);
        }
        dbg.restart();dbg.mode=1;h.trigger=h.grip=false;
        step();assert(r.drawn.props[2] && !dbg.done && !dbg.cancelled);
        h.grip=true;step();assert((n==2?dbg.practice.two.phase==TwoGlass::Opening:dbg.practice.actor==1) && dbg.practice.skill==n);
    }
    puts("PASS isolated debug deck, 10 tool previews and grabs, cancel, lighter and coin throw/catch/reveal");
}
#include "test_coin_play.h"
#ifdef PVR_PAIR_REPLAY
#include "test_pair_bridge.h"
#endif
int main() {
    inputRecovery();
    liveDrawTarget();
    debugDeck();
    deskGlasses();
    testCoinPlay();
    fanReachTests();
    printedCards();
    cardHover();
    handActions();
    ambiguousHands();twoGlassTests();trackingRecovery();
    aimedTools();
    palms();
    objects();
    invalidation();
    fanAndCancel();
    motions();
    turnAndInterrupt();
    puts("PASS table: palms, fan/flip, ordinary card and 10 skills, trigger alternatives, 500 ms hold, last-frame cancel, interruptions, lift/ack, clink, sip");
}
