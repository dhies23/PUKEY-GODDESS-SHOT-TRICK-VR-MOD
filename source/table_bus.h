#pragma once
#include "spatial_ui.h"

// Separate mailboxes in unused gaps of the existing 4096-byte head frame.
// No engine addresses are shared. A press names both the original stage and
// the hand ray generation so a late helper tick cannot take the next glass.
struct LiftRequest {
    volatile LONG seq;
    DWORD id;
    ULONGLONG tick,stage,ray;
    DWORD hand,kind;
    void send(unsigned target,ULONGLONG now,ULONGLONG since,const TouchBus& bus,LONG type,volatile LONG* drink=nullptr){
        const LONG odd=InterlockedIncrement(&seq);
        id=target;tick=now;stage=since;ray=bus.raySince;hand=bus.rayHand;kind=type;
        // A lighter or hammer may also target RayGlass before the UI enters skill mode.
        if(drink)InterlockedExchange(drink,LONG(DWORD(odd)+1u));
        InterlockedIncrement(&seq);
    }
};
static_assert(sizeof(TouchBus)<=152 && sizeof(LiftRequest)==40,"lift ABI");
inline LiftRequest* liftRequest(SpatialControl* p){return (LiftRequest*)((BYTE*)p+216);}
inline volatile LONG* liftAcknowledged(SpatialControl* p){return (volatile LONG*)((BYTE*)p+2800);}
// The 48-byte gap after the desk packet. A stale card must not cause
// either the previous hand's text or a full-size panel to reappear.
struct CardPreview {
    volatile LONG seq;
    DWORD id;
    ULONGLONG tick;
    RoomPoint center;
    LONG recenter;
    DWORD broken;
    volatile LONG drinkSerial; // Only written by the corresponding lift request.
    DWORD fractured(ULONGLONG now,LONG origin)const{
        LONG s=seq;MemoryBarrier();
        DWORD cup=broken;auto t=tick;auto serial=recenter;
        MemoryBarrier();
        return !(s&1) && s==seq && serial==origin && t && t<=now+16 && now<t+125?cup:0;
    }
    void send(DWORD card,RoomPoint pos,ULONGLONG now,LONG origin,DWORD hit=0){
        InterlockedIncrement(&seq);
        id=card;center=pos;tick=now;recenter=origin;broken=hit;
        InterlockedIncrement(&seq);
    }
    bool plane(RoomBoard& board,DWORD raised,ULONGLONG now,LONG origin,const Tile& crop,float aspect,
               const float* q,const float* head)const{
        LONG s=seq;MemoryBarrier();
        DWORD card=id;auto c=center;auto stamp=tick;auto serial=recenter;
        MemoryBarrier();
        if((s&1) || s!=seq || !card || card!=raised || !stamp || stamp>now+16 ||
           now>=stamp+95 || serial!=origin || !crop.active() || !(aspect>.5f && aspect<5))return false;
        float inverse[]={-q[0],-q[1],-q[2],q[3]};
        c=(c+RoomPoint{-head[0],-head[1],-head[2]}).view(q);
        if(!(c.z<-.10f && c.z>-1.6f && fabsf(c.x)<1.5f && fabsf(c.y)<1.5f))return false;
        float distance=-c.z;
        float width=fminf(.32f,fmaxf(.164f,distance*.72f));
        float half=.5f*width/(crop.r-crop.l);
        float gap=.5f*width*(crop.b-crop.t)/((crop.r-crop.l)*aspect)+.012f;
        c.y+=gap;
        // Follow the raised card horizontally until the outer edge of
        // the headset would cut off the text.
        float limit=fmaxf(.01f,.965f*distance-.5f*width-.032f);
        c.x=fminf(limit,fmaxf(-limit,c.x));
        board.right=RoomPoint{half,0,0}.view(inverse);
        board.up=RoomPoint{0,half/aspect,0}.view(inverse);
        board.center=RoomPoint{head[0],head[1],head[2]}+c.view(inverse)+
                     board.right*(1-crop.l-crop.r)+board.up*(crop.t+crop.b-1);
        board.valid=true;
        return true;
    }
};
static_assert(976+sizeof(CardPreview)<=1024,"preview packet");
inline CardPreview* cardPreview(SpatialControl* p){return (CardPreview*)((BYTE*)p-48);}
struct DeckSkills {
    // Keep presentation separate from permission to use a skill.
    static unsigned face(unsigned code){return code & 31u;}
    static unsigned action(unsigned code){return code<=10?code:0;}
    static bool known(unsigned code){return code<64 && face(code)<=18;}
    volatile LONG seq;
    unsigned count;
    ULONGLONG tick;
    DWORD values[18]; // widget id in the low 24 bits
    template<class Resolve> void publish(const UiLayout& ui,ULONGLONG now,Resolve resolve){
        DWORD next[18]={};unsigned n=0;
        for(unsigned i=0;i<ui.count && n<18;++i)if(ui.card[i]){
            unsigned id=ui.buttons[i].id;
            unsigned skill=resolve(id);
            // A current, unlabelled card (0) is still a valid discard target.
            if(id && id<=500000 && known(skill))next[n++]=id|(skill<<24);
        }
        InterlockedIncrement(&seq);
        count=n;tick=now;memcpy(values,next,sizeof(values));
        InterlockedIncrement(&seq);
    }
    bool read(unsigned id,ULONGLONG now,unsigned& skill)const{
        for(int attempt=0;attempt<3;attempt++){
            LONG s=seq;MemoryBarrier();
            if(s&1)continue;
            auto stamp=tick;
            unsigned next=64,n=count;
            for(unsigned i=0;i<n && i<18;i++)if((values[i]&0xffffff)==id)next=values[i]>>24;
            MemoryBarrier();
            if(s!=seq)continue;
            if(!id || !stamp || n>18 || stamp>now+16 || now>=stamp+250 || !known(next))return false;
            skill=next;return true;
        }
        return false;
    }
    unsigned get(unsigned id,ULONGLONG now)const{
        unsigned result=0;
        read(id,now,result);
        return result;
    }
};
static_assert(1472+sizeof(UiMailbox)<=2688 && 2688+sizeof(DeckSkills)<=2776,"skill ABI");
inline DeckSkills* deckSkills(SpatialControl* p){return (DeckSkills*)((BYTE*)p+2688);}

