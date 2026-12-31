#pragma once
#include "table_bus.h"
#include "near_targets.h"
#include "coin_pose.h"
#include "desk_glass.h"
#include "tool_grip.h"

namespace TablePlay {
// The user's grip owns the final decision. Prop animation lengths are independent.
constexpr unsigned ConfirmMs=500;
inline float length2(RoomPoint v){return dotRoom(v,v);}
inline RoomPoint delta(RoomPoint a,RoomPoint b){return a+b*(-1);}
inline bool close(RoomPoint a,RoomPoint b,float r){return length2(delta(a,b))<r*r;}
struct Hand {
    bool valid=false,grip=false,trigger=false;
    RoomPoint p={},x={1,0,0},y={0,1,0},z={0,0,1};
    bool triggerHeld=false; // Physical level. trigger is a single-frame edge.
    RoomPoint grasp(int h)const{return p+x*(h?-.036f:.036f)+y*(-.016f)+z*(-.033f);}
    RoomPoint tip()const{return p+z*(-.097f);}
};
struct Input {
    ULONGLONG now;
    SpatialControl* room;
    bool enabled,canTouch,selecting;
    LONG kind;
    DWORD geometry;
    const UiLayout& ui;
    RoomBoard anchor;
    float aspect;
    RoomPoint head;
    const float* q;
    Hand hands[2];
    bool back=false,tapReady=true;
    // Only the sandboxed single-card practice scene spawns a tool at the hand.
    bool practiceCard=false;
    // Simple has no squeeze. During overflow the right hand still points,
    // the left Select edge toggles the pointed card and right Select submits.
    bool simpleDiscard(){
        if(!ui.cardPage || !ui.battle || !ui.handInfo().discard)return false;
        hands[1].grip=hands[1].valid && hands[0].valid && hands[0].trigger;
        return true;
    }
    RoomPoint view(RoomPoint v)const{return delta(v,head).view(q);}
    RoomPoint world(RoomPoint v)const{
        float inverse[]={-q[0],-q[1],-q[2],q[3]};
        return head+v.view(inverse);
    }
};
struct Target {
    DWORD id=0;ULONGLONG stage=0;
    bool read(SpatialControl* room,LONG kind,ULONGLONG now){
        auto m=(GlassMailbox*)((BYTE*)room+2832);
        LONG s=m->seq;MemoryBarrier();
        auto v=m->value;auto time=m->tick;stage=m->since;id=v.selected;
        MemoryBarrier();
        return !(s&1) && s==m->seq && stage && stage<=time && now-time<110 && v.count<=32 &&
               v.ray()==kind && !v.mode && id && room->hovered;
    }
};
struct Deck {
    const UiRect* a[12]={};
    int n=0;
    void build(const UiLayout& ui){
        for(unsigned j=0;j<ui.count;j++)if(ui.card[j]){
            if(n>=12){n=0;return;}
            const auto& b=ui.buttons[j];int i=n++;
            while(i>0 && a[i-1]->l+a[i-1]->r>b.l+b.r){a[i]=a[i-1];--i;}
            a[i]=&b;
        }
    }
    int find(unsigned id)const{
        for(int i=0;i<n;i++)if(a[i]->id==id)return i;
        return -1;
    }
    static UiHit hit(const UiRect& b){return {b.id,(b.l+b.r)*.5f,(b.t+b.b)*.5f};}
};
struct CardTurn {
    RoomPoint side={},up={};
    // A comfortable quarter-turn of the wrist reveals the printed back.
    // Use the same pivot and orientation for drawing and picking in the fan.
    void axes(const Hand& a,RoomPoint& x,RoomPoint& z)const{
        float roll=atan2f(dotRoom(a.x,up),dotRoom(a.x,side));
        float t=fmaxf(-3.141593f,fminf(3.141593f,2*roll));
        x={cosf(t),0,-sinf(t)};z={sinf(t),0,cosf(t)};
    }
};
struct Motion {
    RoomPoint start={},up={},side={},launch={};
    CardTurn turn;
    ULONGLONG grabbed=0,began=0,contact=0,peak=0,activated=0;
    float swing=0,spread=0;
    bool lifted=false,paired=false,praying=false,departed=false;
    void begin(const Hand& a,ULONGLONG now){
        *this={};start=a.p;turn={a.x,a.y};grabbed=began=now;
    }
    static int prop(unsigned skill){
        static const int tools[]={2,5,2,3,42,4,8,6,9,2,10};
        return skill<=10?tools[skill]:2;
    }
    static unsigned duration(unsigned skill){
        // The bell and prayer already give feedback during the gesture.
        static const unsigned ms[]={0,480,140,155,0,0,175,230,0,240,320};
        return skill<=10?ms[skill]:0;
    }
    // The virtual tool extends past the controller. Finish well before the
    // controllers meet, and measure travel of the tool hand, not the target.
    static RoomPoint palmGoal(const Hand& b,unsigned n){
        return b.grasp(0)+b.z*(n==7?.055f:0.f);
    }
    static RoomPoint downAxis(const Hand& a,const Hand& b,unsigned n){
        // Cant the shaft towards the simulated left palm, clear of the cuff.
        // Approach vertical smoothly when the grip is directly above its goal.
        auto side=delta(palmGoal(b,n),a.grasp(1));
        side.y=0;
        float slope=fminf(5.f,.72f/sqrtf(fmaxf(.0001f,length2(side))));
        return unitRoom(RoomPoint{0,-1,0}+side*slope);
    }
    static float shaftScale(unsigned n){return n==7?2.f:1.14f;}
    static float shaftOffset(unsigned n){return n==7?.024f:.054f;}
    static RoomPoint shaftTip(const Hand& a,const Hand& b,int h,unsigned n){
        float reach=shaftOffset(n)+shaftScale(n)*(n==7?.035f:.082f);
        return a.grasp(h)+downAxis(a,b,n)*reach;
    }
    bool palmStroke(const Input& f,int h,unsigned n){
        auto& a=f.hands[h];auto& b=f.hands[0];
        if(h!=1 || !b.valid){peak=0;return false;}
        auto d=delta(a.grasp(h),palmGoal(b,n));
        auto tip=delta(shaftTip(a,b,h,n),palmGoal(b,n));
        auto side=RoomPoint{tip.x,0,tip.z};
        if(length2(side)>.115f*.115f || d.y<.07f){peak=0;return false;}
        if(!peak || a.p.y>swing || f.now-peak>800){
            peak=f.now;swing=a.p.y;spread=d.y;
        }
        // Safety gap between controllers, even at full virtual penetration.
        return spread>.23f && tip.y<=(n==7?.105f:.068f) && spread-d.y>.055f &&
               length2(side)<.080f*.080f && swing-a.p.y>.071f;
    }
    bool update(const Input& f,int h,unsigned skill){
        auto& a=f.hands[h];auto& b=f.hands[1-h];
        auto p=a.grasp(h);
        const bool alreadyLifted=lifted;
        if(!lifted){
            // Twisting the wrist moves the offset pinch point even when
            // the controller stays still. Only translation draws the card.
            if(!close(a.p,start,.072f) && f.now-began>=65){
                lifted=true;start=p;began=f.now;up=a.y;side=a.x;
            }
            // A pull already in progress when drawing must never arm a use.
            if(!lifted || skill!=2)return false;
        }
        if(f.ui.battle && (skill==3 || skill==7))return palmStroke(f,h,skill);
        if(f.ui.battle && skill==5){
            // Measure the bell mouth, not headset motion. One excursion and
            // reversal within a beat, with no requirement to touch a glass.
            float x=dotRoom(delta(p,start)+delta(up,a.y)*.085f,side);
            if(f.now-began>760){began=f.now;start=p;up=a.y;peak=0;return false;}
            if(!peak){
                if(fabsf(x)>.033f){peak=f.now;swing=x;}
                return false;
            }
            float sign=swing>0?1.f:-1.f;
            if(sign*x>sign*swing)swing=x;
            return f.now-peak>=24 && sign*(swing-x)>.047f;
        }
        if(f.ui.battle && skill==10){
            if(a.p.y<spread || !peak){spread=a.p.y;peak=f.now;}
            return a.trigger && a.p.y-spread>.10f && a.z.view(f.q).z>.75f;
        }
        if(!f.ui.battle && a.trigger && alreadyLifted)return true;
        auto v=delta(p,start);
        if(skill==2){
            if(!b.valid || !b.grip){contact=0;return false;}
            float d=sqrtf(length2(delta(p,b.grasp(1-h))));
            if(!contact){spread=d;contact=f.now;}
            spread=fminf(d,spread);
            return d>.15f && d-spread>.09f && f.now-contact>=65;
        }
        if(f.now-began<65)return false;
        if((!skill || skill==3 || skill==6 || skill==7 || skill==8 || skill==10) && f.now-began>=900){
            start=p;began=f.now;v={};
        }
        auto atFace=[&](){
            auto r=f.view(p);
            return r.z<-.045f && close(r,{0,-.075f,-.11f},.14f);
        };
        switch(skill){
        case 0: return fabsf(v.view(f.q).x)>.105f;
        case 1: return dotRoom(a.y,up)<.72f && a.y.y>.45f;
        case 3: case 6: case 7: return v.y<-.105f && f.now-began<900;
        case 4: {
            bool prayer=b.valid && close(p,b.grasp(1-h),.125f);
            if(!prayer)contact=0;
            if(prayer && !contact)contact=f.now;
            return contact && f.now-contact>=240;
        }
        case 5: {
            float dx=dotRoom(v,side)+.09f*dotRoom(a.y,side);
            if(!peak || f.now-peak>680){
                if(fabsf(dx)>.045f){swing=dx;peak=f.now;}
                else peak=0;
            }else if(dx*swing<0 && fabsf(dx-swing)>.095f)return true;
            return false;
        }
        case 10: return v.y>.10f && a.z.view(f.q).z>.75f;
        case 8: return length2(v)>.045f*.045f; // present the coin before choosing a glass
        case 9: return atFace() && length2(v)>.0036f;
        default: return false;
        }
    }
};
struct Hold {
    enum State { Free,Seeking,Locked,Sent,Carried } state=Free;
    unsigned id=0;
    LONG kind=0,serial=0;
    ULONGLONG stage=0,began=0,drink=0,lost=0,raised=0,confirmed=0;
    RoomPoint start={},origin={},dir={};
    RoomPoint localUp={0,1,0};
    float fill=1,scale=1;
    bool pending()const{return state>=Seeking && state<=Sent;}
};
struct Output {
    int focusHand=-1,rayHand=-1;
    bool capture=false,hideRay=false,cancelled=false;
    DWORD highlight=0,marked=0,broken=0,cup[2]={};
    UiHit focus={},tap={};
    RoomPoint origin={},dir={};
    int pose[2]={};float buzz[2]={};
    ToolGrip grip[2];
    void pulse(int h,float strength){buzz[h]=fmaxf(buzz[h],strength);}
    void point(int h,const UiRect& b){focus=Deck::hit(b);focusHand=h;}
    void press(int h,const UiRect& b){
        point(h,b);tap=focus;capture=true;pulse(h,.55f);
    }
};
#include "two_glass.h"
#include "aimed_tool.h"
#include "coin_play.h"
// The shards stay on the felt while the native card and target are being
// acknowledged. Losing the card before acknowledgement restores the cup.
struct Breakage {
    DWORD id=0;
    ULONGLONG began=0,accepted=0;
    RoomPoint origin={},right={},up={};
    float scale=0,impact=1;
    void start(const Input& f,const AimedTool& tool){
        DeskGlassFrame d={};
        if(!deskGlassBus(f.room)->read(d,f.now))return;
        for(unsigned i=0;i<d.count;i++)if(d.id[i]==tool.target){
            id=d.id[i];began=f.now;accepted=0;impact=tool.impact;
            origin=f.world(d.point[i]);scale=d.scale;
            up=length2(d.up)>.5f?unitRoom(delta(f.world(d.up),f.head)):RoomPoint{0,1,0};
            auto side=delta(f.world(d.right),f.head);
            side=side+up*(-dotRoom(up,side));
            right=length2(side)>.5f?unitRoom(side):RoomPoint{1,0,0};
            return;
        }
    }
    template<class Draw> void emit(const Input& f,Output& o,Draw& draw){
        if(!id || f.now<began)return;
        o.broken=id;
        if(o.highlight==id)o.highlight=0;
        if(o.marked==id)o.marked=0;
        float age=float(f.now-began)*.001f;
        if(age<2.4f)draw.prop(11,f.view(origin),right.view(f.q)*scale,up.view(f.q)*scale,
            right.cross(up).view(f.q)*scale,age,false,impact);
    }
};
struct Play {
    Breakage broken;
    CoinPlay coin;
    AimedTool tool;
    TwoGlass two;
    bool was[2]={true,true},pulled[2]={},palmConflict=false;
    ULONGLONG last=0,lockUntil=0,choiceUntil=0;
    unsigned closingChoice=0;
    int fan=-1,actor=-1;
    DWORD card=0,layout=0,preview=0;
    RoomPoint previewTop={};
    float rise[12]={};
    DWORD riseId[12]={};
    RoomPoint grabStart={};
    CardTurn fanTurn;
    unsigned skill=0,hover=0,cardCode=0;
    DWORD gripPick=0;
    ULONGLONG gripUntil=0,singleStage=0;
    BYTE page=0;
    LONG center=0;
    Motion move;
    Hold held[2];
    int noticeHand=-1,noticeLabel=0;
    ULONGLONG noticeUntil=0;
    bool clink=false;ULONGLONG clinkTime=0;
    bool busy()const{return singleStage || two.phase || tool.phase || coin.phase || actor>=0 || fan>=0 || held[0].state || held[1].state;}
    bool awaitingUse()const{
        return singleStage || (coin.phase && coin.phase<CoinPlay::Opening) || actor>=0 || fan>=0 || held[0].pending() || held[1].pending();
    }
    void clear(SpatialControl* room){
        if(room && (held[0].state==Hold::Sent || held[1].state==Hold::Sent))
            liftRequest(room)->send(0,0,0,*touchBus(room),0);
        if(room && coin.phase)coin.reset(room);
        if(tool.phase)tool.reset(room);
        if(two.phase)two.reset(room);
        *this=Play{};
    }
    void cancel(const Input& f,Output& out,int h){
        out.capture=out.cancelled=true;
        out.focus={};out.focusHand=-1;
        noticeHand=h;noticeLabel=31;noticeUntil=f.now+380;
        if(f.hands[h].valid)out.pulse(h,.12f);
    }
    template<class Draw> void notice(const Input& f,Draw& draw)const{
        if(noticeHand<0 || f.now>=noticeUntil || !f.hands[noticeHand].valid)return;
        auto pos=f.view(f.hands[noticeHand].grasp(noticeHand));
        pos.z=fminf(pos.z,-.30f);pos.y+=.093f;
        draw.label(pos,noticeLabel,.103f,noticeLabel==20,0);
    }
    template<class Draw> static void prompt(Draw& draw,RoomPoint c,int label,ULONGLONG elapsed){
        // Keep both lines legible even for gestures close to the face.
        c.z=fminf(c.z,-.30f);
        c.y=fminf(c.y,-.53f*c.z);
        if(label==19)draw.progress(c,fminf(1.f,float(elapsed)/ConfirmMs));
        else draw.label(c,label,.118f,true,0);
        draw.label(c+RoomPoint{0,-.029f,0},9,.094f,false,0);
    }
    template<class Draw> void choices(const Input& f,Output& out,Draw& draw){
        const auto& ui=f.ui;
        if(!ui.palmOnly && !ui.palmDuel)return;
        if(ui.palmOnly && closingChoice && closingChoice==ui.choice[1] && f.now<choiceUntil){
            out.capture=true;return;
        }
        const bool left=f.hands[0].triggerHeld || f.hands[0].trigger;
        const bool right=f.hands[1].triggerHeld || f.hands[1].trigger;
        if(ui.palmOnly){
            // Releasing only one of two competing pulls must not spend a fee.
            if(left && right)palmConflict=true;
            else if(!left && !right && f.hands[0].valid && f.hands[1].valid)palmConflict=false;
            if(palmConflict)out.capture=true;
        }
        const bool both=ui.palmOnly?palmConflict:f.hands[0].trigger && f.hands[1].trigger;
        for(int h=0;h<2;h++){
            const auto& a=f.hands[h];
            unsigned id=ui.palmOnly?ui.choice[h]:(h?ui.duel:0);
            if(!id || !a.valid)continue;
            // The button follows the hand and reads from either wrist angle.
            auto mid=f.view(a.p+a.y*(-.014f)+a.x*(h?-.018f:.018f));
            mid.z+=.052f;
            if(!h && ui.handInfo().count)mid.y-=.090f;
            bool hot=!both && f.tapReady && f.now>=lockUntil;
            out.pose[h]=12;
            if(ui.palmOnly){
                auto opts=ui.palmOptions();
                draw.choice(mid,h+1,.135f,hot,h?.075f:-.075f,opts.caption[h],opts.fee[h]);
            }else draw.label(mid,3,.119f,hot,.075f);
            if(!a.trigger)continue;
            out.capture=true;
            if(!hot || both || pulled[h] || (ui.palmDuel && a.grip))continue;
            for(unsigned i=0;i<ui.count;i++)if(ui.buttons[i].id==id){
                out.press(h,ui.buttons[i]);lockUntil=f.now+470;
                if(ui.palmOnly && h==1){closingChoice=id;choiceUntil=f.now+1450;}
                break;
            }
        }
    }

