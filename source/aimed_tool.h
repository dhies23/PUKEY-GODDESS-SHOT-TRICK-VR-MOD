#pragma once
// Use the same eye-local frame for the card ray, prop contacts and desk glasses.
struct AimedTool {
    enum Phase { Idle,Card,Aiming,Sent,Result } phase=Idle;
    int hand=0;
    unsigned skill=0;
    DWORD target=0;
    LONG serial=0;
    DWORD retryBack=0;
    ULONGLONG touched=0,stroke=0,lostHands=0;
    float extreme=0,previousY=0,impact=1;
    bool placed=false,apart=false;
    ULONGLONG started=0,since=0,stage=0,settled=0;
    static bool uses(unsigned n){return n==1 || n==4 || n==6;}
    static DWORD contact(const Input& f,RoomPoint tip,float radius,DWORD exclude=0){
        DeskGlassFrame desk={};
        if(!deskGlassBus(f.room)->read(desk,f.now))return 0;
        DWORD id=0;float best=1;
        for(unsigned i=0;i<desk.count;i++){
            if(!desk.id[i] || desk.id[i]==exclude)continue;
            const auto c=desk.point[i];
            if(!(c.z<-.05f && length2(c)<4))continue;
            auto d=delta(tip,c);
            auto up=desk.up;
            if(length2(up)<.5f)up={0,1,0};
            float y=dotRoom(d,up),half=.04f*desk.scale;
            float t=fminf(1.f,fmaxf(0.f,.5f+.5f*y/half));
            float r=(.018f+.008f*t)*desk.scale+radius;
            float dy=fmaxf(0.f,fabsf(y)-half);
            float distance=length2(d+up*(-y))/(r*r)+dy*dy/(radius*radius);
            if(distance<best){id=desk.id[i];best=distance;}
        }
        return id;
    }
    struct Pose {RoomPoint c,x,y,z,tip;float r;};
    static Pose pose(const Input& f,int h,unsigned n){
        auto& a=f.hands[h];
        auto c=f.view(a.grasp(h)),x=a.x.view(f.q),y=a.y.view(f.q),z=a.z.view(f.q);
        if(n==4){
            auto up=RoomPoint{0,1,0}.view(f.q);
            auto side=up.cross({0,0,1});
            side=length2(side)>.001f?unitRoom(side):RoomPoint{1,0,0};
            c=c+up*.032f;
            return {c,side,up,side.cross(up),c+up*(-.050f),.041f};
        }
        if(n==1 || n==5 || n==6){
            auto side=RoomPoint{0,1,0}.cross(a.z);
            if(length2(side)<.01f)side={1,0,0};
            x=unitRoom(side).view(f.q);y=RoomPoint{0,1,0}.view(f.q);z=x.cross(y);
        }
        if(n==1){
            c=c+y*.032f;
            return {c,x*1.32f,y*1.32f,z*1.32f,c+y*.031f+x*(-.0132f),.028f};
        }
        if(n==6){
            // Blender +Y runs up the handle, +X along the double-faced head.
            // The fist holds the lower shaft. Tilt the shaft away over the
            // table with a small inward cant. Follow wrist pitch through the
            // stroke, keeping the lower cap pointed towards the glass.
            const auto reach=unitRoom(z*(-1.f)+x*(h?-.245f:.245f));
            const float elevation=.47f-.29f*fmaxf(-.66f,fminf(.85f,a.z.y));
            const auto shaft=reach*cosf(elevation)+y*sinf(elevation);
            const auto strike=reach*sinf(elevation)+y*(-cosf(elevation));
            c=c+shaft*.044f;
            // Model end cap at X=52 mm, Y=65 mm in tools_model.py.
            return {c,strike,shaft,strike.cross(shaft),c+shaft*.065f+strike*.052f,.0213f};
        }
        if(n==5){c=c+y*(-.047f);return {c,x,y,z,c+y*(-.032f),.043f};}
        return {c,x,y,z,c+y*.033f,.037f};
    }
    template<class Draw> static void render(const Input& f,int h,unsigned n,Output& out,Draw& draw,Pose p,bool active){
        out.pose[h]=Motion::prop(n);
        float fill=n==1?.90f+.095f*sinf(float(f.now%10000)*.046f):1.f;
        out.grip[h].fit(h,out.pose[h],p.c,p.x,p.y,f.hands[h].z.view(f.q));
        draw.prop(out.pose[h],p.c,p.x,p.y,p.z,fill,active);
    }
    void reset(SpatialControl* room){
        if(room && phase==Sent && liftRequest(room)->seq==serial && *liftAcknowledged(room)!=serial)
            liftRequest(room)->send(0,0,0,*touchBus(room),0);
        *this={};
    }
    template<class Draw> bool touch(const Input& f,int h,unsigned n,Motion& move,bool trigger,Output& out,Draw& draw){
        auto p=pose(f,h,n);
        auto& a=f.hands[h];
        DWORD hit=0;
        bool allow=f.now!=move.grabbed && f.tapReady;
        bool gesture=false;
        if(n==4){
            // The feet settle above a live rim. After placing, neither turning
            // the head nor moving the hands changes the chosen glass.
            DeskGlassFrame d={};
            if(deskGlassBus(f.room)->read(d,f.now)){
                if(!placed && f.now>move.grabbed)hit=contact(f,p.tip,p.r);
                if(placed)hit=target;
                auto up=length2(d.up)>.5f?unitRoom(d.up):RoomPoint{0,1,0};
                bool found=false;
                for(unsigned i=0;i<d.count && hit;i++)if(d.id[i]==hit){
                    if(!placed && dotRoom(delta(p.tip,d.point[i]),up)<-.006f)break;
                    if(!placed){placed=true;touched=f.now;}
                    found=true;
                    p.c=d.point[i]+up*(.040f*d.scale+.065f+.002f*sinf(float(f.now-touched)*.005f));
                    break;
                }
                if(!found)hit=0;
            }
            if(placed && !hit){
                out.cancelled=true;return false;
            }
            if(placed){
                auto& b=f.hands[1-h];
                // Joined controllers can briefly occlude one another.
                // Keep a placed doll over the same live rim, but discard
                // all progress until two fresh separated poses are seen.
                if(lostHands && f.now-lostHands>=180){out.cancelled=true;return false;}
                if(!a.valid || !b.valid){
                    if(!lostHands)lostHands=f.now;
                    apart=false;move.contact=0;
                }else{
                    lostHands=0;
                    bool together=close(a.grasp(h),b.grasp(1-h),.16f);
                    if(!together){apart=true;move.contact=0;}
                    if(together && apart && !move.contact)move.contact=f.now;
                    gesture=move.contact && f.now-move.contact>=240;
                }
            }
        }else hit=contact(f,p.tip,p.r);
        if(hit!=target && hit)out.pulse(h,.24f);
        target=hit;out.highlight=hit;
        if(n==1)gesture=trigger;
        const float faceY=n==6?f.world(p.tip).y:0.f;
        if(n==6){
            if(!stroke || faceY>extreme || f.now-stroke>720){stroke=f.now;extreme=faceY;}
            gesture=extreme-faceY>.075f && previousY>faceY+.001f;
            if(faceY>previousY+.015f){stroke=f.now;extreme=faceY;gesture=false;}
            previousY=faceY;
        }
        bool fired=allow && hit && gesture;
        if(placed)draw.prop(Motion::prop(4),p.c,p.x,p.y,p.z,1.f,true);
        else render(f,h,n,out,draw,p,fired);
        if(fired){
            if(n==6)impact=fminf(1.15f,.70f+2.3f*(extreme-faceY));
            hand=h;skill=n;started=since=f.now;phase=Card;
            out.pulse(h,.58f);
            return true;
        }
        // A deliberate post-placement gesture is required. Do not ask
        // players to join hands that were already touching on placement.
        int label=n==4?(!placed?66:!apart?68:24):hit?20+n:45;
        if(placed){
            // Below the floating doll is the glass. Keep both prompts on
            // one line clear of its rim, even before the seat is tracked.
            draw.label(p.c+RoomPoint{-.057f,.084f,0},label,.137f,true,0);
            draw.label(p.c+RoomPoint{.074f,.084f,0},36,.103f,false,0);
        }else{
            draw.label(p.c+RoomPoint{0,.084f,0},label,.137f,true,0);
            draw.label(p.c+RoomPoint{0,n==4?-.113f:-.077f,0},9,.103f,false,0);
        }
        return false;
    }
    // Player consent and IDs are fixed BEFORE the card tap. Only bridge the
    // corresponding native selection. A release, a new aim, or a stale cursor
    // cannot retarget it. Do not replay or fall through to a normal drink.
    template<class Draw> void update(const Input& f,Output& out,Draw& draw){
        out.capture=true;
        const auto& a=f.hands[hand];
        auto bus=touchBus(f.room);
        auto mail=glassMailbox((BYTE*)f.room-1024);
        if(f.back || (f.ui.skill & SkillSkip) || f.ui.checkPage || f.ui.story || f.ui.itemPage || f.ui.exploring || f.kind==RayPickup ||
           f.ui.choice[0] || f.ui.choice[1] || f.now-started>6000){reset(f.room);return;}
        if(phase==Sent && *liftAcknowledged(f.room)==serial){
            phase=Result;since=f.now;
        }
        if(phase==Sent && f.now-since>380){reset(f.room);return;}
        bool selecting=f.selecting && f.kind==RayGlass && mail->since;
        unsigned back=f.ui.standaloneBack;
        DWORD chooser=back && back<=f.ui.count && back<=_countof(f.ui.buttons) && f.canTouch &&
                      !f.ui.skill && !f.ui.cardPage?f.ui.buttons[back-1].id:0;
        if(retryBack && (retryBack!=chooser || !selecting || stage!=mail->since))retryBack=0;
        if(phase==Result){
            if(!selecting || stage!=mail->since){
                out.pulse(hand,.43f);reset(f.room);return;
            }else if(f.now-since>1450){
                reset(f.room);return;
            }
        }
        if(skill==4 && placed){
            DeskGlassFrame d={};
            if(deskGlassBus(f.room)->read(d,f.now))for(unsigned i=0;i<d.count;++i)if(d.id[i]==target){
                auto p=pose(f,hand,4);
                draw.prop(Motion::prop(4),d.point[i]+d.up*(.040f*d.scale+.065f),p.x,p.y,p.z,1.f,true);
            }
        }else if(a.valid && a.grip)render(f,hand,skill,out,draw,pose(f,hand,skill),true);
        out.highlight=target;
        if(phase==Card && selecting && mail->since>=started){
            stage=mail->since;phase=Aiming;since=f.now;
        }
        if(phase==Card){
            // A locked/under-level card can ignore the game's Use command.
            // Return control promptly, never carry its IDs into a later turn.
            if(f.ui.cardPage && f.now-started>=1250){
                reset(f.room);out.cancelled=true;out.highlight=out.marked=0;
            }
            return;
        }
        if(!selecting || mail->since!=stage){
            if(phase==Aiming)reset(f.room);
            return;
        }
        auto age=f.now-stage;
        // Let the controller-to-mouse switch finish before reacquiring the
        // collider. This does not require a second physical input.
        if(phase==Aiming && age>=285 && age<550){settled=0;return;}
        NearTarget targets[5];
        unsigned n=readNearTargets(f.room,targets,f.now);
        bool found=false;
        for(unsigned i=0;i<n;i++)if(targets[i].id==target && length2(targets[i].point)>.0004f){
            found=true;
            out.rayHand=hand;out.origin={};out.dir=unitRoom(targets[i].point);out.hideRay=true;
            Target valid;
            bool ok=valid.read(f.room,RayGlass,f.now) && valid.stage==stage && valid.id==target &&
                f.room->enabled==RayGlass && bus->rayHand==DWORD(hand+1) && bus->rayTime>since &&
                bus->rayTime>bus->raySince && bus->rayTime>stage && f.now-bus->rayTime<100;
            if(!ok)settled=0;
            else if(!settled)settled=f.now;
            auto request=liftRequest(f.room);
            // The helper acknowledges delivery to the window. A still-open
            // native chooser can ignore that click during its entrance. Only
            // retry once on this exact single-target page, never replay a card.
            if(phase==Result && f.now>since && (!ok || request->seq!=serial || *liftAcknowledged(f.room)!=serial))retryBack=0;
            bool firstSend=phase==Aiming && age>=920;
            bool retry=phase==Result && retryBack && f.now-since>=830;
            if(ok && (firstSend || retry) && f.now-settled>=220){
                retryBack=firstSend?chooser:0;
                request->send(target,f.now,stage,*bus,RayGlass);
                phase=Sent;since=f.now;serial=request->seq;
            }
            break;
        }
        if(!found){settled=0;retryBack=0;}
    }
};
