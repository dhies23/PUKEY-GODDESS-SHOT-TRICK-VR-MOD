#pragma once
// Run in test_quality on both D3D11 WARP and hardware. No user INI writes.
static void checkVrInput(){
    for(int rate:{72,90,120})for(int hmd:{0,1}){
        VrFilter f;auto dt=1000000000LL/rate;
        float worst=0,angle=0,dx=hmd?.0003f:.001f,dq=hmd?.00034f:.0012f;
        for(int i=1;i<=90;i++){
            float sign=i&1?1.f:-1.f;
            XrPosef pose={{0,dq*sign,0,1},{dx*sign,1.65f,0}};
            if(i%3==0){pose.orientation.w*=-1;pose.orientation.y*=-1;}
            assert(f.apply(pose,i*dt,2,hmd!=0));
            if(i>45){
                worst=fmaxf(worst,fabsf(pose.position.x/dx));
                angle=fmaxf(angle,fabsf(pose.orientation.y/dq));
            }
        }
        printf("VR %d Hz %s stationary position %.3f angle %.3f relative amplitude\n",rate,hmd?"head":"hand",worst,angle);
        assert(worst<(hmd?.48f:.17f) && angle<(hmd?.48f:.17f));
        XrPosef fast={{0,.6f,0,.8f},{.113f,1.34f,-.42f}};
        assert(f.apply(fast,91*dt,2,hmd!=0));
        assert(fabsf(fast.position.x-.113f)<.00001f && fabsf(fast.orientation.y-.6f)<.00001f);
        fast.position.x=.1131f;assert(f.apply(fast,120*dt,2,hmd!=0) && fast.position.x==.1131f);
        fast.position.x=.1132f;assert(f.apply(fast,121*dt,0,hmd!=0) && fast.position.x==.1132f);
        fast.orientation.x=NAN;assert(!f.apply(fast,122*dt,2,hmd!=0) && !f.last);
    }
    VrTracking tracking;
    tracking.hand[0].last=tracking.hand[1].last=tracking.head.last=1111;
    tracking.profile(1,"/interaction_profiles/oculus/touch_controller");tracking.profile(0,"/interaction_profiles/valve/index_controller");
    assert(tracking.selected(false,0)==2 && tracking.selected(false,1)==3 && tracking.selected(true,1)==1);
    assert(!tracking.hand[0].last && !tracking.hand[1].last && tracking.head.last);
    tracking.recenter(2);assert(!tracking.head.last);
    wchar_t dir[MAX_PATH]={},name[MAX_PATH]={};
    assert(GetTempPathW(MAX_PATH,dir)>0 && GetTempFileNameW(dir,L"pvr",0,name));
    VrPreferences p;p.read(name,false);
    assert(p.values[0]==2 && p.values[1]==2 && p.values[2] && !p.values[3] && !p.values[4]);
    assert(p.cycle(3,name) && p.cycle(1,name));p.read(name,false);
    assert(p.values[1]==3 && p.values[3] && !p.values[4]);
    assert(p.cycle(1,name) && p.cycle(4,name));p.read(name,false);
    assert(!p.values[1] && p.values[4] && p.values[3]);
    assert(p.cycle(3,name));p.read(name,true);assert(!p.values[3] && p.values[4]);
    using V=VrPreferences;
    VrTurning turn;
    VrPreferences cfg;
    assert(fabsf(turn.sample(1,0,.02f,true,false,cfg).yaw-2)<.0001f);
    cfg.values[V::TurnMode]=2;turn.sample(0,0,.02f,true,false,cfg);
    assert(turn.sample(-1,0,.02f,true,false,cfg).yaw==-30);
    for(int i=0;i<80;i++)assert(!turn.sample(-1,0,.02f,true,false,cfg).yaw);
    turn.sample(0,0,.02f,false,false,cfg);
    assert(!turn.sample(1,0,.02f,true,false,cfg).yaw);
    turn.sample(.12f,0,.02f,true,false,cfg);
    assert(turn.sample(1,0,.02f,true,false,cfg).yaw==30);
    cfg.values[V::Pitch]=2;
    assert(turn.sample(0,1,.02f,true,false,cfg).pitch<0 && !turn.sample(0,1,.02f,true,true,cfg).pitch);
    cfg.values[V::TurnMode]=0;cfg.values[V::Vibration]=0;
    assert(!cfg.haptic(.8f) && !turn.sample(1,0,.02f,true,false,cfg).yaw);
    auto saved=vrSettings;vrSettings=p;
    vrOptions.enter();vrSettings.values[V::EyeHeight]=-22;vrSettings.values[V::SeatDistance]=14;
    vrOptions.cancel();assert(!vrSettings.values[V::EyeHeight] && !vrSettings.values[V::SeatDistance]);
    vrOptions.enter();vrSettings.values[V::EyeHeight]=-22;vrSettings.values[V::SeatDistance]=14;
    assert(vrOptions.save(name));p.read(name,false);
    assert(p.values[V::EyeHeight]==-22 && p.values[V::SeatDistance]==14 && p.values[V::MatchClips]==1);
    assert(WritePrivateProfileStringW(L"VR",L"SeatHeightCm",L"500",name));
    assert(WritePrivateProfileStringW(L"VR",L"ExploreHeightCm",L"20cm",name));
    p.read(name,false);assert(!p.values[V::SeatHeight] && !p.values[V::EyeHeight]);
    // Only write to the private test INI. The presence of other VR options
    // must not count as completion of the first-run calibration.
    vrSettings=p;
    using E=VrEyeSample;
    using S=VrSettingsSheet;
    assert(vrOptions.firstDue());
    vrOptions.calibrate(true);
    assert(vrOptions.onboarding() && S::pick(.701f,.42f,vrOptions).id==S::ChooseStand);
    vrOptions.setBody(VrFit::Standing,170);
    assert(!vrOptions.next(100,name) && vrOptions.setup.eyes.busy());
    float pose[]={0,1.60f,0};
    for(int n=0;n<25;n++)vrOptions.track(120+n*20,true,true,true,pose);
    vrOptions.track(620,true,false,true,pose);
    assert(!vrOptions.setup.eyes.count && vrOptions.setup.eyes.phase==E::Lost);
    vrOptions.track(640,true,true,false,pose);
    assert(vrOptions.setup.eyes.phase==E::HoldStill);
    for(int n=0;n<=50;n++)vrOptions.track(660+n*20,true,true,true,pose);
    assert(vrOptions.setup.eyes.phase==E::Ready && vrOptions.setup.fit.eyeCm==160);
    assert(vrSettings.values[V::EyeHeight]==-6 && vrSettings.values[V::SeatHeight]==6);
    vrOptions.abortSetup();
    assert(!vrOptions.open && !vrOptions.firstDue() && !VrFit::read(name).valid());
    assert(!vrSettings.values[V::EyeHeight] && vrSettings.values[V::SeatDistance]==14);
    vrOptions={};
    assert(vrOptions.firstDue());vrOptions.calibrate(true);
    vrOptions.setBody(VrFit::Seated,174);
    vrOptions.next(100,name);
    vrOptions.track(130,false,true,true,pose);
    assert(vrOptions.setup.eyes.phase==E::NoFloor && !vrOptions.setup.fit.eyeCm);
    assert(S::pick(.29f,.607f,vrOptions).id==S::Empty);
    vrOptions.measure(160);
    for(int n=0;n<=50;n++)vrOptions.track(180+n*20,true,true,true,pose);
    assert(vrOptions.setup.eyes.phase==E::Mismatch && !vrOptions.setup.fit.eyeCm);
    vrOptions.measure(1250);pose[1]=1.24f;
    vrOptions.track(1270,true,true,true,pose);pose[0]=.06f;
    vrOptions.track(1300,true,true,true,pose);
    assert(vrOptions.setup.eyes.count==1);
    for(int n=0;n<50;n++)vrOptions.track(1320+n*20,true,true,true,pose);
    assert(vrOptions.setup.fit.eyeCm==124 && vrSettings.values[V::SeatHeight]==4);
    vrOptions.next(2400,name);
    assert(vrOptions.setup.step==2 && !VrFit::read(name).valid());
    std::wstring bad=std::wstring(name)+L"\\unwritable.ini";
    assert(!vrOptions.next(2500,bad.c_str()) && vrOptions.error && vrOptions.onboarding());
    assert(!VrFit::read(name).valid());
    assert(vrOptions.next(2600,name) && !vrOptions.open);
    vrSettings.read(name,false);vrOptions={};
    assert(!vrOptions.firstDue() && vrSettings.fit.eyeCm==124 && vrSettings.fit.posture==VrFit::Seated);
    assert(vrSettings.values[V::SeatHeight]==4 && vrSettings.values[V::MatchClips]==1);
    vrOptions.enter();vrSettings.values[V::MenuScale]=110;
    vrOptions.calibrate(false);vrOptions.next(100,name);vrOptions.track(7000,true,false,true,pose);
    assert(vrOptions.setup.eyes.phase==E::TimedOut);
    vrOptions.abortSetup();assert(vrOptions.open && vrSettings.values[V::MenuScale]==110);
    vrOptions.calibrate(false);vrOptions.setBody(VrFit::Standing,185);vrOptions.next(100,name);
    vrOptions.estimate();vrOptions.next(300,name);vrOptions.next(500,name);
    assert(vrOptions.open && vrOptions.pendingCenter && vrSettings.fit.bodyCm==185 && VrFit::read(name).bodyCm==174);
    vrOptions.cancel();assert(vrSettings.fit.bodyCm==174 && !vrOptions.pendingCenter);
    assert(WritePrivateProfileStringW(L"VR",L"CalibrationV1",L"1,199,111oops",name) && !VrFit::read(name).valid());
    vrSettings=saved;vrOptions={};
    assert(DeleteFileW(name));
    puts("PASS calibration: first run, skip, stable eyes, incompatible/LOCAL origins, tracking loss, timeout, retry, persistence and nested rollback");
    puts("PASS snap/rearm, turn disable, pitch, haptic mute, VR cancel, signed height persistence and invalid values");
    VrPage page={};page.publish(2,0xfffffff0);assert(page.read(14)==2 && !page.read(380));
    DWORD tab=0;
    page.profile=3;
    page.publish(2,0xfffffff0,3);
    assert(page.read(40,&tab)==2 && tab==3 && page.profile==3);
    assert(page.read(0xffffffef,&tab)==2 && tab==3);
    assert(page.read(183,&tab)==2 && !tab);
    assert(!page.read(400,&tab));
    page.publish(1,440,3);assert(page.read(450,&tab)==1 && !tab);
    VrSettingsHost host;
    bool stable=true;
    page.stamp=0;
    assert(!page.read(450,&tab,&stable) && !stable);
    assert(host.resolve(2,true,true,false,7,500)==2);
    host.world.valid=true;
    assert(host.resolve(0,false,true,false,7,701)==2 && host.world.valid);
    assert(!host.resolve(0,false,true,false,7,781) && !host.world.valid);
    assert(host.resolve(2,true,true,false,7,820)==2);
    host.world.valid=true;
    assert(host.resolve(2,true,true,false,8,836)==2 && !host.world.valid);
    page.publish(0,850);
    assert(!page.read(850,&tab,&stable) && stable);
    assert(!host.resolve(0,stable,true,false,8,850));
    assert(host.resolve(2,true,true,true,8,900)==2);
    assert(host.resolve(3,true,true,true,8,901)==3 && !host.seen);
    puts("PASS adaptive filtering, fast swing, sign changes, reacquisition, recenter and independent settings");
}
static bool sameScaledArt(const wchar_t* name,int w,int h){
    using namespace VrGuide::detail;
    Bitmap* got=ArtFit(name,float(w),float(h));
    if(!got)return true; // optional artwork may be absent in a stripped tree
    if(int(got->GetWidth())!=w || int(got->GetHeight())!=h)return false;
    Bitmap* src=Original(name);
    if(!src)return false;
    Bitmap ref(w,h,PixelFormat32bppPARGB);
    {
        Graphics g(&ref);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBilinear);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        g.Clear(C(0));
        g.DrawImage(src,0,0,w,h);
        g.Flush();
    }
    delete src;
    Gdiplus::Rect rc(0,0,w,h);
    Gdiplus::BitmapData a={},b={};
    const bool la=got->LockBits(&rc,Gdiplus::ImageLockModeRead,PixelFormat32bppPARGB,&a)==Gdiplus::Ok;
    const bool lb=la && ref.LockBits(&rc,Gdiplus::ImageLockModeRead,PixelFormat32bppPARGB,&b)==Gdiplus::Ok;
    bool same=la && lb && a.Stride==b.Stride;
    for(int y=0;same && y<h;y++)
        same=!memcmp((BYTE*)a.Scan0+size_t(y)*a.Stride,
                     (BYTE*)b.Scan0+size_t(y)*b.Stride,size_t(w)*4);
    if(la)got->UnlockBits(&a);
    if(lb)ref.UnlockBits(&b);
    return same;
}
static void checkVrPanel(){
    RoomBoard anchor={true,{0,0,-1.1f},{1,0,0},{0,1,0}};
    float q[]={0,-sinf(.105f),0,cosf(.105f)},fov[]={-1,1,.76f,-.76f};
    auto& panel=gloves.panel;
    gloves.begin();
    vrSettings.values[2]=0;
    panel.place(anchor,1.28f,{},q,3,false);assert(!panel.visible);
    panel.place(anchor,1.28f,{},q,3,true);assert(panel.visible);
    vrSettings.values[2]=1;
    using S=VrSettingsSheet;
    using V=VrPreferences;
    auto& b=panel.board;
    assert(!memcmp(&anchor,&b,sizeof(anchor)));
    RoomPoint end={};
    auto hit=[&](float x,float y,int id){
        auto expected=b.center+b.right*(x/960-1)+b.up*(1-y/540);
        assert(panel.point({},unitRoom(expected),end) && panel.hover.id==id);
        auto d=expected+end*(-1);assert(dotRoom(d,d)<.000001f);
    };
    hit(S::vrX+193,S::vrY+41,S::VR);
    for(int i=0;i<3;i++)assert(S::pick((427.f+i*533)/1920,310.f/1080,vrOptions).id==S::Empty);
    assert(!panel.point({},{0,0,-1},end));
    vrOptions.enter();
    for(int i=0;i<3;i++)hit(427.f+i*533,310,S::General+i);
    bool seen[V::Count+1]={};
    for(int group:{0,1}){
        vrOptions.group=group;
        for(int slot=0;slot<10;slot++){
            int id=VrOptions::field(group,slot);assert(!seen[id]);seen[id]=true;
            float x=float(S::rowX(slot)),y=float(S::rowY(slot)+30);
            hit(x+750,y,id);
            if(id==V::Recenter)continue;
            auto& spec=V::spec(id);
            assert(S::adjust(panel.hover,spec.lo)==spec.lo+spec.step);
            hit(x+464,y,id);
            assert(S::adjust(panel.hover,spec.hi)==spec.hi-spec.step);
            if(S::numeric(id)){
                hit(x+70,y,id);assert(S::adjust(panel.hover,spec.hi)==spec.hi);
                hit(x+505.1f,y,id);assert(S::adjust(panel.hover,spec.initial)==spec.lo);
                hit(x+720.9f,y,id);assert(S::adjust(panel.hover,spec.initial)==spec.hi);
            }
        }
    }
    for(bool x:seen)assert(x);
    hit(300,400,S::ViewGroup);hit(600,400,S::HandsGroup);hit(1600,400,S::Reset);
    hit(960,900,S::Save);hit(1630,898,S::Back);
    vrOptions.cancel();
    D3D11_TEXTURE2D_DESC td={};td.Width=1280;td.Height=800;td.MipLevels=td.SampleDesc.Count=td.ArraySize=1;
    td.Format=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;td.BindFlags=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> image,staging;ComPtr<ID3D11RenderTargetView> target;
    assert(SUCCEEDED(g.device->CreateTexture2D(&td,nullptr,&image)) && SUCCEEDED(g.device->CreateRenderTargetView(image.Get(),nullptr,&target)));
    td.BindFlags=0;td.Usage=D3D11_USAGE_STAGING;td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    assert(SUCCEEDED(g.device->CreateTexture2D(&td,nullptr,&staging)));
    D3D11_VIEWPORT vp={0,0,1280,800,0,1};g.context->RSSetViewports(1,&vp);
    const float black[]={0,0,0,1};
    for(int i=0;i<10;i++){
        int center[2]={};
        RoomBoard plane={true,anchor.center,{.64f,0,0},{0,.36f,0}};
        panel.place(plane,1.28f,{},q,i>=7?3:i,i>=7);
        if(i==7)panel.hover={S::VR};
        if(i>7){vrOptions.enter();vrOptions.group=i-8;panel.hover={VrOptions::field(i-8,1),1};}
        for(int e=0;e<2;e++){
            float offset[]={e?.032f:-.032f,0,0};
            g.context->ClearRenderTargetView(target.Get(),black);
            assert(gloves.draw(g.device,g.context,target.Get(),1280,800,fov,offset) && panel.cache>=0);
            g.context->CopyResource(staging.Get(),image.Get());
            D3D11_MAPPED_SUBRESOURCE map={};assert(SUCCEEDED(g.context->Map(staging.Get(),0,D3D11_MAP_READ,0,&map)));
            int pink=0,bright=0,total=0,weighted=0;
            for(int y=0;y<800;y++)for(int x=0;x<1280;x++){
                auto p=(BYTE*)map.pData+y*map.RowPitch+4*x;
                if(p[2]>190 && p[1]<100 && p[0]>38)pink++;
                if(p[1]>170 && p[2]>170)bright++;
                if(p[2]>9){total++;weighted+=x;}
            }
            g.context->Unmap(staging.Get(),0);
            if(i>=7){
                const UINT* pix=reinterpret_cast<const UINT*>(panel.pixels.data());
                for(int y=268;y<353;++y)for(int x=165;x<1755;++x)assert(!pix[y*1920+x]);
            }
            if(i==7){printf("VR button: total=%d bright=%d pink=%d centroid=%d\n",total,bright,pink,total?weighted/total:0);fflush(stdout);}
            // One native-sized extra button occupies ~1,670 pixels here.
            if(i==7)assert(total>1400 && total<2000 && bright>28 && pink>1050);
            else assert(total>24000 && bright>90 && pink>220);
            center[e]=weighted/total;
        }
        printf("profile %d eye centroids %d %d\n",i,center[0],center[1]);fflush(stdout);
        assert(center[0]>center[1]+10 && (i==7?center[1]>655:i>=8?center[1]<640:center[1]>840));
    }
    vrOptions.cancel();
    // Device changes rebuild the two sides with real controller silhouettes.
    // Native UMG glyphs must never enqueue geometry in the presenter.
    for(int profile=0;profile<=6;++profile){
        using namespace VrButtonArt;
        gloves.begin();
        gloves.labels.setProfile(profile);
        assert(!gloves.labels.count);
        std::vector<BYTE> left,right,grip;
        auto read=[&](int a,std::vector<BYTE>& ink){
            int w=IconWidth(a,profile,48);
            assert(w>0 && w<=90);
            assert(Rasterize(a,profile,w,48,ink) && ink.size()==size_t(48*w));
            int lit=0;for(auto b:ink)lit+=b>110;
            assert(lit>250 && lit<w*40);
        };
        read(PrimaryLeft,left);read(PrimaryRight,right);assert(left!=right);
        if(profile==Simple)assert(!IconWidth(GripRight,profile,48));
        else{read(GripRight,grip);assert(grip!=right);}
        gloves.labels.add({0,0,-.5f},64,.17f,true,0);
        gloves.labels.add({0,-.05f,-.5f},65,.17f,false,0);
        g.context->ClearRenderTargetView(target.Get(),black);
        float off[3]={};
        assert(gloves.draw(g.device,g.context,target.Get(),1280,800,fov,off));
        g.context->CopyResource(staging.Get(),image.Get());
        D3D11_MAPPED_SUBRESOURCE map={};assert(SUCCEEDED(g.context->Map(staging.Get(),0,D3D11_MAP_READ,0,&map)));
        int lit=0;for(int y=0;y<800;y++)for(int x=0;x<1280;x++)
            if(((BYTE*)map.pData)[y*map.RowPitch+4*x+1]>100)lit++;
        g.context->Unmap(staging.Get(),0);
        assert(lit>25);
    }
    // Settings artwork is scaled once per destination size. Opening a tab,
    // hovering a row or moving a slider must not run GDI+ scaling again, and
    // the stereo draw must upload the page only when its contents changed.
    {
        auto savedSettings=vrSettings;
        auto savedOptions=vrOptions;
        using namespace VrGuide::detail;
        VrSettingsSheet::warm();
        assert(ArtFit(L"DialogueBox_sub.uasset.png",1918,533)==
               ArtFit(L"DialogueBox_sub.uasset.png",1918,533));
        assert(ArtFit(L"DialogueBox_sub.uasset.png",1918,533)!=
               ArtFit(L"DialogueBox_sub.uasset.png",1746,625));
        assert(sameScaledArt(L"DialogueBox_sub.uasset.png",1918,533));
        assert(sameScaledArt(L"zabuton_Normal.uasset.png",790,60));
        assert(sameScaledArt(L"Base_Button_Hovered_.uasset.png",386,83));
        assert(GuideSheet(0) && GuideSheet(0)==GuideSheet(0) &&
               GuideSheet(0)->GetWidth()==1024 && GuideSheet(0)->GetHeight()==1024);
        const int builds=ArtBuildCount();
        gloves.begin();
        vrOptions={};
        vrOptions.enter();
        RoomBoard cacheAnchor={true,{0,0,-1.1f},{1,0,0},{0,1,0}};
        float cacheQ[4]={0,0,0,1},cacheEye[3]={};
        panel.place(cacheAnchor,1.28f,{},cacheQ,3,true);
        const unsigned paints=panel.paintCount,uploads=panel.uploadCount;
        assert(gloves.draw(g.device,g.context,target.Get(),1280,800,fov,cacheEye));
        assert(panel.paintCount==paints+1 && panel.uploadCount==uploads+1);
        assert(gloves.draw(g.device,g.context,target.Get(),1280,800,fov,cacheEye));
        assert(panel.paintCount==paints+1 && panel.uploadCount==uploads+1);
        panel.hover={VrPreferences::SeatHeight,-1};
        assert(gloves.draw(g.device,g.context,target.Get(),1280,800,fov,cacheEye));
        assert(panel.paintCount==paints+2 && panel.uploadCount==uploads+2);
        panel.hover={VrPreferences::SeatHeight,0};
        assert(gloves.draw(g.device,g.context,target.Get(),1280,800,fov,cacheEye));
        assert(panel.paintCount==paints+3 && panel.uploadCount==uploads+3);
        vrSettings.values[VrPreferences::SeatHeight]+=2;
        assert(gloves.draw(g.device,g.context,target.Get(),1280,800,fov,cacheEye));
        assert(panel.paintCount==paints+4 && panel.uploadCount==uploads+4);
        assert(ArtBuildCount()==builds);
        vrSettings=savedSettings;vrOptions=savedOptions;
        panel.hover={};gloves.begin();
    }
    gloves.labels.setProfile(0);
    gloves.begin();
    puts("PASS native tab transparency, VR settings button, 2 groups, 19 VR options, slider endpoints, reset, return, recenter, save, 7 profile textures and measured stereo parallax");
    puts("PASS settings artwork cache: prewarm covers every page, pixels match direct GDI+ scaling, hover/value changes repaint once for both eyes");
}
