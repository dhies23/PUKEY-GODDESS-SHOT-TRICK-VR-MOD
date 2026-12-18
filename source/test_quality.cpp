#include <cassert>
#include <vector>
#include <wrl/client.h>
#include "xr_present.cpp"
using Microsoft::WRL::ComPtr;

static ComPtr<ID3D11Texture2D> surface;
static int attempts=0;
static bool decline=false;
static void mockRuntime(){
    maxSwapW=maxSwapH=8192;
    g.cfg.mode=xrp::Mode::Stereo_SBS;
    g_windowPanel=true;
    p_xrEnumerateSwapchainFormats=[](XrSession,uint32_t n,uint32_t* count,int64_t* formats){
        *count=1;if(n)formats[0]=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;return XR_SUCCESS;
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
        assert(!surface && SUCCEEDED(g.device->CreateTexture2D(&d,nullptr,&surface)));
        *out=(XrSwapchain)surface.Get();return XR_SUCCESS;
    };
    p_xrEnumerateSwapchainImages=[](XrSwapchain,uint32_t n,uint32_t* count,XrSwapchainImageBaseHeader* images){
        *count=1;if(n)((XrSwapchainImageD3D11KHR*)images)->texture=surface.Get();return XR_SUCCESS;
    };
    p_xrDestroySwapchain=[](XrSwapchain){surface.Reset();return XR_SUCCESS;};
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
        DestroyColorSwap();
        attempts=0;g.panel=PanelSwap();
        assert(PreparePanel(3840,2160));
        assert(attempts==(reject?2:1) && g.panel.width==(reject?1920:3840) && g.panel.height==(reject?1080:2160));
        UploadPanelBits(g.panel.images[0]);
        DestroyPanel();
    }
    DestroyBlit(g_offBlit);
    puts("PASS automatic per-eye and window panel size, fallback and sRGB pixel integrity");
}
