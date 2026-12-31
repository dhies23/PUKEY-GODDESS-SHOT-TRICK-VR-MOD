#pragma once
#include "spatial_ui.h"

// Draw -> presenter. Use exactly 3976..4071 of the existing head mapping.
// Coordinates are head-local OpenXR metres. IDs match GlassSample::selected.
struct NearTarget { RoomPoint point; unsigned id; };
struct NearMailbox {
    volatile LONG seq;
    WORD count,kind;
    ULONGLONG tick;
    NearTarget items[5];
    void send(const NearTarget* src,unsigned n,WorldRay ray,ULONGLONG now){
        InterlockedIncrement(&seq);
        count=src && n<=5 && selectionRay(ray)?WORD(n):0;
        kind=WORD(ray);
        tick=now;
        for(unsigned i=0;i<count;++i)items[i]=src[i];
        InterlockedIncrement(&seq);
    }
};
static_assert(sizeof(NearTarget)==16 && sizeof(NearMailbox)==96 &&
              offsetof(NearMailbox,items)==16 && 3976+sizeof(NearMailbox)==4072,"near targets ABI");
inline NearMailbox* nearMailbox(SpatialControl* room){
    return reinterpret_cast<NearMailbox*>(reinterpret_cast<BYTE*>(room)+(3976-1024));
}
inline unsigned readNearTargets(SpatialControl* room,NearTarget* out,ULONGLONG now){
    if(!room || !out || !selectionRay(room->supported))return 0;
    const auto* box=nearMailbox(room);
    LONG seq=box->seq;
    MemoryBarrier();
    const unsigned count=box->count,kind=box->kind;
    const auto tick=box->tick;
    if((seq&1) || count>5 || !tick || now-tick>100)return 0;
    for(unsigned i=0;i<count;++i){
        const auto item=box->items[i];
        if(!item.id || item.id>500000 || !(dotRoom(item.point,item.point)<4.f))return 0;
        out[i]=item;
    }
    MemoryBarrier();
    // An empty stage or a newly opened second selection invalidates this list
    // even if the next Draw has not finished publishing the new camera yet.
    const auto since=glassMailbox(reinterpret_cast<BYTE*>(room)-1024)->since;
    return seq==box->seq && kind==unsigned(room->supported) && since && tick>=since?count:0;
}
