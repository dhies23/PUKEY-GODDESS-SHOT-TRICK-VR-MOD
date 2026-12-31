#pragma once
#include "table_play.h"

// Exercise the production pose, UI, props and glyph pass together. Never
// open a game window or require an XR session to inspect hand alignment.
static void previewTable(ID3D11Device* dev,ID3D11DeviceContext* ctx,
        ID3D11RenderTargetView* target,ID3D11Texture2D* dst,ID3D11Texture2D* staging){
    alignas(8) BYTE mapping[4096]={};
    auto room=spatialControl(mapping);
    std::vector<UINT> sheet(W*H);
    float q[]={0,0,0,1};
    for(int scene=0;scene<20;scene++){
        gloves.begin();
        TablePlay::Play play;
        UiLayout ui={};
        TablePlay::Input f={1000,room,true,true,false,RayOff,0,ui,
                            {true,{0,0,0},{1,0,0},{0,1,0}},16.f/9,{},q};
        play.last=990;
        for(int h=0;h<2;h++){
            auto& a=f.hands[h];
            a.valid=true;a.grip=scene>0;
            float sign=h?1.f:-1.f;
            a.x={.6f,0,-.8f*sign};a.y={0,1,0};a.z=a.x.cross(a.y);
            a.p={.139f*sign,-.014f,-.41f};
            if(scene==0){
                a.p={.093f*sign,-.002f,-.40f};
                a.x={0,0,-sign};a.y={sign,0,0};a.z=a.x.cross(a.y);
                ui.add(h?.72f:.07f,.42f,h?.93f:.28f,.77f,25+h,h);

            }else if(scene==3){
                auto& b=play.held[h];
                b.state=TablePlay::Hold::Carried;b.kind=RayGlass;b.began=900;
                b.fill=h?.4f:.93f;
            }
        }
        if(scene==0)ui.setPalms({{0,-1},{L"更改",L"就是它了"}});
        if(scene>=16){
            room->enabled=room->supported=f.kind=RayGlass;f.selecting=true;
            play.two.begin(f.now-10);
            if(scene==18)play.two.reserved[0]=81;
            DeskGlassFrame desk={};desk.count=2;desk.scale=1.35f;desk.up={0,1,0};desk.right={1,0,0};
            NearTarget points[2]={};
            for(int h=0;h<2;h++){
                auto& a=f.hands[h];a.grip=scene!=16;
                auto pos=RoomPoint{(h?1.f:-1.f)*(scene<18?.060f:.133f),-.06f,-.54f};
                a.p=a.p+TablePlay::delta(pos,a.grasp(h));
                if(scene<18)pos.x=h?.192f:0;
                if(scene==18 && !h)pos.x=0;
                desk.id[h]=81+h;desk.point[h]=pos;points[h]={pos,81u+h};
            }
            glassMailbox(mapping)->send({},f.now-1);
            glassMailbox(mapping)->send({2,0,0,false,false},f.now);
            nearMailbox(room)->send(points,2,RayGlass,f.now);
            deskGlassBus(room)->send(desk,f.now);
        }else if(scene>=12){
            const int sizes[]={4,8,10,12};
            const int count=sizes[scene-12];
            ui.cardPage=ui.palmDuel=ui.battle=true;
            for(int i=0;i<count;i++)
                ui.addCard(.12f+i*(.76f/count),.5f,.06f,.16f,0,f.aspect,i+1,false);
            ui.duel=75;ui.add(.778f,.755f,1,.87f,75);
            HandInfo info={};info.discard=1;info.count=info.required=info.selected=BYTE(count);
            info.marked=(1u<<count)-1;ui.setHand(info);
            deckSkills(room)->publish(ui,f.now,[](unsigned id){return id|32;});
            f.hands[0].p={-.135f,-.07f,-.56f};
            f.hands[1].p={.177f,-.04f,-.51f};
            f.hands[0].grip=f.hands[1].grip=false;
        }else if(scene>=8){
            auto& a=f.hands[1];
            f.hands[0].p={-.22f,-.09f,-.44f};
            f.hands[0].grip=false;
            a.p={.045f,-.039f,-.36f};
            a.x={0,-.6f,-.8f};a.y={1,0,0};a.z=a.x.cross(a.y);
            a.grip=scene==8 || scene==10;
            auto& s=play.coin;
            using Flip=TablePlay::CoinPlay;
            s.begin(f,1);
            s.since=900;s.tossed=420;
            if(scene==9){
                s.phase=Flip::Flying;s.settle={-.012f,.024f,-.30f};
                s.axis={1,0,0};s.normal={0,1,0};
                a.p={.099f,-.074f,-.365f};
            }else if(scene==10){
                s.phase=Flip::Closed;
                coinBus(room)->publish(1,f.now);
            }else if(scene==11){
                s.phase=Flip::Face;s.face=2;
                coinBus(room)->publish(2,f.now);
            }
        }else if(scene==1 || scene==2 || scene>=4){
            ui.cardPage=ui.palmDuel=ui.battle=true;
            for(int i=0;i<5;i++)ui.addCard(.3f+i*.1f,.5f,.09f,.2f,0,f.aspect,1+i,false);
            deckSkills(room)->publish(ui,f.now,[&](unsigned i){return i|(scene==4?32:0);});
            f.hands[0].p={-.144f,-.052f,-.49f};
            f.hands[0].grip=false;
            auto& a=f.hands[1];
            a.p={.128f,-.041f,-.475f};
            a.x={0,0,-1};a.y={1,0,0};a.z=a.x.cross(a.y);
            if(scene==1 || scene==4){
                a.grip=false;
                if(scene==4){
                    HandInfo info={};info.discard=1;info.required=2;info.selected=1;info.marked=2;
                    ui.setHand(info);
                }
            }else{
                a.p={.112f,.006f,-.49f};
                if(scene==2)a.p.y=.041f;
                play.actor=1;play.card=play.cardCode=play.skill=scene==2?5:scene==5?2:4;
                play.grabStart=a.p;
                play.move.begin(a,900);play.move.lifted=true;
                play.move.start=a.grasp(1);play.move.side=a.x;
                if(scene==5 || scene==7){
                    DeskGlassFrame desk={};desk.scale=1.5f;desk.right={1,0,0};desk.up={0,1,0};
                    desk.count=scene==5?2:1;desk.id[0]=81;desk.id[1]=82;
                    if(scene==5){
                        ui={};play.actor=-1;play.card=0;play.two.begin(900);
                        room->supported=f.kind=RayGlass;f.selecting=true;
                        NearTarget points[2]={};
                        for(int h=0;h<2;h++){
                            auto& b=f.hands[h];b.grip=h==0;
                            b.x={.6f,0,h?-.8f:.8f};b.y={0,1,0};b.z=b.x.cross(b.y);
                            b.p={h?.17f:-.17f,-.04f,-.54f};
                            desk.point[h]=b.grasp(h);
                            points[h]={desk.point[h],desk.id[h]};
                        }
                        glassMailbox(mapping)->send({2,0,0,false,false},f.now);
                        nearMailbox(room)->send(points,2,RayGlass,f.now);
                    }else{
                        a.grip=false;a.p={.182f,-.082f,-.48f};
                        play.tool.placed=true;play.tool.target=81;play.tool.touched=750;
                        desk.point[0]={0,-.105f,-.583f};
                    }
                    deskGlassBus(room)->send(desk,f.now);
                }
            }
        }
        auto o=play.update(f,gloves);
        if(scene>=16){
            const int cues[]={73,72,75,74};
            assert(gloves.labels.count==(scene==18?2:1));
            assert(gloves.labels.data.items[0].row==cues[scene-16] && !o.tap.id);
            drawDeskGlass(room,gloves,f.now,o.cup[0],o.cup[1],o.highlight,o.marked,true,0);
        }else if(scene>=12){
            const auto selected=ui.handInfo().selected;
            unsigned confirm=0,marks=0;
            for(unsigned k=0;k<gloves.labels.count;k++){
                auto& tag=gloves.labels.data.items[k];
                confirm+=tag.row==64 && tag.hot;
                marks+=tag.row==70;
                if(tag.row==64){
                    for(unsigned j=0;j<k;j++){
                        const auto& m=gloves.labels.data.items[j];
                        if(m.row!=70)continue;
                        float s=tag.center.z/m.center.z;
                        for(float eye:{-.032f,.032f}){
                            float dx=fabsf(tag.center.x-eye-(m.center.x-eye)*s);
                            assert(dx>=(tag.width+s*m.width)*.5f ||
                                   fabsf(tag.center.y-m.center.y*s)>=(tag.height+s*m.height)*.5f);
                        }
                    }
                }
                if(tag.row==70){
                    assert(tag.height==tag.width);
                    for(unsigned j=0;j<k;j++){
                        const auto& other=gloves.labels.data.items[j];
                        if(other.row!=70)continue;
                        for(float eye:{-.032f,.032f}){
                            auto projected=[&](RoomPoint p){return (p+RoomPoint{-eye,0,0})*(-1/p.z);};
                            float spacing=(tag.width/-tag.center.z+other.width/-other.center.z)*.5f;
                            assert(!TablePlay::close(projected(tag.center),projected(other.center),spacing));
                        }
                    }
                }
            }
            if(!confirm)fprintf(stderr,"right-hand confirmation lost: %u selected, %u labels, %u marks\n",unsigned(selected),gloves.labels.count,marks);
            assert(confirm==1 && marks==selected && gloves.labels.count==selected+2);
        }
        if(scene==3)assert(gloves.labels.count==1 && gloves.labels.data.items[0].row==7);
        if(scene==5 || scene==7){
            assert(!o.tap.id && o.highlight==(scene==5?82:81));
            if(scene==5)assert(o.cup[0]==81 && !o.cup[1]);
            drawDeskGlass(room,gloves,f.now,o.cup[0],o.cup[1],o.highlight,o.marked,true,0);
        }
        if(scene==6)assert(o.pose[1]==42 && !o.tap.id);
        if(scene==7){
            const auto& cues=gloves.labels.data.items;
            assert(gloves.labels.count==2 && cues[0].row==24 && cues[1].row==36);
            assert(cues[1].center.y==cues[0].center.y && cues[1].center.y>0);
            assert(cues[0].center.x+cues[0].width*.5f<cues[1].center.x-cues[1].width*.5f);
        }
        for(int h=0;h<2;h++){
            const auto& a=f.hands[h];
            auto pose=o.pose[h]?GloveDraw::holding(o.pose[h]):basicFingers(0,false);
            gloves.hand(a.p,a.x,a.y,a.z,h,pose,false,false,false,o.grip[h]);
        }
        assert((scene==11 || gloves.labels.count) && gloves.suit.tracked==3);
        const float bg[]={.065f,.009f,.036f,1},eye[3]={};
        float fov[]={-atanf(.60f),atanf(.60f),atanf(.60f*H/W),-atanf(.60f*H/W)};
        ctx->ClearRenderTargetView(target,bg);
        gloves.draw(dev,ctx,target,W,H,fov,eye);
        assert(gloves.labels.atlas);
        ctx->CopyResource(staging,dst);
        D3D11_MAPPED_SUBRESOURCE map={};
        assert(SUCCEEDED(ctx->Map(staging,0,D3D11_MAP_READ,0,&map)));
        unsigned ink=0;
        for(int y=0;y<H/2;y++){
            auto row=(UINT*)((BYTE*)map.pData+y*2*map.RowPitch);
            for(int x=0;x<W/2;x++){
                auto rgb=row[2*x];
                if(rgb!=row[0])++ink;
                sheet[(y+((scene%4)/2)*(H/2))*W+x+(scene%2)*(W/2)]=x<2||y<2?0xff240e1e:rgb;
            }
        }
        ctx->Unmap(staging,0);
        assert(ink>12000);
        if(scene==3)preview(sheet,L"table.png");
        if(scene==7)preview(sheet,L"confirm.png");
        if(scene==11)preview(sheet,L"coin.png");
        if(scene==15)preview(sheet,L"overflow.png");
        if(scene==19)preview(sheet,L"pair.png");
    }
    puts("PASS 4, 8, 10 and 12 selected cards, separated check marks in both eyes and live right confirmation");
    puts("PASS separate-cup and recovery icons, one shared pair cue, no duplicate selection labels");
    puts("PASS integrated hands, palm labels, discard, bell, double drink, doll in hand and floating on glass");
}
