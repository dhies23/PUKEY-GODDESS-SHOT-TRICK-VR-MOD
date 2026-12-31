#include <cassert>
#include <vector>
#include <wrl/client.h>
#include "xr_present.cpp"
using Microsoft::WRL::ComPtr;

static ComPtr<ID3D11Texture2D> surface,menuSurface;
static int attempts=0;
static bool decline=false;
static DXGI_FORMAT runtimeFormat=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
static void mockRuntime(){
    maxSwapW=maxSwapH=8192;
    g.cfg.mode=xrp::Mode::Stereo_SBS;
    g_windowPanel=true;
    p_xrEnumerateSwapchainFormats=[](XrSession,uint32_t n,uint32_t* count,int64_t* formats){
        *count=1;if(n)formats[0]=runtimeFormat;return XR_SUCCESS;
    };
    p_xrEnumerateViewConfigurationViews=[](XrInstance,XrSystemId,XrViewConfigurationType,uint32_t n,uint32_t* count,XrViewConfigurationView* views){
        *count=2;assert(n==2);
        for(int i=0;i<2;i++){
            views[i].recommendedImageRectWidth=views[i].recommendedImageRectHeight=1808;
            views[i].maxImageRectWidth=views[i].maxImageRectHeight=8192;
        }
        return XR_SUCCESS;
    };
    p_xrCreateSwapchain=[](XrSession,const XrSwapchainCreateInfo* ci,XrSwapchain* out){
        ++attempts;
        if(decline && ci->width>(ci->arraySize==2?1808u:1920u))return XR_ERROR_LIMIT_REACHED;
        D3D11_TEXTURE2D_DESC d={};d.Width=ci->width;d.Height=ci->height;d.ArraySize=ci->arraySize;
        d.MipLevels=d.SampleDesc.Count=1;d.Format=(DXGI_FORMAT)ci->format;d.BindFlags=D3D11_BIND_RENDER_TARGET;
        auto& tex=surface?menuSurface:surface;
        assert(!tex && SUCCEEDED(g.device->CreateTexture2D(&d,nullptr,&tex)));
        *out=(XrSwapchain)tex.Get();return XR_SUCCESS;
    };
    p_xrEnumerateSwapchainImages=[](XrSwapchain chain,uint32_t n,uint32_t* count,XrSwapchainImageBaseHeader* images){
        *count=1;if(n)((XrSwapchainImageD3D11KHR*)images)->texture=(ID3D11Texture2D*)chain;return XR_SUCCESS;
    };
    p_xrDestroySwapchain=[](XrSwapchain chain){
        if(chain==(XrSwapchain)menuSurface.Get())menuSurface.Reset();
        else {assert(chain==(XrSwapchain)surface.Get());surface.Reset();}
        return XR_SUCCESS;
    };
}

// The production blitter receives a BGRA desktop and writes two sRGB slices.
// One-pixel stripes exercise the full source bandwidth. Opposite colour tags
// catch even a single column sampled from the other eye during magnification.
static void checkPixels(int w,int h,bool native){
    std::vector<unsigned> pixels(w*h);
    for(int y=0;y<h;y++)for(int x=0;x<w;x++){
        unsigned value=((x+y)&1)?230:24;
        pixels[y*w+x]=0xff000000u|(x<w/2?0xff0000u:0xffu)|(value<<8);
    }
    D3D11_TEXTURE2D_DESC d={};d.Width=w;d.Height=h;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
    d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA data={pixels.data(),UINT(w*4),0};
    ComPtr<ID3D11Texture2D> src,cpu;
    assert(SUCCEEDED(g.device->CreateTexture2D(&d,&data,&src)));
    xrp::EyeCrop crops[2];
    assert(RenderEyesInternal(g.device,g.context,src.Get(),g.cfg.mode,g.color.views,g.color.width,g.color.height,crops));
    surface->GetDesc(&d);d.Usage=D3D11_USAGE_STAGING;d.BindFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    assert(SUCCEEDED(g.device->CreateTexture2D(&d,nullptr,&cpu)));
    g.context->CopyResource(cpu.Get(),surface.Get());
    double contrast=0;
    for(int eye=0;eye<2;eye++){
        D3D11_MAPPED_SUBRESOURCE read={};
        assert(SUCCEEDED(g.context->Map(cpu.Get(),eye,D3D11_MAP_READ,0,&read)));
        for(UINT y=0;y<d.Height;y++){
            auto row=(BYTE*)read.pData+y*read.RowPitch;
            for(UINT x=0;x<d.Width;x++){
                auto pixel=row+x*4;
                assert(pixel[eye?0:2]==255 && !pixel[eye?2:0] && pixel[3]==255);
                if(native)assert(abs(int(pixel[1])-int((pixels[y*w+x+crops[eye].x]>>8)&255))<=1);
                contrast+=abs(int(pixel[1])-127);
            }
        }
        g.context->Unmap(cpu.Get(),eye);
    }
    contrast/=2*d.Width*d.Height;
    printf("%dx%d to %ux%u per eye: pattern contrast %.2f, no cross-eye pixels\n",w,h,d.Width,d.Height,contrast);
    if(native)assert(contrast>101);else assert(contrast>20);
}

