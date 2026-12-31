#pragma once
#include "spatial_ui.h"

// The last 192 bytes of Local\pukevr_head are outside the frozen panel, hand
// and glass ABIs. The presenter writes poses, Draw writes only feedback.
struct FamHands {
    RoomPoint tip[2],palm[2];
    unsigned tracked;
    unsigned ageMs; // Reader-local; reuses the mailbox's trailing padding.
};
struct FamMailbox {
    static constexpr unsigned freshMs=115;
    volatile LONG seq;
    volatile LONG feedback;
    ULONGLONG tick;
    FamHands pose;
    void send(const FamHands& hands, ULONGLONG now) {
        InterlockedIncrement(&seq);
        pose=hands; tick=now;
        InterlockedIncrement(&seq);
    }
    bool read(FamHands& hands, ULONGLONG now) const {
        for(int i=0;i<3;++i) {
            const LONG n=seq;
            MemoryBarrier();
            if(n&1)continue;
            const auto time=tick;
            const FamHands copy=pose;
            MemoryBarrier();
            if(n==seq && time && now-time<=freshMs && copy.tracked<=3) {
                hands=copy;
                hands.ageMs=unsigned(now-time);
                return true;
            }
        }
        hands={};return false;
    }
};
static_assert(offsetof(FamMailbox,pose)==16 && sizeof(FamMailbox)==72,"Fam mailbox layout");
static_assert(3856+sizeof(GlassMailbox)<=3904 && 3904+sizeof(FamMailbox)<=4096,"Fam pose ABI");
inline FamMailbox* famMailbox(SpatialControl* room) {
    return reinterpret_cast<FamMailbox*>(reinterpret_cast<BYTE*>(room)+(3904-1024));
}

inline bool famExplore(const UiLayout& ui) {
    return ui.exploring && !ui.battle && !ui.checkPage && !ui.itemPage && !ui.skill &&
           !ui.cardPage && !ui.story && !ui.choice[0] && !ui.choice[1] &&
           !(ui.fullPage && ui.count);
}

struct FamTouch {
    ULONGLONG since[2]={}, last[2]={};
    unsigned touching=0;
    static constexpr unsigned invite=4, clap=8;
    struct Palm {
        ULONGLONG since=0, last=0, raised=0, contact=0;
        bool landed=false;
    } palms[2];
    unsigned partner=0;

    // In the character's facing frame, her left palm meets the player's
    // right at (+32, +42, 173) cm. Either controller can reach this target.
    static double palmDistance(RoomPoint p,RoomPoint head) {
        const double x=head.x,y=head.y+244.,d=sqrt(x*x+y*y);
        if(!(d>=8 && d<125 && head.z>60 && head.z<275))return 1e9;
        const double side=(p.x*y-(p.y+244.)*x)/d-32.;
        const double ahead=(p.x*x+(p.y+244.)*y)/d-42.;
        const double z=p.z-173.;
        return side*side+ahead*ahead+z*z;
    }
    unsigned feedback(unsigned active) const {
        return (active&3) | ((active&clap)?partner:0);
    }

