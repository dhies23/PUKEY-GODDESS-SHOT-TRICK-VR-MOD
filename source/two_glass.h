#pragma once
// The native card opens RunSkill before the two WaitSelectGlass stages.
// Grip each physical cup independently. Only the overlap of both holds
// authorizes the pair. The game still requires one validated click per stage.
struct TwoGlass {
    enum Phase { Idle, Opening, Holding, Aiming, Sent, Next, Finishing } phase=Idle;
    DWORD id[2]={},reserved[2]={},initialCount=0;
    int conflictHand=-1;
    void suspend(int h){
        if(id[h])reserved[h]=id[h];
        id[h]=0;overlap=0;
    }
    void suspendBoth(){
        suspend(0);suspend(1);conflictHand=-1;
    }
    ULONGLONG started=0,stage=0,since=0,settled=0,overlap=0;
    LONG serial=0;
    int hand=0;
    bool retried=false,retryAfterAck=false,leftCards=false,taken=false;
    ULONGLONG closed=0;
    // Once both grips have committed, ordinary single-glass input must stay
    // suspended through both picks, including the animation between them.
    bool committed()const{return phase>=Aiming;}
    float scale[2]={1,1};
    RoomPoint localUp[2]={{0,1,0},{0,1,0}};

    void reset(SpatialControl* room){
        if(room && phase==Sent && liftRequest(room)->seq==serial && *liftAcknowledged(room)!=serial)
            liftRequest(room)->send(0,0,0,*touchBus(room),0);
        *this={};
    }
    void begin(ULONGLONG now){
        *this={};phase=Opening;started=since=now;
    }
    static int find(const NearTarget* a,unsigned count,DWORD key){
        for(unsigned i=0;i<count;i++)if(a[i].id==key && a[i].point.z<-.05f)return i;
        return -1;
    }
    template<class Draw> void update(const Input& f,Output& out,Draw& draw){
        out.capture=out.hideRay=true;
        auto room=f.room;
        auto m=glassMailbox((BYTE*)room-1024);
        auto bus=touchBus(room);
        if(f.back || f.ui.itemPage || f.ui.story || f.ui.exploring || f.ui.checkPage ||
           f.ui.palmOnly || f.ui.choice[0] || f.ui.choice[1] || f.kind==RayPickup ||
           f.kind==RayInspect || (leftCards && f.ui.cardPage) ||
           (phase==Opening && f.now-started>12000)){
            reset(room);return;
        }
        if(committed() && f.now-since>10000){
            // Do not carry a stalled request into an unrelated turn.
            reset(room);out.cancelled=true;return;
        }
        if(f.ui.skill || f.selecting)leftCards=true;
        if(phase==Opening && !leftCards && f.ui.cardPage && f.now-started>1600){
            reset(room);out.cancelled=true;return;
        }
        const LONG seq=m->seq;
        MemoryBarrier();
        const auto current=m->since;
        const auto tick=m->tick;
        const auto sample=m->value;
        const auto receipt=m->receipt;
        MemoryBarrier();
        const bool fresh=!(seq&1) && seq==m->seq && tick && tick<=f.now+16 && tick+130>f.now;
        const bool selecting=f.selecting && f.kind==RayGlass && fresh &&
            current && current>=started && tick>=current && sample.ray()==RayGlass;
        NearTarget points[5]={};
        unsigned count=selecting?readNearTargets(room,points,f.now):0;
        if(seq!=m->seq){overlap=settled=0;return;}

        if(phase==Opening){
            if(!selecting || count<2 || sample.count<2 || (f.ui.skill&SkillSkip))return;
            initialCount=sample.count;
            stage=current;since=f.now;phase=Holding;
        }
        const bool checked=serial && fresh && receipt.serial==serial && liftRequest(room)->seq==serial;
        if(checked && receipt.taken)taken=true;
        const bool delivered=serial && *liftAcknowledged(room)==serial;
        const bool second=selecting && current>stage && sample.count+1==initialCount &&
            (taken || (!checked && sample.count==count)) && find(points,count,id[0])<0 && find(points,count,id[1])>=0;
        if(phase==Sent || (phase==Aiming && retried)){
            // A late delivery or native acceptance can race the retry aim.
            const bool retryPageGone=phase==Aiming && retryAfterAck && fresh && current!=stage;
            if(taken || retryPageGone || (delivered && (phase==Sent || !retryAfterAck))){
                phase=hand?Finishing:Next;since=f.now;settled=0;
            }else if(phase==Sent && f.now-since>360 && !retried && selecting && current==stage &&
                     liftRequest(room)->seq==serial){
                retried=true;phase=Aiming;settled=0;
            }
        }
        if(phase==Next && second){
            hand=1;phase=Aiming;stage=current;since=f.now;settled=0;
            serial=0;retried=retryAfterAck=taken=false;
        }
        if(phase==Finishing){
            // Never infer a closed native chooser from a lost ray, tracking,
            // stick cooldown or one empty frame between two Draw publications.
            if(fresh && !current && !sample.count && room->supported==RayOff && f.kind==RayOff){
                if(!closed)closed=tick;
                if(tick>=closed+160){
                    out.pulse(0,.5f);out.pulse(1,.5f);
                    reset(room);return;
                }
            }else closed=0;
        }
        if(phase==Next || phase==Finishing){
            // Window delivery alone cannot prove that UE consumed a click.
            // Only retry a positively unselected glass on the very same live
            // page. Require a new ray hit below. Never replay the card.
            if(retried || taken || !delivered || f.now-since<1500 || !checked ||
               !selecting || current!=stage || sample.count!=initialCount-hand ||
               count!=sample.count || find(points,count,id[hand])<0)return;
            retried=retryAfterAck=true;phase=Aiming;settled=0;
        }
        if(phase==Aiming && hand && !retried && second){
            // The first actor can be marked taken before the second page
            // really opens. Reacquire the same remaining target after the gap.
            stage=current;settled=0;
        }
        DeskGlassFrame desk={};
        bool haveDesk=deskGlassBus(room)->read(desk,f.now);
        int conflict=-1;
        if(phase==Holding){
            if(!selecting || current!=stage || count<2){
                suspendBoth();
                if(selecting && current!=stage){reset(room);return;}
                if(f.now-since>1800)reset(room);
                return;
            }
            since=f.now;
            for(int h=0;h<2;h++){
                auto& a=f.hands[h];
                // If tracking or a desk update drops out, a closed hand
                // may only reattach to the same glass. No silent retarget.
                if(!a.valid || (id[h] && find(points,count,id[h])<0))suspend(h);
                if(a.valid && !a.grip){
                    if(id[h])overlap=0;
                    reserved[h]=id[h]=0;
                }
            }
            for(int h=0;h<2;h++){
                auto& a=f.hands[h];
                if(!a.valid || id[h])continue;
                const auto grasp=f.view(a.grasp(h));
                float best=.105f*.105f;
                DWORD candidate=0;float size=1.f;
                for(unsigned j=0;j<count;j++){
                    auto point=points[j].point;
                    if(point.z>=-.05f)continue;
                    float s=1.f;
                    if(haveDesk)for(unsigned k=0;k<desk.count;k++)if(desk.id[k]==points[j].id){
                        point=desk.point[k];s=desk.scale;break;
                    }
                    float d=length2(delta(grasp,point));
                    if(d<best){best=d;candidate=points[j].id;size=s;}
                }
                if(reserved[h] && candidate!=reserved[h])candidate=0;
                if(candidate && (candidate==id[1-h] || candidate==reserved[1-h])){
                    if(a.grip)conflict=h;
                    candidate=0;
                }
                if(h)out.highlight=candidate;else out.marked=candidate;
                if(candidate && a.grip){
                    id[h]=candidate;reserved[h]=0;scale[h]=size;
                    localUp[h]={a.x.y,a.y.y,a.z.y};
                    out.pulse(h,.32f);
                }
            }
            if(conflict>=0 && conflictHand!=conflict)out.pulse(conflict,.14f);
            conflictHand=conflict;
            if(!id[0] || !id[1] || id[0]==id[1])overlap=0;
            else if(!overlap)overlap=f.now;
            else if(f.now-overlap>=100){
                phase=Aiming;since=f.now;
                out.pulse(0,.55f);out.pulse(1,.55f);
            }
        }
        RoomPoint label[2]={};
        for(int h=0;h<2;h++){
            const auto& a=f.hands[h];
            if(!a.valid)continue;
            auto pos=f.view(a.grasp(h));
            if(id[h] && a.grip){
                auto u=localUp[h];
                auto up=a.x*u.x+a.y*u.y+a.z*u.z;
                auto side=up.cross(a.z);
                if(length2(side)<.0001f)side=up.cross(a.x);
                auto x=unitRoom(side).view(f.q),y=up.view(f.q);
                out.pose[h]=1;out.cup[h]=id[h];
                out.grip[h].fit(h,1,pos,x*scale[h],y*scale[h],a.z.view(f.q));
                draw.prop(1,pos,x*scale[h],y*scale[h],x.cross(y)*scale[h],.88f,true);
            }
            pos.z=fminf(pos.z,-.25f);
            label[h]=pos+RoomPoint{0,.109f,0};
        }
        if(phase==Holding){
            bool together=false;
            if(f.hands[0].valid && f.hands[1].valid){
                float s=label[0].z/label[1].z;
                together=fabsf(label[0].x-label[1].x*s)<.071f*(1+s)+.040f*fabsf(1-s) &&
                         fabsf(label[0].y-label[1].y*s)<.021f*(1+s);
            }
            bool paired=id[0] && id[1];
            if(conflict>=0 || together || paired){
                int retry=reserved[0]?(reserved[1]?76:75):reserved[1]?47:0;
                int cue=conflict>=0?72:retry?retry:paired?74:id[0]?18:id[1]?22:73;
                auto at=conflict>=0 && !together?label[conflict]:(label[0]+label[1])*.5f;
                draw.label(at,cue,(cue==73 || cue==76)?.184f:.151f,true,0);
            }else for(int h=0;h<2;h++)if(f.hands[h].valid)
                draw.label(label[h],reserved[h]?(h?47:75):id[h]?67:h?18:22,.130f,true,0);
            return;
        }
        if(phase!=Aiming && phase!=Sent)return;
        if(!selecting || current!=stage){settled=0;return;}
        if(phase==Aiming && retried && (liftRequest(room)->seq!=serial ||
           (delivered && (!checked || receipt.taken || count!=sample.count || sample.count!=initialCount-hand)))){
            settled=0;return;
        }
        auto index=find(points,count,id[hand]);
        if(index<0){settled=0;return;}
        out.rayHand=hand;out.origin={};out.dir=unitRoom(points[index].point);
        if(phase==Sent)return;
        Target hit;
        const bool ok=hit.read(room,RayGlass,f.now) && hit.id==id[hand] && hit.stage==stage &&
            room->enabled==RayGlass && bus->rayHand==DWORD(hand+1) &&
            bus->rayTime>bus->raySince && bus->rayTime>stage && bus->rayTime>since && f.now-bus->rayTime<100;
        if(!ok){settled=0;return;}
        if(!settled)settled=f.now;
        if(f.now-stage<550 || f.now-settled<105 || m->seq!=seq)return;
        if(retried && !retryAfterAck && *liftAcknowledged(room)==serial)return;
        auto request=liftRequest(room);
        request->send(id[hand],f.now,stage,*bus,RayGlass);
        serial=request->seq;phase=Sent;since=f.now;
    }
};