    // The progress subsystem already has the deal while BeforeStart buttons
    // are being built. This fan has no clickable IDs, even during a reroll.
    template<class Draw> static void deal(const Input& f,Output& out,Draw& draw){
        if(!f.hands[0].valid || f.ui.checkPage || f.ui.skill || f.ui.story || f.ui.itemPage ||
           f.ui.exploring || f.ui.coveredChoice || f.selecting && f.kind!=RayInspect)return;
        auto info=f.ui.handInfo();
        if(!info.count || info.count>12)return;
        auto c=f.view(f.hands[0].grasp(0));
        out.pose[0]=2;
        out.grip[0].fit(0,2,c+RoomPoint{0,.058f,0},{1,0,0},{0,1,0},{0,0,1});
        for(int i=0;i<info.count;i++){
            float a=(i-.5f*(info.count-1))*fminf(.198f,1.48f/info.count);
            RoomPoint x={cosf(a),-sinf(a),0},y={sinf(a),cosf(a),0};
            auto pos=c+RoomPoint{0,-.092f,.0028f*i}+y*.15f;
            draw.prop(2,pos,x,y,{0,0,1},1.f+info.faces[i],false);
        }
    }
    template<class Draw> void cards(const Input& f,Output& out,Draw& draw,const bool* edge){
        Deck deck;
        if(!f.hands[1].valid || !f.hands[1].grip || f.now>gripUntil)gripPick=0;
        if(f.canTouch && f.ui.cardPage && !f.ui.checkPage && !f.ui.skill)deck.build(f.ui);
        if(!deck.n || (fan>=0 && deck.n>8) ||
           ((fan>=0 || actor>=0) && ((!f.ui.battle && layout!=f.geometry) || page!=f.ui.handPage))){
            fan=actor=-1;card=hover=gripPick=0;return;
        }
        auto& hands=f.hands;
        if(fan>=0 && (!hands[fan].valid || !hands[fan].grip))fan=-1;
        if(actor>=0 && ((!hands[actor].valid && !(tool.placed && skill==4)) || deck.find(card)<0)){
            actor=fan=-1;card=hover=0;return;
        }
        const bool autoFan=f.ui.battle && hands[0].valid && fan<0;
        auto info=f.ui.handInfo();
        const bool discard=info.discard!=0;
        auto start=[&](int h,int i,bool inHand=false){
            unsigned current;
            out.capture=true;
            if(!deckSkills(f.room)->read(deck.a[i]->id,f.now,current) || (inHand && !DeckSkills::face(current))){
                if(!discard && !gripPick && inHand && h==1){
                    gripPick=deck.a[i]->id;gripUntil=f.now+150;page=f.ui.handPage;
                }
                return;
            }
            gripPick=0;
            if(discard || (current&32)){
                // A grip toggles this exact native slot. Never turn a discard
                // into a tool or send a second click on a held grip.
                if(discard && (current&32) && f.tapReady && h==1){
                    out.press(h,*deck.a[i]);lockUntil=f.now+310;
                }
                return;
            }
            actor=h;card=deck.a[i]->id;layout=f.geometry;page=f.ui.handPage;
            cardCode=current;skill=DeckSkills::action(current);
            grabStart=hands[h].p;
            tool={};move.begin(hands[h],f.now);
            if(inHand){
                move.lifted=true;move.start=hands[h].grasp(h);
                move.side=hands[h].x;move.up=hands[h].y;
                if(skill==5){
                    auto right=delta(f.world({1,0,0}),f.head);
                    right.y=0;
                    move.side=length2(right)>.01f?unitRoom(right):RoomPoint{1,0,0};
                }
                if(skill==10){move.spread=hands[h].p.y;move.peak=f.now;}
            }
            out.pulse(h,.32f);
        };
        // With the left controller missing there is no fan to point at.
        // Never fall back to the game's invisible 2D card buttons.
        if(f.ui.battle && !autoFan && actor<0 && !f.practiceCard){
            gripPick=hover=0;fan=-1;
            if(hands[1].grip)out.capture=true;
            return;
        }
        if(actor<0 && fan<0 && !autoFan && f.now>=lockUntil){
            for(int h=0;h<2;h++)if(edge[h]){
                auto& a=hands[h];
                UiHit pick;
                pick.cast(f.ui,f.anchor,f.aspect,a.p,a.z*(-1));
                int i=deck.find(pick.id);
                if(i<0 && f.ui.battle && deck.n==1)i=0;
                if(i>=0){start(h,i,f.ui.battle);break;}
                if(!pick.id && deck.n<=8){
                    fan=h;fanTurn={a.x,a.y};page=f.ui.handPage;layout=f.geometry;out.pulse(h,.17f);break;
                }
            }
        }
        const int holder=autoFan?0:fan;
        if(holder>=0 && (!autoFan || actor<0 || (actor==1 && Motion::prop(skill)==2))){
            if(!autoFan)out.capture=true;
            out.pose[holder]=2;
            int other=1-holder;
            auto center=f.view(hands[holder].grasp(holder));
            RoomPoint right={1,0,0},normal={0,0,1};
            if(!autoFan)fanTurn.axes(hands[holder],right,normal);
            else if(actor<0)out.grip[holder].fit(holder,2,center+RoomPoint{0,.058f,0},right,{0,1,0},normal);
            auto& a=hands[other];
            auto probe=f.view(a.tip()),pinch=f.view(a.grasp(other));
            auto from=f.view(a.p),ray=a.z.view(f.q)*(-1);
            RoomPoint positions[12],xs[12],ys[12];
            float best=1e6f;
            int pick=-1;
            for(int i=0;i<deck.n;i++){
                float angle=(i-.5f*(deck.n-1))*fminf(.198f,1.48f/deck.n);
                RoomPoint x=right*cosf(angle)+RoomPoint{0,-sinf(angle),0};
                RoomPoint y=right*sinf(angle)+RoomPoint{0,cosf(angle),0};
                const DWORD slot=deck.a[i]->id;
                const bool chosen=discard && (info.marked&(1u<<i));
                if(riseId[i]!=slot){riseId[i]=slot;rise[i]=0;}
                RoomPoint c=center+RoomPoint{0,-.092f,0}+normal*(.0028f*i)+y*(.15f+(chosen?.031f:0.f));
                positions[i]=c;xs[i]=x;ys[i]=y;
                if(!a.valid || actor>=0)continue;
                // Hit-test the pose the player just saw, including the animated
                // lift and the printed check. Keep the swept base under a
                // stationary pointer so the rising card cannot unpick itself.
                const float lift=rise[i]*.027f;
                const auto shown=c+y*lift+normal*(rise[i]*.010f);
                auto consider=[&](RoomPoint at,bool contact){
                    auto d=delta(at,shown);
                    float u=fabsf(dotRoom(d,x)),v=dotRoom(d,y),z=dotRoom(d,normal);
                    const float high=chosen?.075f:.055f;
                    // The 10 mm pop towards the viewer must not penalize
                    // a fingertip still on the resting card. Use distance
                    // to the whole swept depth for both gating and ranking.
                    float dz=fmaxf(0.f,fmaxf(z,-z-rise[i]*.010f));
                    if(u>=.036f || v<-.055f-lift || v>high || (contact && dz>.057f))return;
                    // A small lateral dead band prevents rapid haptic chatter
                    // on the seam. It never extends the contact bounds.
                    if(hover==slot)u=fmaxf(0.f,u-.003f);
                    float dv=fmaxf(0.f,fmaxf(-.0475f-lift-v,v-(chosen?.064f:.0475f)));
                    float score=(contact?.68f*dz*dz:.01f)+u*u+dv*dv;
                    if(score<best){pick=i;best=score;}
                };
                consider(probe,true);consider(pinch,true);
                if(autoFan && ray.z<-.12f){
                    float t=(shown.z-from.z)/ray.z;
                    if(t>0 && t<1.4f)consider(from+ray*t,false);
                }
            }
            // Native focus survives the pointer leaving the fan. It is
            // useful for descriptions but cannot authorize a real draw.
            if(pick<0 && f.practiceCard && autoFan && a.valid && actor<0 && !discard && deck.n==1)
                pick=0;
            const bool touching=autoFan && pick>=0 && best<1.f;
            unsigned hot=pick<0 || (autoFan && !touching)?0:deck.a[pick]->id;
            // A delayed face publication only completes a grip that never
            // left this slot. Moving away, even briefly, revokes that intent.
            if(gripPick && (hot!=gripPick || !autoFan || discard || page!=f.ui.handPage))gripPick=0;
            const bool syncing=autoFan && pick>=0 &&
                !DeckSkills::face(deckSkills(f.room)->get(deck.a[pick]->id,f.now));
            if(hot && hot!=hover && !syncing)out.pulse(other,.12f);
            hover=syncing?0:hot;
            if(pick>=0){
                if(!syncing && (!autoFan || touching))out.point(other,*deck.a[pick]);
                const bool retry=autoFan && a.grip && page==f.ui.handPage && gripPick==deck.a[pick]->id;
                if((edge[other] || retry) && f.now>=lockUntil)start(other,pick,autoFan);
            }
            // Validate the held card and grip again below, including on the
            // first frame after the previous native press has debounced.
            const bool pair=actor>=0 && f.ui.battle && skill==2;
            if(pair){out.pose[holder]=0;out.grip[holder]={};}
            if(autoFan && actor<0){
                auto label=center+RoomPoint{0,-.047f,.022f};
                label.z=fminf(-.23f,label.z);
                if(discard){
                    const int remaining=int(info.required)-int(info.selected);
                    int hint=info.ready()?63:remaining>0 && remaining<=12?50+remaining:50;
                    draw.label(label,hint,.192f,true,0);
                }else draw.label(label,syncing?48:a.grip?47:touching?46:71,.141f,touching && !syncing,0);
            }
            for(int i=0;!pair && i<deck.n;i++){
                if(actor>=0 && card==deck.a[i]->id)continue;
                bool chosen=discard && (info.marked&(1u<<i));
                bool raised=pick==i && (!autoFan || touching);
                float blend=last?fminf(1.f,float(f.now-last)/46.f):1.f;
                rise[i]+=((raised?1.f:0.f)-rise[i])*blend;
                auto c=positions[i]+ys[i]*(rise[i]*.027f)+normal*(rise[i]*.010f);
                auto face=DeckSkills::face(deckSkills(f.room)->get(deck.a[i]->id,f.now));
                // No made-up face or anonymous back during a torn publication.
                if(autoFan && !face)continue;
                if(raised && autoFan && actor<0){
                    preview=deck.a[i]->id;
                    previewTop=f.world(c+ys[i]*(chosen?.076f:.052f));
                }
                if(chosen){
                    // One check per raised card. Stacking a second ribbon and
                    // keyboard number used to exhaust the 20-label buffer.
                    draw.label(c+ys[i]*.064f+normal*.003f,70,.020f,true,0);
                }
                draw.prop(2,c,xs[i],ys[i],normal,1.f+face,raised || chosen);
                if(!discard && normal.z>.4f && i<8)draw.label(c+ys[i]*.035f+normal*.003f,10+i,.027f,raised,atan2f(xs[i].y,xs[i].x));
            }
        }
        if(actor<0)return;
        int h=actor;
        auto& a=hands[h];auto& b=hands[1-h];auto& target=*deck.a[deck.find(card)];
        out.capture=true;
        unsigned id=0;
        if(!close(a.p,grabStart,.065f))move.departed=true;
        // Check cancellation first, including on the exact deadline frame.
        if((!a.grip && !tool.placed) || (f.ui.battle && (skill==3 || skill==7) && (h!=1 || !b.valid)) || !deckSkills(f.room)->read(card,f.now,id) || id!=cardCode ||
           f.now-move.grabbed>(f.ui.battle?45000:12000) || (move.activated && move.departed && !(f.ui.battle && (skill==3 || skill==7)) && close(a.p,grabStart,.04f)) ||
           (move.paired && (!b.valid || !b.grip)) ||
           (move.praying && (!b.valid || !close(a.grasp(h),b.grasp(1-h),.17f)))){
            cancel(f,out,h);
            actor=fan=-1;card=hover=0;return;
        }
        out.point(h,target);
        if(f.ui.battle && skill==2){
            if(f.tapReady){
                out.press(h,target);two.begin(f.now);noticeHand=-1;
                actor=fan=-1;card=hover=0;
            }else{
                // The previous tap is still debouncing. Keep a cancellable
                // card preview until the input mailbox can accept a press.
                auto pos=f.view(a.grasp(h))+RoomPoint{0,.038f,0};
                out.pose[h]=2;
                out.grip[h].fit(h,2,pos,{1,0,0},{0,1,0},a.z.view(f.q));
                draw.prop(2,pos,{1,0,0},{0,1,0},{0,0,1},3.f,false);
            }
            return;
        }
        if(f.ui.battle && AimedTool::uses(skill)){
            if(tool.touch(f,h,skill,move,a.trigger && !pulled[h],out,draw)){
                out.press(h,target);lockUntil=f.now+420;noticeHand=-1;
                actor=fan=-1;card=hover=0;
            }else if(out.cancelled){
                cancel(f,out,h);tool={};actor=fan=-1;card=hover=0;
            }
            return;
        }
        if(!move.activated){
            bool before=move.lifted;
            auto contact=move.contact,peak=move.peak;
            auto action=f;
            if(f.ui.battle && skill==10)action.hands[h].trigger=a.trigger && !pulled[h];
            if(f.now!=move.grabbed && move.update(action,h,skill)){
                move.activated=f.now;
                move.paired=skill==2 && !a.trigger;
                move.praying=skill==4 && !a.trigger;
                move.launch=a.grasp(h);
                out.pulse(h,.38f);
                if(move.paired || (skill==4 && !a.trigger) || (f.ui.battle && (skill==3 || skill==7)))out.pulse(1-h,.42f);
            }
            if(!before && move.lifted){
                out.pulse(h,.23f);
                if(skill==2 || skill==4)fan=-1;
            }
            if(!contact && move.contact){out.pulse(1-h,.2f);out.pulse(h,.14f);}
            if(peak!=move.peak && move.peak)out.pulse(h,.24f);
        }
        unsigned duration=Motion::duration(skill);
        bool active=move.activated!=0;
        auto elapsed=active?f.now-move.activated:0;
        const bool direct=f.ui.battle && (skill==5 || skill==0);
        if(active && (direct?f.tapReady:elapsed>=ConfirmMs)){
            out.press(h,target);lockUntil=f.now+420;
            if(skill==8){coin.begin(f,h);noticeHand=-1;}
            else {noticeHand=h;noticeLabel=20;noticeUntil=f.now+380;}
            actor=fan=-1;card=hover=0;return;
        }
        float t=duration?fminf(1.f,float(elapsed)/duration):0.f;
        int kind=move.lifted?Motion::prop(skill):2;
        out.pose[h]=kind;
        RoomPoint c=f.view(a.grasp(h)),x=a.x.view(f.q),y=a.y.view(f.q),z=a.z.view(f.q);
        float fill=kind==2?1.f+DeckSkills::face(cardCode):1.f;
        bool hot=active;
        auto pitch=[&](float angle){
            auto old=y;
            y=old*cosf(angle)+z*sinf(angle);
            z=z*cosf(angle)+old*(-sinf(angle));
        };
        if(kind==2){
            if(f.ui.battle){x={1,0,0};z={0,0,1};}
            else move.turn.axes(a,x,z);
            y={0,1,0};
            c=c+y*.038f;
            if(move.lifted && skill==4 && move.contact){
                float prayer=fminf(1.f,float(f.now-move.contact)/240.f);
                c=(c+f.view(b.grasp(1-h)))*.5f+RoomPoint{0,.02f+.055f*prayer,0};
                hot=true;
            }else if(active && skill==9 && !f.ui.battle){
                c=f.view(move.launch)+RoomPoint{0,.038f+.045f*t,-.18f*t};pitch(.47f*t);
            }
        }else if(kind==42){
            auto doll=AimedTool::pose(f,h,4);c=doll.c;x=doll.x;y=doll.y;z=doll.z;
        }else if(kind==10){
            // The Blender barrel runs along -X. Its muzzle follows aim -Z.
            // Strip wrist roll independently so the stock stays underneath.
            auto across=RoomPoint{0,1,0}.cross(a.z);
            if(length2(across)>.01f){
                x=unitRoom(across).view(f.q);
                y=z.cross(x);
            }
            float kick=f.ui.battle?0.f:.28f*sinf(3.141593f*sqrtf(t))*(1-t);
            c=c+z*(.015f*kick);
            pitch(kick);
            auto right=x;x=z;z=right*(-1);
        }
        else if(kind==4){
            if(f.ui.battle){
                auto p=AimedTool::pose(f,h,5);c=p.c;x=p.x;y=p.y;z=p.z;
            }else c=c+y*(-.047f);
            hot=active || move.peak!=0;
        }else if(f.ui.battle && (kind==3 || kind==6)){
            y=Motion::downAxis(a,b,skill).view(f.q);
            auto side=y.cross(z);
            x=unitRoom(length2(side)>.01f?side:y.cross(x));z=x.cross(y);
            c=c+y*Motion::shaftOffset(skill);
            float scale=Motion::shaftScale(skill);
            x=x*scale;y=y*scale;z=z*scale;
            if(kind==6){
                auto d=delta(a.grasp(h),Motion::palmGoal(b,skill));
                fill=active?0.f:!b.valid?1.f:fminf(1.f,fmaxf(0.f,(sqrtf(length2(d))-.18f)*9.f));
            }
        }else if(kind==8){
            auto p=AimedTool::pose(f,h,6);
            c=p.c;x=p.x;y=p.y;z=p.z;
        }else if(kind==3){
            float rebound=sinf(3.141593f*t);
            pitch(.19f*rebound);
            c.y+=.015f*rebound;
            c=c+y*(-.042f);x=x*(-1);y=y*(-1);
        }else if(kind==6){
            x=x*(-1);y=y*(-1);fill=fmaxf(0,1-1.12f*t);
        }else if(kind==9){
            c=f.view(CoinPlay::pin(a,h,false));
            CoinPlay::axes(f,a,h,false,x,y,z);
        }
        out.grip[h].fit(h,kind,c,x,y,a.z.view(f.q));
        draw.prop(kind,c,x,y,z,fill,hot);
        int label=active?19:!move.lifted?4:skill==8?40:!skill?5:skill==2 && !move.contact?18:20+skill;
        auto mark=f.view(a.grasp(h));
        mark.y+=kind==4?-.132f:kind==8 || kind==10 || kind==2?.147f:.112f;
        prompt(draw,mark,label,elapsed);
        if(f.ui.battle && kind==2 && !active){
            // Only actual cards carry their native tooltip into the right
            // hand. Keep it above the grip hint and drop it on play/release.
            preview=card;
            previewTop=f.world(mark+RoomPoint{0,.026f,0});
        }
    }


