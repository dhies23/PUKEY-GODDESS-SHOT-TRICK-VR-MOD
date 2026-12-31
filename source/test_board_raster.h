#pragma once
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#pragma comment(lib,"d3d11.lib")
#pragma comment(lib,"d3dcompiler.lib")

// Replay the actual Slate hook's matrices and scissors with a full-viewport
// source quad. Red marks samples leaking across the split or the eye boundary.
struct RasterProbe {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    Ptr<ID3D11Device> device;
    Ptr<ID3D11DeviceContext> ctx;
    Ptr<ID3D11VertexShader> vs;
    Ptr<ID3D11PixelShader> ps;
    Ptr<ID3D11Buffer> constants;
    Ptr<ID3D11Texture2D> image,readback;
    Ptr<ID3D11RenderTargetView> target;
    struct Params {float m[16],width,height,edge,pass,box[4];} params={};
    RasterProbe(){
        assert(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,
            D3D11_SDK_VERSION,&device,nullptr,&ctx)));
        const char* shader=R"(
            cbuffer Params {row_major float4x4 m; float2 size; float split; float drawIndex; float4 box;};
            struct V {float4 p:SV_Position; float2 uv:TEXCOORD0;};
            V VS(uint i:SV_VertexID){
                V v;float2 uv=float2(i&1,i>>1);
                v.p=mul(float4(uv*size,0,1),m);v.uv=uv;return v;
            }
            float4 PS(V v):SV_Target {
                if(split==5){
                    // Render one inset ink quad per submitted glyph. Additive
                    // blending also exposes two copies at exactly the same pixel.
                    float2 d=abs(v.uv*size-box.xy);
                    bool ink=all(d<box.zw);
                    return float4(0,ink?.25:0,0,ink?.25:0);
                }
                if(split==3 || split==4){
                    // Test marks inside the game text and help button bounds.
                    if((drawIndex==0)!=(v.p.x<size.x*.5))return float4(1,0,0,0);
                    float y=split==3?.69:.82;
                    bool glyph=abs(v.uv.x-.5)<.15 && abs(v.uv.y-y)<.025;
                    bool help=abs(v.uv.x-.728)<.018 && abs(v.uv.y-y)<.036;
                    return float4(0,glyph?1:0,help?1:0,1);
                }
                if(split==2){
                    // A full screen dimmer behind two distant source buttons.
                    bool back=drawIndex==0 || drawIndex==2;
                    bool inside=abs(v.uv.x-(back?.08:.92))<.061 && abs(v.uv.y-.92)<.031;
                    if((drawIndex<2)!=(v.p.x<size.x*.5) || !inside)return float4(1,0,0,1);
                    return back?float4(0,1,0,1):float4(0,0,1,1);
                }
                if(split<0){
                    if((drawIndex==0)!=(v.p.x<size.x*.5))return float4(1,0,0,0);
                    // A coin and two frame rails cross the old dialogue cut.
                    float2 d=(v.uv-float2(.19,-split))*float2(16./9.,1);
                    bool coin=length(d)<.049;
                    bool rail=abs(abs(v.uv.x-.5)-.43)<.009;
                    return float4(0,rail?1:0,coin?1:0,1);
                }
                bool top=drawIndex==0 || drawIndex==2;
                if((drawIndex<2)!=(v.p.x<size.x*.5) || (top?v.uv.y>split+.0001:v.uv.y<split-.0001))
                    return float4(1,0,0,1);
                // Two 90-pixel test lines with a small gap at the measured text origin.
                float y=v.uv.y*2160-(split>.20?385:105);
                bool ink=abs(v.uv.x-.5)<.085 && ((y>=0 && y<90) || (y>=98 && y<188));
                return top?float4(0,1,0,ink?1:0):float4(0,0,1,0);
            })";
        Ptr<ID3DBlob> v,p;
        assert(SUCCEEDED(D3DCompile(shader,strlen(shader),nullptr,nullptr,nullptr,"VS","vs_5_0",0,0,&v,nullptr)));
        assert(SUCCEEDED(D3DCompile(shader,strlen(shader),nullptr,nullptr,nullptr,"PS","ps_5_0",0,0,&p,nullptr)));
        assert(SUCCEEDED(device->CreateVertexShader(v->GetBufferPointer(),v->GetBufferSize(),nullptr,&vs)));
        assert(SUCCEEDED(device->CreatePixelShader(p->GetBufferPointer(),p->GetBufferSize(),nullptr,&ps)));
        D3D11_BUFFER_DESC cb={sizeof(Params),D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER};
        assert(SUCCEEDED(device->CreateBuffer(&cb,nullptr,&constants)));
        ctx->VSSetShader(vs.Get(),nullptr,0);ctx->PSSetShader(ps.Get(),nullptr,0);
        ctx->VSSetConstantBuffers(0,1,constants.GetAddressOf());ctx->PSSetConstantBuffers(0,1,constants.GetAddressOf());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        D3D11_RASTERIZER_DESC rd={};rd.FillMode=D3D11_FILL_SOLID;rd.CullMode=D3D11_CULL_NONE;
        rd.ScissorEnable=rd.DepthClipEnable=TRUE;
        Ptr<ID3D11RasterizerState> rs;
        assert(SUCCEEDED(device->CreateRasterizerState(&rd,&rs)));ctx->RSSetState(rs.Get());
        D3D11_BLEND_DESC bd={};auto& rt=bd.RenderTarget[0];
        rt.BlendEnable=TRUE;rt.BlendOp=rt.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        rt.SrcBlend=rt.DestBlend=rt.SrcBlendAlpha=rt.DestBlendAlpha=D3D11_BLEND_ONE;
        rt.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        Ptr<ID3D11BlendState> blend;
        assert(SUCCEEDED(device->CreateBlendState(&bd,&blend)));ctx->OMSetBlendState(blend.Get(),nullptr,~0u);
    }
    void resize(int w,int h){
        params.width=(float)w;params.height=(float)h;
        D3D11_TEXTURE2D_DESC td={};td.Width=w;td.Height=h;td.ArraySize=td.MipLevels=td.SampleDesc.Count=1;
        td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;td.BindFlags=D3D11_BIND_RENDER_TARGET;
        assert(SUCCEEDED(device->CreateTexture2D(&td,nullptr,&image)));
        assert(SUCCEEDED(device->CreateRenderTargetView(image.Get(),nullptr,&target)));
        td.BindFlags=0;td.Usage=D3D11_USAGE_STAGING;td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        assert(SUCCEEDED(device->CreateTexture2D(&td,nullptr,&readback)));
        D3D11_VIEWPORT vp={0,0,(float)w,(float)h,0,1};ctx->RSSetViewports(1,&vp);
        ctx->OMSetRenderTargets(1,target.GetAddressOf(),nullptr);
    }
    void begin(float split){
        params.edge=split;float clear[4]={};ctx->ClearRenderTargetView(target.Get(),clear);
    }
    void draw(const float* matrix,const SF_Zone& z,int index){
        D3D11_RECT rect={(LONG)z.tl.x,(LONG)z.tl.y,(LONG)z.br.x,(LONG)z.br.y};
        ctx->RSSetScissorRects(1,&rect);
        memcpy(params.m,matrix,sizeof(params.m));params.pass=(float)index;
        ctx->UpdateSubresource(constants.Get(),0,nullptr,&params,0,0);ctx->Draw(4,0);
    }
    void glyph(const float* matrix,const SF_Zone& cut,float l,float t,float r,float b){
        params.box[0]=(l+r)*.5f;params.box[1]=(t+b)*.5f;
        params.box[2]=(r-l)*.39f;params.box[3]=(b-t)*.39f;
        draw(matrix,cut,0);
    }
    void verify(bool front,int expectedRows=0){
        ctx->CopyResource(readback.Get(),image.Get());D3D11_MAPPED_SUBRESOURCE map;
        assert(SUCCEEDED(ctx->Map(readback.Get(),0,D3D11_MAP_READ,0,&map)));
        int w=(int)params.width,h=(int)params.height,hits[4]={},wrong=0;
        int lines[2]={},inkHeight[2]={},coinRuns[2]={},coinRows[2]={};bool last[2]={},prevCoin[2]={};
        for(int y=0;y<h;y++){
            auto row=(BYTE*)map.pData+y*map.RowPitch;
            bool ink[2]={},coin[2]={};
            for(int x=0;x<w;x++){
                auto pixel=row+x*4;
                wrong+=pixel[0]!=0 || (params.edge==5 && pixel[3]>65);
                ink[x>=w/2]|=pixel[3]!=0;
                coin[x>=w/2]|=pixel[2]!=0;
                hits[2*(x>=w/2)]+=pixel[1]!=0;hits[2*(x>=w/2)+1]+=pixel[2]!=0;
            }
            for(int i=0;i<2;i++){
                lines[i]+=ink[i] && !last[i];inkHeight[i]+=ink[i];last[i]=ink[i];
                coinRuns[i]+=coin[i] && !prevCoin[i];coinRows[i]+=coin[i];prevCoin[i]=coin[i];
            }
        }
        ctx->Unmap(readback.Get(),0);
        assert(!wrong);
        if(params.edge==5){
            for(int e=0;e<2;e++){
                assert(lines[e]==expectedRows && inkHeight[e]>=expectedRows*6 && hits[e*2]>expectedRows*120);
            }
            return;
        }
        if(params.edge==3 || params.edge==4){
            for(int eye=0;eye<2;eye++){
                assert(hits[2*eye]>100 && hits[2*eye+1]>20);
            }
            return;
        }
        if(params.edge==2){
            for(int n:hits)assert(n>w*h/2000 && n<w*h/200);
            return;
        }
        if(params.edge<0){
            for(int i=0;i<2;i++){
                assert(lines[i]==1 && inkHeight[i]>h/10);
                if(front){
                    float scale=h*.92f/.50f*.6905f*.5f*9/16;
                    assert(coinRuns[i]==1 && fabsf(coinRows[i]-.098f*scale)<2);
                    assert(hits[2*i]>h*h*.002f && fabsf(inkHeight[i]-scale)<2);
                }
            }
            return;
        }
        for(int n:hits)assert(n>w*h/1000);
        if(front)for(int i=0;i<2;i++){
            float expected=180.f*h/2160*.96f/.52f*.6905f*.5f*9/16;
            assert(lines[i]==2 && fabsf(inkHeight[i]-expected)<2.f);
        }
    }
};
