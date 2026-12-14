#pragma once
#include <windows.h>
#include <stdint.h>
#ifndef PVR_FRAME_NAME
#define PVR_FRAME_NAME L"Local\\pukevr_frame_auto_063"
#endif
struct PvrFrameInput {
 uint32_t magic; volatile LONG seq; uint64_t tick;
 uint32_t active, buttons; float axes[6];
};
static_assert(sizeof(PvrFrameInput)==48,"Frame contract");
inline bool PvrReadFrame(PvrFrameInput& out) {
 static HANDLE h=nullptr;static PvrFrameInput* view=nullptr;
 if(!view){h=OpenFileMappingW(FILE_MAP_READ,FALSE,PVR_FRAME_NAME);if(h)view=(PvrFrameInput*)MapViewOfFile(h,FILE_MAP_READ,0,0,48);if(h&&!view){CloseHandle(h);h=nullptr;}}
 if(!view)return false;
 // A writer may be preempted mid-copy. Reuse only a recent complete
 // sample, never partial fields, and never extend its original timestamp.
 static PvrFrameInput last{};
 for(int n=0;n<4;n++){
    LONG s=view->seq;
    if(s&1) continue;
    MemoryBarrier();
    memcpy(&out,view,sizeof(out));
    MemoryBarrier();
    if(s!=view->seq) continue;
    if(out.magic!=0x4652414d || GetTickCount64()-out.tick>=150 || !(out.active&0xfffff)){
        last={};
        return false;
    }
    out.buttons &= out.active & 0xffff;
    for(int hand=0;hand<2;hand++){
        if(!(out.active&(1u<<(16+hand)))) out.axes[2*hand]=out.axes[2*hand+1]=0;
        if(!(out.active&(1u<<(18+hand)))) out.axes[4+hand]=0;
    }
    last=out;
    return true;
 }
 if(last.magic && GetTickCount64()-last.tick<50){
    out=last;
    return true;
 }
 return false;
}