    template<class Draw> void objects(const Input& f,Output& out,Draw& draw,const bool* presses){
        auto room=f.room;
        auto bus=touchBus(room);
        Target target;
        bool selecting=f.selecting && selectionRay(f.kind);
        bool fresh=selecting && target.read(room,f.kind,f.now) && room->enabled==f.kind &&
                   bus->rayTime>bus->raySince && bus->rayTime>target.stage && f.now-bus->rayTime<100;
        NearTarget points[5]={};
        unsigned n=selecting?readNearTargets(room,points,f.now):0;
        bool edge[]={presses[0],presses[1]};
        // A normal chooser accepts just one grip. If both close together,
        // keep the remaining near hand when the other lets go. Never turn a
        // lost pose, stale target or changed page into a delayed selection.
        const auto stage=selecting && f.kind==RayGlass?glassMailbox((BYTE*)room-1024)->since:0;
        if(singleStage && (stage!=singleStage || !f.hands[0].valid || !f.hands[1].valid))
            singleStage=0;
        if(stage && !held[0].state && !held[1].state && ((edge[0] && edge[1]) || singleStage)){
            auto& l=f.hands[0];auto& r=f.hands[1];
            if(l.grip && r.grip){
                singleStage=stage;
                auto mid=f.view((l.grasp(0)+r.grasp(1))*.5f);
                mid.z=fminf(mid.z,-.30f);mid.y+=.125f;
                draw.label(mid,69,.144f,true,0);
                out.capture=out.hideRay=true;return;
            }
            singleStage=0;
            int h=r.grip?1:0;
            if(f.hands[h].grip){
                for(unsigned i=0;i<n;i++)if(points[i].point.z<-.05f &&
                    close(f.view(f.hands[h].grasp(h)),points[i].point,.105f))edge[h]=true;
            }
        }
        int closest=-1;unsigned candidate=0;RoomPoint point={};float best=.105f*.105f;
        for(int h=0;h<2;h++){
            auto& a=f.hands[h];
            if(!a.valid || held[h].state || ((edge[0] || edge[1]) && !edge[h]))continue;
            for(unsigned i=0;i<n;i++){
                float d=length2(delta(f.view(a.grasp(h)),points[i].point));
                if(d<best && length2(points[i].point)>.0004f){best=d;closest=h;candidate=points[i].id;point=points[i].point;}
            }
        }
        bool pending=held[0].pending() || held[1].pending();
        if(!pending && closest>=0 && length2(point)>.0004f){
            // Approach the centre from the viewer's side. An origin inside
            // the glass may miss its own collision shell.
            out.rayHand=closest;out.origin={};out.dir=unitRoom(point);
            out.hideRay=true;
            bool hot=fresh && bus->rayHand==DWORD(closest+1) && target.id==candidate;
            draw.beam(point+RoomPoint{0,.055f,0},point+RoomPoint{0,.035f,0},true,hot);
            if(hot && hover!=candidate)out.pulse(closest,.14f);
            hover=hot?candidate:0;
        }else if(!pending)hover=0;
        if(selecting && !pending && !(edge[0] && edge[1]) && f.now>=lockUntil){
            for(int h=0;h<2;h++)if(edge[h] && !held[h].state){
                auto& a=f.hands[h];
                UiHit hit;
                if(closest<0 && f.canTouch && hit.cast(f.ui,f.anchor,f.aspect,a.p,a.z*(-1)))continue;
                if(closest>=0 && closest!=h)continue;
                const DWORD intended=closest==h?candidate:(fresh && bus->rayHand==DWORD(h+1)?target.id:0);
                // Grip never reserves the next object that crosses an empty ray.
                if(!intended)continue;
                auto& b=held[h];
                b.state=Hold::Seeking;b.start=a.p;b.began=f.now;b.kind=f.kind;
                b.stage=glassMailbox((BYTE*)room-1024)->since;
                b.id=intended;
                b.origin=closest==h?f.head:a.p+a.z*(-.118f)+a.x*(h?.00324f:-.00324f)+a.y*(-.003f);
                b.dir=closest==h?unitRoom(delta(f.world(point),f.head)):a.z*(-1);
                break;
            }
        }
        RoomPoint rims[2]={},tiltPos={},toastPos={};
        int cups=0,tilts=0,toasts=0;
        for(int h=0;h<2;h++){
            auto& b=held[h];auto& a=f.hands[h];
            if(!b.state)continue;
            out.capture=true;
            if(b.state==Hold::Sent && *liftAcknowledged(room)==b.serial){
                b.state=Hold::Carried;b.began=f.now;out.pulse(h,.52f);
            }
            if(!a.valid || !a.grip || f.now-b.began>15000 ||
               (b.state==Hold::Sent && f.now-b.began>240) ||
               (b.state==Hold::Carried && b.kind==RayPickup && f.now-b.began>650)){
                if(b.state==Hold::Seeking || b.state==Hold::Locked)cancel(f,out,h);
                if(b.state==Hold::Sent)liftRequest(room)->send(0,0,0,*bus,0);
                b={};continue;
            }
            if(b.pending()){
                if(b.state!=Hold::Sent && (!selecting || b.kind!=f.kind || !b.stage ||
                    b.stage!=glassMailbox((BYTE*)room-1024)->since)){b={};continue;}
                out.rayHand=h;out.origin=f.view(b.origin);out.dir=b.dir.view(f.q);out.hideRay=true;
                if(b.state==Hold::Seeking){
                    if(f.now-b.began>680 || (f.now-b.began>240 && f.now-glassMailbox((BYTE*)room-1024)->tick>150)){b={};continue;}
                    if(f.now-b.began<32 || !fresh || bus->rayTime<=b.began ||
                       bus->rayHand!=DWORD(h+1) || b.id!=target.id)continue;
                    b.id=target.id;b.state=Hold::Locked;out.pulse(h,.29f);
                    b.localUp={a.x.y,a.y.y,a.z.y};
                    if(b.kind==RayGlass){
                        DeskGlassFrame desk={};
                        if(deskGlassBus(room)->read(desk,f.now)){
                            for(unsigned i=0;i<desk.count;i++)if(desk.id[i]==b.id){
                                b.scale=desk.scale;b.fill=.88f;break;
                            }
                        }
                    }
                }
                if(b.state==Hold::Locked){
                    if(!fresh && !b.lost)b.lost=f.now;
                    if(fresh)b.lost=0;
                    if((b.lost && f.now-b.lost>145) || (fresh && target.id!=b.id)){b={};continue;}
                    float lift=a.p.y-b.start.y;
                    if(b.raised && lift<.035f){
                        cancel(f,out,h);b={};out.rayHand=-1;continue;
                    }
                    bool matched=fresh && target.stage==b.stage && bus->rayHand==DWORD(h+1);
                    if(!matched)b.raised=0;
                    else if(!b.raised && lift>.055f){
                        b.raised=f.now;
                        out.pulse(h,.38f);
                    }
                    if(b.raised && f.now-b.raised>=ConfirmMs){
                        auto r=liftRequest(room);
                        r->send(b.id,f.now,b.stage,*bus,b.kind,
                                b.kind==RayGlass && !f.ui.skill && !f.ui.standaloneBack?&cardPreview(room)->drinkSerial:nullptr);
                        b.serial=r->seq;b.state=Hold::Sent;b.began=f.now;
                        if(b.kind==RayGlass){b.confirmed=f.now;out.pulse(h,.48f);}
                    }
                }
            }
            RoomPoint pos=f.view(a.grasp(h));
            auto up=a.x*b.localUp.x+a.y*b.localUp.y+a.z*b.localUp.z;
            auto side=up.cross(a.z);
            if(length2(side)<.0001f)side=up.cross(a.x);
            auto x=unitRoom(side).view(f.q),y=up.view(f.q),z=x.cross(y);
            int kind=b.kind==RayGlass?1:7;
            out.pose[h]=kind;
            if(b.state==Hold::Locked)
                prompt(draw,pos+RoomPoint{0,.121f,0},b.raised?19:6,b.raised?f.now-b.raised:0);
            // The visible wave starts at submission. The native acknowledgement
            // is asynchronous and must not restart it or drain the drink.
            bool toast=kind==1 && b.confirmed && f.now-b.confirmed<440;
            float phase=toast?float(f.now-b.confirmed)/440.f:0.f;
            float ripple=toast?.34f*cosf(phase*12.56637f)*(1-phase)*(1-phase):0.f;
            if(toast && pos.z<-.23f){
                toastPos=toastPos+pos+RoomPoint{0,.112f+.025f*phase,0};
                ++toasts;
            }
            if(b.state==Hold::Carried && kind==1){
                ++cups;rims[h]=pos+y*(.04f*b.scale);
                bool sip=pos.z<-.05f && close(rims[h],{0,-.075f,-.11f},.14f) && up.y<.78f && y.z>.14f;
                if(sip && b.fill>0){
                    if(!b.drink)b.drink=f.now;
                    if(f.now-b.drink>=85){
                        b.fill=fmaxf(0,b.fill-float(f.now-last)/430.f);
                        if(!b.fill)out.pulse(h,.24f);
                    }
                }else b.drink=0;
                if(!toast && !sip && b.fill>0 && f.now-b.began<1700 && pos.z<-.25f){
                    tiltPos=tiltPos+pos;
                    ++tilts;
                }
            }
            out.grip[h].fit(h,kind,pos,x*b.scale,y*b.scale,a.z.view(f.q));
            draw.prop(kind,pos,x*b.scale,y*b.scale,z*b.scale,b.fill,b.state==Hold::Locked || toast,ripple);
        }
        if(cups==1 && selecting && out.rayHand<0 && !pending){
            // The second selector belongs to the empty hand, even if the
            // controller runtime still prefers the hand holding the first cup.
            int freeHand=held[0].state==Hold::Carried?1:0;
            const auto& a=f.hands[freeHand];
            if(a.valid && !held[freeHand].state){
                out.rayHand=freeHand;out.dir=(a.z*(-1)).view(f.q);
                out.origin=f.view(a.p+a.z*(-.118f)+a.x*(freeHand?.00324f:-.00324f)+a.y*(-.003f));
            }
        }
        if(cups==2 && !clink && close(rims[0],rims[1],.065f)){
            out.pulse(0,.42f);out.pulse(1,.42f);clink=true;clinkTime=f.now;
        }
        // Emit one shared instruction even before the seat is available.
        // Clinking takes priority over raising, then tilting the glass.
        if(cups==2 && clinkTime && f.now-clinkTime<350)
            draw.label((rims[0]+rims[1])*.5f+RoomPoint{0,.1f,0},8,.09f,true,0);
        else if(toasts)draw.label(toastPos*(1.f/toasts),49,.107f,true,0);
        else if(tilts)draw.label(tiltPos*(1.f/tilts)+RoomPoint{0,.087f,0},7,.113f,true,0);
        if(cups!=2 || !close(rims[0],rims[1],.093f))clink=false;
        if(cups!=2)clinkTime=0;
    }

