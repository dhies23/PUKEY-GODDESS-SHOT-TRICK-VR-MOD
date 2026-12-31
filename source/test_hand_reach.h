#pragma once
// Aim at the positions actually emitted to Draw. Do not duplicate the
// production fan transform here, or a layout drift would go unnoticed.
static void discardFan(Replay& r,int count,unsigned mask){
    r.ui.cardPage=r.ui.palmDuel=r.ui.battle=true;
    for(int i=count-1;i>=0;--i)
        r.ui.addCard(.12f+i*(.76f/count),.5f,.06f,.16f,0,r.f.aspect,101+i,false);
    r.ui.duel=75;r.ui.add(.778f,.755f,1,.87f,75);
    HandInfo info={};info.discard=1;info.count=info.required=BYTE(count);
    info.marked=mask;
    for(int i=0;i<count;i++)info.selected+=BYTE((mask>>i)&1u);
    r.ui.setHand(info);r.ui.arrange();
    r.place(0,{-.08f,-.23f,-.59f});
    r.f.hands[1].p={.46f,-.23f,-.24f};
    r.skill=32|7;
}
static void fanReachTests(){
    int cases=0,misses=0;
    for(int n=1;n<=12;n++)for(int i=0;i<n;i++)
    for(bool all:{false,true})for(bool touch:{false,true})for(bool marker:{false,true}){
        Replay r;
        discardFan(r,n,all?(1u<<n)-1:1u<<i);
        r.step();
        assert(r.drawn.props[2]==n && r.drawn.labels[70]==(all?n:1));
        auto& a=r.f.hands[1];
        bool ok=true;
        for(int frame=0;frame<6;frame++){
            auto& print=r.drawn.fan[i];
            const auto p=marker?r.drawn.checks[all?i:0]:print.c+print.y*.044f;
            a.p=p+a.z*(touch?.097f:.30f);
            a.grip=frame==5;
            auto o=r.step(32);
            ok=ok && o.focus.id==101+i && o.tap.id==(a.grip?101+i:0) && !r.play.two.phase;
        }
        if(!ok)++misses;
        ++cases;
    }
    fprintf(stderr,"%s raised discard: %d/%d misses, 1-12 cards, fingertip and rays, top edge and check, single/all marked\n",
            misses?"FAIL":"PASS",misses,cases);
    assert(!misses);
    int jitter=0;
    for(int side:{-1,1})for(bool touch:{false,true}){
        Replay r;discardFan(r,12,0);
        r.step();
        auto mid=(r.drawn.fan[5].c+r.drawn.fan[6].c)*.5f;
        auto& a=r.f.hands[1];
        auto point=[&](float x){
            a.p=mid+RoomPoint{x*side,0,touch?.097f:.32f};
            return r.step(16);
        };
        int held=side==1?107:106;
        assert(point(.009f).focus.id==held);
        for(int i=0;i<30;i++){
            auto o=point(i%2?.00065f:-.00065f);
            jitter+=o.focus.id!=held || o.buzz[1]>0;
        }
        auto o=point(-.009f);
        assert(o.focus.id==213-held && o.buzz[1]>0 && !o.tap.id);
    }
    fprintf(stderr,"%s stable hover: %d/120 accidental changes or repeated haptics on 12-card seam\n",jitter?"FAIL":"PASS",jitter);
    assert(!jitter);
}
