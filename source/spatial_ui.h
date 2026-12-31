#pragma once
#include <math.h>
#include <initializer_list>

enum WorldRay : LONG { RayOff=0, RayGlass=1, RayInspect=2, RayPickup=3 };
inline bool selectionRay(LONG kind){return kind==RayGlass || kind==RayPickup;}
enum CheckPage : BYTE { NoCheck=0, CheckStatus=1, CheckHand=2 };
// Unused area of the 4096-byte head mapping. Each LONG has exactly one writer.
struct SpatialControl {
    volatile LONG screen; // active viewport widget
    volatile LONG center;
    volatile LONG status;  // game -> presenter
    volatile LONG supported; // WorldRay requested by the game
    volatile LONG seq,enabled; // WorldRay actually drawn by the presenter
    ULONGLONG time;
    float hand[3],dir[3]; // head-local OpenXR metres
    volatile LONG hovered,stickTime; // helper confirms a registered world target
};
static_assert(offsetof(SpatialControl,hovered)==56 && sizeof(SpatialControl)==64,"cup helper ABI");
inline SpatialControl* spatialControl(void* base) {
    return (SpatialControl*)((BYTE*)base + 1024);
}
// 776..799. Preserve the page ABI. The presenter sends the controller
// profile. The game returns only the active settings tab and page, never
// per-button screen positions.
struct VrPage {
    volatile LONG profile,reserved,tab,unused,kind,stamp;
    void publish(int page,DWORD now,DWORD activeTab=0){
        InterlockedExchange(&stamp,0);
        tab=page==2 && activeTab<=3?LONG(activeTab):0;
        kind=page;
        InterlockedExchange(&stamp,LONG(now));
    }
    int read(DWORD now,DWORD* activeTab=nullptr,bool* complete=nullptr)const{
        if(activeTab)*activeTab=0;
        if(complete)*complete=false;
        for(int attempt=0;attempt<3;++attempt){
            LONG s=stamp;
            if(!s)continue;
            MemoryBarrier();
            const int page=int(kind);
            const DWORD current=DWORD(tab);
            MemoryBarrier();
            if(s!=stamp)continue;
            DWORD age=now-DWORD(s);
            if(age>0xfffffff0u)age=0;
            if(age>=360)return 0;
            if(activeTab && age<185)*activeTab=current;
            if(complete)*complete=true;
            return page;
        }
        return 0;
    }
};
static_assert(sizeof(VrPage)==24 && offsetof(VrPage,kind)==16,"VR page ABI");
inline VrPage* vrPageAt(SpatialControl* c){return reinterpret_cast<VrPage*>((BYTE*)c-248);}
struct FilmGate {
    bool active=false, candidate=false;
    ULONGLONG since=0;
    bool update(bool playing, bool signal, ULONGLONG now) {
        if (!playing) {
            candidate=active=false;
            since=now;
        } else {
            if (candidate!=signal) {candidate=signal; since=now;}
            if (now-since >= (signal?150u:350u)) active=signal;
        }
        return active;
    }
};

struct RoomPoint {
    float x,y,z;
    RoomPoint operator+(RoomPoint b) const {return {x+b.x,y+b.y,z+b.z};}
    RoomPoint operator*(float s) const {return {x*s,y*s,z*s};}
    RoomPoint cross(RoomPoint b) const {return {y*b.z-z*b.y,z*b.x-x*b.z,x*b.y-y*b.x};}
    RoomPoint view(const float* q) const {
        RoomPoint v={-q[0],-q[1],-q[2]};
        return *this + v.cross((*this)*q[3]+v.cross(*this))*2;
    }
};
inline bool readHand(const SpatialControl* c,RoomPoint& hand,RoomPoint& dir,ULONGLONG now){
    if(!c || !c->supported) return false;
    LONG n=c->seq;
    MemoryBarrier();
    if((n&1)||!c->enabled || c->enabled!=c->supported || now-c->time>120) return false;
    hand={c->hand[0],c->hand[1],c->hand[2]};
    dir={c->dir[0],c->dir[1],c->dir[2]};
    MemoryBarrier();
    float length=dir.x*dir.x+dir.y*dir.y+dir.z*dir.z;
    return n==c->seq && length>.98f && length<1.02f &&
        hand.x*hand.x+hand.y*hand.y+hand.z*hand.z<4;
}
inline float dotRoom(RoomPoint a,RoomPoint b){return a.x*b.x+a.y*b.y+a.z*b.z;}
inline RoomPoint unitRoom(RoomPoint v){return v*(1/sqrtf(dotRoom(v,v)));}
struct BoardAngles { float yaw,pitch; };
struct RoomBoard {
    bool valid=false;
    RoomPoint center,right,up;
    // Roll stays level. The same basis drives Slate, the handle and hit tests.
    void orient(float heading,float pitch){
        right={cosf(heading),0,-sinf(heading)};
        up={sinf(heading)*sinf(pitch),cosf(pitch),cosf(heading)*sinf(pitch)};
    }
    RoomPoint worldVector(RoomPoint local)const{
        return right*local.x+up*local.y+right.cross(up)*local.z;
    }
    void place(const float* q,const float* p,float depth,float aspect) {
        float yaw=atan2f(2*(q[3]*q[1]+q[0]*q[2]),1-2*(q[1]*q[1]+q[0]*q[0]));
        float s=sinf(yaw),c=cosf(yaw);
        center={p[0]-s*depth,p[1]-.07f,p[2]-c*depth};
        right={c*.63f*depth,0,-s*.63f*depth};
        up={0,.63f*depth/aspect,0};
        valid=true;
    }
};
// Homogeneous map from original Slate NDC to the shared side-by-side surface.
struct BoardEye {
    RoomPoint a,b,t;
    void setup(const RoomBoard& panel,const float* q,const float* p,int eye,
               float ex,float ey,float ez,float fx,float fy,float ox,float oy) {
        auto project=[&](RoomPoint v) -> RoomPoint {
            float w=-v.z;
            return {.5f*(fx*v.x+(ox+(eye?1.f:-1.f))*w),fy*v.y+oy*w,w};
        };
        a=project(panel.right.view(q)); b=project(panel.up.view(q));
        t=project((panel.center+RoomPoint{-p[0],-p[1],-p[2]}).view(q)+RoomPoint{-ex,-ey,-ez});
    }
    void transform(float* m) const {
        for(int i=0;i<16;i+=4){
            RoomPoint r=a*m[i]+b*m[i+1]+t*m[i+3];
            m[i]=r.x;m[i+1]=r.y;m[i+2]=0;m[i+3]=r.z;
        }
    }
};

