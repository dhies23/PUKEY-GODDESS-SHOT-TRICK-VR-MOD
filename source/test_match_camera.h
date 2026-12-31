#pragma once
// Exercise the same stereo callback and hand deprojection as a live match.
static void check_match_camera(void* base){
    UiLayout ui={};
    assert(seatStage(Match,ui,false,false));
    assert(!seatStage(Normal,ui,false,false));
    ui.exploring=true;
    assert(!seatStage(Match,ui,true,true));
    ui={};ui.cardPage=true;
    assert(seatStage(Normal,ui,false,true) && !seatStage(Normal,ui,false,false));
    ui={};ui.skill=SkillActive|SkillBack;
    assert(seatStage(Normal,ui,true,true) && !seatStage(PlayerAnimation,ui,true,true));
    ui={};
    assert(seatStage(Normal,ui,true,true) && !seatStage(Comic,ui,true,true));
    assert(!seatStage(Opening,ui,true,true) && !seatStage(Credits,ui,true,true));
    auto seatRoom=spatialControl(base);
    *seatTick(seatRoom)=-15;assert(atSeat(seatRoom,35) && !atSeat(seatRoom,240));
    *seatTick(seatRoom)=0;assert(!atSeat(seatRoom,10));
    auto frame=static_cast<PvrHeadFrame*>(base);
    auto room=spatialControl(base);
    auto nearEq=[](double x,double y){return fabs(x-y)<.00005;};
    float q[]={0,0,0,1},p[]={.19f,1.71f,-.1f};
    float fov[2][4]={{-.84f,.76f,.89f,-.86f},{-.76f,.84f,.89f,-.86f}};
    float eye[2][3]={{-.033f,0,0},{.033f,0,0}};
    pvr_head_publish_fov(frame,GetTickCount64()*.001,fov,eye,1);
    pvr_mode_write(base,1);
    auto begin=[&](){
        auto stamp=GetTickCount64();
        pvr_head_publish(frame,1,stamp*.001,q,p);
        g_seat.begin(true,room->center,stamp);
        assert(g_seat.tracked);
    };
    auto render=[&](int i,double y,double z,double pitch,float units=100.f){
        FVec3 loc={0,y,z};FRot rot={pitch,-90,0};
        g_drawDepth=1;
        vt_calc_offset(nullptr,i,&rot,units,&loc);
        g_drawDepth=0;
        assert(g_offBeforeY==y && g_offBeforeZ==z);
        assert(nearEq(rot.Pitch,g_seat.rotation.Pitch) && nearEq(rot.Yaw,g_seat.rotation.Yaw));
        return loc;
    };
    begin();
    auto left=render(0,40,170,0);
    assert(nearEq(left.X,-3.3) && nearEq(left.Y,-88) && nearEq(left.Z,165));
    assert(nearEq(g_famCamera.pos.X,0) && nearEq(g_famCamera.rot.Yaw,-90));
    // An intervening HMD update must not shear the two eyes.
    p[0]+=.04f;p[1]-=.03f;p[2]-=.08f;
    pvr_head_publish(frame,1,GetTickCount64()*.001,q,p);
    auto right=render(1,20.6815,164.8236,-15);
    assert(nearEq(right.X-left.X,6.6) && nearEq(right.Y,left.Y) && nearEq(right.Z,left.Z));
    assert(g_seat.rotation.Pitch==0);
    begin();
    render(0,-18,145,0);
    auto c=g_famCamera.pos;
    assert(nearEq(c.X,4) && nearEq(c.Y,-96) && nearEq(c.Z,162));
    auto home=seatHome();
    assert(home.valid && nearEq(home.center.y,1.71) && nearEq(home.right.x,1));
    ++room->center;
    assert(!g_seat.fresh(GetTickCount64(),room->center));
    begin();
    render(0,20.6815,164.8236,-15);
    c=g_famCamera.pos;
    assert(nearEq(c.X,0) && nearEq(c.Y,-88) && nearEq(c.Z,165));
    assert(nearEq((c.Z-120.1)*.01,.449) && nearEq((c.Y+140)*.01,.52));
    assert(nearEq(26./(2*(c.Y+140)),.25));
    assert(nearEq(seatHome().center.y,p[1]) && nearEq(seatHome().center.z,p[2]-.12));
    // Raising the camera lowers the physical desk by exactly the same amount.
    for(int step:{-1,1}){
        VrComfort t={step*40,step*24,step<0?-12:24,100+step*20};
        t.send(base);
        auto r=VrComfort::read(base);
        assert(r.menu==t.menu && r.explore==t.explore && r.seat==t.seat && r.distance==t.distance);
        assert(nearEq(r.explorationZ(120),step*48));
        begin();
        auto a=render(0,20,165,0);
        VrComfort{}.send(base);
        auto b=render(1,20,165,0);
        assert(nearEq(a.Z,165+t.seat) && nearEq(b.Z,a.Z) && nearEq(a.Y,-88+t.distance) && nearEq(a.Y,b.Y));
        assert(nearEq(seatHome().center.y,p[1]-t.heightM()) && nearEq(seatHome().center.z,p[2]-t.distanceM()));
    }
    *VrComfort::word(base)=0;
    assert(VrComfort::read(base).menu==100);
    puts("PASS independent exploration height, stereo seat height, depth, UI scale and felt compensation");
    g_turnYaw=30;g_turnPitch=18;
    q[0]=sinf(-.12f);q[3]=cosf(-.12f);
    begin();
    render(0,40,170,0,120);
    assert(nearEq(g_famCamera.rot.Yaw,-60) && nearEq(g_famCamera.rot.Pitch,-.24*180/3.14159265359));
    assert(nearEq(seatHome().right.z,-.5));
    room->supported=room->enabled=RayGlass;
    // The camera used for deprojection must be the rendered centre, with
    // the original WorldToMeters. Round-trip all three known glass positions.
    TargetFrame cups={};
    cups.kind=RayGlass;cups.count=3;cups.tick=GetTickCount64();
    for(int i=0;i<3;i++){
        cups.centers[i]={26.*(i-1),-140,141};cups.ids[i]=i+1;
    }
    cups.publish(room,g_famCamera);
    auto box=nearMailbox(room);
    assert(box->count==3);
    for(int i=0;i<3;i++){
        auto a=box->items[i].point;
        for(float x:{-.15f,.15f}){
            RoomPoint hand={x,-.05f,-.12f};
            auto dir=unitRoom(a+hand*(-1));
            memcpy(room->hand,&hand,sizeof(hand));memcpy(room->dir,&dir,sizeof(dir));
            room->time=GetTickCount64();
            FVec3 from,ray;
            assert(glassProject(room,nullptr,&from,&ray));
            auto delta=a+hand*(-1);
            double t=sqrt(dotRoom(delta,delta))*120.;
            auto cup=cups.centers[i];
            assert(nearEq(from.X+t*ray.X,cup.X) && nearEq(from.Y+t*ray.Y,cup.Y) && nearEq(from.Z+t*ray.Z,cup.Z));
        }
    }
    g_seat.tick-=121;
    FVec3 from,ray;
    assert(!glassProject(room,nullptr,&from,&ray));
    g_famCamera.valid=false;
    pvr_head_publish(frame,0,GetTickCount64()*.001,q,p);
    g_seat.begin(true,room->center,GetTickCount64());
    assert(!g_seat.tracked && !seatHome().valid);
    auto frozen=render(0,40,170,0,120);
    assert(nearEq(frozen.Y,-85.6-120*.033*.5));
    assert(!g_famCamera.valid && !glassProject(room,nullptr,&from,&ray));
    begin();
    render(0,40,170,0);
    assert(g_famCamera.valid && nearEq(g_famCamera.pos.Y,-88));
    g_seat.begin(false,room->center,GetTickCount64());
    assert(!seatHome().valid);
    g_turnYaw=g_turnPitch=0;g_famCamera={};g_fovValid=g_ipdSrc=0;
    memset(room,0,sizeof(*room));
    memset(frame,0,sizeof(*frame));
    puts("PASS match seat: 52 cm to glass targets, 44.9 cm above felt, draw-card close-up removed, tracked stereo, reanchor and six world rays at 120 uu/m");
}