// Replay the asymmetric frusta and 65.4 mm IPD from the affected menu session.
// Read the final swapchain slices, including the panel and the two gloves.
static void checkMenuStereo(bool sharp=false){
    unsigned backdrop[]={0xffff0000,0xff0000ff};
    float fovs[2][4]={{-1.029247f,.882816f,.868722f,-1.042915f},
                      {-.881423f,1.029364f,.865846f,-1.044255f}};
    memcpy(g.fov,fovs,sizeof(fovs));
    for(int e=0;e<2;e++){
        g.headToEye[e][0]=e?.0327f:-.0327f;
        g_back[e].w=g_back[e].h=1;g_back[e].pixels=(BYTE*)&backdrop[e];
    }
    std::vector<unsigned> pixels(512*288,0xff00ff00);
    for(int y=60;y<84;y++)for(int x=308;x<332;x++)pixels[y*512+x]=0xffffff00;
    D3D11_TEXTURE2D_DESC d={};d.Width=512;d.Height=288;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
    d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA data={pixels.data(),512*4,0};
    ComPtr<ID3D11Texture2D> src,cpu;
    assert(SUCCEEDED(g.device->CreateTexture2D(&d,&data,&src)));
    assert(EnsureBlitter(g.blit,g.device,g.context) && EnsureSourceSrv(g.blit,src.Get(),true));
    assert(stereoMenu.init());
    const auto& color=sharp?stereoMenu.target(true):g.color;
    auto output=sharp?menuSurface.Get():surface.Get();
    assert(output && color.handle==(XrSwapchain)output);
    output->GetDesc(&d);d.Usage=D3D11_USAGE_STAGING;d.BindFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    assert(SUCCEEDED(g.device->CreateTexture2D(&d,nullptr,&cpu)));
    int red=d.Format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB?0:2,blue=2-red;
    g.headPosValid=g.headQNowValid=true;
    g.headQNow[1]=0;g.headQNow[3]=1;g.headPos[0]=0;
    g.panel.anchorValid=false;EnsurePanelAnchor(g.panel);
    for(float yaw:{0.f,.21f}){
        g.headQNow[1]=sinf(yaw/2);g.headQNow[3]=cosf(yaw/2);g.headPos[0]=yaw*.3f;
        auto at=[&](RoomPoint p){return (p+RoomPoint{-g.headPos[0],0,0}).view(g.headQNow);};
        gloves.begin();
        for(int h=0;h<2;h++)gloves.hand(at({h?.18f:-.18f,-.12f,-.44f}),
            RoomPoint{1,0,0}.view(g.headQNow),{0,1,0},RoomPoint{0,0,1}.view(g.headQNow),h,{},false,false);
        auto tip=at({.16f,.07f,-1.10f});
        gloves.beam(at({.18f,-.12f,-.56f}),tip);
        for(int e=0;e<2;e++)stereoMenu.draw(e,color.views[e],color);
        assert(gloves.depthW==d.Width && gloves.depthH==d.Height);
        g.context->CopyResource(cpu.Get(),output);
        XrCompositionLayerProjection layer={XR_TYPE_COMPOSITION_LAYER_PROJECTION};
        XrCompositionLayerProjectionView views[2]={};
        for(auto& v:views){v.subImage.swapchain=color.handle;v.next=&layer;}
        auto submitted=MenuStereo::projection(layer,views);
        assert(submitted->type==XR_TYPE_COMPOSITION_LAYER_PROJECTION && layer.views==views && layer.viewCount==2 && !layer.layerFlags);
        double gloveX[2][2]={};
        for(int e=0;e<2;e++){
            auto& view=views[e];auto& f=view.fov;
            assert(!view.next && view.subImage.imageArrayIndex==e && view.subImage.swapchain==color.handle);
            assert(fabsf(view.pose.orientation.y-sinf(yaw/2))<.00001f);
            auto eye=g.headToEye[e][0];
            assert(fabsf(view.pose.position.x-g.headPos[0]-eye*cosf(yaw))<.00001f);
            float l=tanf(f.angleLeft),t=tanf(f.angleUp),w=tanf(f.angleRight)-l,h=t-tanf(f.angleDown);
            float tx=((tip.x-eye)/(-tip.z)-l)*d.Width/w,ty=(t-tip.y/(-tip.z))*d.Height/h;
            D3D11_MAPPED_SUBRESOURCE read={};
            assert(SUCCEEDED(g.context->Map(cpu.Get(),e,D3D11_MAP_READ,0,&read)));
            int glovesSeen[2]={},label=0,cloth=0,beamRows=0,diamond=0,back=0;
            for(UINT y=0;y<d.Height;y++){
                auto row=(BYTE*)read.pData+y*read.RowPitch;
                int first=-1,last=-1;
                for(UINT x=0;x<d.Width;x++){
                    auto p=row+x*4;
                    assert(p[3]==255);
                    if(p[e?blue:red]==255 && !p[1] && !p[e?red:blue])back++;
                    if(p[1]>250 && p[red]>250 && p[blue]<5 && fabsf(x-tx)<18 && fabsf(y-ty)<18)label++;
                    if(p[red]>250 && p[1]<5 && abs(int(p[blue])-90)<4){if(first<0)first=x;last=x;}
                    if(p[red]>250 && p[1]>240 && p[blue]>240){
                        if(fabsf(x+.5f-tx)<3 && fabsf(y+.5f-ty)<3)diamond++;
                        if(t-(y+.5f)*h/d.Height<-.12f){
                            float slope=l+(x+.5f)*w/d.Width;
                            float worldX=g.headPos[0]+eye*cosf(yaw)+(.44f-eye*sinf(yaw))*(cosf(yaw)*slope-sinf(yaw))/(cosf(yaw)+sinf(yaw)*slope);
                            int side=worldX>0;
                            gloveX[e][side]+=worldX;glovesSeen[side]++;
                        }
                    }
                    if(abs(int(p[red])-63)<=2 && abs(int(p[1])-60)<=2 && abs(int(p[blue])-66)<=2)cloth++;
                }
                if(first>=0 && y>ty+10){assert(last-first<=(sharp?16:10));beamRows++;}
            }
            g.context->Unmap(cpu.Get(),e);
            printf("  eye %d yaw %.2f left=%d right=%d coat=%d ray=%d target=%d tip=%d back=%d\n",
                e,yaw,glovesSeen[0],glovesSeen[1],cloth,beamRows,label,diamond,back);
            fflush(stdout);
            assert(glovesSeen[0]>250 && glovesSeen[1]>250 && cloth==0 && beamRows>45 && label>90 && diamond>2 && back>100000);
            for(int side=0;side<2;side++)gloveX[e][side]/=glovesSeen[side];
        }
        for(int h=0;h<2;h++){
            assert(fabs(gloveX[0][h]-gloveX[1][h])<.025);
            assert(fabs(gloveX[0][h]-(h?.18:-.18))<.06);
        }
    }
    if(sharp){
        g.panel.modeSwitched=true;
        assert(&stereoMenu.target(false)==&g.color && !menuSurface && surface);
        assert(gloves.init(g.device,g.color.width,g.color.height) && gloves.depthW==g.color.width && gloves.depthH==g.color.height);
        g.panel.modeSwitched=false;
        surface->GetDesc(&d);d.Usage=D3D11_USAGE_STAGING;d.BindFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        assert(SUCCEEDED(g.device->CreateTexture2D(&d,nullptr,cpu.ReleaseAndGetAddressOf())));
    }
    // A bright red right half and a green left half expose any SBS leakage.
    for(int y=0;y<288;y++)for(int x=256;x<512;x++)pixels[y*512+x]=0xffff0000;
    g.context->UpdateSubresource(src.Get(),0,nullptr,pixels.data(),512*4,0);
    RoomBoard movie={true,{0,-.07f,-storyDepth},{1,0,0},{0,1,0}};
    gloves.begin();
    for(float yaw:{0.f,.21f}){
        g.headQNow[1]=sinf(yaw/2);g.headQNow[3]=cosf(yaw/2);
        for(int e=0;e<2;e++)stereoMenu.draw(e,g.color.views[e],g.color,&movie);
        g.context->CopyResource(cpu.Get(),surface.Get());
        for(int e=0;e<2;e++){
            D3D11_MAPPED_SUBRESOURCE read={};
            assert(SUCCEEDED(g.context->Map(cpu.Get(),e,D3D11_MAP_READ,0,&read)));
            int frame=0,picture=0,other=0;
            for(UINT y=0;y<d.Height;y++){
                auto row=(BYTE*)read.pData+y*read.RowPitch;
                for(UINT x=0;x<d.Width;x++){
                    auto p=row+x*4;
                    if(p[1]>250 && p[red]==0)picture++;
                    if(p[red]>2 && p[red]==p[1] && p[1]==p[blue])frame++;
                    if(p[red]>p[1])other++;
                }
            }
            g.context->Unmap(cpu.Get(),e);
            assert(!frame && picture>100000 && !other);
        }
    }
    puts("PASS stereo story frame: no added gray border, same movie in both eyes, zero opposite-half bleed at two head angles");
    stereoMenu.release();DestroyBlit(g.blit);
    for(auto& b:g_back)b.pixels=nullptr;
    puts("PASS merged menu: both hands and a single beam per eye, 65.4 mm IPD, target alignment at rest and after a head turn");
}