// Last 24 bytes of the existing mapping, immediately after NearMailbox.
// Game -> presenter publishes the visible native widget. Presenter -> pad
// requests a single NextInput for that exact appearance, never for a later one.
struct CoinBus {
    volatile LONG64 widget; // tick (low 32), episode (30), phase (2)
    volatile LONG64 request; // tick (low 32), episode (high 32)
    volatile LONG center;
    volatile LONG pendingCard;
    static DWORD phase(ULONGLONG data){return DWORD(data>>62);}
    static DWORD episode(ULONGLONG data){return DWORD(data>>32)&0x3fffffff;}
    static bool fresh(ULONGLONG data,ULONGLONG now){return LONG(now-DWORD(data))>=-16 && LONG(now-DWORD(data))<165;}
    void publish(BYTE state,ULONGLONG now){
        ULONGLONG prev=widget;
        DWORD epoch=episode(prev);
        if(state==1 && (phase(prev)!=1 || !fresh(prev,now)))epoch=epoch==0x3fffffff?1:epoch+1;
        InterlockedExchange64(&widget,(ULONGLONG(state)<<62)|(ULONGLONG(epoch)<<32)|DWORD(now));
    }
    void confirm(DWORD epoch,LONG origin,ULONGLONG now){
        center=origin;
        InterlockedExchange64(&request,(ULONGLONG(epoch)<<32)|DWORD(now));
    }
};
static_assert(4072+sizeof(CoinBus)==4096,"coin ABI");
inline CoinBus* coinBus(SpatialControl* p){return (CoinBus*)((BYTE*)p+3048);}
