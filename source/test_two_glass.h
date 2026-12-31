#pragma once
static void twoGlassTests(){
    for(int path=0;path<24;path++){
        Replay r;
        r.handCards();r.ui.battle=r.ui.palmDuel=true;r.ui.raised=102;r.skill=2;
        auto& two=r.play.two;
        auto& l=r.f.hands[0];auto& h=r.f.hands[1];
        r.aimMiddle();r.step();h.grip=true;
        if(path==8 || path==9){
            r.f.tapReady=false;
            assert(!r.step().tap.id && r.play.actor==1);
            r.f.tapReady=true;
            if(path==9){
                h.grip=false;
                assert(!r.step().tap.id && !two.phase && r.play.actor<0);
                continue;
            }
        }
        auto tap=r.step();
        assert(tap.tap.id==102 && tap.capture && two.phase==TwoGlass::Opening);
        assert(!r.drawn.props[2] && !cardPreview(r.room)->id && r.play.actor<0);
        h.grip=false;
        for(int i=0;i<5;i++)assert(!r.step(60).tap.id);
        r.ui={};r.ui.skill=SkillActive|SkillSkip;
        for(int i=0;i<26;++i)assert(!r.step(100).tap.id && two.phase==TwoGlass::Opening);
        if(path==10)assert(!r.step(550).tap.id && two.phase==TwoGlass::Opening);
        r.ui={};
        NearTarget row[]={{{-.18f,-.21f,-.40f},81},{{.18f,-.21f,-.40f},82},{{0,-.21f,-.40f},83}};
        r.select(0,81);
        r.glasses->value.count=3;
        int start=0;
        auto step=[&](int dt=60){
            if(r.f.selecting)nearMailbox(r.room)->send(row+start,3-start,RayGlass,r.f.now);
            auto o=r.step(dt);
            assert(!o.tap.id && !r.drawn.props[2] && (!two.phase || !r.drawn.beams));
            return o;
        };
        for(int i=0;i<2;i++)r.place(i,row[i].point);
        h.trigger=l.trigger=true;
        for(int i=0;i<10;i++)assert(!step().cup[0] && !r.lift->seq);
        assert(two.phase==TwoGlass::Holding && !two.id[0] && !two.id[1]);
        assert(r.drawn.labels[22] && r.drawn.labels[18]);
        l.trigger=h.trigger=false;
        if(path==1)h.grip=true;else l.grip=true;
        for(int i=0;i<5;i++)assert(!step().cup[path==1?0:1] && !r.lift->seq);
        if(path==2){
            r.place(1,row[0].point);h.grip=true;
            for(int i=0;i<5;i++)assert(!step().cup[1] && !r.lift->seq);
            r.place(1,row[1].point);
        }
        l.grip=h.grip=true;
        auto o=step();
        assert(o.cup[0]==81 && o.cup[1]==82 && r.drawn.labels[74]==1 && !r.drawn.labels[67] && r.drawn.props[1]==2 && !r.lift->seq);
        if(path==3 || path==4){
            if(path==3)l.grip=false;else h.valid=false;
            for(int i=0;i<10;i++)assert(!step().cup[path==3?0:1] && !r.lift->seq);
            r.f.back=true;step();assert(!two.phase);continue;
        }
        step();step();assert(two.phase==TwoGlass::Aiming);
        r.glasses->value.selected=83;
        for(int i=0;i<5;i++)assert(step().rayHand==0 && !r.lift->seq);
        r.glasses->value.selected=81;
        for(int i=0;i<4 && !r.lift->seq;i++)step();
        assert(two.phase==TwoGlass::Sent && r.lift->id==81 && r.lift->hand==1);
        if(path==5){
            auto seq=r.lift->seq;
            for(int i=0;i<14 && r.lift->seq==seq;i++)step();
            assert(r.lift->seq==seq+2 && r.lift->id==81);
        }
        auto first=r.lift->seq;
        l.grip=h.grip=false;
        if(path==12){
            // A late ACK arrives during reacquisition. Never reissue it.
            for(int i=0;i<7;i++)step();
            assert(two.phase==TwoGlass::Aiming && two.retried && r.lift->seq==first);
        }
        if(path==13)r.glasses->receipt={first,1}; // game advanced ahead of input helper
        else *liftAcknowledged(r.room)=first;
        if(path==14){
            r.glasses->receipt={first,0};
            for(int i=0;i<40 && r.lift->seq==first;i++)step();
            assert(r.lift->seq==first+2 && r.lift->id==81 && r.lift->hand==1);
            first=r.lift->seq;*liftAcknowledged(r.room)=first;
            r.glasses->receipt={first,1};
        }
        for(int i=0;i<6;i++)step();
        assert(two.phase==TwoGlass::Next && r.lift->seq==first);
        r.f.selecting=false;r.f.kind=RayOff;r.glasses->send({},r.f.now);
        if(path==15)step(2800);
        for(int i=0;i<(path==15?33:12);i++)step(100);
        assert(two.phase==TwoGlass::Next && r.lift->seq==first);
        r.select(1,82);
        if(path==11){
            // A temporary loss of one world position does not remove a
            // candidate from the actual game's list.
            start=1;r.glasses->value.count=3;
            for(int i=0;i<20;i++)step(100);
            assert(two.phase==TwoGlass::Next && r.lift->seq==first);
            r.select(1,82);
        }
        if(path==6 || path==7){
            if(path==7)start=2;
            for(int i=0;i<45;i++)step(100);
            assert(two.phase==TwoGlass::Next);
            for(int i=0;i<60;i++)step(100);
            assert(!two.phase && r.lift->seq==first);continue;
        }
        start=1;
        if(path==16){
            // Count can drop before the real second chooser opens.
            step();assert(two.phase==TwoGlass::Aiming && two.hand==1);
            r.f.selecting=false;r.f.kind=RayOff;r.glasses->send({},r.f.now);
            step(100);step(100);
            r.select(1,82);
        }
        for(int i=0;i<12 && r.lift->seq==first;i++)step();
        assert(r.lift->seq==first+2 && r.lift->id==82 && r.lift->hand==2 && r.lift->stage==r.glasses->since);
        assert(cardPreview(r.room)->drinkSerial!=r.lift->seq);
        auto last=r.lift->seq;
        if(path==17)r.glasses->receipt={last,1};
        else *liftAcknowledged(r.room)=last;
        if(path==18 || path==19 || path==23)r.glasses->receipt={last,0};
        if(path==20)r.glasses->receipt={first,0}; // stale receipt
        if(path==21)r.glasses->receipt={last,1};
        step();assert(two.phase==TwoGlass::Finishing && r.play.busy());
        auto guarded=[&](int ms=60){
            auto frame=step(ms);
            assert(frame.capture && frame.hideRay && !frame.tap.id && frame.rayHand<0 && !r.drawn.beams);
            assert(!r.play.held[0].state && !r.play.held[1].state && r.lift->seq==last);
            assert(two.phase==TwoGlass::Finishing && !frame.cancelled);
        };
        // The game may keep publishing the second selector. Exercise trigger,
        // release, a new squeeze and a lift longer than ordinary confirmation.
        h.trigger=true;guarded();h.trigger=false;guarded();
        h.grip=true;guarded();guarded();h.p.y+=.075f;
        for(int i=0;i<12;i++)guarded();
        h.grip=false;guarded();
        if(path==18 || path==19 || path==23){
            for(int i=0;i<18 && two.phase!=TwoGlass::Aiming;i++)step();
            assert(two.phase==TwoGlass::Aiming && r.lift->seq==last);
            if(path==23){
                r.f.selecting=false;r.room->supported=r.f.kind=RayOff;
                r.glasses->send({},r.f.now);
                guarded();r.select(1,82);guarded();
            }else if(path==19){
                r.glasses->receipt={last,1}; // accepted just before retry
                guarded();
            }else{
                for(int i=0;i<10 && r.lift->seq==last;i++)step();
                assert(r.lift->seq==last+2 && r.lift->id==82 && r.lift->hand==2);
                last=r.lift->seq;*liftAcknowledged(r.room)=last;
                r.glasses->receipt={last,0};
                guarded();
            }
        }
        if(path==22){
            // Direction cooldown, transient empty selector, then same page.
            r.f.selecting=false;
            for(int i=0;i<8;i++)guarded();
            r.room->supported=r.f.kind=RayOff;r.glasses->send({},r.f.now);
            guarded();r.select(1,82);guarded();
        }
        for(int i=0;i<55;i++)guarded(100);
        r.f.selecting=false;r.f.kind=r.room->supported=RayOff;
        auto close=[&](){
            r.glasses->send({},r.f.now);
            return step(60);
        };
        close();assert(two.phase==TwoGlass::Finishing);
        for(int i=0;i<5;i++)guarded(); // repeated reads of a stale snapshot
        close();assert(two.phase==TwoGlass::Finishing);
        close();close();close();
        assert(!two.phase && !r.play.busy() && r.lift->seq==last);
        // A new, unrelated glass is still a normal single grab and lift.
        r.send(1,99);assert(r.lift->id==99 && r.lift->seq==last+2);
    }
    puts("PASS double drink: native acceptance, dropped / late ACKs, ignored clicks, delayed reopen, no extra pick and fresh next turn");
    puts("PASS draw once into two-hand grip, skill gap, both orders, same cup, release, tracking loss, delayed stage, delivery and mismatched IDs");
}

