#pragma once
#include "table_play.h"
#include "pvr_paths.h"
#include <ctime>

// The local practice deck has a private head block. Native tap, coin, lift,
// focus and preview mailboxes must never receive synthetic card or glass IDs.
struct TableDebug {
    alignas(8) BYTE block[4096]={};
    TablePlay::Play practice;
    DWORD nonce=0,mode=0,skill=0,target=0,second=0;
    ULONGLONG nextRead=0,nextWrite=0;
    bool engaged=false,done=false,active=false,cancelled=false;
    const char* event="off";
    void restart(){
        ZeroMemory(block,sizeof(block));
        practice={};target=second=0;engaged=done=cancelled=false;
    }
    void state(const char* value,ULONGLONG now){
        if(!nonce || (now<nextWrite && !strcmp(event,value)))return;
        event=value;nextWrite=now+200;
        auto tmp=pvr_path_w(L"out\\table_debug.state.tmp");
        FILE* fp=_wfopen(tmp,L"wb");
        if(!fp)return;
        fprintf(fp,"{\"nonce\":%lu,\"mode\":%lu,\"skill\":%lu,\"event\":\"%s\","
                   "\"target\":%lu,\"second\":%lu,\"updated\":%lld}\n",
                nonce,mode,skill,event,target,second,(long long)time(nullptr));
        if(!fclose(fp))MoveFileExW(tmp,pvr_path_w(L"out\\table_debug.state"),MOVEFILE_REPLACE_EXISTING);
    }
    void control(ULONGLONG now){
        if(now<nextRead)return;
        nextRead=now+(mode?100:250);
        DWORD id=0,m=0,n=0;unsigned long long until=0;
        auto path=pvr_path_w(L"out\\table_debug.cmd");
        FILE* fp=_wfopen(path,L"rb");
        if(fp){
            char extra=0;
            int fields=fscanf(fp,"PVRDBG1 %lu %lu %lu %llu %c",&id,&m,&n,&until,&extra);
            fclose(fp);
            if(fields!=4 || !id || m>2 || (m?(!n || n>10):n!=0))id=0;
        }
        ULONGLONG wall=time(nullptr);
        if(!id || until<=wall || until-wall>14400){
            if(mode){mode=0;skill=0;restart();state("off",now);}
            return;
        }
        if(nonce==id)return;
        nonce=id;mode=m;skill=n;nextWrite=0;restart();
        if(!mode)state("off",now);
    }
    void coinStage(TablePlay::Input& f,const DeskGlassFrame& desk){
        auto& coin=practice.coin;
        auto room=f.room;
        if(coin.phase<=TablePlay::CoinPlay::Aiming){
            NearTarget points[5]={};
            for(unsigned i=0;i<desk.count;i++)points[i]={desk.point[i],desk.id[i]};
            auto id=coin.target;
            room->enabled=room->supported=f.kind=RayGlass;f.selecting=true;
            room->hovered=id!=0;
            glassMailbox(block)->send({desk.count,id,0,false,false},f.now);
            nearMailbox(room)->send(points,desk.count,RayGlass,f.now);
            auto bus=touchBus(room);
            bus->rayTime=f.now;bus->rayHand=coin.hand+1;
        }else{
            *liftAcknowledged(room)=coin.serial;
            auto box=coinBus(room);
            box->publish(box->request?2:1,f.now);
        }
    }
    template<class Draw> TablePlay::Output frame(const TablePlay::Input& live,Draw& draw){
        using namespace TablePlay;
        Output out;out.capture=true;
        DeskGlassFrame desk={};
        bool real=deskGlassBus(live.room)->read(desk,live.now);
        if(!real && (AimedTool::uses(skill) || skill==2 || skill==8)){
            // Temporary targets for a battle page with no live selectable row.
            desk.count=3;desk.scale=1.93f;
            desk.right=RoomPoint{1,0,0}.view(live.q);desk.up=RoomPoint{0,1,0}.view(live.q);
            auto side=RoomPoint{0,1,0}.cross(delta(live.world({0,0,1}),live.head));
            side=length2(side)>.01f?unitRoom(side):RoomPoint{1,0,0};
            desk.right=side.view(live.q);
            for(int i=0;i<3;i++){
                desk.id[i]=i+1;
                desk.point[i]=desk.right*(.24f*(i-1))+desk.up*(-.38f)+desk.right.cross(desk.up)*(-.405f);
            }
        }
        if(done || cancelled){
            deskGlassBus(spatialControl(block))->send(desk,live.now);
            state(cancelled?"cancelled":"confirmed",live.now);
            if(live.hands[1].valid)draw.label(live.view(live.hands[1].p)+RoomPoint{0,.08f,0},cancelled?31:20,.113f,true,0);
            out.marked=target;out.highlight=second;
            if(done && skill==6){
                auto& tool=practice.tool;
                if(live.hands[tool.hand].valid && live.hands[tool.hand].grip)
                    AimedTool::render(live,tool.hand,6,out,draw,AimedTool::pose(live,tool.hand,6),true);
                practice.broken.emit(live,out,draw);
            }
            if(!real && desk.count)drawDeskGlass(spatialControl(block),draw,live.now,0,0,second,target,true,out.broken);
            return out;
        }
        auto room=spatialControl(block);
        deskGlassBus(room)->send(desk,live.now);
        UiLayout ui={};ui.cardPage=ui.battle=ui.palmDuel=true;ui.raised=1;ui.handPage=1;
        ui.addCard(.5f,.5f,.115f,.21f,0,16.f/9,1,true);ui.arrange();
        deckSkills(room)->publish(ui,live.now,[&](unsigned){return skill;});
        Input f={live.now,room,true,true,false,RayOff,1,ui,live.anchor,16.f/9,live.head,live.q};
        f.practiceCard=true;
        f.hands[0]=live.hands[0];f.hands[1]=live.hands[1];f.back=live.back;
        if(!practice.coin.phase && mode==2 && !engaged && f.hands[1].valid){
            // Spawn a preview at the right controller immediately. The grip
            // must actually be squeezed before any stroke or trigger counts.
            practice={};practice.was[1]=false;
            engaged=f.hands[1].grip;
            if(!engaged){f.hands[1].grip=true;f.hands[1].trigger=false;f.tapReady=false;}
        }
        if(practice.coin.phase){
            ui={};f.canTouch=false;
            coinStage(f,desk);
        }
        if(practice.two.phase){
            ui={};f.canTouch=false;
            NearTarget items[5]={};
            for(unsigned j=0;j<desk.count;++j)items[j]={desk.point[j],desk.id[j]};
            room->enabled=room->supported=f.kind=RayGlass;f.selecting=true;
            glassMailbox(block)->send({desk.count,0,0,false,false},f.now);
            nearMailbox(room)->send(items,desk.count,RayGlass,f.now);
        }
        out=practice.update(f,draw);
        if(!real && desk.count)drawDeskGlass(room,draw,f.now,out.cup[0],out.cup[1],out.highlight,out.marked,true,out.broken);
        if(practice.two.phase){
            target=practice.two.id[0];second=practice.two.id[1];
            done=practice.two.phase==TwoGlass::Aiming;
        }else if(practice.tool.phase){
            target=practice.tool.target;done=true;
        }else if(out.cancelled){
            restart();cancelled=true;
        }else if(practice.coin.phase){
            target=practice.coin.target;
            done=practice.coin.phase==CoinPlay::Face;
        }else if(out.tap.id && !out.cancelled)done=true;
        else if(!practice.busy() && engaged){
            restart();cancelled=out.cancelled=true;
        }else{
            target=out.marked?out.marked:out.highlight;second=out.marked?out.highlight:0;
        }
        const char* result=done?"confirmed":out.cancelled?"cancelled":practice.coin.phase>=CoinPlay::Flying?
            (practice.coin.phase>=CoinPlay::Closed?"caught":"catch"):out.marked?"first":out.highlight?"contact":practice.move.activated?"holding":
            practice.actor>=0 && (mode!=2 || engaged)?"held":"ready";
        state(result,live.now);
        out.focus=out.tap={};out.focusHand=out.rayHand=-1;out.hideRay=out.capture=true;
        return out;
    }
    template<class Draw> TablePlay::Output update(TablePlay::Play& play,const TablePlay::Input& f,Draw& draw){
        control(f.now);
        bool use=mode && f.room && !f.room->status && f.room->screen==7 /* Match */ &&
                 !f.ui.story && !f.ui.exploring && !f.ui.itemPage && !f.ui.checkPage;
        if(active!=use){
            play.clear(f.room);active=use;restart();
            if(!active){
                for(int h=0;h<2;h++)play.pulled[h]=f.hands[h].trigger;
                TablePlay::Output stopped;stopped.capture=true;return stopped;
            }
        }
        if(!active){
            if(mode)state("waiting",f.now);
            return play.update(f,draw);
        }
        if(!f.enabled){state("waiting",f.now);TablePlay::Output o;o.capture=true;return o;}
        if(f.hands[0].valid)draw.label(f.view(f.hands[0].p)+RoomPoint{0,-.084f,0},38,.125f,true,0);
        return frame(f,draw);
    }
};
