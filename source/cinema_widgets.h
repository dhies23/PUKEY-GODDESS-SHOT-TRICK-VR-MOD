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
// These viewport dialogs also appear in exploration, with no WB_MainGame.
inline bool pageWidget(const char* s,unsigned len){
    if(len<9 || memcmp(s,"WB_",3))return false;
    static const char* const names[]={
        "WB_MainGame_DrawCard_C","WB_MainGame_SelectSkillCard_C","WB_MainGame_StatusCheck_C",
        "WB_MainGame_HandCheck_C","WB_Choise_C","WB_ChoiseSimple_C","WB_GameMenu_C",
        "WB_ItemGet_C","WB_SoulResult_C","WB_SoulTrickResult_C","WB_GameOver_C",
        "WB_TutorialDialog_C","WB_Setting_C","WB_Setting_Confirm_C",
        "WB_MainGame_SelectSkillItem_C","WB_MainGame_FamTrickHelpDialog_C"
    };
    for(auto name:names)if(len==strlen(name) && !memcmp(s,name,len))return true;
    return false;
}
inline ScreenKind screenForControls(ScreenKind screen,const UiLayout& ui,bool play){
    return play && screen==Normal && ui.count && ui.grouped?Match:screen;
}
inline bool battlePanel(ScreenKind screen,const UiLayout& ui,bool play){
    return play && !ui.exploring && (screen==Match || (screen==Normal && ui.cardPage));
}
// Read the final painted geometry, including DPI and render transform, only
// from visible UMG controls attached to a live viewport root.
static BYTE* liveSlate(BYTE* widget,int offset){
    auto s=*(BYTE**)(widget+offset),r=*(BYTE**)(widget+offset+8);
    return s && r && *(int*)(r+8)>0?s:nullptr;
}
static bool pageVisible(BYTE* widget,BYTE* root,BYTE mask=0x10){
    auto own=liveSlate(widget,0xf8);
    return root && (root[0x31]&mask) && *(float*)(root+0x11c)>.01f &&
           (!own || ((own[0x31]&mask) && *(float*)(own+0x11c)>.01f));
}
enum class WidgetRole { Button, Choice, Label, Dialogue, Counter, Conversation, Status };
static bool namedWidget(BYTE** blocks,BYTE* object,const char* name){
    if(!blocks || !object)return false;
    DWORD id=*(DWORD*)(object+24);
    if((id>>16)>=8192 || !blocks[id>>16])return false;
    auto entry=blocks[id>>16]+2*(id&65535);
    unsigned hdr=*(unsigned short*)entry;
    return !(hdr&1) && (hdr>>6)==strlen(name) && !_strnicmp((const char*)entry+2,name,hdr>>6);
}
// WB_Choise uses invisible nav wrappers. Their child SButton can disappear
// during navigation. Use the painted outer widget and its live hand slot too.
static int handSide(BYTE** names,BYTE* node){
    if(namedWidget(names,node,"NavButtonLeft") || namedWidget(names,node,"Root_Hand_Left"))return 0;
    if(namedWidget(names,node,"NavButtonRight") || namedWidget(names,node,"Root_Hand_Right"))return 1;
    return -1;
}
static int labelSide(BYTE** names,BYTE* o){
    if(namedWidget(names,o,"WidgetSwitcher_Text_Left") || namedWidget(names,o,"WidgetSwitcher_Image_Left"))return 0;
    if(namedWidget(names,o,"WidgetSwitcher_Text_Right") || namedWidget(names,o,"WidgetSwitcher_Image_Right"))return 1;
    return -1;
}
// BeforeStart_V2 has 12 pages, including the empty and overflow hands. Old
// pages retain painted geometry. Validate the actual child slot against the
// UPanelWidget Slots array before using the adjacent ActiveWidgetIndex.
static bool currentHandPage(BYTE* sw,BYTE* slot,BYTE& page){
    for(int off=0x128;off<=0x1b0;off+=8){
        if(*(int*)(sw+off+8)!=12 || *(unsigned*)(sw+off+12)>64 || *(int*)(sw+off+12)<12)continue;
        BYTE** slots=*(BYTE***)(sw+off);
        if(!slots)continue;
        for(int j=0;j<12;j++)if(slots[j]==slot){
            unsigned active=*(unsigned*)(sw+off+24);
            if(active<12)page=BYTE(active+1);
            return active==unsigned(j);
        }
    }
    return false;
}
static void collectControl(BYTE* o,UiLayout& ui,unsigned id,float width,float height,WidgetRole role=WidgetRole::Button,BYTE** names=nullptr){
    __try{
        auto s=liveSlate(o,0xf8);
        if(!s || (role==WidgetRole::Button && s[0x31]!=0x19))return;
        BYTE* node=o;
        const bool label=role==WidgetRole::Label;
        int side=label?labelSide(names,o):-1;
        if(label && (side<0 || !(*(float*)(s+0x11c)>.90f)))return;
        if(role==WidgetRole::Choice){
            auto slot=*(BYTE**)(o+0x30);
            if(!slot || *(BYTE**)(slot+0x30)!=o)return;
            if(handSide(names,o)<0 && handSide(names,*(BYTE**)(slot+0x28))<0)return;
        }
        bool choice=false,card=false,duel=false,status=false,pre=false,main=false;
        const bool nav=role==WidgetRole::Button && namedWidget(names,o,"NavButton");
        const bool open=role==WidgetRole::Status || (role==WidgetRole::Button && namedWidget(names,o,"OpenButton"));
        float* hand=nullptr;
        for(int depth=0;;depth++){
            if(depth==28 || !node || (*(DWORD*)(node+8)&0x38030))return;
            auto painted=liveSlate(node,0xf8);
            // The text overlay is intentionally HitTestInvisible. Require its
            // parent hand and the rest of the viewport chain to allow input.
            if(!painted || !(painted[0x31]&((label && depth<2)?1:0x10)))return;
            if(*(float*)(painted+0x11c)<.01f && !(depth==0 && role==WidgetRole::Choice))return;
            if(names && (role==WidgetRole::Button || role==WidgetRole::Choice || label || open)){
                int found=handSide(names,node);
                if(found>=0){
                    if(side>=0 && side!=found)return;
                    side=found;
                    if((role==WidgetRole::Choice && depth==1) || (label && depth==2))hand=(float*)painted;
                }
                auto cls=*(BYTE**)(node+16);
                if(namedWidget(names,cls,"WB_Choise_C"))choice=true;
                if(nav && namedWidget(names,cls,"WB_MainGame_SkillCard_C"))card=true;
                if((nav || label) && namedWidget(names,cls,"WB_ChoiseHandItem_Right_C"))duel=true;
                if(open && namedWidget(names,cls,"WB_MainGame_StatusCheckButton_C"))status=true;
                if(namedWidget(names,cls,"WB_MainGame_BeforeStart_V2_C"))pre=true;
                if(namedWidget(names,cls,"WB_MainGame_C"))main=true;
            }
            if(node[0xd9]&0x20){
                auto root=liveSlate(node,0x118);
                if(!root || !(root[0x31]&0x10))return;
                break;
            }
            auto slot=*(BYTE**)(node+0x30);
            if(slot){
                if(*(BYTE**)(slot+0x30)!=node)return;
                node=*(BYTE**)(slot+0x28);
                if(card && node && namedWidget(names,*(BYTE**)(node+16),"WidgetSwitcher") &&
                   namedWidget(names,node,"WidgetSwitcher") && !currentHandPage(node,slot,ui.handPage))return;
            }else{
                auto tree=*(BYTE**)(node+32);
                if(!tree)return;
                node=*(BYTE**)(tree+32);
            }
        }
        if(label && (!hand || (!choice && !duel)))return;
        if((card || duel) && !pre)return;
        if(status && !pre && !main)return;
        if(role==WidgetRole::Status && !status)return;
        auto f=label && !duel?hand:(float*)s;
        float w=width,h=height;
        if(!(w>=640 && h>=360 && w<=16384 && h<=16384))return;
        if(!choice)side=-1;
        if(role==WidgetRole::Choice && side<0)return;
        float l=f[0xbc/4]/w,t=f[0xc0/4]/h;
        float right=l+f[0x90/4]*f[0xac/4]/w,bottom=t+f[0x94/4]*f[0xb8/4]/h;
        if(card || duel || status){
            float xx=f[0xac/4],xy=f[0xb0/4],yx=f[0xb4/4],yy=f[0xb8/4];
            float sx=hypotf(xx,xy),sy=hypotf(yx,yy);
            float cx=l+.5f*(f[0x90/4]*xx+f[0x94/4]*yx)/w,cy=t+.5f*(f[0x90/4]*xy+f[0x94/4]*yy)/h;
            float dx=sx*f[0x90/4]/w,dy=sy*f[0x94/4]/h;
            if(!(sx>0 && sy>0 && xx*yy-xy*yx>.98f*sx*sy && cx>0 && cx<1 && cy>0 && cy<1))return;
            if(card){
                // Focused applies a 1.125 vertical scale and lifts NavButton.
                ui.addCard(cx,cy,dx,dy,atan2f(xy,xx),w/h,id,sy/sx>1.07f && sy/sx<1.18f);
                return;
            }
            if(duel){
                // Its full-screen hand animation and the central invisible
                // NavButton are siblings. Prefer the actual painted ribbon.
                if(cx<.60f || cy<.35f || dx>.42f || dy>.7f)return;
                if(nav){ui.duelX=cx;ui.duelY=cy;}
                dx=fmaxf(.14f,dx);dy=fmaxf(.115f,dy);
            }else if(!(dx>.04f && dx<.42f && dy>.02f && dy<.22f))return;
            auto& key=duel?ui.duel:ui.statusButton;
            if(key){
                if(duel || !pre || role==WidgetRole::Status)return;
                for(unsigned i=0;i<ui.count;i++)if(ui.buttons[i].id==key){
                    ui.buttons[i]={cx-dx/2,cy-dy/2,cx+dx/2,cy+dy/2,id};key=id;return;
                }
            }
            unsigned n=ui.count;
            ui.add(cx-dx/2,cy-dy/2,cx+dx/2,cy+dy/2,id);
            if(ui.count>n)key=id;
            return;
        }
        if(side>=0 && right<l){float swap=l;l=right;right=swap;}
        if(side>=0 && bottom<t){float swap=t;t=bottom;bottom=swap;}
        if(fabsf(f[0xb0/4])>.002f || fabsf(f[0xb4/4])>.002f){
            if(side<0)return;
            // Inscribe a safe rectangle inside the animated hand's transformed NavButton.
            float ax=f[0x90/4]*f[0xac/4],ay=f[0x90/4]*f[0xb0/4];
            float bx=f[0x94/4]*f[0xb4/4],by=f[0x94/4]*f[0xb8/4];
            float cx=f[0xbc/4]/w+(ax+bx)*.5f/w,cy=f[0xc0/4]/h+(ay+by)*.5f/h;
            if(ax<0){ax=-ax;ay=-ay;}
            if(by<0){bx=-bx;by=-by;}
            if(!(ax>0 && by>0 && fabsf(ay)<.5f*ax && fabsf(bx)<.5f*by))return;
            float scale=(ax*by-ay*bx)/fmaxf(by*ax+fabsf(bx)*by,ax*by+fabsf(ay)*ax);
            l=cx-.5f*ax*scale/w;right=cx+.5f*ax*scale/w;
            t=cy-.5f*by*scale/h;bottom=cy+.5f*by*scale/h;
        }
        if(hand && fabsf(hand[0xb0/4])<.002f && fabsf(hand[0xb4/4])<.002f){
            // Both labels follow Root_Hand, not the inner SizeBox. Use the
            // same height reference even when the right nav slot is centred.
            float dx=hand[0x90/4]*hand[0xac/4]/w,dy=hand[0x94/4]*hand[0xb8/4]/h;
            if(dx>.16f && dx<.36f && dy>.35f && dy<.86f){
                float x=hand[0xbc/4]/w,y=hand[0xc0/4]/h;
                l=x+dx*(side?.09f:-.035f);right=x+dx*(side?1.035f:.91f);
                t=y+dy*(100.f/(side?749.42f:770.f));bottom=y+dy*.79f;
            }
        }
        if(!(right>l && bottom>t && l<1 && right>0 && t<1 && bottom>0))return;
        if(role==WidgetRole::Dialogue){
            if(t>=-.02f && bottom>t && bottom<.36f)
                ui.dialogueBottom=fmaxf(ui.dialogueBottom,bottom);
            return;
        }
        if(role==WidgetRole::Counter)ui.counter={l,t,right,bottom,0};
        else if(role==WidgetRole::Conversation)ui.conversation={l,t,right,bottom,0};
        else ui.add(l,t,right,bottom,id,side,role==WidgetRole::Choice);
    }__except(EXCEPTION_EXECUTE_HANDLER){}
}
// Reuse the existing screen walk. Keep only a slot number between frames and
// revalidate its class and lifetime before reading the native selection state.
static bool isSelector(BYTE* base,const GameBuild& build,BYTE* o){
    return o && *(BYTE**)o==base+build.selector && !(*(DWORD*)(o+8)&0x38030) &&
        *(BYTE**)(o+16) && *(BYTE**)(o+16)==*(BYTE**)(base+build.selectorClass);
}
static GlassSample sampleSelector(BYTE* base,const GameBuild& build,int index){
    if(index<0)return {};
    __try {
        auto table=base+build.objects;
        auto chunks=*(BYTE***)table;
        if(!chunks || index>=*(int*)(table+8) || !chunks[index>>16])return {};
        BYTE* o=*(BYTE**)(chunks[index>>16]+(index&65535)*24+8);
        if(!isSelector(base,build,o) || o[0xfa]!=1 || o[0xd0]>1)return {};
        // TSparseArray may contain holes. Reject non-inline masks or malformed sizes.
        int slots=*(int*)(o+0x70);
        auto items=*(BYTE**)(o+0x68);
        if(!items || slots<1 || slots>32 || *(int*)(o+0x90)!=slots || *(void**)(o+0x88))return {};
        DWORD mask=*(DWORD*)(o+0x78);
        GlassSample out={0,0,o[0xd0]};
        for(int i=0;i<slots;i++)if(mask&(1u<<i)){
            auto actor=*(BYTE**)(items+56*i);
            if(!actor || *(BYTE**)actor!=base+build.glass || (*(DWORD*)(actor+8)&0x38030))continue;
            ++out.count;
            if(actor==*(BYTE**)(o+0xb8))out.selected=*(DWORD*)(actor+12)+1;
        }
        return out;
    } __except(EXCEPTION_EXECUTE_HANDLER){return {};}
}
static ScreenKind scanScreens(BYTE* base,const GameBuild& build,UiLayout* ui=nullptr,float width=0,float height=0,int* selectorIndex=nullptr) {
    if(selectorIndex)*selectorIndex=-1;
    __try {
        BYTE* table=base+build.objects;
        auto chunks=*(BYTE***)table;
        int count=*(int*)(table+8);
        if(!chunks || count<1 || count>500000) return Normal;
        auto blocks=(BYTE**)(base+build.names);
        ScreenKind result=Normal;
        UiLayout labels={};bool covered=false;
        for(int index=count-1;index>=0;--index){
            auto chunk=chunks[index>>16];
            if(!chunk) continue;
            auto o=*(BYTE**)(chunk+(index&65535)*24+8);
            if(!o || (*(DWORD*)(o+8)&0x38030)) continue;
            if(selectorIndex && isSelector(base,build,o)){
                if(*selectorIndex<0 || sampleSelector(base,build,index).count)*selectorIndex=index;
                continue;
            }
            auto cls=*(BYTE**)(o+16);
            if(!cls) continue;
            DWORD id=*(DWORD*)(cls+24);
            if((id>>16)>=8192 || !blocks[id>>16]) continue;
            auto entry=blocks[id>>16]+2*(id&65535);
            unsigned hdr=*(unsigned short*)entry;
            if(ui && !(hdr&1) && (hdr>>6)==14 && !memcmp(entry+2,"WidgetSwitcher",14)){
                int side=labelSide(blocks,o);
                if(side>=0)collectControl(o,labels,index+1,width,height,WidgetRole::Label,blocks);
                continue;
            }
            if(ui && !(hdr&1) && (((hdr>>6)==6 && !memcmp(entry+2,"Button",6)) ||
                ((hdr>>6)==15 && !memcmp(entry+2,"UINavButtonBase",15)))){
                collectControl(o,*ui,index+1,width,height,WidgetRole::Button,blocks);
                continue;
            }
            if((hdr&1) || (hdr>>6)<9 || memcmp(entry+2,"WB_",3)) continue;
            const char* widget=(char*)entry+2;
#define NAMED(s) ((hdr>>6)==sizeof(s)-1 && !memcmp(widget,s,sizeof(s)-1))
            if(ui && (o[0xd9]&0x20) && NAMED("WB_SearchMode_C")){
                // Search HUD can be hit-test invisible while the main HUD is still attached.
                if(pageVisible(o,liveSlate(o,0x118),1))ui->exploring=true;
                continue;
            }
            if(ui && NAMED("WB_UINavButton_NoImage_C")){
                collectControl(o,*ui,index+1,width,height,WidgetRole::Choice,blocks);
                continue;
            }
            if(ui && NAMED("WB_MainGame_StatusCheckButton_C")){
                collectControl(o,labels,index+1,width,height,WidgetRole::Status,blocks);
                continue;
            }
            if(ui && (NAMED("WB_MainGame_DialogueText_C") || NAMED("WB_MainGame_RountTurnCount_C") ||
                      NAMED("WB_CommonDialogue_C") || NAMED("WB_CommonDialogue_ForSearch_C"))){
                auto role=NAMED("WB_MainGame_DialogueText_C")?WidgetRole::Dialogue:
                    NAMED("WB_MainGame_RountTurnCount_C")?WidgetRole::Counter:WidgetRole::Conversation;
                collectControl(o,*ui,0,width,height,role);
                continue;
            }
            if(ui && (o[0xd9]&0x20) &&
               (NAMED("WB_MainGame_BeforeStart_V2_C") || pageWidget(widget,hdr>>6))){
                auto root=liveSlate(o,0x118);
                if(NAMED("WB_MainGame_BeforeStart_V2_C") && !pageVisible(o,root))continue;
                if(root && (root[0x31]&0x10)){
                    ui->grouped=true;
                    // The frame and dimmer span the page, including the coin row.
                    // BeforeStart can still split when its dialogue is independent.
                    if(NAMED("WB_MainGame_BeforeStart_V2_C"))ui->cardPage=true;
                    else {
                        ui->fullPage=true;
                        // DrawCard hosts the same live hand when entering discard mode.
                        if(!NAMED("WB_MainGame_DrawCard_C"))covered=true;
                    }
                }
            }
#undef NAMED
            ScreenKind k=classifyWidget((char*)entry+2,hdr>>6);
            if(!k || !(o[0xd9]&0x20)) continue;
            for(int off=0x118;off>=0xf8;off-=0x20) {
                auto slate=*(BYTE**)(o+off);
                auto refs=*(BYTE**)(o+off+8);
                if(!slate || !refs || *(int*)(refs+8)<=0) continue;
                if(k==Match){if(pageVisible(o,slate))result=Match;}
                else if(slate[0x31]&0x19){
                    if(k==Ending || k==Credits || k==Opening)return k;
                    if(result!=Match && (k==PlayerAnimation || result==Normal))result=k;
                }
                break;
            }
        }
        // DisablePress dims both switchers in the live hand. A hidden nav
        // from a previous page must not veto an enabled label on this one.
        if(ui){
            for(unsigned i=0;i<labels.count;i++){
                auto a=labels.buttons[i];
                if(a.id==labels.duel || a.id==labels.statusButton){
                    auto& key=a.id==labels.duel?ui->duel:ui->statusButton;
                    if(key){
                        if(a.id==labels.duel)for(unsigned j=0;j<ui->count;j++)if(ui->buttons[j].id==key){
                            a.id=key;ui->buttons[j]=a;break;
                        }
                    }else if(ui->count<44){ui->buttons[ui->count++]=a;key=a.id;}
                    continue;
                }
                int side=a.id==labels.choice[1]?1:0;
                if(!ui->choice[side])ui->add(a.l,a.t,a.r,a.b,a.id,side);
            }
            if(covered || !ui->cardPage){
                unsigned keep=0;
                for(unsigned j=0;j<ui->count;j++){
                    unsigned key=ui->buttons[j].id;
                    if(ui->card[j] || key==ui->duel || (covered && key==ui->statusButton))continue;
                    ui->buttons[keep]=ui->buttons[j];ui->card[keep++]=0;
                }
                ui->count=keep;ui->duel=ui->raised=0;
                if(covered)ui->statusButton=0;
            }
        }
        return result;
    } __except(EXCEPTION_EXECUTE_HANDLER) {return Normal;}
    return Normal;
}
