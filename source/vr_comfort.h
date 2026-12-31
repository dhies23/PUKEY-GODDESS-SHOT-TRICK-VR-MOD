#pragma once
#include <windows.h>

// Presenter -> game. One atomic snapshot between the 672..687 nav message
// and 736..775 pad message. A zero (old presenter) is the original camera.
struct VrComfort {
    int explore=0,seat=0,distance=0,menu=100;
    static volatile LONG* word(void* map){return (volatile LONG*)((BYTE*)map+720);}
    void send(void* map)const{
        if(!map)return;
        DWORD raw=0xD0000000u | DWORD(explore+40) | (DWORD(seat+24)<<7) |
                  (DWORD(distance+12)<<13) | (DWORD(menu-80)<<19);
        if(DWORD(*word(map))!=raw)InterlockedExchange(word(map),LONG(raw));
    }
    static VrComfort read(const void* map){
        DWORD raw=map?DWORD(*word(const_cast<void*>(map))):0;
        if((raw&0xfe000000u)!=0xd0000000u)return {};
        VrComfort v={int(raw&127)-40,int((raw>>7)&63)-24,int((raw>>13)&63)-12,int((raw>>19)&63)+80};
        return v.explore<=40 && v.seat<=24 && v.distance<=24 && v.menu<=120?v:VrComfort{};
    }
    float distanceM()const{return .12f+distance*.01f;}
    float heightM()const{return seat*.01f;}
    double explorationZ(double units)const{return explore*.01*units;}
};
