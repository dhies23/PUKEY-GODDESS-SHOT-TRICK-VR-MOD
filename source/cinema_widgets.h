#pragma once
#include "spatial_ui.h"
#include "game_build.h"
// Reads only on the game thread, before Draw. No object pointer survives a frame.
// Shipping layouts verified against UWidget::IsInViewport, IsVisible
// and FName::GetPlainNameString. Ignore blueprint defaults and unloaded widgets.
enum ScreenKind { Normal, Opening, Comic, Ending, Credits, PlayerAnimation, StoryImage, Match };
inline bool useTheatre(ScreenKind k){
    return k==Opening || k==Ending || k==Credits || k==Comic || k==StoryImage;
}
inline bool updateCinema(FilmGate& gate,bool playing,ScreenKind screen,ULONGLONG now){
    // Hold the screen across brief gaps between movie widgets only. A known
    // gameplay screen needs stereo and controller input on the first frame.
    return gate.update(playing && screen!=Match && screen!=PlayerAnimation,useTheatre(screen),now);
}
inline ScreenKind classifyWidget(const char* s,int len) {
#define W(name,kind) if(len==sizeof(name)-1 && !memcmp(s,name,len)) return kind
    W("WB_MainGame_C",Match);
    W("WB_Boot_C",Opening);
    W("WB_ComicEvent_C",Comic);
    W("WB_Ending_C",Ending);
    W("WB_Ending_Kari_C",Ending);
    W("WB_Credits_C",Credits);
    W("WB_PlayerAnimation_C",PlayerAnimation);
    W("WB_ShowImageCommand_C",StoryImage);
#undef W
    return Normal;
}
// Read the final painted geometry, including DPI and render transform, only
// from visible UMG controls attached to a live viewport root.
static BYTE* liveSlate(BYTE* widget,int offset){
    auto s=*(BYTE**)(widget+offset),r=*(BYTE**)(widget+offset+8);
    return s && r && *(int*)(r+8)>0?s:nullptr;
}
enum class WidgetRole { Button, Dialogue, Counter, Conversation };
static void collectControl(BYTE* o,UiLayout& ui,unsigned id,float width,float height,WidgetRole role=WidgetRole::Button){
    __try{
        auto s=liveSlate(o,0xf8);
        if(!s || (role==WidgetRole::Button && s[0x31]!=0x19))return;
        BYTE* node=o;
        for(int depth=0;;depth++){
            if(depth==28 || !node || (*(DWORD*)(node+8)&0x38030))return;
            auto painted=liveSlate(node,0xf8);
            if(!painted || !(painted[0x31]&0x10) || *(float*)(painted+0x11c)<.01f)return;
            if(node[0xd9]&0x20){
                auto root=liveSlate(node,0x118);
                if(!root || !(root[0x31]&0x19))return;
                break;
            }
            auto slot=*(BYTE**)(node+0x30);
            if(slot){
                if(*(BYTE**)(slot+0x30)!=node)return;
                node=*(BYTE**)(slot+0x28);
            }else{
                auto tree=*(BYTE**)(node+32);
                if(!tree)return;
                node=*(BYTE**)(tree+32);
            }
        }
        auto f=(float*)s;
        float w=width,h=height;
        if(!(w>=640 && h>=360 && w<=16384 && h<=16384))return;
        if(fabsf(f[0xb0/4])>.002f || fabsf(f[0xb4/4])>.002f)return;
        float l=f[0xbc/4]/w,t=f[0xc0/4]/h;
        float right=l+f[0x90/4]*f[0xac/4]/w,bottom=t+f[0x94/4]*f[0xb8/4]/h;
        if(!(right>l && bottom>t && l<1 && right>0 && t<1 && bottom>0))return;
        if(role==WidgetRole::Dialogue){
            if(t>=-.02f && bottom>t && bottom<.36f)
                ui.dialogueBottom=fmaxf(ui.dialogueBottom,bottom);
            return;
        }
        if(role==WidgetRole::Counter)ui.counter={l,t,right,bottom,0};
        else if(role==WidgetRole::Conversation)ui.conversation={l,t,right,bottom,0};
        else ui.add(l,t,right,bottom,id);
    }__except(EXCEPTION_EXECUTE_HANDLER){}
}
static ScreenKind scanScreens(BYTE* base,const GameBuild& build,UiLayout* ui=nullptr,float width=0,float height=0) {
    __try {
        BYTE* table=base+build.objects;
        auto chunks=*(BYTE***)table;
        int count=*(int*)(table+8);
        if(!chunks || count<1 || count>500000) return Normal;
        auto blocks=(BYTE**)(base+build.names);
        ScreenKind result=Normal;
        for(int index=count-1;index>=0;--index){
            auto chunk=chunks[index>>16];
            if(!chunk) continue;
            auto o=*(BYTE**)(chunk+(index&65535)*24+8);
            if(!o || (*(DWORD*)(o+8)&0x38030)) continue;
            auto cls=*(BYTE**)(o+16);
            if(!cls) continue;
            DWORD id=*(DWORD*)(cls+24);
            if((id>>16)>=8192 || !blocks[id>>16]) continue;
            auto entry=blocks[id>>16]+2*(id&65535);
            unsigned hdr=*(unsigned short*)entry;
            if(ui && !(hdr&1) && (((hdr>>6)==6 && !memcmp(entry+2,"Button",6)) ||
                ((hdr>>6)==15 && !memcmp(entry+2,"UINavButtonBase",15)))){
                collectControl(o,*ui,index+1,width,height);
                continue;
            }
            if((hdr&1) || (hdr>>6)<9 || memcmp(entry+2,"WB_",3)) continue;
            const char* widget=(char*)entry+2;
#define NAMED(s) ((hdr>>6)==sizeof(s)-1 && !memcmp(widget,s,sizeof(s)-1))
            if(ui && (NAMED("WB_MainGame_DialogueText_C") || NAMED("WB_MainGame_RountTurnCount_C") || NAMED("WB_CommonDialogue_C"))){
                auto role=NAMED("WB_MainGame_DialogueText_C")?WidgetRole::Dialogue:
                    NAMED("WB_CommonDialogue_C")?WidgetRole::Conversation:WidgetRole::Counter;
                collectControl(o,*ui,0,width,height,role);
                continue;
            }
            if(ui && (o[0xd9]&0x20) &&
               (NAMED("WB_MainGame_BeforeStart_V2_C") || NAMED("WB_MainGame_DrawCard_C") ||
                NAMED("WB_MainGame_SelectSkillCard_C") || NAMED("WB_MainGame_StatusCheck_C") || NAMED("WB_MainGame_HandCheck_C") ||
                NAMED("WB_Choise_C") || NAMED("WB_ChoiseSimple_C") || NAMED("WB_GameMenu_C"))){
                auto root=liveSlate(o,0x118);
                if(root && (root[0x31]&0x10)){
                    ui->grouped=true;
                    // The frame and dimmer span the page, including the coin row.
                    // BeforeStart can still split when its dialogue is independent.
                    if(!NAMED("WB_MainGame_BeforeStart_V2_C"))ui->fullPage=true;
                }
            }
#undef NAMED
            ScreenKind k=classifyWidget((char*)entry+2,hdr>>6);
            if(!k || !(o[0xd9]&0x20)) continue;
            for(int off=0x118;off>=0xf8;off-=0x20) {
                auto slate=*(BYTE**)(o+off);
                auto refs=*(BYTE**)(o+off+8);
                if(!slate || !refs || *(int*)(refs+8)<=0) continue;
                if(k==Match) result=Match;
                else if(slate[0x31]&0x19){
                    if(k==Ending || k==Credits || k==Opening)return k;
                    if(result!=Match && (k==PlayerAnimation || result==Normal))result=k;
                }
                break;
            }
        }
        return result;
    } __except(EXCEPTION_EXECUTE_HANDLER) {return Normal;}
    return Normal;
}