struct Tile {
    float l,t,r,b,x,y,z,width,yaw;
    bool active() const {return l<r && t<b && width>0;}
    // An extra revolution distinguishes tabletop rotations without changing
    // the packed Slate/presenter layout. Upright panel angles are +/-1.4 rad.
    bool flat()const{return yaw>5.f;}
    bool contains(float u,float v)const{return u>=l && u<r && v>=t && v<b;}
    // Slate multiplies the source vertex by this matrix before rasterization.
    // A single horizontal split can use D3D's Z >= 0 plane, even with head roll.
    void project(const BoardEye& eye,float* m) const {
        float y[4]={m[1],m[5],m[9],m[13]},x[4]={m[0],m[4],m[8],m[12]};
        eye.transform(m);
        if(yaw==0 && l>0 && r<1 && b==1){
            // Bound both sides of the bonus panel even when a rolled eye's
            // rectangular scissor would include part of a neighbouring hand.
            float edge=2*l-1;
            float w=eye.t.z+(2*r-1)*eye.a.z+fminf((1-2*t)*eye.b.z,-eye.b.z);
            float slope=fmaxf(.002f,w/(2*(r-l)));
            for(int i=0;i<4;i++)m[4*i+2]=slope*(x[i]-(i==3?edge:0));
            return;
        }
        if(flat() && l>0 && r<1){
            // The native challenge panel has its own horizontal band.
            for(int i=0;i<4;i++)m[4*i+2]=.002f*((i==3?1-2*t:0)-y[i]);
            return;
        }
        if(flat() && l==0){
            // The left readout tilts toward the viewer. Protect its lower
            // edge from the much larger native hand drawn below the balance.
            for(int i=0;i<4;i++)m[4*i+2]=.002f*(y[i]-(i==3?1-2*b:0));
            return;
        }
        if(flat() || ((l==0)!=(r==1) && yaw==0)){
            // Clip the inward edge of each flat panel and the complementary
            // edge of the upright notch. These two sides share a source seam.
            // Keep the central game image out of angled readouts even when
            // Slate provides a single unbounded full-screen batch.
            float edge=2*(l==0?r:l)-1;
            for(int i=0;i<4;i++)m[4*i+2]=(l==0?-.002f:.002f)*(x[i]-(i==3?edge:0));
            return;
        }
        if(l!=0 || r!=1 || (t==0 && b==1))return;
        if(t>0 && b<1){
            // Interior bands have two boundaries. Z >= 0 clips the top and
            // Z <= W clips the bottom. At oblique angles use the smaller W
            // of the bottom corners to keep all native glyphs inside.
            float top=1-2*t;
            float w=eye.t.z+(1-2*b)*eye.b.z-fabsf(eye.a.z);
            float slope=fmaxf(.002f,w/(2*(b-t)));
            for(int i=0;i<4;i++)m[4*i+2]=slope*((i==3?top:0)-y[i]);
            return;
        }
        const float edge=1-2*(t==0?b:t);
        for(int i=0;i<4;i++)
            m[4*i+2]=(t==0?.002f:-.002f)*(y[i]-(i==3?edge:0));
    }
    RoomBoard plane(const RoomBoard& anchor,float aspect) const {
        RoomPoint right=unitRoom(anchor.right),up=unitRoom(anchor.up),back=right.cross(up);
        if(flat()){
            up={0,1,0};back=right.cross(up);
            auto c=anchor.center+right*x+up*y+back*(-z);
            float half=.5f*width/(r-l);
            auto a=(right*cosf(yaw)+back*(-sinf(yaw)))*half;
            auto v=up.cross(a)*(1.f/aspect);
            return {true,c+a*(1-l-r)+v*(t+b-1),a,v};
        }
        // anchor is the user's level origin, not the previous full-screen board.
        RoomPoint mid=anchor.center+right*x+up*y+back*(-z);
        RoomPoint a=(right*cosf(yaw)+back*(-sinf(yaw)))*(.5f*width/(r-l));
        RoomPoint v=up*(.5f*width/(r-l)/aspect);
        return {true,mid+a*(1-l-r)+v*(t+b-1),a,v};
    }
};
// Source UV, centre in metres, width and inward cant. Leave the table clear.
static const Tile tiles[]={
    {0,0,1,.19f, 0,.164f,.52f,.96f,0},
    {0,.19f,.25f,.74f,-.326f,-.075f,.399f,.177f,.61f},
    {.75f,.19f,1,.74f,.326f,-.075f,.399f,.177f,-.61f},
    {.25f,.19f,.75f,.74f,0,-.060f,.492f,.405f,0},
    {0,.74f,1,1,0,-.265f,.393f,.60f,0}
};
constexpr int tileCount=sizeof(tiles)/sizeof(Tile);
struct TouchBus {
    volatile LONG layoutSeq;
    float aspect;
    ULONGLONG layoutTime;
    RoomBoard anchor;
    volatile LONG tapSeq;
    float u,v;unsigned tapId;
    ULONGLONG tapTime;
    volatile ULONGLONG rayTime;
    // Layout writer, then presenter. Unlike layoutSeq these change only when
    // the displayed planes change or input resumes after an interruption.
    DWORD geometry,tapGeometry,pointerGeometry;
    DWORD rayHand;
    ULONGLONG raySince;
    // Presenter owns this translation, Slate owns the displayed anchor above.
    volatile LONG moveSeq;
    LONG moveCenter;
    RoomPoint translation;
    LONG layoutCenter;
    volatile ULONGLONG dragTime;
    BoardAngles angles;
    void move(LONG serial,RoomPoint shift,BoardAngles orientation={}){
        InterlockedIncrement(&moveSeq);
        moveCenter=serial;translation=shift;angles=orientation;
        InterlockedIncrement(&moveSeq);
    }
    bool offset(LONG serial,RoomPoint& out,BoardAngles* orientation=nullptr)const{
        LONG n=moveSeq;
        if(n&1)return false;
        MemoryBarrier();
        RoomPoint v=moveCenter==serial?translation:RoomPoint{};
        BoardAngles a=moveCenter==serial?angles:BoardAngles{};
        MemoryBarrier();
        if(n!=moveSeq || !(v.x*v.x+v.y*v.y+v.z*v.z<2.25f))return false;
        if(!(fabsf(a.yaw)<=1.4f && fabsf(a.pitch)<=.9f))return false;
        out=v;if(orientation)*orientation=a;return true;
    }
};
static_assert(offsetof(TouchBus,dragTime)==136,"drag helper ABI");
static_assert(offsetof(TouchBus,raySince)==104,"glass ray start ABI");
static_assert(offsetof(TouchBus,tapSeq)==56 && offsetof(TouchBus,tapTime)==72,"touch ABI");
static_assert(offsetof(TouchBus,geometry)==88 && offsetof(TouchBus,pointerGeometry)==96 && sizeof(TouchBus)<=192,"panel geometry ABI");
inline TouchBus* touchBus(SpatialControl* room){return (TouchBus*)(room+1);}
struct MoveBar {
    RoomPoint center,right,up,normal;
    bool locate(const Tile* layout,const RoomBoard& anchor,float aspect){
        for(int j=0;j<tileCount;j++){
            auto& s=layout[j];
            if(!s.active() || s.b!=1 || s.l>.5f || s.r<=.5f)continue;
            auto plane=s.plane(anchor,aspect);
            right=plane.right*(1/sqrtf(dotRoom(plane.right,plane.right)));
            up=unitRoom(plane.up);normal=right.cross(up);
            center=plane.center+plane.up*(-1)+up*(-.026f);
            return true;
        }
        return false;
    }
    bool hit(RoomPoint from,RoomPoint direction,float& distance)const{
        RoomPoint d=from+center*(-1);
        auto inside=[&](RoomPoint a){
            return fabsf(dotRoom(a,right))<=.077f && fabsf(dotRoom(a,up))<=.018f;
        };
        if(inside(d) && fabsf(dotRoom(d,normal))<.047f){distance=0;return true;}
        float slope=dotRoom(direction,normal);
        if(slope>=-.05f)return false;
        distance=-dotRoom(d,normal)/slope;
        return distance>0 && distance<1.8f && inside(d+direction*distance);
    }
    RoomPoint limit(RoomPoint shift)const{
        auto clamp=[](float v,float lo,float hi){return fmaxf(lo,fminf(v,hi));};
        return right*clamp(dotRoom(shift,right),-.65f,.65f)+up*clamp(shift.y,-.45f,.60f)
             + normal*clamp(dotRoom(shift,normal),-.85f,.18f);
    }
};
struct UiRect {
    float l,t,r,b;
    unsigned id;
    bool contains(float u,float v)const{return u>=l && u<r && v>=t && v<b;}
};
enum SkillFlags : BYTE { SkillActive=1, SkillBack=2, SkillSkip=4 };
struct PalmOptions {
    int fee[2];
    wchar_t caption[2][28];
};
// Display-only deal and discard data. Button ids remain native and clickable
// only on the active BeforeStart page. No UObject pointers cross processes.
struct HandInfo {
    DWORD tag;
    BYTE count,discard,required,selected;
    BYTE faces[12];
    DWORD marked;
    bool ready()const{return discard && required && selected==required;}
};
struct UiLayout {
    unsigned count;
    UiRect buttons[44];
    Tile panels[tileCount];
    float dialogueBottom;
    bool grouped,fullPage,palmOnly;
    BYTE palmDuel:1,standaloneBack:6,coveredChoice:1;
    UiRect counter,conversation;
    unsigned choice[2];
    unsigned duel,statusButton,raised;
    // 0 = regular button. Cards store clockwise degrees + 90 in pixel space.
    BYTE card[44];
    float cardAspect;
    float duelX,duelY;
    bool battle,cardPage,exploring;
    BYTE handPage; // one-based, zero until the active slot is verified
    unsigned handButton;
    CheckPage checkPage;
    bool itemPage;
    BYTE skill,story;
    // WB_Choise uses only a few buttons. Keep its text and prices in the
    // unused tail, without changing any offsets read by the input helper.
    static constexpr unsigned palmStart=38;
    static_assert(sizeof(PalmOptions)<=sizeof(UiRect)*(44-palmStart),"palm payload");
    static constexpr unsigned handStart=36;
    static_assert(sizeof(HandInfo)<=sizeof(UiRect)*(palmStart-handStart),"hand payload");
    void setHand(HandInfo info){
        if(count>handStart)return;
        info.tag=0x35444e48;
        memcpy(buttons+handStart,&info,sizeof(info));
    }
    HandInfo handInfo()const{
        HandInfo a={};
        if(count<=handStart)memcpy(&a,buttons+handStart,sizeof(a));
        return a.tag==0x35444e48 && a.count<=12 && a.required<=12 && a.selected<=12?a:HandInfo{};
    }
    bool rerollPage()const{
        return battle && !cardPage && !exploring && !checkPage && !itemPage && !skill && !story &&
               choice[0] && choice[1] && !coveredChoice;
    }
    void setPalms(const PalmOptions& p){
        if(count>palmStart)return;
        memcpy(buttons+palmStart,&p,sizeof(p));
        palmOnly=true;
    }
    PalmOptions palmOptions()const{
        PalmOptions p={{-1,-1}};
        if(palmOnly && count<=palmStart)memcpy(&p,buttons+palmStart,sizeof(p));
        p.caption[0][27]=p.caption[1][27]=0;
        return p;
    }
    // The counter is a non-interactive container. Its unused id carries the
    // painted money band's three nonzero edges in 10-bit normalized units.
    void moneyBounds(UiRect a){
        auto pack=[](float x){return unsigned(fminf(1,fmaxf(x,0))*1023.f+.5f);};
        counter.id=pack(a.t)|(pack(a.r)<<10)|(pack(a.b)<<20);
    }
    bool owns(const Tile& tile,float u,float v)const{
        if(!tile.contains(u,v))return false;
        if(!tile.flat())for(auto& other:panels)if(other.flat() && other.contains(u,v))return false;
        return true;
    }
    // Express the fixed point on the table in the movable board's coordinates.
    static Tile placeFlat(const RoomBoard& anchor,const RoomBoard& seat,UiRect bounds,float x,float depth,float width){
        RoomPoint up={0,1,0};
        auto rt=unitRoom(seat.right),ar=unitRoom(anchor.right);
        auto d=seat.center+anchor.center*(-1)+rt*x+up*(-.442f)+rt.cross(up)*(-depth);
        float a=atan2f(dotRoom(rt.cross(up),ar),dotRoom(rt,ar));
        return {bounds.l,bounds.t,bounds.r,bounds.b,dotRoom(d,ar),d.y,-dotRoom(d,ar.cross(up)),width,a+12.566371f};
    }
    bool onFelt(const RoomBoard& anchor,const RoomBoard& seat){
        if(skill && seat.valid && anchor.valid){
            for(int i=0;i<2;i++){
                auto& p=panels[i];
                if(p.active())p=placeFlat(anchor,seat,{p.l,p.t,p.r,p.b,0},i?.293f:-.293f,.304f,.16f);
            }
            return true;
        }
        Tile status={},back={};
        if(battle && !skill && !checkPage && !story && !exploring && !itemPage && !cardPage &&
           !palmOnly && !palmDuel && !coveredChoice && anchor.valid && seat.valid &&
           !choice[0] && !choice[1] && (standaloneBack || statusButton)){
            // Small counter help buttons can share the same frame with
            // Status and Back. Collect all four before grouping the page.
            bool standalone=true;
            for(unsigned i=0;i<count;i++){
                const auto& a=buttons[i];
                if(standaloneBack!=i+1 && a.id!=statusButton){
                    if(a.r-a.l>.13f || a.b-a.t>.17f)standalone=false;
                    continue;
                }
                if(a.l<.64f || a.r-a.l>.34f || a.b-a.t>.17f)continue;
                UiRect crop={a.l-.016f,a.t-.012f,1,fminf(1,a.b+.012f),0};
                if(standaloneBack==i+1)back=placeFlat(anchor,seat,crop,-.257f,.315f,.223f);
                else if(a.id==statusButton)status=placeFlat(anchor,seat,crop,.299f,.315f,.183f);
            }
            if(!standalone || (status.active() && back.active() && status.b>back.t))
                status=back={};
        }
        if(!battle || skill || checkPage || story || exploring || itemPage ||
           (conversation.b>conversation.t && !palmOnly && !palmDuel && !status.active() && !back.active()) ||
           !anchor.valid || !seat.valid)return false;
        Tile left={},right={};
        auto region=[&](float l,float t,float r,float b,float side){
            // Preserve the original help buttons even where they protrude a
            // little beyond their parent. Never tear through a card or popup.
            for(unsigned i=0;i<count;i++){
                auto a=buttons[i];
                if(a.l>=r || a.r<=l || a.t>=b || a.b<=t)continue;
                if(card[i] || isChoice(a.id) || isCheck(a.id) || a.r-a.l>.13f || a.b-a.t>.17f)return Tile{};
                l=fminf(l,a.l-.004f);r=fmaxf(r,a.r+.004f);t=fminf(t,a.t-.004f);b=fmaxf(b,a.b+.004f);
            }
            auto level=RoomPoint{0,1,0};
            auto rt=unitRoom(seat.right),ar=unitRoom(anchor.right);
            auto d=seat.center+anchor.center*(-1)+rt*(side*.367f)+level*(-.445f)+rt.cross(level)*(-.413f);
            float angle=atan2f(dotRoom(rt.cross(level),ar),dotRoom(rt,ar))-side*.22f;
            return Tile{fmaxf(l,0),fmaxf(t,0),fminf(r,1),fminf(b,1),dotRoom(d,ar),d.y,
                        -dotRoom(d,ar.cross(level)),side<0?.196f:.233f,angle+12.566371f};
        };
        if(counter.id){
            float t=(counter.id&1023)/1023.f,r=((counter.id>>10)&1023)/1023.f,b=(counter.id>>20)/1023.f;
            if(r>.10f && r<.34f && t>.24f && b>t && b<.61f)
                left=region(0,fminf(t-.012f,.334f),fmaxf(r+.009f,.235f),fmaxf(b+.012f,.478f),-1);
        }
        if(counter.l>.60f && counter.r>counter.l && counter.t>.08f && counter.b>counter.t && counter.b<.34f)
            right=region(fminf(counter.l-.008f,.703f),fminf(counter.t-.005f,.16f),
                         1,fmaxf(counter.b+.031f,.285f),1);
        if(left.active() && right.active() && left.t<=right.b)return false;
        if(back.active() && (back.t<left.b || back.t<right.b))back={};
        if(!left.active() && !right.active() && !status.active() && !back.active() && !palmOnly && !palmDuel)return false;
        fullPage=true;groupBody();
        panels[0]=status;panels[1]=left;panels[2]=right;panels[4]=back;
        if(palmOnly || palmDuel){
            // The native status/hand-check ribbon can slide horizontally on
            // focus. Keep the tile at a fixed spot beside the right glass.
            for(unsigned i=0;i<count;i++){
                const auto& a=buttons[i];
                if(!isCheck(a.id) || a.l<.66f || a.t<.35f || a.b>.64f)continue;
                panels[0]=placeFlat(anchor,seat,{a.l-.012f,a.t-.01f,1,a.b+.01f,0},.356f,.279f,.184f);
                break;
            }
        }
        if(palmDuel){
            // Source crop only. Slate projects it above the touched card,
            // independent of the geometry used for persistent buttons.
            panels[4]={.226f,.732f,.774f,1,0,0,0,.26f,12.566371f};
        }else if(palmOnly){
            // Above the glass row from the seated player's point of view.
            // Transform the centre back into board space so drag and tilt
            // affect the floating controls only. The help hit follows this tile.
            panels[4]=placeFlat(anchor,seat,{.226f,.607f,.774f,.884f,0},0,.593f,.604f);
        }
        return true;
    }
    bool isCheck(unsigned id)const{return id && (id==statusButton || id==handButton);}
    bool isChoice(unsigned id)const{return id && (id==choice[0] || id==choice[1]);}
    bool deliberate(const UiRect* a)const{
        return a && (skill || itemPage || isChoice(a->id) || a->id==duel || isCheck(a->id) || card[a-buttons]);
    }
    void addCard(float x,float y,float w,float h,float angle,float aspect,unsigned id,bool focused){
        if(count>=44 || !(x>0 && x<1 && y>0 && y<1 && w>.015f && w<.36f && h>.03f && h<.7f &&
            fabsf(angle)<1.1f && aspect>.5f && aspect<5))return;
        cardAspect=aspect;
        card[count]=BYTE(90+roundf(angle*57.29578f));
        buttons[count++]={x-w*.5f,y-h*.5f,x+w*.5f,y+h*.5f,id};
        if(focused)raised=id;
        grouped=fullPage=true;
    }
    void add(float l,float t,float r,float b,unsigned id,int side=-1,bool wrapper=false){
        if(!id || !(r-l>.003f && b-t>.005f))return;
        if(side<0){
            if(count>=44 || r-l>=.75f || b-t>=.60f)return;
        }else if(side>1 || r-l>.42f || b-t>.85f)return;
        l=fmaxf(0,l);t=fmaxf(0,t);r=fminf(1,r);b=fminf(1,b);
        if(r-l<.003f || b-t<.005f)return;
        if(side>=0){
            // A sliver of the entering animation is not an actionable hand.
            if(r-l<.085f || b-t<.105f || (side==0?r>.46f:l<.54f))return;
            if(choice[side]){
                if(wrapper)for(unsigned i=0;i<count;i++)if(buttons[i].id==choice[side]){
                    buttons[i]={l,t,r,b,id};choice[side]=id;break;
                }
                return;
            }
            choice[side]=id;
            fullPage=grouped=true;
            if(count==44)--count;
            for(unsigned i=count;i>0;--i){buttons[i]=buttons[i-1];card[i]=card[i-1];}
            card[0]=0;
            buttons[0]={l,t,r,b,id};
            ++count;
            return;
        }
        buttons[count++]={l,t,r,b,id};
    }
    const UiRect* hit(float u,float v)const{
        // The raised right choice is inserted at index 0 and overlaps the HUD.
        if(statusButton || handButton)for(unsigned i=0;i<count;i++)
            if(isCheck(buttons[i].id) && buttons[i].contains(u,v))return &buttons[i];
        const UiRect* best=nullptr;
        const UiRect* pick=nullptr;float score=1e8f;
        for(unsigned i=0;i<count;i++){
            auto& a=buttons[i];
            if(card[i]){
                // Keep the original IDs for confirmed uses, but don't let
                // invisible card rectangles steal a help or status tap.
                if(palmDuel)continue;
                float rad=(int(card[i])-90)*.017453293f;
                float dx=(2*u-a.l-a.r)*cardAspect,dy=2*v-a.t-a.b;
                float x=(dx*cosf(rad)+dy*sinf(rad))/((a.r-a.l)*cardAspect);
                float y=(dy*cosf(rad)-dx*sinf(rad))/(a.b-a.t);
                if(fabsf(x)<=1 && fabsf(y)<=1 && x*x+y*y<score){score=x*x+y*y;pick=&a;}
                continue;
            }
            if((palmOnly && isChoice(a.id)) || (palmDuel && a.id==duel))continue;
            if((a.id==choice[0] || a.id==choice[1]) && a.contains(u,v))return &a;
            if(a.contains(u,v) && (!best || (a.r-a.l)*(a.b-a.t)<(best->r-best->l)*(best->b-best->t)))best=&a;
        }
        return pick?pick:best;
    }
    float cut(float base,bool vertical,float range,float lo=0,float hi=1)const{
        float best=base,score=1e8f;
        for(int k=-20;k<=20;k++){
            float c=base+range*k/20.f,cost=fabsf(c-base);
            for(unsigned i=0;i<count;i++){
                auto a=buttons[i];
                if(vertical && (a.b<=lo || a.t>=hi))continue;
                float start=vertical?a.l:a.t,end=vertical?a.r:a.b;
                if(c>start-.004f && c<end+.004f)cost+=1.f/(.05f+end-start);
            }
            if(cost<score){score=cost;best=c;}
        }
        return best;
    }
    bool crosses(float edge) const {
        for(auto a:{&counter,&conversation})
            if(a->b>a->t && a->t-.006f<edge && a->b+.006f>edge)return true;
        for(unsigned i=0;i<count;i++)
            if(buttons[i].t-.006f<edge && buttons[i].b+.006f>edge)return true;
        return false;
    }
    int activeCount() const {
        int n=0;
        for(auto& tile:panels)if(tile.active())n++;
        return n;
    }
    void groupBody(){
        float t=panels[0].b;
        memset(panels,0,sizeof(panels));
        if(!fullPage && t>0 && t<.4f && !crosses(t)){
            panels[0]=tiles[0];
            panels[0].b=t;
            panels[0].y=.106f+.27f*t;
        }else t=0;
        // Keep the original dialogue angular size on a continuous sheet.
        if(t==0)panels[3]={0,0,1,1,0,-.05f,.50f,.92f,0};
        else panels[3]={0,t,1,1,0,-.079f-.19f*t,.50f,.82f,0};
        grouped=true;
    }
    void arrange(){
        if(skill){
            // Fixed slots: losing Back must not move Skip under a resting finger.
            memset(panels,0,sizeof(panels));
            unsigned i=0;
            for(int j=0;j<2 && i<count;j++)if(skill & (j?SkillSkip:SkillBack)){
                auto a=buttons[i++];
                panels[j]={a.l,a.t,a.r,a.b,j?.087f:-.087f,-.156f,.48f,.15f,0};
            }
            return;
        }
        if(fullPage){groupBody();return;}
        // Keep both the normal subtitle and the lower pre-round line intact.
        // The pre-round text starts at y=385 and two lines extend beyond
        // its 450px parent bottom. Reserve through y=583 at 2160p.
        float t=dialogueBottom>.13f?.27f:.16f;
        t=fmaxf(t,dialogueBottom+.012f);
        while(t<.36f && crosses(t))t+=.005f;
        if(t>=.36f)t=0;
        float b=cut(.74f,false,.07f);
        float l=cut(.25f,true,.055f,t,b),r=cut(.75f,true,.055f,t,b);
        memcpy(panels,tiles,sizeof(panels));
        panels[0].b=t;panels[4].t=b;
        panels[0].y=.106f+.27f*t;
        for(int i=1;i<=3;i++){panels[i].t=t;panels[i].b=b;}
        panels[1].r=panels[3].l=l;panels[2].l=panels[3].r=r;
        // Preserve horizontal clearance between the tilted side panels and centre.
        for(int i=1;i<=3;i++){
            float desired=tiles[i].width*(panels[i].r-panels[i].l)/(tiles[i].r-tiles[i].l);
            panels[i].width=fminf(i==3?.414f:.191f,desired);
        }
        if(grouped || !t || crosses(b)){groupBody();return;}
        for(unsigned i=0;i<count+2;i++){
            auto a=i<count?buttons[i]:(i==count?counter:conversation);
            if(a.b<=t || a.t>=b)continue;
            if((a.l<l && a.r>l) || (a.l<r && a.r>r)){groupBody();return;}
        }
    }
};
// Merge immediately. During a fade, a clipped subpass or a single missing
// dimmer must not bring back a seam. Only hold the partition, never old UVs.
struct PanelHold {
    ULONGLONG pageUntil=0,bodyUntil=0;
    void apply(UiLayout& ui,ULONGLONG now){
        if(ui.skill){pageUntil=bodyUntil=0;return;}
        const int n=ui.activeCount();
        if(n==1)pageUntil=now+160;
        if(n<=2)bodyUntil=now+160;
        if(n>1 && now<pageUntil){ui.fullPage=true;ui.groupBody();}
        else if(n>2 && now<bodyUntil)ui.groupBody();
    }
};
// Use metres for the finger pad even on narrow, tilted panels. The returned
// UV always belongs to a real button, including at the edge of a small icon.
inline bool pointingFinger(float curl,float trigger){return curl<.76f && trigger<.50f;}
struct Finger {
    int armed=-1;
    unsigned target=0;
    Tile surface={};
    RoomPoint origin={};
    bool held=false;
    ULONGLONG last=0;
    unsigned resting=0;
    ULONGLONG restSince=0;
    bool onButton(unsigned id,bool tap,const Tile* layout){
        if(!id || (target && target!=id)){armed=-1;target=0;return false;}
        if(tap)return target==id;
        if(armed>=0){target=id;surface=layout[armed];}
        return false;
    }
    bool sample(const RoomBoard& anchor,float aspect,RoomPoint tip,ULONGLONG now,float& u,float& v,
                bool& inRange,const Tile* layout=tiles,const UiLayout* ui=nullptr){
        if(now-last>95)resting=0;
        int prev=now-last<=95?armed:-1;
        if(prev>=0 && (memcmp(&surface,&layout[prev],sizeof(Tile)) ||
                       memcmp(&origin,&anchor.center,sizeof(origin))))prev=-1;
        last=now;armed=-1;inRange=false;
        if(prev<0)target=0;
        int pick=-1;
        float depth=0,score=1;
        for(int i=0;i<tileCount;i++){
            auto& s=layout[i];
            if(!s.active() || (ui && ui->palmDuel && s.flat() && s.t==ui->panels[4].t && s.l==ui->panels[4].l))continue;
            auto p=s.plane(anchor,aspect);
            auto delta=tip+p.center*(-1);
            auto n=p.right.cross(p.up);
            float d=dotRoom(delta,n)/sqrtf(dotRoom(n,n));
            if(!(d>=-.065f && d<=.135f))continue;
            float x=.5f+.5f*dotRoom(delta,p.right)/dotRoom(p.right,p.right);
            float y=.5f-.5f*dotRoom(delta,p.up)/dotRoom(p.up,p.up);
            if(!s.contains(x,y) || (ui && !ui->owns(s,x,y)))continue;
            float gap=0;
            if(ui && !ui->hit(x,y)){
                float scale=s.width/(s.r-s.l),best=1.f,ux=0,vy=0;
                bool found=false;
                for(unsigned k=0;k<ui->count;k++){
                    auto& a=ui->buttons[k];
                    if(ui->card[k] || (ui->palmOnly && ui->isChoice(a.id)) || (ui->palmDuel && a.id==ui->duel))continue;
                    if(!ui->owns(s,(a.l+a.r)*.5f,(a.t+a.b)*.5f) && (s.flat() || ui->panels[0].flat() || ui->panels[1].flat() || ui->panels[2].flat() || ui->panels[4].flat()))continue;
                    float l=fmaxf(a.l,s.l),r=fminf(a.r,s.r),t=fmaxf(a.t,s.t),b=fminf(a.b,s.b);
                    if(l>=r || t>=b)continue;
                    float dx=scale*(x-fmaxf(l,fminf(x,r))),dy=scale*(y-fmaxf(t,fminf(y,b)))/aspect;
                    float pad=ui->deliberate(&a)?.019f:.008f;
                    if(dx*dx+dy*dy>=fminf(best,pad*pad))continue;
                    best=dx*dx+dy*dy;found=true;
                    ux=fmaxf(l+.2f*(r-l),fminf(x,r-.2f*(r-l)));
                    vy=fmaxf(t+.2f*(b-t),fminf(y,b-.2f*(b-t)));
                }
                if(!found)continue;
                gap=sqrtf(best);x=ux;y=vy;
            }
            float cost=fabsf(d)+gap;
            if(cost<score){score=cost;pick=i;depth=d;u=x;v=y;}
        }
        if(pick<0){target=resting=0;return false;}
        inRange=true;
        auto button=ui?ui->hit(u,v):nullptr;
        bool choice=ui && ui->deliberate(button);
        if(depth>=(choice?.045f:.032f))held=false;
        if(held)return false;
        if(choice && depth<=.023f){
            // A user can slide onto the side label without crossing the
            // plane's front band. Require continuous contact in that case.
            if(resting!=button->id){resting=button->id;restSince=now;}
            if((prev==pick && target==button->id) || (depth>=-.035f && now-restSince>=55)){
                target=button->id;held=true;resting=0;return true;
            }
            return false;
        }
        resting=0;
        if(depth>=.018f || prev==pick){
            if(prev!=pick)target=0;
            if(depth<=.010f){held=true;return true;}
            armed=pick;surface=layout[pick];origin=anchor.center;
        }
        return false;
    }
};
struct UiMailbox{
    volatile LONG seq;
    DWORD epoch;
    ULONGLONG tick;
    UiLayout layout;
    void send(const UiLayout& data,ULONGLONG now){
        InterlockedIncrement(&seq);
        if(memcmp(&layout,&data,sizeof(layout)))++epoch;
        layout=data;tick=now;
        InterlockedIncrement(&seq);
    }
    bool get(UiLayout& data,ULONGLONG now,ULONGLONG* stamp=nullptr)const{
        if(stamp)*stamp=0;
        for(int attempt=0;attempt<3;++attempt){
            LONG n=seq;
            if(n&1)continue;
            MemoryBarrier();
            data=layout;ULONGLONG t=tick;
            MemoryBarrier();
            if(seq!=n)continue;
            if(!t || (t>now?t-now>16:now-t>=250) || data.count>44)break;
            if(stamp)*stamp=t;
            return true;
        }
        data={};
        return false;
    }
};
static_assert(offsetof(UiMailbox,layout)==16 && sizeof(UiRect)==20,"Python widget ABI");
static_assert(offsetof(UiMailbox,layout)+offsetof(UiLayout,choice)==1128,"choice identity ABI");
static_assert(offsetof(UiMailbox,layout)+offsetof(UiLayout,duel)==1136 && offsetof(UiLayout,card)==1132,"card helper ABI");
static_assert(offsetof(UiMailbox,layout)+offsetof(UiLayout,handButton)==1208 &&
              offsetof(UiMailbox,layout)+offsetof(UiLayout,checkPage)==1212,"check page ABI");
