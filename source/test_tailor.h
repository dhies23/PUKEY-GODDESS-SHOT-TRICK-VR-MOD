#pragma once
// Render the same gestures as the Blender scene through the actual presenter.
static void testTailor(ID3D11Device* dev,ID3D11DeviceContext* ctx){
    float lo=1,hi=-1,heel=-1,tip=1;
    int light=0,dark=0;
    for(const auto& v:tailorMesh){
        assert(v.z<.050f && (v.material==0 || v.material==1));
        assert(v.digit>=-1 && v.digit<=4 && fabsf(v.paint)<=1.001f);
        if(v.material)continue;
        if(v.z>-.024f && v.z<-.005f && v.x>-.002f){
            lo=fminf(lo,v.y);hi=fmaxf(hi,v.y);
        }
        heel=fmaxf(heel,v.z);tip=fminf(tip,v.z);
        if(v.paint>.4f)light++;
        if(v.paint<-.4f)dark++;
    }
    float span=(hi-lo)*GloveDraw::breadth;
    printf("Hand only: length %.1f mm palm %.1f mm wrist %.1f mm\n",(heel-tip)*1000,span*1000,heel*1000);
    assert(heel-tip>.171f && heel-tip<.182f && span>.078f && span<.084f);
    assert(light>500 && dark>500);
    const UINT w=1440,h=900;
    D3D11_TEXTURE2D_DESC d={};
    d.Width=w;d.Height=h;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
    d.Format=DXGI_FORMAT_R8G8B8A8_TYPELESS;d.BindFlags=D3D11_BIND_RENDER_TARGET;
    ID3D11Texture2D *tex=nullptr,*cpu=nullptr;
    assert(SUCCEEDED(dev->CreateTexture2D(&d,nullptr,&tex)));
    d.BindFlags=0;d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    assert(SUCCEEDED(dev->CreateTexture2D(&d,nullptr,&cpu)));
    D3D11_VIEWPORT vp={0,0,float(w),float(h),0,1};
    ctx->RSSetViewports(1,&vp);
    struct Result{int white,shadow,black,coat,red,pink,outline,clear;double sum;};
    auto shot=[&](float offset,bool srgb,const char* out,bool transparent=false){
        D3D11_RENDER_TARGET_VIEW_DESC desc={};
        desc.Format=srgb?DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.ViewDimension=D3D11_RTV_DIMENSION_TEXTURE2D;
        ID3D11RenderTargetView* rtv=nullptr;
        assert(SUCCEEDED(dev->CreateRenderTargetView(tex,&desc,&rtv)));
        float color[]={.31f,.08f,.18f,1};
        if(transparent)memset(color,0,sizeof(color));
        ctx->ClearRenderTargetView(rtv,color);
        float fov[]={-atanf(.54f),atanf(.54f),atanf(.3375f),-atanf(.3375f)},eye[]={offset,0,0};
        gloves.draw(dev,ctx,rtv,w,h,fov,eye);
        ctx->CopyResource(cpu,tex);
        D3D11_MAPPED_SUBRESOURCE m;
        assert(SUCCEEDED(ctx->Map(cpu,0,D3D11_MAP_READ,0,&m)));
        FILE* f=out?fopen(out,"wb"):nullptr;
        if(out){assert(f);fprintf(f,"P6\n%u %u\n255\n",w,h);}
        Result r={};
        for(UINT y=0;y<h;y++){
            BYTE* p=(BYTE*)m.pData+y*m.RowPitch;
            for(UINT x=0;x<w;x++,p+=4){
                if(!p[3]){++r.clear;continue;}
                auto match=[&](int a,int b,int c){
                    return abs(int(p[0])-a)<=2 && abs(int(p[1])-b)<=2 && abs(int(p[2])-c)<=2;
                };
                if(match(254,244,248)){r.white++;r.sum+=x;}
                if(match(151,132,150)){r.shadow++;r.sum+=x;}
                if(match(0,0,0))r.black++;
                if(match(63,60,66)||match(46,42,51))r.coat++;
                if(match(207,0,84)||match(127,56,71))r.red++;
                if(match(255,0,90))r.pink++;
                if(match(35,31,32))r.outline++;
                if(f)fwrite(p,1,3,f);
            }
        }
        if(f)fclose(f);
        ctx->Unmap(cpu,0);rtv->Release();
        printf("  %s eye=%.3f white=%d shadow=%d ink=%d coat=%d enamel=%d\n",
            srgb?"sRGB":"UNORM",offset,r.white,r.shadow,r.black,r.coat,r.red);
        return r;
    };
    auto pose=[](bool grip){
        gloves.begin();
        for(int i=0;i<2;i++){
            float a=(i?20.f:-5.f)*.017453293f,b=(i?-13.f:-9.f)*.017453293f,c=(i?19.f:-16.f)*.017453293f;
            auto rotate=[&](RoomPoint p){
                RoomPoint q={p.x*cosf(a)+p.z*sinf(a),p.y,p.z*cosf(a)-p.x*sinf(a)};
                RoomPoint r={q.x,q.y*cosf(b)-q.z*sinf(b),q.z*cosf(b)+q.y*sinf(b)};
                return RoomPoint{r.x*cosf(c)-r.y*sinf(c),r.y*cosf(c)+r.x*sinf(c),r.z};
            };
            FingerPose hand=i?FingerPose{{.05f,.02f,.71f,.82f,.85f},{.68f,.68f,.68f,.68f},1}
                             :FingerPose{{.11f,.12f,.14f,.18f,.24f},{.63f,.63f,.63f,.63f},1};
            RoomPoint center={i?.084f:-.078f,-.032f,-.40f};
            gloves.hand(center+rotate({-.031575f,0,0}),rotate({0,0,1}),rotate({-1,0,0}),
                rotate({0,-1,0}),i,grip?basicFingers(1,true):hand,false,false);
        }
        assert(gloves.suit.tracked==3 && !gloves.count);
    };
    pose(false);
    auto center=shot(0,false,"tailored.ppm"),gamma=shot(0,true,nullptr);
    assert(center.white>25000 && center.shadow>8000 && center.black>4000 && !center.coat && !center.red);
    assert(abs(center.white-gamma.white)<1500 && abs(center.shadow-gamma.shadow)<1500 && abs(center.black-gamma.black)<500);
    auto left=shot(-.032f,false,nullptr),right=shot(.032f,false,nullptr);
    double shift=left.sum/(left.white+left.shadow)-right.sum/(right.white+right.shadow);
    assert(shift>160 && shift<270);
    gloves.beam({.07f,-.04f,-.38f},{.35f,.18f,-1.10f});
    for(float eye:{-.032f,.032f}){
        auto overlay=shot(eye,true,nullptr,true);
        assert(overlay.white>20000 && !overlay.coat && !overlay.red && overlay.pink>70 && overlay.clear>500000);
    }
    puts("PASS isolated glove pass: hands only, pink ray and clear background in each eye");
    pose(true);
    auto curled=shot(0,false,"grip.ppm");
    assert(curled.white+curled.shadow<(center.white+center.shadow)*.94);
    for(int side=0;side<2;side++){
        gloves.begin();
        gloves.hand({side?.081f:-.081f,0,-.40f},{0,0,1},{-1,0,0},{0,-1,0},side,{},false,false);
        auto one=shot(0,false,nullptr,true);
        assert(gloves.suit.tracked==(1u<<side) && one.white+one.shadow>42000);
        assert(!one.coat && !one.red && one.clear>920000);
        assert((one.sum/(one.white+one.shadow)>w/2)==bool(side));
    }
    gloves.begin();
    auto empty=shot(0,false,nullptr);
    assert(!empty.white && !empty.shadow && !empty.black && !empty.coat && !empty.red);
    UiLayout fan={};
    fan.addCard(.54f,.5f,.115f,.27f,-.43633f,1.6f,99,true);fan.arrange();
    RoomBoard anchor={true,{0,0,0},{1,0,0},{0,1,0}};
    UiHit mark={99,.54f,.50f};float rotation[]={0,0,0,1};
    gloves.cornerMarks(fan,anchor,1.6f,mark,{},rotation);
    auto frame=shot(0,false,nullptr);
    assert(frame.pink>50 && frame.outline>50 && frame.white>5);
    gloves.beam({-.16f,-.08f,-.36f},{.0368f,-.05f,-.50f});
    auto colors=shot(0,false,"pointer.ppm"),linear=shot(0,true,nullptr);
    assert(colors.pink>frame.pink+100 && colors.outline>frame.outline+100 && colors.white>frame.white);
    assert(abs(colors.pink-linear.pink)<20 && abs(colors.outline-linear.outline)<20 && abs(colors.white-linear.white)<20);
    printf("PASS tilted card and pointer UNORM/sRGB pink=%d/%d ink=%d/%d glint=%d/%d\n",
        colors.pink,linear.pink,colors.outline,linear.outline,colors.white,linear.white);
    cpu->Release();tex->Release();gloves.release();
    printf("PASS mirrored poses, palette, gamma, tracking loss and 64 mm stereo disparity %.1f px\n",shift);
}