// Compare the same four-pixel strokes in a central strip of each projected eye.
static void checkTitleDetail(){
    if(decline){
        auto tries=attempts;
        for(int i=0;i<3;i++)assert(&stereoMenu.target(true)==&g.color);
        assert(attempts==tries+1 && !menuSurface && surface);
        stereoMenu.release();
        puts("PASS title supersampling declined: one attempt, original stereo target retained");
        return;
    }
    assert(&stereoMenu.target(false)==&g.color && !menuSurface);
    auto limit=menuLimitW;menuLimitW=g.color.width-1;
    assert(&stereoMenu.target(true)==&g.color && !menuSurface);
    stereoMenu.release();menuLimitW=limit;
    unsigned back=0xff000000;
    for(auto& bg:g_back)bg.pixels=(BYTE*)&back;
    g.headQNow[1]=0;g.headQNow[3]=1;g.headPos[0]=0;
    g.panel.anchorValid=false;EnsurePanelAnchor(g.panel);gloves.begin();
    std::vector<unsigned> pixels(3840*2160);
    for(size_t i=0;i<pixels.size();i++)pixels[i]=(i&4)?0xffeeeeee:0xff111111;
    D3D11_TEXTURE2D_DESC d={};d.Width=3840;d.Height=2160;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
    d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA data={pixels.data(),3840*4,0};
    ComPtr<ID3D11Texture2D> src;
    assert(SUCCEEDED(g.device->CreateTexture2D(&d,&data,&src)));
    assert(EnsureBlitter(g.blit,g.device,g.context) && EnsureSourceSrv(g.blit,src.Get(),true) && stereoMenu.init());
    const auto& high=stereoMenu.target(true);
    assert(high.width==3072 && high.height==3456 && high.handle!=g.color.handle && &stereoMenu.target(true)==&high);
    for(int e=0;e<2;e++){
        auto contrast=[&](const ColorSwap& c){
            stereoMenu.draw(e,c.views[e],c);
            auto tex=(ID3D11Texture2D*)c.handle;
            tex->GetDesc(&d);d.Height=d.ArraySize=1;d.Usage=D3D11_USAGE_STAGING;d.BindFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            ComPtr<ID3D11Texture2D> cpu;
            assert(SUCCEEDED(g.device->CreateTexture2D(&d,nullptr,&cpu)));
            auto p=MenuStereo::params(e);
            auto x=UINT(c.width*(-p.eye.x/p.eye.z-p.corner.x)/p.across.x);
            auto y=UINT(c.height*(-p.eye.y/p.eye.z-p.corner.y)/p.down.y);
            D3D11_BOX strip={0,y,0,c.width,y+1,1};
            g.context->CopySubresourceRegion(cpu.Get(),0,0,0,0,tex,e,&strip);
            D3D11_MAPPED_SUBRESOURCE read={};
            assert(SUCCEEDED(g.context->Map(cpu.Get(),0,D3D11_MAP_READ,0,&read)));
            double delta=0;auto half=c.width/8;
            for(UINT i=x-half;i<x+half;i++)delta+=fabs(((BYTE*)read.pData)[4*i+1]-127.5);
            g.context->Unmap(cpu.Get(),0);
            return delta/(2*half);
        };
        double before=contrast(g.color),after=contrast(high);
        printf("Title 4K fine strokes eye %d: contrast %.2f -> %.2f, %ux%u -> %ux%u\n",e,before,after,g.color.width,g.color.height,high.width,high.height);
        fflush(stdout);assert(after>before*1.25);
    }
    for(auto& bg:g_back)bg.pixels=nullptr;
    stereoMenu.release();DestroyBlit(g.blit);
}

