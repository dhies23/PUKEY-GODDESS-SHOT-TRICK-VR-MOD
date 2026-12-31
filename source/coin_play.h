#pragma once
// Included inside TablePlay. Only a confirmed draw of Heaven/Hell enters this
// state machine. Native glass selection and WaitNextInput are separate commits.
struct CoinPlay {
    enum Phase {Idle, Card, Aiming, Sent, Flying, Closed, Opening, Face} phase=Idle;
    int hand=0;
    unsigned target=0,face=0;
    LONG serial=0;
    DWORD epoch=0;
    ULONGLONG since=0,stage=0,aimed=0,tossed=0,opened=0,seen=0;
    RoomPoint origin={},dir={},launch={},axis={},normal={},settle={};
    float low=0;
    bool returning=false,physical=false;
    RoomPoint touchPoint={};
    ULONGLONG rising=0;
    ULONGLONG withdrawn=0;
    static RoomPoint pin(const Hand& a,int h,bool palm){
        auto d=palm?CoinPose::palmOffset():CoinPose::thumbCoinPoint();
        return a.p+a.x*(h?d.x:-d.x)+a.y*d.y+a.z*d.z;
    }
    static RoomPoint palmNormal(const Hand& a,int h){return a.x*(h?-1.f:1.f);}
    static void axes(const Input& f,const Hand& a,int h,bool reverse,RoomPoint& x,RoomPoint& y,RoomPoint& z){
        z=palmNormal(a,h).view(f.q)*(reverse?-1.f:1.f);
        y=a.z.view(f.q)*(-1);x=y.cross(z);
    }
    void begin(const Input& f,int h){
        *this={};hand=h;since=f.now;phase=Card;physical=f.ui.battle;
        coinBus(f.room)->pendingCard=LONG(f.now);
    }
    void reset(SpatialControl* room){
        if(phase==Sent)liftRequest(room)->send(0,0,0,*touchBus(room),0);
        auto box=coinBus(room);
        box->pendingCard=0;
        if(phase==Opening)InterlockedExchange64(&box->request,0);
        *this={};
    }
    void retry(const Input& f,Output& out){
        out.capture=true;
        if(phase==Sent && *liftAcknowledged(f.room)!=serial){
            reset(f.room);out.cancelled=true;return;
        }
        // The game's glass has already been selected. B drops this catch,
        // leaving the live flip unconfirmed and available for another try.
        phase=Flying;opened=0;since=f.now;
        out.pulse(hand,.12f);
    }
    void toss(const Input& f){
        auto& a=f.hands[hand];
        phase=Sent;tossed=since=f.now;
        auto r=liftRequest(f.room);
        r->send(target,f.now,stage,*touchBus(f.room),RayGlass);
        serial=r->seq;
        launch=pin(a,hand,false);
        normal=palmNormal(a,hand);
        axis=normal.cross(a.z);
        // Keep the arc in tracking space. The player can lean, look away or
        // approach from either side without pulling the catch point along.
        auto end=f.view(launch);
        end.x=fmaxf(-.26f,fminf(.26f,end.x*.8f));
        end.y=fmaxf(-.095f,fminf(.115f,end.y+.16f));
        end.z=fmaxf(-.52f,fminf(-.34f,end.z-.055f));
        settle=f.world(end);
    }
    RoomPoint airborne(ULONGLONG now)const{
        float t=fminf(1.f,float(now-tossed)/410);
        float k=t*(2-t);
        return launch+delta(settle,launch)*k+RoomPoint{0,.72f*t*(1-t)*(1-t),0};
    }
    template<class Draw> void update(const Input& f,Output& out,Draw& draw,const bool* edge){
        auto& a=f.hands[hand];auto box=coinBus(f.room);auto bus=touchBus(f.room);
        box->pendingCard=LONG(f.now);
        out.capture=true;
        const ULONGLONG widget=box->widget;
        DWORD state=CoinBus::fresh(widget,f.now)?CoinBus::phase(widget):0;
        const auto episode=CoinBus::episode(widget);
        auto label=[&](RoomPoint c,int id,int hint=0){
            c=f.view(c);c.y+=phase==Closed?.109f:.069f;c.z=fminf(-.30f,c.z);
            draw.label(c,id,.113f,true,0);
            if(hint)draw.label(c+RoomPoint{0,-.029f,0},hint,.091f,false,0);
        };
        // A fast release can precede the native Back button or the card tap
        // cooldown. Keep only a short, non-interactive cancellation window.
        if(phase<=Aiming && (returning || f.back || (a.valid && !a.grip))){
            if(!returning){returning=true;withdrawn=f.now;out.pulse(hand,.12f);}
            out.cancelled=f.now==withdrawn;
            if(a.valid)label(pin(a,hand,false),31);
            if(state || f.ui.checkPage || f.ui.itemPage || f.ui.exploring || f.ui.story ||
               f.ui.choice[0] || f.ui.choice[1] || f.kind==RayPickup || f.now-withdrawn>1250 ||
               (stage && f.selecting && glassMailbox((BYTE*)f.room-1024)->since!=stage)){
                reset(f.room);return;
            }
            if(f.tapReady && f.canTouch && (f.ui.skill&SkillBack) && f.ui.count){
                out.tap=Deck::hit(f.ui.buttons[0]);reset(f.room);
            }
            return;
        }
        auto abort=[&](){
            if(a.valid && phase<=Aiming)draw.label(f.view(a.p)+RoomPoint{0,.082f,0},31,.097f,false,0);
            if(phase<=Aiming){
                out.cancelled=true;
            }
            reset(f.room);
        };
        if(f.ui.checkPage || f.ui.itemPage || f.ui.exploring || f.ui.story || f.kind==RayPickup ||
           f.ui.choice[0] || f.ui.choice[1] || (phase>=Aiming && f.canTouch && !f.selecting && f.ui.cardPage) ||
           (!a.valid && phase!=Flying) || f.now-since>45000){abort();return;}
        if(phase==Card || phase==Aiming){
            if(!a.grip || state || (phase==Card && f.now-since>5500)){abort();return;}
            auto mailbox=glassMailbox((BYTE*)f.room-1024);
            if(phase==Card && f.selecting && f.kind==RayGlass && mailbox->since && mailbox->since>=since){
                stage=mailbox->since;phase=Aiming;since=f.now;
            }
            if(phase==Aiming && (!f.selecting || f.kind!=RayGlass || mailbox->since!=stage)){abort();return;}
            auto c=pin(a,hand,false);
            out.pose[hand]=9;
            RoomPoint x,y,z;axes(f,a,hand,false,x,y,z);
            bool hot=false;
            if(phase==Aiming){
                Target t;
                bool valid=t.read(f.room,RayGlass,f.now) && t.stage==stage && f.room->enabled==RayGlass &&
                    bus->rayHand==DWORD(hand+1) && bus->rayTime>bus->raySince && bus->rayTime>stage &&
                    f.now-bus->rayTime<100;
                if(physical){
                    auto hit=AimedTool::contact(f,f.view(c),.04f);
                    if(!hit && target && f.now-aimed<430 && a.p.y>low+.012f){
                        auto d=delta(a.p,touchPoint);
                        if(d.x*d.x+d.z*d.z<.08f*.08f && d.y<.32f &&
                           AimedTool::contact(f,f.view(c+d*(-1.f)),.04f)==target)hit=target;
                    }
                    if(hit!=target){
                        if(hit)out.pulse(hand,.22f);
                        low=a.p.y;touchPoint=a.p;rising=0;target=hit;
                    }
                    if(hit && a.p.y<=low+.003f){
                        low=fminf(low,a.p.y);touchPoint=a.p;aimed=f.now;rising=0;
                    }
                    if(hit && a.p.y-low>.068f && f.now-aimed<430 && !rising)rising=f.now;
                    if(hit && f.now-aimed>=430){low=a.p.y;touchPoint=a.p;aimed=f.now;rising=0;}
                    out.highlight=hit;
                    NearTarget choices[5];
                    unsigned count=readNearTargets(f.room,choices,f.now);
                    for(unsigned j=0;hit && j<count;j++){
                        if(choices[j].id!=hit || length2(choices[j].point)<.0004f)continue;
                        origin=f.head;dir=unitRoom(delta(f.world(choices[j].point),origin));
                        out.origin={};out.dir=unitRoom(choices[j].point);out.rayHand=hand;out.hideRay=true;
                        hot=true;
                        if(valid && t.id==hit && rising && a.p.y-low>.055f){
                            toss(f);out.pulse(hand,.48f);
                        }
                        break;
                    }
                }else{
                if(!valid || target!=t.id || !aimed || f.now-aimed>950){
                    if(valid && target!=t.id)out.pulse(hand,.22f);
                    target=valid?t.id:0;low=a.p.y;aimed=valid?f.now:0;
                }
                low=fminf(low,a.p.y);
                hot=valid && f.now-aimed>=80;
                out.rayHand=hand;out.hideRay=true;
                // Lock the ray as the thumb starts rising. Continue to require
                // native hover of that exact glass, stage and hand on commit.
                if(!hot || a.p.y-low<.025f){
                    origin=a.p+a.z*(-.10f);dir=a.z*(-1);
                }
                out.origin=f.view(origin);out.dir=dir.view(f.q);
                if(hot && (a.p.y-low>.068f || a.trigger)){
                    toss(f);out.pulse(hand,.48f);
                }
                }
            }
            if(phase!=Sent){
                draw.prop(9,f.view(c),x,y,z,1,hot);
                label(c,phase==Card?37:hot?42:32,9);
                return;
            }
        }
        if(phase==Sent){
            if(*liftAcknowledged(f.room)==serial){phase=Flying;since=f.now;}
            else if(f.now-since>350){abort();return;}
            else{
                out.rayHand=hand;out.origin=f.view(origin);out.dir=dir.view(f.q);out.hideRay=true;
            }
        }
        if(phase>=Flying && phase<Face){
            if(f.selecting && stage && glassMailbox((BYTE*)f.room-1024)->since!=stage){abort();return;}
            if(state==1){
                if(epoch && epoch!=episode){abort();return;}
                epoch=episode;seen=f.now;
            }
            if(state>=2){
                if(!epoch || epoch!=episode || phase!=Opening){abort();return;}
                phase=Face;face=state;since=f.now;
                out.pulse(hand,.54f);
            }else if((!epoch && f.now-tossed>5500) || (epoch && f.now-seen>1300) ||
                     (phase==Opening && f.now-since>4000)){abort();return;}
        }
        if(phase==Sent || phase==Flying){
            auto c=airborne(f.now);
            float t=float(f.now-tossed)*.001f;
            float angle=5.2f*t+8.f*(1-expf(-6*t));
            auto x=axis.view(f.q);
            auto z=(normal*cosf(angle)+axis.cross(normal)*sinf(angle)).view(f.q);
            bool withinReach=false;
            for(int h:{hand,1-hand}){
                auto& b=f.hands[h];
                if(!b.valid || !close(pin(b,h,true),c,.093f) || t<.27f || phase!=Flying)continue;
                withinReach=true;
                if(edge[h]){
                    hand=h;phase=Closed;since=f.now;out.pulse(h,.63f);out.pose[h]=11;
                    label(pin(b,h,true),35,44);return;
                }
            }
            if(a.valid)out.pose[hand]=a.grip?11:12;
            draw.prop(9,f.view(c),x,z.cross(x),z,1,withinReach);
            label(c,a.grip?33:34,44);return;
        }
        auto c=pin(a,hand,true);
        if(phase==Closed){
            out.pose[hand]=a.grip?11:12;
            // Both opening the fingers AND turning palm-up are deliberate.
            // Reclosing, B and a stale widget invalidate the final dwell.
            if(a.grip || palmNormal(a,hand).y<.52f || !epoch || state!=1){
                opened=0;label(c,!epoch?41:a.grip?35:43,44);return;
            }
            if(!opened)opened=f.now;
            if(f.now-opened<ConfirmMs){
                auto mark=f.view(c)+RoomPoint{0,.080f,0};
                draw.revealProgress(mark,float(f.now-opened)/ConfirmMs);
                draw.label(mark+RoomPoint{0,-.03f,0},44,.093f,false,0);
                return;
            }
            box->confirm(epoch,f.room->center,f.now);
            phase=Opening;since=f.now;out.pulse(hand,.33f);
        }
        out.pose[hand]=12;
        if(phase==Opening){label(c,41);return;}
        if(a.grip || f.now-since>2250){reset(f.room);return;}
        RoomPoint x,y,z;axes(f,a,hand,face==3,x,y,z);
        draw.prop(9,f.view(c),x,y,z,1,true);
    }
};