    // LV_Sandbox_SearchMode_Fam root=(0,-244,-1) cm. Centre the crown between
    // the bangs and horns, following the head's approach towards the player.
    static bool hit(RoomPoint p,RoomPoint head,bool keep) {
        const double x=head.x,y=head.y+244.,d=sqrt(x*x+y*y);
        if(!(d>=8 && d<125 && head.z>60 && head.z<275))return false;
        const double a=fmax(0.,fmin(1.,(110.-d)/48.));
        const double nearPose=a*a*(3.-2.*a);
        const double ahead=(p.x*x+(p.y+244.)*y)/d - (2.5+6.2*nearPose);
        const double side=(p.x*y-(p.y+244.)*x)/d;
        const double z=p.z-(198.-4.8*nearPose);
        const double margin=keep?3.0:0.;
        const double rx=15.2+margin,ry=15.8+margin,rz=12.1+margin;
        return (p.z>=185.-4.8*nearPose-margin) &&
               side*side/(rx*rx)+ahead*ahead/(ry*ry)+z*z/(rz*rz)<=1.;
    }
    template<typename ToWorld>
    unsigned update(bool enabled, RoomPoint head, const FamHands& hands, ToWorld convert, ULONGLONG now) {
        // Multiple Draw calls can observe one pose. Only fresh samples count
        // towards contact time, including after a stalled game frame.
        const ULONGLONG sample=now-hands.ageMs;
        for(int h=0;h<2;++h) {
            const unsigned bit=1u<<h;
            const bool tracked=enabled && (hands.tracked&bit);
            if(!tracked || sample-last[h]>FamMailbox::freshMs) {
                since[h]=last[h]=0;touching&=~bit;
                if(!tracked)continue;
            }
            auto test=[&](RoomPoint v) {
                return dotRoom(v,v)<1.38f*1.38f && hit(convert(v),head,(touching&bit)!=0);
            };
            if(test(hands.tip[h]) || test(hands.palm[h])) {
                if(!since[h])since[h]=sample;
                last[h]=sample;
                if(sample-since[h]>=32)touching|=bit;
            } else if(!(touching&bit) || now-last[h]>75) {
                since[h]=last[h]=0;touching&=~bit;
            }
        }
        // Only the palm can invite or strike. A held invitation keeps one
        // partner and one contact edge until withdrawal. Head pats win.
        if(touching || !enabled) {
            palms[0]=palms[1]={};partner=0;
            return touching;
        }
        for(int h=0;h<2;++h) {
            auto& state=palms[h];
            const unsigned bit=1u<<h;
            const auto v=hands.palm[h];
            const bool tracked=(hands.tracked&bit) && dotRoom(v,v)<1.38f*1.38f;
            if(!tracked || sample-state.last>FamMailbox::freshMs) {
                state={};partner&=~bit;
                if(!tracked)continue;
            }
            if(partner && partner!=bit) { state={};continue; }
            const double distance2=palmDistance(convert(v),head);
            const double radius=state.raised?26.:21.;
            if(!(distance2<=radius*radius)) {
                if(!state.raised || now-state.last>75) {
                    state={};partner&=~bit;
                } else state.contact=0;
                continue;
            }
            if(!state.since)state.since=sample;
            state.last=sample;
            if(!state.raised && sample-state.since>=95) {
                state.raised=sample;
                partner=bit;
                palms[1-h]={};
            }
            if(state.raised && !state.landed && sample-state.raised>=650) {
                if(distance2<=10.*10.) {
                    if(!state.contact)state.contact=sample;
                    state.landed=sample-state.contact>=32;
                } else state.contact=0;
            }
        }
        if(!partner)return 0;
        const auto& state=palms[partner-1];
        return invite | (state.landed?clap:0);
    }
};

// Express contact as an ephemeral, zero-length presence marker. Never replace
// an existing path. Windows closes and deletes it even on an abnormal exit.
struct FamFlags {
    HANDLE handles[4]={INVALID_HANDLE_VALUE,INVALID_HANDLE_VALUE,INVALID_HANDLE_VALUE,INVALID_HANDLE_VALUE};
    wchar_t names[4][MAX_PATH]={};
    bool ready=false;
    DWORD error=0;
    unsigned blocked=0;

    bool openFolder(const wchar_t* dir) {
        wchar_t pack[MAX_PATH]={};
        if(swprintf_s(pack,L"%s\\PukeVR_Fam_084_P.utoc",dir)<0)return false;
        const DWORD attr=GetFileAttributesW(pack);
        if(attr==INVALID_FILE_ATTRIBUTES || (attr&FILE_ATTRIBUTE_DIRECTORY))return false;
        for(int h=0;h<4;++h)
            if(swprintf_s(names[h],L"%s\\PukeVR_FamPat%c.flag",dir,L"LRHC"[h])<0)return false;
        return ready=true;
    }
    bool init() {
        wchar_t path[MAX_PATH]={};
        const DWORD n=GetModuleFileNameW(nullptr,path,MAX_PATH);
        if(!n || n>=MAX_PATH)return false;
        for(int i=0;i<3;++i) {
            auto end=wcsrchr(path,L'\\');
            if(!end)return false;
            *end=0;
        }
        if(wcslen(path)+58>=MAX_PATH)return false;
        wcscat_s(path,L"\\Content\\Paks\\~mods");
        return openFolder(path);
    }
    unsigned set(unsigned requested) {
        unsigned result=0;
        if(!ready)return 0;
        blocked&=requested;
        for(int h=0;h<4;++h) {
            const unsigned bit=1u<<h;
            auto& file=handles[h];
            if(bit==FamTouch::clap && !(result&FamTouch::invite))requested&=~bit;
            if(!(requested&bit)) {
                if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);
                file=INVALID_HANDLE_VALUE;
            } else if(!(blocked&bit)) {
                if(file==INVALID_HANDLE_VALUE) {
                    file=CreateFileW(names[h],GENERIC_READ|DELETE,
                        FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,CREATE_NEW,
                        FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr);
                    if(file==INVALID_HANDLE_VALUE) {
                        error=GetLastError();blocked|=bit;
                    }
                }
                if(file!=INVALID_HANDLE_VALUE)result|=bit;
            }
        }
        return result;
    }
};
