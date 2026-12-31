#pragma once
#include "frame_input_state.h"
#include "pvr_key_pulse.h"
#include "pvr_paths.h"
#include <cmath>

struct FrameControls {
    bool active=false, navigation=false, lastWorld=false;
    bool cancelTable=false;
    unsigned previous=0, worldPad=0, stickHeld=0;
    WORD keys[16]={};
    bool configured=false;
    void load() {
        const wchar_t* names[]={L"A",L"B",L"X",L"Y",L"Up",L"Down",L"Left",L"Right",
            L"View",L"Menu",L"LB",L"RB",L"L3",L"R3",L"LeftGrip",L"RightGrip"};
        const wchar_t* defaults[]={L"",L"",L"Q",L"E",L"W",L"S",L"A",L"D",L"ESC",L"O",L"Q",L"E",L"ESC",L"ENTER",L"ESC",L"ENTER"};
        for(int i=2;i<16;i++) {
            wchar_t value[32]={};
            GetPrivateProfileStringW(i>=4&&i<8?L"ui":L"buttons",names[i],defaults[i],value,32,pvr_path_w(L"frame.ini"));
            if(!_wcsicmp(value,L"ESC")) keys[i]=VK_ESCAPE;
            else if(!_wcsicmp(value,L"ENTER")) keys[i]=VK_RETURN;
            else if(!_wcsicmp(value,L"SPACE")) keys[i]=VK_SPACE;
            else if(value[0] && !value[1] && towupper(value[0])>=L'A' && towupper(value[0])<=L'Z') keys[i]=(WORD)towupper(value[0]);
        }
        configured=true;
    }
    void reset() {
        if(active) PvrReleaseKeys();
        active=navigation=cancelTable=false;
        previous=worldPad=stickHeld=0;
    }
    void apply(const PvrFrameInput& sample, HWND hwnd, bool world, bool triggerEdge, bool tableGrips=false, bool tableActive=false) {
        cancelTable=false;
        if(!configured) load();
        if(active && lastWorld!=world){
            PvrReleaseKeys();
            navigation=false;
        }
        lastWorld=world;
        active=true;
        unsigned down=sample.buttons & 0xffff;
        unsigned edge=down & ~previous;
        // Keep the physical state in previous even when the table owns this
        // squeeze. Leaving a page with the grip held must not send Enter.
        if(world && tableGrips)edge&=~(3u<<14);
        // Rolling across a diagonal must not produce a second menu step.
        const unsigned oldDir=previous&0xf0;
        const unsigned opposite=((oldDir&0x50)<<1)|((oldDir&0xa0)>>1);
        if(oldDir && (down&0xf0)!=opposite) edge &= ~0xf0u;
        previous=down;
        const float axes[]={sample.axes[2],-sample.axes[2],sample.axes[3],-sample.axes[3]};
        unsigned oldStick=stickHeld;
        for(unsigned i=0;i<4;i++){
            if(axes[i]>.55f) stickHeld|=1u<<i;
            else if(axes[i]<.25f) stickHeld&=~(1u<<i);
        }
        if(world || triggerEdge) navigation=false;
        else if((edge & 0xfffc) || (stickHeld & ~oldStick)) navigation=true;

        unsigned held=down & 0xf0;
        worldPad=world ? ((held & (0u-held)) << 4) : 0;
        unsigned dir=world ? 0 : edge & 0xf0;
        edge=(edge & ~0xf0u) | (dir & (0u-dir));
        // Coalesce simultaneous aliases, preserving sequential presses.
        bool sent[256]={};
        auto send=[&](WORD key){
            if(world && (tableActive || tableGrips) && (key==VK_RETURN || key==VK_SPACE))return;
            if(world && (tableActive || (tableGrips && (down&(3u<<14)))) && key==VK_ESCAPE){cancelTable=true;return;}
            if(key && key<256 && !sent[key]){
                sent[key]=true;
                PvrQueueKey(key,hwnd);
            }
        };
        for(unsigned i=2;i<16;i++) if(edge & (1u<<i)) send(keys[i]);
        if(!world && navigation && (edge & 1)) send(VK_RETURN);
        if(!world && (edge & 2)) send(VK_ESCAPE);
    }
};
static FrameControls frameControls;
