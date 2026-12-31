#pragma once
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <cmath>

// Run on the presenter's immediate-context thread. The owner remains the
// original WGC source, so the desktop copy never feeds back into the HMD.
class EyeMirror {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    static constexpr auto name=L"PukeVR.LeftEye.084";
    HWND window=nullptr,owner=nullptr;
    Ptr<IDXGISwapChain1> chain;
    Ptr<ID3D11Texture2D> buffer;
    Ptr<ID3D11RenderTargetView> clearView;
    UINT width=0,height=0;
    DXGI_FORMAT format=DXGI_FORMAT_UNKNOWN;
    ULONGLONG next=0,last=0;
    bool enabled=false;
    struct Dpi {
        DPI_AWARENESS_CONTEXT old=SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        ~Dpi(){if(old)SetThreadDpiAwarenessContext(old);}
    };
    static LRESULT CALLBACK proc(HWND h,UINT m,WPARAM w,LPARAM l){
        if(m==WM_NCHITTEST)return HTTRANSPARENT;
        if(m==WM_MOUSEACTIVATE)return MA_NOACTIVATE;
        if(m==WM_ERASEBKGND)return 1;
        return DefWindowProcW(h,m,w,l);
    }
    static DXGI_FORMAT storage(DXGI_FORMAT f){
        // Both views contain display-encoded bytes already. Preserve their
        // order and encoding on the way to the compositor.
        switch(f){
        case DXGI_FORMAT_B8G8R8A8_UNORM:
        case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
        case DXGI_FORMAT_B8G8R8A8_TYPELESS:return DXGI_FORMAT_B8G8R8A8_UNORM;
        case DXGI_FORMAT_R8G8B8A8_UNORM:
        case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        case DXGI_FORMAT_R8G8B8A8_TYPELESS:return DXGI_FORMAT_R8G8B8A8_UNORM;
        default:return DXGI_FORMAT_UNKNOWN;
        }
    }
    void hide(){
        if(window && IsWindowVisible(window))ShowWindow(window,SW_HIDE);
        last=0;
    }
    bool place(HWND game,POINT p,LONG w,LONG h){
        if(!window){
            WNDCLASSW wc={};
            wc.hInstance=GetModuleHandleW(nullptr);
            wc.lpfnWndProc=proc;wc.lpszClassName=name;
            if(!RegisterClassW(&wc) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)return false;
            const DWORD style=WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW;
            window=CreateWindowExW(style,name,L"PukeVR Left Eye",WS_POPUP,p.x,p.y,w,h,
                                   game,nullptr,wc.hInstance,nullptr);
            if(!window || !SetLayeredWindowAttributes(window,0,255,LWA_ALPHA))return false;
            owner=game;
        }
        RECT current={};
        if(!GetWindowRect(window,&current))return false;
        if(current.left==p.x && current.top==p.y && current.right==p.x+w && current.bottom==p.y+h)return true;
        return !!SetWindowPos(window,nullptr,p.x,p.y,w,h,SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOOWNERZORDER);
    }
    bool allocate(ID3D11Device* device,UINT w,UINT h,DXGI_FORMAT fmt){
        if(chain && w==width && h==height && fmt==format){
            Ptr<ID3D11Device> live;buffer->GetDevice(&live);
            if(live.Get()==device)return true;
        }
        clearView.Reset();buffer.Reset();chain.Reset();
        Ptr<IDXGIDevice> dx;Ptr<IDXGIAdapter> adapter;Ptr<IDXGIFactory2> factory;
        if(FAILED(device->QueryInterface(IID_PPV_ARGS(&dx))) ||
           FAILED(dx->GetAdapter(&adapter)) || FAILED(adapter->GetParent(IID_PPV_ARGS(&factory))))return false;
        DXGI_SWAP_CHAIN_DESC1 d={};
        d.Width=w;d.Height=h;d.Format=fmt;d.SampleDesc.Count=1;
        d.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;d.BufferCount=1;
        // Use window redirection for the click-through layered HWND. A
        // flip-model chain can bypass the redirected surface entirely.
        d.SwapEffect=DXGI_SWAP_EFFECT_DISCARD;d.Scaling=DXGI_SCALING_STRETCH;
        if(FAILED(factory->CreateSwapChainForHwnd(device,window,&d,nullptr,nullptr,&chain)) ||
           FAILED(chain->GetBuffer(0,IID_PPV_ARGS(&buffer))) ||
           FAILED(device->CreateRenderTargetView(buffer.Get(),nullptr,&clearView)))return false;
        width=w;height=h;format=fmt;
        return true;
    }
public:
    EyeMirror()=default;
    EyeMirror(const EyeMirror&)=delete;
    EyeMirror& operator=(const EyeMirror&)=delete;
    ~EyeMirror(){reset();}
    void reset(){
        clearView.Reset();buffer.Reset();chain.Reset();
        if(window && IsWindow(window))DestroyWindow(window);
        owner=window=nullptr;
        last=next=0;enabled=false;
    }
    // Call once per frame even when the headset skips rendering.
    void tick(bool match){
        if(window){
            MSG msg;
            for(int i=0;i<24 && PeekMessageW(&msg,window,0,0,PM_REMOVE);i++){
                if(msg.message==WM_QUIT){PostQuitMessage(int(msg.wParam));break;}
                DispatchMessageW(&msg);
            }
            if(!IsWindow(window) || !IsWindow(owner) || GetWindow(window,GW_OWNER)!=owner)reset();
            else if(!match || IsIconic(owner) || !IsWindowVisible(owner) || GetTickCount64()-last>200)hide();
        }
        enabled=match;
    }
    // Call before xrReleaseSwapchainImage, after gloves.draw() for eye 0.
    bool present(HWND game,ID3D11DeviceContext* ctx,ID3D11RenderTargetView* eye,const float* fov=nullptr){
        if(!enabled || !game || !ctx || !eye || !IsWindowVisible(game) || IsIconic(game)){
            hide();return false;
        }
        const auto now=GetTickCount64();
        if(owner && owner!=game){reset();enabled=true;}
        if(now<next)return last!=0;
        next=now+33;
        auto fail=[&](){reset();next=now+1000;return false;};
        Dpi dpi;
        RECT client={};POINT p={};
        if(!GetClientRect(game,&client) || !ClientToScreen(game,&p) ||
           client.right<32 || client.bottom<32)return fail();
        D3D11_RENDER_TARGET_VIEW_DESC rd={};eye->GetDesc(&rd);
        const auto fmt=storage(rd.Format);
        if(fmt==DXGI_FORMAT_UNKNOWN ||
           !((rd.ViewDimension==D3D11_RTV_DIMENSION_TEXTURE2D && rd.Texture2D.MipSlice==0) ||
             (rd.ViewDimension==D3D11_RTV_DIMENSION_TEXTURE2DARRAY && rd.Texture2DArray.MipSlice==0 &&
              rd.Texture2DArray.FirstArraySlice==0 && rd.Texture2DArray.ArraySize==1)))return fail();
        Ptr<ID3D11Resource> resource;eye->GetResource(&resource);
        Ptr<ID3D11Texture2D> src;
        if(!resource || FAILED(resource.As(&src)))return fail();
        Ptr<ID3D11Device> device,source;
        ctx->GetDevice(&device);src->GetDevice(&source);
        D3D11_TEXTURE2D_DESC d={};src->GetDesc(&d);
        if(!device || device.Get()!=source.Get() || d.SampleDesc.Count!=1 || storage(d.Format)!=fmt)return fail();
        // XR render-target aspect is often different from the optical aspect.
        // Keep both controllers in frame, padding instead of clipping the view.
        double imageAspect=double(d.Width)/d.Height;
        if(fov){
            double dx=std::tan(double(fov[1]))-std::tan(double(fov[0]));
            double dy=std::tan(double(fov[2]))-std::tan(double(fov[3]));
            if(dx>.1 && dy>.1 && dx/dy>.3 && dx/dy<4)imageAspect=dx/dy;
        }
        const double ratio=double(client.right)/client.bottom/imageAspect;
        if(!(ratio>.25 && ratio<4))return fail();
        UINT w=ratio>1?UINT(d.Width*ratio+.5):d.Width;
        UINT h=ratio<1?UINT(d.Height/ratio+.5):d.Height;
        // Runtime optics can vary by a fraction of a pixel. Preserve the
        // existing swapchain for small changes in the padding.
        if(width>=d.Width && height>=d.Height && std::abs(int(width)-int(w))<=2 &&
           std::abs(int(height)-int(h))<=2){w=width;h=height;}
        if(w>8192 || h>8192 || UINT64(w)*h>24000000 ||
           !place(game,p,client.right,client.bottom) || !allocate(device.Get(),w,h,fmt))return fail();
        if(w!=d.Width || h!=d.Height){
            const float black[4]={0,0,0,1};
            ctx->ClearRenderTargetView(clearView.Get(),black);
        }
        ctx->CopySubresourceRegion(buffer.Get(),0,(w-d.Width)/2,(h-d.Height)/2,0,src.Get(),0,nullptr);
        HRESULT result=chain->Present(0,DXGI_PRESENT_DO_NOT_WAIT);
        if(result==DXGI_ERROR_WAS_STILL_DRAWING)return last!=0;
        if(FAILED(result))return fail();
        if(!IsWindowVisible(window))ShowWindow(window,SW_SHOWNOACTIVATE);
        last=now;
        return true;
    }
};
