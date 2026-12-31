#pragma once
#include "spatial_ui.h"

// Head block 800..975 is between the pad state (ends at 776) and SpatialControl.
// A new presenter explicitly leases the replacement, so old or stopped
// presenters never cause native glasses to be hidden.
struct DeskGlassFrame {
    DWORD count,hot;
    RoomPoint point[5];
    DWORD id[5];
    RoomPoint up,right;
    float scale;
    RoomBoard seat;
};
struct DeskGlassBus {
    volatile LONG ready,seq;
    ULONGLONG time;
    DeskGlassFrame frame;
    bool available(DWORD now)const{
        DWORD t=ready;
        return t && DWORD(now-t)<120;
    }
    void send(const DeskGlassFrame& data,ULONGLONG now){
        InterlockedIncrement(&seq);
        time=now;frame=data;
        InterlockedIncrement(&seq);
    }
    bool snapshot(DeskGlassFrame& data,ULONGLONG now)const{
        for(int attempt=0;attempt<3;attempt++){
            LONG s=seq;
            if(!(s&1)){
                MemoryBarrier();data=frame;auto t=time;MemoryBarrier();
                if(s==seq)return t && t<=now+16 && t+120>now;
            }
            YieldProcessor();
        }
        return false;
    }
    bool read(DeskGlassFrame& data,ULONGLONG now)const{
        return snapshot(data,now) && data.count && data.count<=5 && data.scale>.25f && data.scale<3;
    }
};
static_assert(offsetof(DeskGlassFrame,scale)==112 && sizeof(DeskGlassBus)==176 && 800+sizeof(DeskGlassBus)<=1024,"desk glass head mapping");
inline DeskGlassBus* deskGlassBus(SpatialControl* room){return (DeskGlassBus*)((BYTE*)room-224);}
template<class Draw> inline unsigned drawDeskGlass(SpatialControl* room,Draw& draw,ULONGLONG now,DWORD left=0,DWORD right=0,DWORD contact=0,DWORD marked=0,bool usingTool=false,DWORD broken=0){
    DeskGlassFrame f={};
    if(!room || !deskGlassBus(room)->read(f,now))return 0;
    RoomPoint x=f.right*f.scale,y=f.up*f.scale,z=f.right.cross(f.up)*f.scale;
    unsigned drawn=0;
    for(unsigned i=0;i<f.count;i++){
        if(f.id[i]==left || f.id[i]==right || f.id[i]==broken)continue;
        ++drawn;
        bool glow=contact==f.id[i] || marked==f.id[i] || (!usingTool && f.hot==f.id[i]);
        draw.prop(1,f.point[i],x,y,z,.88f,glow);
    }
    return drawn;
}