static void trackingRecovery(){
    int swapped=0,clashed=0,dropped=0;
    for(int h:{0,1})for(int path=0;path<4;path++){
        Replay r;
        r.play.two.begin(r.f.now);
        r.select(h,81);
        NearTarget row[]={{{-.18f,-.21f,-.40f},81},{{.18f,-.21f,-.40f},82},{{0,-.21f,-.40f},83}};
        r.glasses->value.count=3;
        auto step=[&](int ms=28){
            nearMailbox(r.room)->send(row,3,RayGlass,r.f.now);
            auto out=r.step(ms);
            assert(!r.lift->seq && !out.tap.id);
            return out;
        };
        auto& a=r.f.hands[h];auto& b=r.f.hands[1-h];
        r.place(h,row[h].point);r.place(1-h,row[h].point);
        step();a.grip=true;step();b.grip=true;
        auto clash=step();
        auto stable=step();
        clashed+=!r.drawn.labels[72] || r.drawn.labels[18] || r.drawn.labels[22] ||
                 r.drawn.labels[67] || !clash.buzz[1-h] || stable.buzz[1-h] || stable.cup[1-h]!=0;
        r.place(1-h,row[1-h].point);
        assert(step().cup[1-h]==82-h);
        auto saved=row[h];
        if(path==0 || path==3)a.valid=false;
        if(path==1)row[h].id=99;
        if(path==2)r.f.selecting=false;
        step();a.valid=true;row[h]=saved;r.f.selecting=true;
        if(path!=3)r.place(h,row[2].point);
        auto o=step();step();
        if(path==3){
            assert(o.cup[h]==81+h && r.play.two.phase==TwoGlass::Holding);
        }else{
            swapped+=o.cup[h]!=0 || !r.drawn.labels[h?47:75];
            a.grip=false;step();
            a.grip=true;
            assert(step().cup[h]==83);
        }
        assert(r.play.two.phase==TwoGlass::Holding);
    }
    for(int hand:{0,1})for(int path=0;path<3;path++){
        Replay d;
        d.handCards();d.ui.battle=d.ui.palmDuel=true;d.ui.raised=102;d.skill=4;
        auto& a=d.f.hands[1];auto& lost=d.f.hands[hand];
        d.aimMiddle();d.step();a.grip=true;d.step();
        DeskGlassFrame desk={};desk.count=1;desk.id[0]=45;desk.scale=1.85f;desk.up={0,1,0};
        desk.point[0]=AimedTool::pose(d.f,1,4).tip;
        auto step=[&](){deskGlassBus(d.room)->send(desk,d.f.now);return d.step(60);};
        d.place(0,a.grasp(1)+RoomPoint{-.26f,0,0});step();a.grip=false;
        d.place(0,a.grasp(1)+RoomPoint{-.10f,0,0});
        for(int i=0;i<3;i++)assert(!step().tap.id);
        lost.valid=false;
        auto o=step();
        if(o.cancelled || o.tap.id || !d.drawn.props[42] || d.play.actor!=1){
            ++dropped;continue;
        }
        if(path==1){
            for(int i=0;i<4;i++)assert(!step().tap.id);
            assert(d.play.actor<0);continue;
        }
        if(path==2){
            desk.id[0]=46;assert(step().cancelled && d.play.actor<0);continue;
        }
        lost.valid=true;
        for(int i=0;i<6;i++)assert(!step().tap.id && d.drawn.labels[68]);
        d.place(0,a.grasp(1)+RoomPoint{-.26f,0,0});
        assert(!step().tap.id && d.drawn.labels[24]);
        d.place(0,a.grasp(1)+RoomPoint{-.10f,0,0});
        for(int i=0;i<4;i++)assert(!step().tap.id);
        assert(step().tap.id==102);
    }
    fprintf(stderr,"%s tracking gaps: swapped cup %d, same-cup prompt or buzz conflict %d, dropped doll %d\n",
        swapped||clashed||dropped?"FAIL":"PASS",swapped,clashed,dropped);
    assert(!swapped && !clashed && !dropped);
}
