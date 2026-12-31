#pragma once
static void testCoinPlay(){
    for(int back=0;back<=1;back++){
        Replay r;gesture(r,8);r.beforeDeadline();assert(r.step(1).tap.id==102);
        r.f.tapReady=false;r.f.back=bool(back);r.f.hands[1].grip=bool(back);
        auto a=r.step(24);assert(a.cancelled && !a.tap.id && r.play.coin.returning);
        r.f.back=false;r.ui={};r.ui.skill=SkillActive|SkillBack;r.ui.add(.2f,.5f,.3f,.55f,88);
        r.f.canTouch=true;
        for(int j=0;j<3;j++){auto b=r.step(90);assert(b.capture && !b.tap.id && !r.lift->id);}
        r.f.tapReady=true;assert(r.step(8).tap.id==88 && !r.play.coin.phase);
        assert(!r.step(30).tap.id && !coinBus(r.room)->pendingCard);
    }
    // Read the game-owned widget only after an acknowledged, player-aimed toss.
    for(int mode=0;mode<16;++mode){
        Replay r;
        auto& s=r.play.coin;auto& a=r.f.hands[1];auto box=coinBus(r.room);
        gesture(r,8);r.beforeDeadline();
        assert(r.step(1).tap.id==102 && s.phase==CoinPlay::Card);
        r.ui={};r.f.canTouch=false;
        r.step(45);
        if(mode==0){
            r.ui.skill=SkillActive|SkillBack;r.ui.add(.1f,.7f,.2f,.8f,32);
            r.f.canTouch=true;r.f.back=true;auto o=r.step();
            assert(o.cancelled && o.tap.id==32 && !s.phase && !box->request);
            continue;
        }
        r.select(1,73);
        auto o=r.step();
        assert(o.rayHand==1 && s.phase==CoinPlay::Aiming && o.pose[1]==9 && r.drawn.props[9]);
        if(mode==1)r.bus->rayHand=1;
        if(mode==2)r.room->hovered=0;
        if(mode==3)r.glasses->since++;
        if(mode==4)r.glasses->value.selected=75;
        if(mode==5)a.grip=false;
        a.p.y+=.085f;
        if(mode==6){a.p.y-=.085f;a.trigger=true;}
        o=r.step(100);a.trigger=false;
        if(mode<=5){assert(!r.lift->id && !box->request);continue;}
        assert(o.capture && r.lift->id==73 && s.phase==CoinPlay::Sent && r.lift->stage==s.stage);
        if(mode==7){
            for(int j=0;j<5;++j)r.step(100);
            assert(!s.phase && !r.lift->id && !box->request);continue;
        }
        *liftAcknowledged(r.room)=s.serial;
        auto start=s.launch;
        a.p.x+=.25f;
        r.f.selecting=false;r.f.kind=r.room->enabled=r.room->supported=0;
        r.step(100);
        auto arc=r.drawn.sample[9];assert(arc.c.y>start.y && fabsf(arc.c.x-start.x)<.03f);
        assert(s.phase==CoinPlay::Flying && r.drawn.labels[33]);
        a.grip=false;
        auto next=[&](unsigned ms=100,unsigned state=1){
            box->publish(BYTE(state),r.f.now+ms);
            return r.step(ms);
        };
        for(int j=0;j<5;++j)next();
        auto c=r.drawn.sample[9].c;
        assert(close(c,s.settle,.0001f) && !box->request);
        int h=mode%2;
        auto& b=r.f.hands[h];
        b.p={.4f,.42f,-.55f};b.grip=true;
        next();assert(s.phase==CoinPlay::Flying && !box->request);
        b.p=b.p+delta(c,CoinPlay::pin(b,h,true));next();
        assert(s.phase==CoinPlay::Flying); // a closed hand cannot sweep through to catch
        b.grip=false;next();
        b.grip=true;o=next();
        assert(o.pose[h]==11 && !r.drawn.props[9] && s.phase==CoinPlay::Closed);
        b.grip=false;
        for(int j=0;j<7;++j)next();
        assert(!s.opened && !box->request);
        b.x={0,h?-1.f:1.f,0};b.y={h?1.f:-1.f,0,0};b.z=b.x.cross(b.y);
        for(int j=0;j<5;++j)next();
        next(99);assert(!box->request && r.drawn.labels[43]);
        if(mode==8)r.f.back=true;
        if(mode==9)b.grip=true;
        if(mode==10)b.valid=false;
        if(mode==11)r.room->center++;
        if(mode==12)r.f.enabled=false;
        if(mode==13)box->publish(0,r.f.now);
        next(1);
        if(mode>=8 && mode<=13){
            assert(!box->request);
            if(mode==8)assert(s.phase==CoinPlay::Flying);
            continue;
        }
        auto request=box->request;
        assert(request && s.phase==CoinPlay::Opening && !r.drawn.props[9]);
        next();assert(request==box->request);
        int face=mode%2?3:2;
        o=next(100,face);
        assert(s.phase==CoinPlay::Face && o.pose[h]==12 && r.drawn.props[9]==1);
        assert(r.drawn.sample[9].z.y==(face==2?1.f:-1.f));
        assert(close(r.drawn.sample[9].c,CoinPlay::pin(b,h,true),.0001f));
        for(int j=0;j<24;++j)next(100,0);
        assert(!s.phase && !box->pendingCard && !r.drawn.props[9]);
    }
    puts("PASS Heaven/Hell: named glass, thumb throw, stationary catch, two hands, B/regrip, last-ms veto, native faces and one reveal");
}