#include "test_vr_page.h"
int main(int argc,char** argv){
    SetErrorMode(SEM_NOGPFAULTERRORBOX);
    ComPtr<ID3D11Device> device;ComPtr<ID3D11DeviceContext> ctx;
    const bool hardware=argc>1 && !strcmp(argv[1],"--gpu");
    assert(SUCCEEDED(D3D11CreateDevice(nullptr,hardware?D3D_DRIVER_TYPE_HARDWARE:D3D_DRIVER_TYPE_WARP,
        nullptr,0,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&ctx)));
    ComPtr<IDXGIDevice> dx;ComPtr<IDXGIAdapter> adapter;DXGI_ADAPTER_DESC desc={};
    assert(SUCCEEDED(device.As(&dx)) && SUCCEEDED(dx->GetAdapter(&adapter)) && SUCCEEDED(adapter->GetDesc(&desc)));
    printf("D3D11 adapter %ls\n",desc.Description);
    g.device=device.Get();g.context=ctx.Get();mockRuntime();
    checkVrInput();checkVrPanel();
    assert(EyeExtent(1808,2160,8192,2000,8192)==2000);
    assert(EyeExtent(1808,4320,8192,8192,8192)==2260);
    assert(EyeExtent(3000,2160,8192,8192,8192)==3000);
    assert(EyeExtent(1808,2160,8192,8192,0)==1808);
    for(bool reject:{false,true}){
        attempts=0;decline=reject;
        assert(CreateSwapchains(3840,2160));
        assert(attempts==(reject?2:1) && g.color.width==(reject?1808:1920) && g.color.height==(reject?1808:2160));
        checkPixels(3840,2160,!reject);
        checkPixels(2561,1440,false);
        checkMenuStereo();
        checkTitleDetail();
        DestroyColorSwap();
        attempts=0;g.panel=PanelSwap();
        assert(PreparePanel(3840,2160));
        assert(attempts==(reject?2:1) && g.panel.width==(reject?1920:3840) && g.panel.height==(reject?1080:2160));
        UploadPanelBits(g.panel.images[0]);
        DestroyPanel();
    }
    decline=false;runtimeFormat=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    assert(CreateSwapchains(3840,2160) && g.color.format==runtimeFormat);
    puts("Replaying menu in R8G8B8A8_UNORM_SRGB at 1920x2160 per eye");
    checkMenuStereo();checkTitleDetail();checkMenuStereo(true);DestroyColorSwap();
    DestroyBlit(g_offBlit);
    puts("PASS automatic per-eye and window panel size, fallback and sRGB pixel integrity");
}
