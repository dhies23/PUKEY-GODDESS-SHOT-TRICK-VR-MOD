// Offline D3D11 render check, no OpenXR installation, game, or input required.
// From build in a VS x64 prompt: cl /EHsc /O2 ../source/test_props.cpp
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <wincodec.h>
#include <cstdio>
#include <cassert>
#include <vector>
#pragma comment(lib,"d3d11.lib")
#pragma comment(lib,"d3dcompiler.lib")
#pragma comment(lib,"windowscodecs.lib")
#pragma comment(lib,"ole32.lib")
#define LogLine printf
#include "spatial_ui.h"
#include "white_gloves.h"
using Microsoft::WRL::ComPtr;
constexpr UINT W=1520,H=1200;

void preview(const std::vector<UINT>& pixels,const wchar_t* file){
    ComPtr<IWICImagingFactory> wic;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> png;
    ComPtr<IWICBitmapFrameEncode> image;
    assert(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&wic))));
    assert(SUCCEEDED(wic->CreateStream(&stream)));
    assert(SUCCEEDED(stream->InitializeFromFilename(file,GENERIC_WRITE)));
    assert(SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng,nullptr,&png)));
    assert(SUCCEEDED(png->Initialize(stream.Get(),WICBitmapEncoderNoCache)));
    assert(SUCCEEDED(png->CreateNewFrame(&image,nullptr)) && SUCCEEDED(image->Initialize(nullptr)));
    WICPixelFormatGUID format=GUID_WICPixelFormat32bppBGRA;
    assert(SUCCEEDED(image->SetSize(W,H)) && SUCCEEDED(image->SetPixelFormat(&format)));
    assert(SUCCEEDED(image->WritePixels(H,4*W,4*W*H,(BYTE*)pixels.data())));
    assert(SUCCEEDED(image->Commit()) && SUCCEEDED(png->Commit()));
}

#include "table_preview.h"
#include "test_grip.h"

static void testFeltHints(){
    HandLabels labels{};
    assert(HandLabels::labelAction(73)==VrButtonArt::GestureSeparateCups &&
           HandLabels::labelAction(73)!=HandLabels::labelAction(24));
    assert(HandLabels::labelAction(71)==VrButtonArt::GesturePointCard);
    assert(HandLabels::labelAction(75)==VrButtonArt::GripLeft);
    HDC dc=CreateCompatibleDC(nullptr);auto font=HandLabels::labelFont(44);
    assert(dc && font);
    std::vector<UINT> pixels(HandLabels::atlasWidth*HandLabels::atlasRowHeight);
    for(int profile=0;profile<=6;profile++){
        labels.setProfile(profile);
        for(int i=1;i<HandLabels::firstChoice;i++){
            bool fits=labels.paintLabel(dc,pixels.data(),0,i,font);
            if(!fits)fprintf(stderr,"truncated hand hint profile=%d label=%d\n",profile,i);
            assert(fits);
        }
    }
    DeleteObject(font);DeleteDC(dc);
    puts("PASS all 7 hand-hint layouts fit without ellipses, including 1-12 discards");

    RoomBoard seat={true,{0,1.65f,0},{1,0,0},{0,1,0}};
    RoomPoint left={-.20f,-.15f,-.4f},right={.20f,-.15f,-.4f};
    float q[]={0,0,0,1};
    auto resolve=[&](){labels.onFelt(seat,seat.center,q);};
    for(bool held:{false,true}){
        labels.count=0;
        labels.add(left,held?67:22,.13f,true,0);
        labels.add(right,18,.13f,true,0);
        resolve();
        auto& a=labels.data.items[0];auto& b=labels.data.items[1];
        assert(labels.count==2 && !a.flat && !b.flat && a.center.x==left.x && b.center.x==right.x);
    }
    labels.count=0;
    labels.add(left,7,.11f,true,0);
    labels.add(left,67,.04f,true,0);
    labels.add(right,67,.04f,true,0);
    resolve();
    assert(labels.count==3 && labels.data.items[0].row==7 && labels.data.items[0].flat);
    assert(labels.data.items[1].row==67 && labels.data.items[2].row==67);
    labels.count=0;
    labels.add(left,8,.10f,true,0);
    resolve();
    assert(labels.count==1 && labels.data.items[0].row==8 && labels.data.items[0].flat);
    labels.count=0;
    for(int id:{68,24}){
        labels.count=0;
        labels.add(left,id,.137f,true,0);labels.add(right,36,.103f,false,0);
        resolve();
        assert(labels.count==2 && labels.data.items[0].flat && labels.data.items[1].flat);
        assert(labels.data.items[0].center.x+.188f<labels.data.items[1].center.x);
    }
    labels.count=0;
    labels.add(left,19,.14f,true,0,.5f);labels.add(left,9,.10f,false,0);
    resolve();
    assert(labels.count==2 && labels.data.items[0].progress==.5f && labels.data.items[1].row==9);
    assert(labels.data.items[0].center.x+.188f<labels.data.items[1].center.x);
    puts("PASS seated instructions: separate grip badges, one tilt or clink cue, preserved marks and cancel");
}

