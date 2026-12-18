#pragma once
#include <math.h>
#include <initializer_list>

// Unused area of the 4096-byte head mapping. Each LONG has exactly one writer.
struct SpatialControl {
    volatile LONG screen; // active viewport widget
    volatile LONG center;
    volatile LONG status;  // game -> presenter
    volatile LONG supported;
    volatile LONG seq,enabled;
    ULONGLONG time;
    float hand[3],dir[3]; // head-local OpenXR metres
    volatile LONG hovered,stickTime; // helper confirms a glass via the native selector
};
static_assert(offsetof(SpatialControl,hovered)==56 && sizeof(SpatialControl)==64,"cup helper ABI");
inline SpatialControl* spatialControl(void* base) {
    return (SpatialControl*)((BYTE*)base + 1024);
}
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
    if((n&1)||!c->enabled || now-c->time>120) return false;
    hand={c->hand[0],c->hand[1],c->hand[2]};
    dir={c->dir[0],c->dir[1],c->dir[2]};
    MemoryBarrier();
    float length=dir.x*dir.x+dir.y*dir.y+dir.z*dir.z;
    return n==c->seq && length>.98f && length<1.02f &&
        hand.x*hand.x+hand.y*hand.y+hand.z*hand.z<4;
}
struct RoomBoard {
    bool valid=false;
    RoomPoint center,right,up;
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
    // Slate multiplies the source vertex by this matrix before rasterization.
    // A single horizontal split can use D3D's Z >= 0 plane, even with head roll.
    void project(const BoardEye& eye,float* m) const {
        float y[4]={m[1],m[5],m[9],m[13]};
        eye.transform(m);
        if(l!=0 || r!=1 || (t==0 && b==1))return;
        const float edge=1-2*(t==0?b:t);
        for(int i=0;i<4;i++)
            m[4*i+2]=(t==0?.002f:-.002f)*(y[i]-(i==3?edge:0));
    }
    RoomBoard plane(const RoomBoard& anchor,float aspect) const {
        RoomPoint right=anchor.right*(1/sqrtf(anchor.right.x*anchor.right.x+anchor.right.z*anchor.right.z));
        RoomPoint up={0,1,0},back=right.cross(up);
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
};
static_assert(offsetof(TouchBus,tapSeq)==56 && offsetof(TouchBus,tapTime)==72,"touch ABI");
static_assert(offsetof(TouchBus,geometry)==88 && offsetof(TouchBus,pointerGeometry)==96 && sizeof(TouchBus)<=192,"panel geometry ABI");
inline TouchBus* touchBus(SpatialControl* room){return (TouchBus*)(room+1);}
inline float dotRoom(RoomPoint a,RoomPoint b){return a.x*b.x+a.y*b.y+a.z*b.z;}
struct UiRect {
    float l,t,r,b;
    unsigned id;
    bool contains(float u,float v)const{return u>=l && u<r && v>=t && v<b;}
};
struct UiLayout {
    unsigned count;
    UiRect buttons[44];
    Tile panels[tileCount];
    float dialogueBottom;
    bool grouped,fullPage;
    UiRect counter,conversation;
    void add(float l,float t,float r,float b,unsigned id){
        if(!id || count>=44 || !(r-l>.003f && b-t>.005f && r-l<.75f && b-t<.60f))return;
        l=fmaxf(0,l);t=fmaxf(0,t);r=fminf(1,r);b=fminf(1,b);
        if(r-l<.003f || b-t<.005f)return;
        buttons[count++]={l,t,r,b,id};
    }
    const UiRect* hit(float u,float v)const{
        const UiRect* best=nullptr;
        for(unsigned i=0;i<count;i++){
            auto& a=buttons[i];
            if(a.contains(u,v) && (!best || (a.r-a.l)*(a.b-a.t)<(best->r-best->l)*(best->b-best->t)))best=&a;
        }
        return best;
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
    bool onButton(unsigned id,bool tap,const Tile* layout){
        if(!id || (target && target!=id)){armed=-1;target=0;return false;}
        if(tap)return target==id;
        if(armed>=0){target=id;surface=layout[armed];}
        return false;
    }
    bool sample(const RoomBoard& anchor,float aspect,RoomPoint tip,ULONGLONG now,float& u,float& v,
                bool& inRange,const Tile* layout=tiles,const UiLayout* ui=nullptr){
        int prev=now-last<=95?armed:-1;
        if(prev>=0 && (memcmp(&surface,&layout[prev],sizeof(Tile)) ||
                       memcmp(&origin,&anchor.center,sizeof(origin))))prev=-1;
        last=now;armed=-1;inRange=false;
        if(prev<0)target=0;
        int pick=-1;
        float depth=0,score=1;
        for(int i=0;i<tileCount;i++){
            auto& s=layout[i];
            if(!s.active())continue;
            auto p=s.plane(anchor,aspect);
            auto delta=tip+p.center*(-1);
            auto n=p.right.cross(p.up);
            float d=dotRoom(delta,n)/sqrtf(dotRoom(n,n));
            if(!(d>=-.065f && d<=.135f))continue;
            float x=.5f+.5f*dotRoom(delta,p.right)/dotRoom(p.right,p.right);
            float y=.5f-.5f*dotRoom(delta,p.up)/dotRoom(p.up,p.up);
            if(!(x>=s.l && x<s.r && y>=s.t && y<s.b))continue;
            float gap=0;
            if(ui && !ui->hit(x,y)){
                float scale=s.width/(s.r-s.l),best=.008f*.008f,ux=0,vy=0;
                bool found=false;
                for(unsigned k=0;k<ui->count;k++){
                    auto& a=ui->buttons[k];
                    float l=fmaxf(a.l,s.l),r=fminf(a.r,s.r),t=fmaxf(a.t,s.t),b=fminf(a.b,s.b);
                    if(l>=r || t>=b)continue;
                    float dx=scale*(x-fmaxf(l,fminf(x,r))),dy=scale*(y-fmaxf(t,fminf(y,b)))/aspect;
                    if(dx*dx+dy*dy>=best)continue;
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
        if(pick<0){target=0;return false;}
        inRange=true;
        if(depth>=.032f)held=false;
        if(held)return false;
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
        LONG n=seq;
        if(n&1)return false;
        MemoryBarrier();
        data=layout;ULONGLONG t=tick;
        MemoryBarrier();
        if(seq!=n)return false;
        if(!t || (t>now?t-now>16:now-t>=250) || data.count>44){
            if(stamp)*stamp=0;
            return false;
        }
        if(stamp)*stamp=t;
        return true;
    }
};
static_assert(offsetof(UiMailbox,layout)==16 && sizeof(UiRect)==20,"Python widget ABI");
struct UiPointer{volatile LONG seq;unsigned id;float u,v;ULONGLONG tick;};
static_assert(sizeof(UiMailbox)<=1216 && sizeof(UiPointer)==24,"UI mapping");
inline UiMailbox* gameUI(SpatialControl* c){return (UiMailbox*)((BYTE*)c+256);}
inline UiMailbox* shownUI(SpatialControl* c){return (UiMailbox*)((BYTE*)c+1472);}
inline UiPointer* pointerUI(SpatialControl* c){return (UiPointer*)((BYTE*)c+2776);}
// One aligned word at byte 3840, after UiPointer. Only Draw publishes it.
// 0 = no sample, 1 = full-width menu, 2 = stereo, 3 = duplicated movie.
static_assert(2776+sizeof(UiPointer)<=2816 && 1024+2816+sizeof(LONG)<=4096,"desktop state ABI");
inline volatile LONG* desktopState(SpatialControl* c){return (volatile LONG*)((BYTE*)c+2816);}
struct UiHit{
    unsigned id=0;float u=0,v=0,d=10;RoomPoint point={};
    bool cast(const UiLayout& ui,const RoomBoard& anchor,float aspect,RoomPoint start,RoomPoint dir){
        for(auto& tile:ui.panels){
            if(!tile.active())continue;
            auto p=tile.plane(anchor,aspect);
            auto normal=p.right.cross(p.up);
            float slope=dotRoom(dir,normal);
            if(slope>=-.0001f)continue;
            float distance=dotRoom(p.center+start*(-1),normal)/slope;
            if(!(distance>.005f && distance<d && distance<1.8f))continue;
            RoomPoint pos=start+dir*distance,delta=pos+p.center*(-1);
            float x=.5f+.5f*dotRoom(delta,p.right)/dotRoom(p.right,p.right);
            float y=.5f-.5f*dotRoom(delta,p.up)/dotRoom(p.up,p.up);
            if(x<tile.l||x>=tile.r||y<tile.t||y>=tile.b)continue;
            auto a=ui.hit(x,y);
            if(a){id=a->id;u=x;v=y;d=distance;point=pos;}
        }
        return id!=0;
    }
};