    template<class Draw> Output update(const Input& f,Draw& draw){
        preview=0;
        // A native acknowledgement can close selection in that very frame.
        if(broken.id && f.room && tool.phase==AimedTool::Sent && tool.skill==6 &&
           tool.target==broken.id && *liftAcknowledged(f.room)==tool.serial)broken.accepted=f.now;
        auto o=advance(f,draw);
        if(tool.skill==6 && tool.phase==AimedTool::Card && tool.started==f.now)broken.start(f,tool);
        if(broken.id){
            if(tool.phase==AimedTool::Result && tool.skill==6 && !broken.accepted)broken.accepted=f.now;
            if((!broken.accepted && !tool.phase) || (broken.accepted && !tool.phase &&
                (f.now-broken.accepted>1850 || f.ui.palmOnly || f.ui.cardPage || f.selecting)))broken={};
            else broken.emit(f,o,draw);
        }
        if(f.room)cardPreview(f.room)->send(preview,previewTop,f.now,f.room->center,o.broken);
        return o;
    }
    template<class Draw> Output advance(const Input& f,Draw& draw){
        Output out;
        // Also swallow the input on the frame that invalidates a held card.
        out.capture=busy();
        if(two.phase && f.enabled && f.room && !f.room->status &&
           center==f.room->center && last && (f.now-last<=1800 || two.committed())){
            // Skill animation and the change of chooser can hitch. Keep the
            // transaction, but require fresh contact and fresh aim after a gap.
            if(f.now-last>180){
                two.settled=two.overlap=two.closed=0;
                if(two.phase==TwoGlass::Holding)two.suspendBoth();
            }
            two.update(f,out,draw);
            for(int h=0;h<2;h++){
                was[h]=!f.hands[h].valid || f.hands[h].grip;
                pulled[h]=f.hands[h].trigger;
            }
            last=f.now;return out;
        }
        if(tool.phase && f.enabled && f.room && !f.room->status &&
           last && center==f.room->center && f.now-last<=180){
            tool.update(f,out,draw);
            for(int h=0;h<2;h++){
                was[h]=!f.hands[h].valid || f.hands[h].grip;
                pulled[h]=f.hands[h].trigger;
            }
            last=f.now;return out;
        }
        if(f.back && awaitingUse() && coin.phase>=CoinPlay::Sent && f.enabled && f.room && !f.room->status &&
           last && center==f.room->center && f.now-last<=180){
            coin.retry(f,out);
            last=f.now;return out;
        }
        if(f.back && coin.phase && coin.phase<=CoinPlay::Aiming && f.enabled && f.room && !f.room->status &&
           last && center==f.room->center && f.now-last<=180){
            bool noEdges[2]={};
            coin.update(f,out,draw,noEdges);last=f.now;return out;
        }
        if(f.back && awaitingUse()){
            int h=coin.phase?coin.hand:actor>=0?actor:fan>=0?fan:held[0].pending()?0:1;
            clear(f.room);
            cancel(f,out,h);
            if(f.enabled)notice(f,draw);
            return out;
        }
        if(f.back || !f.enabled || !f.room || f.room->status || (last && (center!=f.room->center || f.now-last>180))){
            clear(f.room);return out;
        }
        center=f.room->center;
        bool edge[2]={};
        for(int h=0;h<2;h++){
            const auto& a=f.hands[h];
            edge[h]=a.valid && a.grip && !was[h];
            was[h]=!a.valid || a.grip;
        }
        if(coin.phase){
            coin.update(f,out,draw,edge);
            last=f.now;return out;
        }
        const bool pageControls=f.canTouch && (f.ui.choice[0] || f.ui.choice[1] || f.ui.cardPage);
        if(!pageControls || !f.ui.palmOnly)palmConflict=false;
        if(!pageControls || !f.ui.cardPage || f.ui.palmOnly)gripPick=0;
        if(pageControls){
            singleStage=0;
            clink=false;clinkTime=0;
            for(auto& b:held){
                if(b.state==Hold::Sent)liftRequest(f.room)->send(0,0,0,*touchBus(f.room),0);
                b={};
            }
            const bool freeHands=fan<0 && actor<0;
            if(f.ui.palmOnly){
                if(!freeHands){actor=fan=-1;card=hover=0;tool={};}
                if(freeHands)choices(f,out,draw);
                deal(f,out,draw);
            }else{
                cards(f,out,draw,edge);
                // The right trigger must not start a duel while inspecting a card.
                auto info=f.ui.handInfo();
                if(!f.ui.palmDuel && actor<0 && !two.phase && !out.pose[0])deal(f,out,draw);
                if(info.discard && f.ui.battle){
                    if(f.hands[0].trigger || f.hands[1].grip)out.capture=true;
                    const auto& right=f.hands[1];
                    const bool enough=f.ui.duel && (!info.required || info.ready());
                    const bool ready=enough && !right.grip && f.tapReady && f.now>=lockUntil;
                    if(right.valid){
                        auto label=f.view(right.grasp(1))+RoomPoint{0,.087f,.028f};
                        label.z=fminf(-.23f,label.z);
                        // Keep one actionable hint. The grip can still undo a mark.
                        draw.label(label,enough?64:65,.158f,enough?ready:!right.grip,0);
                        if(right.trigger){
                            out.capture=true;
                            if(ready && !pulled[1] && !out.tap.id){
                                for(unsigned j=0;j<f.ui.count;j++)if(f.ui.buttons[j].id==f.ui.duel){
                                    out.press(1,f.ui.buttons[j]);lockUntil=f.now+600;break;
                                }
                            }
                        }
                    }
                }else if(f.ui.palmDuel){
                    if(f.hands[1].grip || preview)out.capture=true;
                    else if(freeHands && actor<0 && fan<0)choices(f,out,draw);
                }
            }
        }else{
            bool cancelled=actor>=0 || fan>=0;
            actor=fan=-1;card=hover=0;skill=0;
            if(!cancelled)objects(f,out,draw,edge);
            if(!out.capture && !held[0].state && !held[1].state)deal(f,out,draw);
        }
        for(int h=0;h<2;h++)pulled[h]=f.hands[h].trigger;
        if(!out.cancelled && awaitingUse())noticeHand=-1;
        notice(f,draw);
        last=f.now;
        return out;
    }
};
} // namespace TablePlay
