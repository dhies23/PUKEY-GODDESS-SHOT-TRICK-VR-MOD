#pragma once
#include "vr_preferences.h"
#include "vr_settings_sheet.h"
#include <vector>
#include <wrl/client.h>

// The native page owns the lifetime. Its tabs are optional hit targets,
// never a prerequisite for drawing a VR sheet. Retain world geometry only,
// not button identities, screen coordinates, or a head-relative pose.
struct VrSettingsHost {
    RoomBoard world={};
    LONG center=0;
    ULONGLONG seen=0;
    bool title=false;
    int resolve(int raw,bool complete,bool allowed,bool menu,LONG serial,ULONGLONG now){
        if(!allowed || menu!=title || serial!=center)world={};
        if(allowed && raw==2){
            title=menu;center=serial;seen=now;
            return 2;
        }
        // A concurrent publish is not an exit. Explicit screen changes,
        // including a valid page 0, take precedence over the grace period.
        if(allowed && !complete && seen && menu==title && now-seen<=280){
            center=serial;
            return 2;
        }
        seen=0;world={};
        return raw;
    }
};

// Both eyes, pointer hit testing and the beam endpoint share this one
// physical rectangle. Geometry is fixed to the page even when looking away.
struct VrPanel {
    using Sheet=VrSettingsSheet;
    bool visible=false,settings=false;
    int profile=0;
    Sheet::Hit hover={};
    RoomBoard board={},view={};
    void begin(){visible=settings=false;hover={};}
    void place(const RoomBoard& anchor,float width,RoomPoint head,const float* q,int device,bool options){
        begin();
        if(!anchor.valid || !(width>.1f) || (!options && !vrSettings.values[VrPreferences::Guide]))return;
        if(options){
            // Exact projected Slate plane, including its crop, tilt and depth.
            // Only the title guide uses the space beside the main screen.
            board=anchor;
        }else{
            auto x=unitRoom(anchor.right),y=unitRoom(anchor.up),normal=x.cross(y);
            auto across=x*.8f+normal*.6f;
            float half=width*.30f;
            auto c=anchor.center+x*(width*.525f)+across*half;
            board={true,c,across*half,y*half};
        }
        view={true,(board.center+head*(-1)).view(q),board.right.view(q),board.up.view(q)};
        visible=true;profile=device;settings=options;
    }
    bool uv(RoomPoint p,float& u,float& v)const{
        auto d=p+board.center*(-1);
        u=.5f+.5f*dotRoom(d,board.right)/dotRoom(board.right,board.right);
        v=.5f-.5f*dotRoom(d,board.up)/dotRoom(board.up,board.up);
        return u>=0 && u<1 && v>=0 && v<1;
    }
    bool point(RoomPoint start,RoomPoint forward,RoomPoint& endpoint){
        hover={};
        if(!visible || !settings)return false;
        auto n=board.right.cross(board.up);
        float den=dotRoom(forward,n);
        if(!(den<-.0001f))return false;
        float t=dotRoom(board.center+start*(-1),n)/den;
        if(!(t>0 && t<6.f))return false;
        endpoint=start+forward*t;
        float u,v;
        if(!uv(endpoint,u,v))return false;
        hover=Sheet::pick(u,v,vrOptions);
        return vrOptions.open || hover.id==Sheet::VR;
    }
    struct Params {float tangent[4],eye[4];RoomPoint center;float pad0;RoomPoint x;float pad1;RoomPoint y;float pad2;};
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler;
    Microsoft::WRL::ComPtr<ID3D11Buffer> cb;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps;
    int cache=-1;
    unsigned paintCount=0,uploadCount=0; // CPU sheet paints / GPU texture uploads
    unsigned priorSetup=0;
    int prior[VrPreferences::Count]={};
    std::vector<BYTE> pixels;
    bool tried=false;
    bool init(ID3D11Device* dev){
        if(tried)return srv.Get()!=nullptr;
        tried=true;
        static const char shader[]=R"(
cbuffer Page:register(b0){float4 tangent,eye,center,across,up;};
Texture2D sheet:register(t4);SamplerState clampLinear:register(s4);
struct V{float4 pos:SV_Position;float2 uv:TEXCOORD;};
V vertex(uint i:SV_VertexID){
    float2 d=float2((i==1||i==4||i==5)?1:-1,(i==2||i==3||i==5)?1:-1);
    float3 p=center.xyz+d.x*across.xyz+d.y*up.xyz-eye.xyz;
    float w=-p.z;
    V o;
    o.pos=float4((2*p.x-(tangent.x+tangent.y)*w)/(tangent.y-tangent.x),
                 (2*p.y-(tangent.z+tangent.w)*w)/(tangent.z-tangent.w),w-.025,w);
    o.uv=d*float2(.5,-.5)+.5;
    return o;
}
float4 pixel(V i):SV_Target{
    float2 uv=i.uv;
    if(center.w<.5)uv*=float2(1024./1920.,1024./1080.);
    float4 texel=sheet.Sample(clampLinear,uv);
    clip(texel.a-.45);
    float3 rgb=saturate(texel.rgb/max(.45,texel.a));
    if(eye.w>0)rgb=lerp(rgb/12.92,pow(saturate((rgb+.055)/1.055),2.4),step(.04045,rgb));
    return float4(rgb,1);
})";
        Microsoft::WRL::ComPtr<ID3DBlob> code;
        auto compile=[&](const char* fn,const char* model){
            Microsoft::WRL::ComPtr<ID3DBlob> err;
            HRESULT hr=D3DCompile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,fn,model,0,0,code.ReleaseAndGetAddressOf(),&err);
            if(err)LogLine("[VR page] %s",(char*)err->GetBufferPointer());
            return SUCCEEDED(hr);
        };
        if(!compile("vertex","vs_5_0") || FAILED(dev->CreateVertexShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&vs)) ||
           !compile("pixel","ps_5_0") || FAILED(dev->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&ps)))return false;
        D3D11_BUFFER_DESC desc={};desc.ByteWidth=sizeof(Params);desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        D3D11_TEXTURE2D_DESC td={};td.Width=1920;td.Height=1080;td.ArraySize=td.SampleDesc.Count=1;
        td.Format=DXGI_FORMAT_B8G8R8A8_UNORM;td.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        td.MiscFlags=D3D11_RESOURCE_MISC_GENERATE_MIPS;
        D3D11_SAMPLER_DESC sd={};sd.Filter=D3D11_FILTER_ANISOTROPIC;sd.MaxAnisotropy=4;
        sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;sd.MaxLOD=D3D11_FLOAT32_MAX;
        return SUCCEEDED(dev->CreateBuffer(&desc,nullptr,&cb)) && SUCCEEDED(dev->CreateSamplerState(&sd,&sampler)) &&
               SUCCEEDED(dev->CreateTexture2D(&td,nullptr,&texture)) && SUCCEEDED(dev->CreateShaderResourceView(texture.Get(),nullptr,&srv));
    }
    bool upload(ID3D11DeviceContext* ctx){
        int key=profile;
        if(settings)key|=8 | (int(vrOptions.open)<<4) | (vrOptions.group<<5) |
            (vrOptions.tab<<6) | ((hover.id+1)<<8) | ((hover.part+1)<<15) | (int(vrOptions.error)<<18);
        const auto& w=vrOptions.setup;
        unsigned stamp=w.active?1u|(unsigned(w.first)<<1)|(unsigned(w.step)<<2)|(unsigned(w.fit.posture)<<4)|
            (unsigned(w.fit.bodyCm)<<6)|(unsigned(w.fit.eyeCm)<<14)|(unsigned(w.eyes.phase)<<22)|
            (unsigned(w.eyes.progress)<<26):unsigned(vrOptions.pendingCenter)<<30;
        if(cache==key && (!settings || (priorSetup==stamp && !memcmp(prior,vrSettings.values,sizeof(prior)))))return true;
        constexpr int pitch=1920*4;
        pixels.resize(pitch*1080);
        if(settings){
            if(!Sheet::paint(pixels.data(),pitch,profile,hover,vrOptions,vrSettings))return false;
        }else{
            memset(pixels.data(),0,pixels.size());
            if(!VrGuide::paint(pixels.data(),pitch,profile))return false;
        }
        ctx->UpdateSubresource(texture.Get(),0,nullptr,pixels.data(),pitch,0);
        memcpy(prior,vrSettings.values,sizeof(prior));
        ctx->GenerateMips(srv.Get());
        ++paintCount;++uploadCount;
        cache=key;priorSetup=stamp;
        return true;
    }
    void draw(ID3D11Device* dev,ID3D11DeviceContext* ctx,const float* tangent,const float* eye){
        if(!visible || !init(dev) || !upload(ctx))return;
        Params data={};memcpy(data.tangent,tangent,16);memcpy(data.eye,eye,16);
        data.pad0=settings?1.f:0.f;data.center=view.center;data.x=view.right;data.y=view.up;
        ctx->UpdateSubresource(cb.Get(),0,nullptr,&data,0,0);
        ctx->VSSetShader(vs.Get(),nullptr,0);ctx->PSSetShader(ps.Get(),nullptr,0);
        ctx->VSSetConstantBuffers(0,1,cb.GetAddressOf());ctx->PSSetConstantBuffers(0,1,cb.GetAddressOf());
        ctx->PSSetShaderResources(4,1,srv.GetAddressOf());ctx->PSSetSamplers(4,1,sampler.GetAddressOf());
        ctx->Draw(6,0);
        ID3D11ShaderResourceView* empty=nullptr;ctx->PSSetShaderResources(4,1,&empty);
        ID3D11SamplerState* off=nullptr;ctx->PSSetSamplers(4,1,&off);
    }
};