static_assert(offsetof(UiMailbox,layout)+offsetof(UiLayout,story)==1215,"story screen ABI");
struct UiPointer{volatile LONG seq;unsigned id;float u,v;ULONGLONG tick;};
static_assert(sizeof(UiMailbox)<=1216 && sizeof(UiPointer)==24,"UI mapping");
inline UiMailbox* gameUI(SpatialControl* c){return (UiMailbox*)((BYTE*)c+256);}
inline UiMailbox* shownUI(SpatialControl* c){return (UiMailbox*)((BYTE*)c+1472);}
inline UiPointer* pointerUI(SpatialControl* c){return (UiPointer*)((BYTE*)c+2776);}
// One aligned word at byte 3840, after UiPointer. Only Draw publishes it.
// 0 = no sample, 1 = full-width menu, 2 = stereo, 3 = duplicated movie.
static_assert(2776+sizeof(UiPointer)<=2816 && 1024+2816+sizeof(LONG)<=4096,"desktop state ABI");
// Game thread owns the match seat stamp. Let the presenter route horizontal
// turns through the seat even in a build with native mouse look enabled.
inline volatile LONG* seatTick(SpatialControl* c){return (volatile LONG*)((BYTE*)c+2820);}
inline bool atSeat(SpatialControl* c,DWORD now){
    DWORD stamp=c?DWORD(*seatTick(c)):0;
    return stamp && DWORD(now-stamp)<250;
}
inline volatile LONG* desktopState(SpatialControl* c){return (volatile LONG*)((BYTE*)c+2816);}
// The Draw thread owns this snapshot. No game pointer crosses the process boundary.
struct GlassSample {
    DWORD count,selected,mode;
    bool pickup,componentHit;
    WorldRay ray()const{return !count?RayOff:pickup?RayPickup:RayGlass;}
};
// Draw validates the lift against the native glass. A zero serial means
// unknown, independently of the input helper's window delivery ACK.
struct GlassReceipt { LONG serial; DWORD taken; };
struct GlassMailbox {
    volatile LONG seq;
    DWORD pid;
    ULONGLONG tick;
    GlassSample value;
    ULONGLONG since;
    GlassReceipt receipt;
    void send(GlassSample v,ULONGLONG now,GlassReceipt result={}){
        InterlockedIncrement(&seq);
        // A second selection may open and close between two helper polls.
        if(!v.count)since=0;
        else if(!since || value.ray()!=v.ray() || value.count!=v.count)since=now;
        pid=GetCurrentProcessId();tick=now;value=v;receipt=result;
        InterlockedIncrement(&seq);
    }
};
static_assert(offsetof(GlassMailbox,value)==16 && offsetof(GlassMailbox,since)==32 &&
              offsetof(GlassSample,pickup)==12 && offsetof(GlassMailbox,receipt)==40 && sizeof(GlassMailbox)==48,"selection helper ABI");
