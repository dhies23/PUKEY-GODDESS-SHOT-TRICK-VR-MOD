#pragma once
// Mirror the vertex shader to test the skinned Blender surface instead of
// assuming the bone centres coincide with the finger pads.
static RoomPoint skinnedPoint(const TailoredHands::Pose& pose,const TailorVertex& v){
    RoomPoint p={v.x,v.y,v.z};
    if(v.digit>=0){
        int last=v.digit==0?10:12;
        float t=fmaxf(0,fminf(1,v.t))*last;
        int i=(int)t<last?(int)t:last-1;
        auto at=[&](int j){
            auto& b=pose.bones[v.digit*13+j];
            return RoomPoint{dotRoom(b.x.v,p)+b.x.w,dotRoom(b.y.v,p)+b.y.w,dotRoom(b.z.v,p)+b.z.w};
        };
        p=p*(1-v.weight)+(at(i)*(1-(t-i))+at(i+1)*(t-i))*v.weight;
    }
    return pose.origin.v+pose.right.v*p.x+pose.up.v*p.y+pose.back.v*p.z;
}
static void checkHandle(const TailoredHands::Pose& skin,const HeldProps::Pose& p,bool report=false){
    assert(dotRoom(unitRoom(skin.up.v),p.y.axis)>.999f);
    float gap[6]={1,1,1,1,1,1},at[6]={};
    for(auto& v:tailorMesh){
        if(v.material!=0)continue;
        auto offset=skinnedPoint(skin,v)+p.center.axis*(-1);
        float h=dotRoom(offset,p.y.axis);
        if(h<-.084f || h>.014f)continue;
        // Taper through the rolled end, shaft and upper collar in tools_model.py.
        float r=h<-.070f?.0096f-(h+.070f)*(.0004f/.014f):
                h<.008f?.0096f-(h+.070f)*(.0022f/.078f):.0074f-(h-.008f)*(.0004f/.006f);
        auto planar=offset+p.y.axis*(-h);
        float d=sqrtf(dotRoom(planar,planar))-r;
        int j=v.weight<.2f?0:v.digit+1;
        if(d<gap[j]){gap[j]=d;at[j]=h;}
    }
    // The thumb closes above the index. Every finger touches a distinct
    // part of the handle, not the head or the decorative bottom cap.
    for(int j=0;j<6;j++){
        assert(fabsf(gap[j])<.001f);
        if(j>1)assert(at[j-1]-at[j]>.010f);
    }
    if(report){
        printf("Mallet palm/thumb/finger gaps (mm)");
        for(int j=0;j<6;j++)printf(" %+.2f",gap[j]*1000);
        puts("");
    }
}
static void gripSheet(ID3D11Device* dev,ID3D11DeviceContext* ctx,
        ID3D11RenderTargetView* target,ID3D11Texture2D* dst,ID3D11Texture2D* staging){
    using namespace TablePlay;
    alignas(8) BYTE block[4096]={};
    auto room=spatialControl(block);
    std::vector<UINT> sheet(W*H);
    unsigned tests[]={6,3,7,5,1,10,4,0,0};
    const float fov[]={-atanf(.36f),atanf(.36f),atanf(.36f*H/W),-atanf(.36f*H/W)};
    const float bg[]={.058f,.008f,.036f,1};
    float q[]={-.258819f,0,0,.965926f};
    float inv[]={-q[0],0,0,q[3]};
    for(int h=0;h<2;h++)for(int rot=0;rot<12;rot++){
        gloves.begin();
        UiLayout ui={};
        Input f={1000,room,true,true,false,RayOff,0,ui,{},16.f/9,{},q};
        auto& a=f.hands[h];a.valid=a.grip=true;
        float angle=rot*.52359878f;
        a.p={h?.19f:-.19f,-.15f,-.42f};
        a.x={cosf(angle),sinf(angle),0};a.y={-sinf(angle),cosf(angle),0};a.z=a.x.cross(a.y);
        auto p=AimedTool::pose(f,h,6);
        Output out={};
        AimedTool::render(f,h,6,out,gloves,p,false);
        assert(out.grip[h].valid && !out.grip[1-h].valid && gloves.props.count==1);
        gloves.hand(f.view(a.p),a.x.view(q),a.y.view(q),a.z.view(q),h,
                    GloveDraw::holding(out.pose[h]),false,false,false,out.grip[h]);
        checkHandle(gloves.suit.poses[h],gloves.props.items[0].pose);
    }
    puts("PASS mallet handle contact on palm and five digits, 12 wrist angles on both sides");
    for(int i=0;i<9;++i){
        auto skill=tests[i];
        gloves.begin();
        Play play;
        UiLayout ui={};
        ui.battle=ui.cardPage=ui.palmDuel=true;ui.raised=102;
        ui.addCard(.3f,.5f,.09f,.2f,0,16.f/9,102,false);
        Input f={1000,room,true,true,false,RayOff,0,ui,{},16.f/9,{},q};
        deckSkills(room)->publish(ui,f.now,[&](unsigned){return skill;});
        auto& a=f.hands[1];
        f.practiceCard=true; // isolate the held pose from the card fan
        a.valid=f.hands[0].valid=true;
        a.p=RoomPoint{.016f,i==0?-.074f:-.033f,i==0?-.490f:-.437f}.view(inv);
        f.hands[0].p=RoomPoint{-.22f,-.12f,-.40f}.view(inv);
        a.x=RoomPoint{0,0,-1}.view(inv);a.y={1,0,0};a.z=a.x.cross(a.y);
        play.update(f,gloves);gloves.begin();f.now+=15;a.grip=true;
        if(i>=7){
            ui={};
            auto& b=play.held[1];
            b.state=Hold::Carried;b.kind=i==7?RayGlass:RayPickup;b.began=1000;
            b.localUp={a.x.y,a.y.y,a.z.y};b.scale=i==7?1.931f:1.f;
        }
        auto o=play.update(f,gloves);
        int k=i==7?1:i==8?7:Motion::prop(skill);
        assert(o.grip[1].valid && o.pose[1]==k && gloves.props.count==1);
        gloves.hand(f.view(a.p),a.x.view(q),a.y.view(q),a.z.view(q),1,
                    GloveDraw::holding(k),false,false,false,o.grip[1]);
        if(k==8)checkHandle(gloves.suit.poses[1],gloves.props.items[0].pose,true);
        gloves.labels.count=0;
        float eye[]={.002f,0,0};
        ctx->ClearRenderTargetView(target,bg);
        assert(gloves.draw(dev,ctx,target,W,H,fov,eye));
        ctx->CopyResource(staging,dst);
        D3D11_MAPPED_SUBRESOURCE map={};
        assert(SUCCEEDED(ctx->Map(staging,0,D3D11_MAP_READ,0,&map)));
        for(int y=0;y<H/3;++y){
            auto row=(UINT*)((BYTE*)map.pData+y*3*map.RowPitch);
            for(int x=0;x<W/3;++x)
                sheet[(y+(i/3)*H/3)*W+x+(i%3)*(W/3)]=x<2||y<2?0xff1d0712:row[x*3];
        }
        ctx->Unmap(staging,0);
    }
    preview(sheet,L"test_grips.png");
}