int main(int argc,char**){
    testFeltHints();
    setvbuf(stdout,nullptr,_IONBF,0);
    assert(SUCCEEDED(CoInitializeEx(nullptr,COINIT_MULTITHREADED)));
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    assert(SUCCEEDED(D3D11CreateDevice(nullptr,argc>1?D3D_DRIVER_TYPE_HARDWARE:D3D_DRIVER_TYPE_WARP,
        nullptr,0,nullptr,0,D3D11_SDK_VERSION,&dev,nullptr,&ctx)));
    ComPtr<ID3D11Texture2D> dst,staging;
    ComPtr<ID3D11RenderTargetView> rtv;
    D3D11_TEXTURE2D_DESC d={};d.Width=W;d.Height=H;d.Format=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    d.BindFlags=D3D11_BIND_RENDER_TARGET;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
    assert(SUCCEEDED(dev->CreateTexture2D(&d,nullptr,&dst)));
    assert(SUCCEEDED(dev->CreateRenderTargetView(dst.Get(),nullptr,&rtv)));
    d.BindFlags=0;d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    assert(SUCCEEDED(dev->CreateTexture2D(&d,nullptr,&staging)));
    D3D11_VIEWPORT vp={0,0,W,H,0,1};
    ctx->RSSetViewports(1,&vp);
    assert(gloves.init(dev.Get(),W,H));
    assert(gloves.props.initialize(dev.Get(),ctx.Get()));
    assert(gloves.props.textures.size()>=22 && gloves.props.pieces.size()>=16);
    RoomPoint x={1,0,0},y={0,.96f,.28f},z=x.cross(y);
    for(bool lit:{false,true})for(int eye=-1;eye<=1;++eye){
        gloves.begin();
        for(int i=0;i<10;i++){
            int k=i==9?1:i+1;
            gloves.prop(k,{(i%5-2)*.143f,i<5?.092f:-.097f,-.63f},x,y,z,i==9?.13f:.84f,(i==9 && lit)||k==5);
        }
        int total=gloves.props.count;
        for(int j=0;j<5;++j){
            float a=.18f*(2.f-j);
            gloves.prop(2,{.022f*(j-2.f),-.27f+.01f*cosf(3*a),-.59f+j*.002f},x*cosf(a)+y*sinf(a),
                y*cosf(a)+x*(-sinf(a)),z,j==4?1.f:float(j+2),j==4);
        }
        gloves.prop(10,{.298f,-.287f,-.63f},x,y,z,1,false);
        gloves.beam({-.3f,-.28f,-.6f},{-.17f,-.28f,-.6f},true,true);
        assert(total==10 && gloves.props.count==16 && gloves.count>0);
        assert(gloves.count<gloves.maxParts);
        float fov[]={-atanf(.36f/.63f),atanf(.36f/.63f),atanf(.19f/.63f),-atanf(.38f/.63f)};
        float offset[]={eye*.032f,0,0};
        float background[]={.127f,.091f,.143f,1};
        ctx->ClearRenderTargetView(rtv.Get(),background);
        gloves.draw(dev.Get(),ctx.Get(),rtv.Get(),W,H,fov,offset);
        ctx->CopyResource(staging.Get(),dst.Get());
        D3D11_MAPPED_SUBRESOURCE mapped={};
        assert(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)));
        std::vector<UINT> pixels(W*H);
        for(int row=0;row<H;row++)memcpy(&pixels[row*W],(BYTE*)mapped.pData+mapped.RowPitch*row,W*4);
        ctx->Unmap(staging.Get(),0);
        if(!eye)preview(pixels,L"test_props.png");
        int reset=0;
        for(int b=815;b<1110;++b)for(int a=1135-eye*64;a<1440-eye*64;++a){
            auto rgb=pixels[b*W+a];
            if(rgb!=pixels.front())++reset;
            assert(!((rgb>>8&255)>172 && (rgb>>16&255)<75 && (rgb&255)<75));
        }
        assert(reset>8000);
        for(int i=0;i<10;i++){
            int cx=W/2+(i%5-2)*302-eye*67,cy=i<5?206:604;
            int samples=0,pink=0,green=0,white=0,amber=0;
            for(int a=-67;a<67;a++)for(int b=-123;b<123;b++){
                auto c=pixels[(cy+b)*W+cx+a];
                if(c!=pixels[0])++samples;
                int r=(c>>16)&255,g=(c>>8)&255,blue=c&255;
                if(r>160 && r>g+30 && blue>g-8)++pink;
                if(g>140 && g>r+65 && g>blue+65)++green;
                if(r>220 && g>190 && blue>207)++white;
                if(r>200 && g>135 && blue+20<g)++amber;
            }
            printf("eye %d prop %d: area=%d pink=%d green=%d\n",eye,i+1,samples,pink,green);
            assert(samples>1600 && green<8);
            if(i==0)assert(pink>8900);
            if(i==9 && !lit)assert(pink>3200 && pink<7200);
            if(i==9 && lit){
                printf("pink-white focus: white=%d amber=%d\n",white,amber);
                assert(pink>samples/2 && white>100 && amber<8);
            }
        }
    }
    gloves.begin();
    for(int j=0;j<10;j++)gloves.prop(2,{.076f*(j%5-2),j<5?.075f:-.075f,-.5f},
        x,{0,1,0},{0,0,1},float(j+2),j==9);
    assert(gloves.props.count==10 && !gloves.count);
    const float offset[]={0,0,0},fov[]={-atanf(.38f),atanf(.38f),atanf(.30f),-atanf(.30f)};
    const float background[]={.024f,.014f,.028f,1};
    ctx->ClearRenderTargetView(rtv.Get(),background);
    gloves.draw(dev.Get(),ctx.Get(),rtv.Get(),W,H,fov,offset);
    ctx->CopyResource(staging.Get(),dst.Get());
    D3D11_MAPPED_SUBRESOURCE mapped={};
    assert(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)));
    std::vector<UINT> cards(W*H);
    for(int row=0;row<H;row++)memcpy(&cards[row*W],(BYTE*)mapped.pData+mapped.RowPitch*row,W*4);
    ctx->Unmap(staging.Get(),0);
    auto sample=[&](int j,int a,int b){
        return cards[(300+600*(j/5)+b)*W+152+304*(j%5)+a];
    };
    // The same engraved frame surrounds ten different paintings. Compare the
    // central picture and the common red level-one seal separately.
    for(int j=0;j<10;j++){
        int ink=0,red=0,delta[10]={};
        for(int a=-103;a<=103;a++)for(int b=-170;b<=170;b++){
            auto c=sample(j,a,b);
            if(c!=cards.front())++ink;
            if(a<-44 && b<-117 && (c>>16&255)>(c>>8&255)+55)++red;
            if(abs(b)>107 || abs(a)>87)continue;
            for(int k=0;k<j;k++){
                auto o=sample(k,a,b);
                for(int t=0;t<24;t+=8)if(abs(int(c>>t&255)-int(o>>t&255))>34){++delta[k];break;}
            }
        }
        assert(ink>68000 && red>380);
        for(int k=0;k<j;k++)assert(delta[k]>5000);
    }
    preview(cards,L"test_skill_cards.png");
    for(float time:{0.f,.055f,.145f,.25f,.39f,.72f,1.5f,2.18f,2.41f}){
        gloves.begin();
        const RoomPoint center={0,.012f,-.72f},up={0,.8f,.6f};
        const float scale=1.93f;
        gloves.prop(11,center,x*scale,up*scale,x.cross(up)*scale,time,false,1.08f);
        const bool crown=time>0 && time<.285f;
        assert(gloves.props.count==(time<2.4f?47+int(crown):0));
        if(!gloves.props.count)continue;
        UINT beads=0,spots=0,rings=0;
        for(UINT i=28;i<gloves.props.count;++i){
            auto& item=gloves.props.items[i];
            beads+=item.kind==39;spots+=item.kind==40;rings+=item.kind==41;
            assert(item.pose.center.w>0 && item.pose.center.w<=1);
        }
        assert(beads+spots==19 && rings==UINT(crown));
        if(time<.145f)assert(beads==18);
        if(time>.5f)assert(spots==19);
        for(UINT i=0;i<28;i++){
            auto& item=gloves.props.items[i];auto& m=item.pose;
            assert(item.kind==11+i);
            float low=1.f;
            for(auto a:gloves.props.cells[i].hull){
                auto point=m.center.axis+m.x.axis*a.x+m.y.axis*a.y+m.z.axis*a.z;
                low=fminf(low,dotRoom(point+center*(-1),up)+.04f*scale);
            }
            assert(low>=-.0001f && (time<.72f || low<.0001f));
        }
        for(float eye:{-.032f,.032f}){
            const float eyeOffset[]={eye,0,0};
            ctx->ClearRenderTargetView(rtv.Get(),background);
            assert(gloves.draw(dev.Get(),ctx.Get(),rtv.Get(),W,H,fov,eyeOffset));
            if(time!=.145f)continue;
            ctx->CopyResource(staging.Get(),dst.Get());
            assert(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)));
            std::vector<UINT> pixels(W*H);
            for(int row=0;row<H;row++)memcpy(&pixels[row*W],(BYTE*)mapped.pData+mapped.RowPitch*row,W*4);
            ctx->Unmap(staging.Get(),0);
            int coverage=0;for(auto pixel:pixels)coverage+=pixel!=pixels[0];
            int rose=0;
            for(auto p:pixels)if(((p>>16)&255)>180 && ((p>>8)&255)<163 && (p&255)>78)rose++;
            assert(coverage>13000 && rose>2500);
            if(eye<0)preview(pixels,L"test_shatter.png");
        }
    }
    puts("PASS 28 Blender fragments, wine volume, crown, 18 beads to puddles, stereo coverage, ground contact, bounce, expiry");
    gripSheet(dev.Get(),ctx.Get(),rtv.Get(),dst.Get(),staging.Get());
    previewTable(dev.Get(),ctx.Get(),rtv.Get(),dst.Get(),staging.Get());
    CoUninitialize();
    gloves.release();
    puts("PASS held prop stereo projections, wine levels, card fan, ten distinct original prints and red seals");
}
