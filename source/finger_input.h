#pragma once
#include <windows.h>
#include <cmath>
static const wchar_t fingerMapName[]=L"Local\\PukeVR_Fingers_072";
struct FingerPose {
    float curl[5],spread[4];
    int level; // 0 estimated, 1 partial, 2 full
};
struct FingerPacket {
    volatile LONG seq;
    unsigned valid;
    ULONGLONG tick;
    FingerPose hand[2];
};
inline bool cleanPose(FingerPose& pose){
    for(int i=0;i<9;i++){
        float& x=i<5?pose.curl[i]:pose.spread[i-5];
        if(!std::isfinite(x))return false;
        x=fminf(1.f,fmaxf(0.f,x));
    }
    return true;
}
inline bool sampleFingers(const FingerPacket* view,FingerPacket& out,ULONGLONG now){
    if(!view)return false;
    for(int i=0;i<4;i++){
        LONG seq=view->seq;
        if(seq&1)continue;
        MemoryBarrier();memcpy(&out,view,sizeof(out));MemoryBarrier();
        if(view->seq!=seq)continue;
        if(now-out.tick>=130)return false;
        for(int h=0;h<2;h++)if(!cleanPose(out.hand[h]))out.valid&=~(1u<<h);
        return out.valid!=0;
    }
    return false;
}
inline bool readFingers(FingerPacket& out,ULONGLONG now){
    static FingerPacket* view=nullptr;
    static ULONGLONG next=0;
    if(!view && now>=next){
        next=now+500;
        HANDLE map=OpenFileMappingW(FILE_MAP_READ,FALSE,fingerMapName);
        if(map){
            view=(FingerPacket*)MapViewOfFile(map,FILE_MAP_READ,0,0,sizeof(FingerPacket));
            CloseHandle(map);
        }
    }
    return sampleFingers(view,out,now);
}

inline FingerPose basicFingers(float trigger,bool grip){
    if(grip)return {{.8f,trigger,.92f,.92f,.92f},{.5f,.32f,.3f,.3f},-1};
    // Fan the free fingers as in Twohand. The index stays on the pointer axis.
    return {{.12f,trigger,.14f,.18f,.24f},{.62f,.48f,.49f,.56f},-1};
}
struct FingerFilter{
    FingerPose current={};
    ULONGLONG last=0;
    FingerPose update(const FingerPose& next,ULONGLONG now){
        float t=(!last || now-last>100 || current.level!=next.level)?1.f:1-expf(-float(now-last)/26.f);
        last=now;
        current.level=next.level;
        for(int i=0;i<5;i++)current.curl[i]+=(next.curl[i]-current.curl[i])*t;
        for(int i=0;i<4;i++)current.spread[i]+=(next.spread[i]-current.spread[i])*t;
        return current;
    }
};
