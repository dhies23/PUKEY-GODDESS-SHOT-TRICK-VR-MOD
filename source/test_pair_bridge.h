// Offline bridge for test_selection.py. The native table and Python input
// helper share the real 4096-byte layout. No named mapping or OS input.
static Replay* bridge;
extern "C" __declspec(dllexport) BYTE* startPair(){
    delete bridge;
    bridge=new Replay();
    auto& r=*bridge;
    r.handCards();r.ui.battle=r.ui.palmDuel=true;r.ui.raised=102;r.skill=2;
    r.aimMiddle();r.step();r.f.hands[1].grip=true;
    auto draw=r.step();
    if(draw.tap.id!=102 || r.play.two.phase!=TwoGlass::Opening)return nullptr;
    r.ui={};r.f.hands[1].grip=false;r.room->screen=7;
    return r.mapping;
}
extern "C" __declspec(dllexport) int framePair(unsigned now,int page,int actions,int taken){
    auto& r=*bridge;
    const NearTarget row[]={{{-.18f,-.21f,-.40f},81},{{.18f,-.21f,-.40f},82},{{0,-.21f,-.40f},83}};
    for(int h=0;h<2;h++){
        auto pos=row[h].point;
        if(h && (actions&4))pos.y+=.08f;
        r.place(h,pos);
        r.f.hands[h].grip=(actions&(1<<h))!=0;
        r.f.hands[h].trigger=(actions&8)!=0;
    }
    r.f.kind=r.room->supported=page?RayGlass:RayOff;
    r.f.selecting=page!=0;
    GlassReceipt receipt={r.lift->seq,DWORD(taken)};
    GlassSample sample={};
    if(page){
        sample.count=4-page;
        sample.selected=r.room->enabled==RayGlass?80+r.bus->rayHand:0;
        nearMailbox(r.room)->send(row+page-1,sample.count,RayGlass,now);
    }
    r.glasses->send(sample,now,receipt);
    auto o=r.step(now-unsigned(r.f.now));
    if(o.tap.id || o.cancelled || r.drawn.beams || r.play.held[0].state || r.play.held[1].state)return -1;
    if(r.play.two.phase && (!o.capture || !o.hideRay))return -2;
    if(o.rayHand>=0){
        if(!r.room->enabled || r.bus->rayHand!=DWORD(o.rayHand+1)){
            r.bus->rayHand=o.rayHand+1;r.bus->raySince=now;
        }
        r.room->enabled=RayGlass;
    }else r.room->enabled=RayOff;
    r.room->time=now;
    return int(r.play.two.phase);
}