static_assert(3856+sizeof(GlassMailbox)<=4096,"head mapping bounds");
inline GlassMailbox* glassMailbox(void* base){return (GlassMailbox*)((BYTE*)base+3856);}
struct UiHit{
    unsigned id=0;float u=0,v=0,d=10;RoomPoint point={};
    bool cast(const UiLayout& ui,const RoomBoard& anchor,float aspect,RoomPoint start,RoomPoint dir){
        for(auto& tile:ui.panels){
            if(!tile.active() || (ui.palmDuel && &tile==&ui.panels[4]))continue;
            auto p=tile.plane(anchor,aspect);
            auto normal=p.right.cross(p.up);
            float slope=dotRoom(dir,normal);
            if(slope>=-.0001f)continue;
            float distance=dotRoom(p.center+start*(-1),normal)/slope;
            if(!(distance>.005f && distance<d && distance<1.8f))continue;
            RoomPoint pos=start+dir*distance,delta=pos+p.center*(-1);
            float x=.5f+.5f*dotRoom(delta,p.right)/dotRoom(p.right,p.right);
            float y=.5f-.5f*dotRoom(delta,p.up)/dotRoom(p.up,p.up);
            if(!ui.owns(tile,x,y))continue;
            auto a=ui.hit(x,y);
            if(a){id=a->id;u=x;v=y;d=distance;point=pos;}
        }
        return id!=0;
    }
};
