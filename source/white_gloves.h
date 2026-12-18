#pragma once
#include "finger_input.h"
// Lofted fabric sections. Each instance joins two adjacent rings.
struct GloveDraw {
    struct Part { RoomPoint center; float material; RoomPoint x;float pad0;RoomPoint y;float pad1;RoomPoint z;float pad2; };
    struct Batch {float tangents[4],eye[4]; Part parts[448];} data={};
    int count=0;
    ID3D11VertexShader* vs=nullptr;
    ID3D11PixelShader* ps=nullptr;
    ID3D11Buffer* constants=nullptr;
    ID3D11DepthStencilView* depth=nullptr;
    ID3D11RasterizerState* raster=nullptr;
    bool tried=false;
    void release(){
        if(vs)vs->Release(); if(ps)ps->Release(); if(constants)constants->Release();
        if(depth)depth->Release(); if(raster)raster->Release();
        *this=GloveDraw{};
    }
    bool init(ID3D11Device* device,UINT w,UINT h){
        if(tried)return depth!=nullptr;
        tried=true;
        const char* shader=R"(
struct Part {float4 center,x,y,z;};
cbuffer Model:register(b0){float4 tangents,eye; Part parts[448];};
struct V{float4 pos:SV_Position;float3 n:NORMAL;float mat:TEXCOORD0;};
V vertex(uint i:SV_VertexID,uint instance:SV_InstanceID){
    uint k=i%6;
    uint j=instance+((k==2||k==3||k==5)?1:0);
    float phi=(i/6+((k==1||k==4||k==5)?1:0))*.261799388;
    Part p=parts[j];
    float2 a=float2(cos(phi),sin(phi));
    float3 offset=p.x.xyz*a.x+p.y.xyz*a.y;
    float3 pos=p.center.xyz+offset-eye.xyz;
    float d=-pos.z;
    V o;
    o.pos=float4((2*pos.x-(tangents.y+tangents.x)*d)/(tangents.y-tangents.x),
        (2*pos.y-(tangents.z+tangents.w)*d)/(tangents.z-tangents.w),d-.025,d);
    if(parts[instance].x.w<0)o.pos=float4(0,0,0,1);
    float3 radial=normalize(p.x.xyz*a.x/dot(p.x.xyz,p.x.xyz)+p.y.xyz*a.y/dot(p.y.xyz,p.y.xyz));
    // Ease the dorsal knuckle transition where the finger tubes enter the palm.
    o.n=normalize(radial+p.z.xyz);
    o.mat=parts[instance].center.w;
    return o;
}
float4 pixel(V i):SV_Target{
    float3 n=normalize(i.n);
    float diff=dot(n,normalize(float3(-.38,.72,.58)));
    float rim=pow(1-abs(n.z),3);
    float weave=frac(52.982*frac(dot(i.pos.xy,float2(.06711,.00584))))-.5;
    float3 cloth=lerp(float3(.62,.62,.69),float3(1,.994,1),saturate(.46+.54*diff));
    if(i.mat>3.5)return float4(.31,1,.49,1);
    if(i.mat>2.5)return float4(.21,.84,1,1);
    if(i.mat>1.5)return float4(float3(.025,.027,.041)+.047*saturate(diff)+rim*.034+.009*weave,1);
    if(i.mat>.5)cloth*=.87;
    return float4(cloth+.022*weave+.045*rim,1);
})";
        ID3DBlob* bin=nullptr;
        auto compile=[&](const char* name,const char* target){
            ID3DBlob* msg=nullptr;
            HRESULT hr=D3DCompile(shader,strlen(shader),nullptr,nullptr,nullptr,name,target,0,0,&bin,&msg);
            if(msg){LogLine("[hands] %s",(char*)msg->GetBufferPointer());msg->Release();}
            return SUCCEEDED(hr);
        };
        if(!compile("vertex","vs_5_0"))return false;
        HRESULT hr=device->CreateVertexShader(bin->GetBufferPointer(),bin->GetBufferSize(),nullptr,&vs);
        bin->Release();bin=nullptr;
        if(FAILED(hr)||!compile("pixel","ps_5_0"))return false;
        hr=device->CreatePixelShader(bin->GetBufferPointer(),bin->GetBufferSize(),nullptr,&ps);
        bin->Release();if(FAILED(hr))return false;
        D3D11_BUFFER_DESC cb={};cb.ByteWidth=sizeof(data);cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        if(FAILED(device->CreateBuffer(&cb,nullptr,&constants)))return false;
        D3D11_RASTERIZER_DESC rs={};rs.FillMode=D3D11_FILL_SOLID;rs.CullMode=D3D11_CULL_NONE;rs.DepthClipEnable=TRUE;
        if(FAILED(device->CreateRasterizerState(&rs,&raster)))return false;
        D3D11_TEXTURE2D_DESC td={};td.Width=w;td.Height=h;td.MipLevels=td.ArraySize=td.SampleDesc.Count=1;
        td.Format=DXGI_FORMAT_D16_UNORM;td.BindFlags=D3D11_BIND_DEPTH_STENCIL;
        ID3D11Texture2D* texture=nullptr;
        if(FAILED(device->CreateTexture2D(&td,nullptr,&texture)))return false;
        hr=device->CreateDepthStencilView(texture,nullptr,&depth);
        texture->Release();
        return SUCCEEDED(hr);
    }
    void ring(RoomPoint c,RoomPoint x,RoomPoint y,float m,RoomPoint normal={},bool end=false){
        if(count>=448)return;
        data.parts[count++]={c,m,x,end?-1.f:0.f,y,0,normal,0};
    }
    // A local frame in metres. +X is the back of the glove, -Z points down the index.
    struct Joint{RoomPoint center,x,y,forward;float radius;};
    static Joint digit(const FingerPose& pose,int j,int step){
        const float length[]={.080f,.087f,.080f,.065f};
        const float radius[]={.0104f,.0106f,.0100f,.0092f};
        const float baseZ[]={-.031f,-.034f,-.030f,-.024f};
        const float baseY[]={-.003f,-.0235f,-.0435f,-.0625f};
        float spread=0;
        for(int k=1;k<=j;k++)spread-=.006f+.109f*pose.spread[k];
        float curl=pose.curl[1+j];
        spread*=1-.87f*curl;
        RoomPoint o={.004f,baseY[j],baseZ[j]},x={1,0,0};
        RoomPoint y={0,cosf(spread),sinf(spread)},z={0,sinf(spread),-cosf(spread)};
        RoomPoint f=z;
        float angle=0;
        for(int i=0;i<step;i++){
            float t=(i+.5f)/12.f;
            // MCP, PIP and DIP flexion, with softer bends between the joints.
            angle=curl*(1.12f+1.47f/(1+expf(-27*(t-.445f)))+.88f/(1+expf(-27*(t-.747f))));
            f=z*cosf(angle)+x*(-sinf(angle));
            o=o+f*(length[j]/12);
        }
        float t=step/12.f;
        float r=radius[j]*(1.04f-.27f*t+.029f*cosf(14*t));
        return {o,x*cosf(angle)+z*sinf(angle),y,f,r};
    }
    static RoomPoint fingertip(const FingerPose& pose,int side){
        auto a=digit(pose,0,12);auto end=a.center+a.forward*a.radius;
        end.x*=side?.81f:-.81f; end.y=end.y*.87f-.0004f;
        return end;
    }
    void hand(RoomPoint origin,RoomPoint right,RoomPoint up,RoomPoint back,int side,
              const FingerPose& pose,bool ray,bool hit,bool contact=false){
        // A slim tailored fit, preserving the reach along the pointing axis.
        origin=origin+up*(-.0004f);
        right=right*(side?.81f:-.81f);
        up=up*.87f;
        auto vec=[&](RoomPoint v){return right*v.x+up*v.y+back*v.z;};
        auto point=[&](RoomPoint v){return origin+vec(v);};
        auto section=[&](float z,float a,float b,float mat=0,bool end=false){
            ring(point({.002f,-.032f,z}),right*a,up*b,mat,{},end);
        };
        // Rounded knuckle line, metacarpals and wrist. Short turned hem above a shirt cuff.
        section(-.042f,.0005f,.024f);section(-.039f,.009f,.032f);
        section(-.031f,.014f,.039f);section(-.018f,.017f,.041f);
        section(.003f,.0195f,.042f);section(.025f,.020f,.039f);
        section(.040f,.019f,.034f);section(.048f,.0196f,.0335f);
        section(.052f,.0187f,.032f);section(.058f,.020f,.032f);
        section(.061f,.021f,.033f,1);section(.062f,.0218f,.034f);
        section(.065f,.022f,.034f);section(.066f,.0205f,.032f,1);
        section(.068f,.020f,.032f,1,true);
        section(.063f,.020f,.031f);section(.067f,.024f,.0365f);
        section(.069f,.0246f,.037f,1);section(.0698f,.0246f,.037f);
        section(.082f,.026f,.039f);section(.085f,.027f,.039f,0,true);
        section(.081f,.026f,.039f,2);section(.082f,.032f,.044f,2);
        section(.085f,.0325f,.044f,2);section(.10f,.032f,.044f,2);
        section(.164f,.041f,.05f,2);section(.28f,.052f,.06f,2,true);
        // Three narrow raised seams over the back of the hand.
        for(int j=-1;j<=1;j++){
            for(int i=0;i<=9;i++){
                float t=i/9.f;
                float y=.021f*j*(1-.21f*t);
                float rx=.017f+.003f*sinf(2.5f*t);
                float ry=.041f-.003f*t;
                float x=.00218f+rx*sqrtf(1-y*y/(ry*ry));
                ring(point({x,y-.032f,-.017f+.051f*t}),right*.00072f,up*.0006f,1,{},i==9);
            }
        }
        auto roundTip=[&](Joint a){
            for(int i=1;i<=4;i++){
                float phi=i*.391f;
                float r=a.radius*cosf(phi);
                ring(point(a.center+a.forward*(a.radius*sinf(phi))),vec(a.x)*r,vec(a.y)*r,0,
                    vec(a.forward)*tanf(phi),i==4);
            }
        };
        for(int j=0;j<4;j++){
            auto rootJoint=digit(pose,j,0);
            for(int k=4;k>0;k--){
                float t=.25f*k;
                RoomPoint q=rootJoint.center;
                q.z+=.017f*t;q.x-=.003f*t;q.y+=(-.032f-q.y)*t*.28f;
                float r=rootJoint.radius*(1-t*t*.76f);
                ring(point(q),right*(r+.002f),up*(r+.001f),0,right*(.36f+.38f*t));
            }
            for(int i=0;i<=12;i++){
                auto a=digit(pose,j,i);
                float root=fmaxf(0.f,1-i*.24f);
                ring(point(a.center),vec(a.x)*(a.radius+root*.002f),vec(a.y)*(a.radius+root*.001f),0,
                    vec(a.x)*(.36f*root));
                if(i==12)roundTip(a);
            }
        }
        // The thumb opposes the fingers across the palm as it folds.
        float c=pose.curl[0],abduct=pose.spread[0]*(1-c);
        RoomPoint center={-.001f,-.014f,.037f};
        for(int i=0;i<=10;i++){
            float t=i*.1f,theta=.58f+.32f*abduct-.51f*t;
            float pitch=.80f+.29f*abduct-.84f*t-1.12f*c*t;
            RoomPoint x={cosf(theta),0,-sinf(theta)};
            RoomPoint f={-sinf(theta)*cosf(pitch),sinf(pitch),-cosf(theta)*cosf(pitch)};
            RoomPoint y=x.cross(f);
            if(i)center=center+f*.009f;
            float r=.0103f+.0042f*sinf(3.14159f*fminf(1,t*1.36f));
            ring(point(center),vec(x)*r,vec(y)*r,0);
            if(i==10)roundTip({center,x,y,f,r});
        }
        auto index=digit(pose,0,12);auto tip=index.center+index.forward*index.radius;
        if(ray || contact){
            auto start=point(tip);
            float m=(hit||contact)?4.f:3.f;
            if(ray){
                ring(start,right*.0012f,up*.0012f,m);
                start=start+back*(-.9f);
                ring(start,right*.0012f,up*.0012f,m,{},true);
            }
            for(int j=-3;j<=3;j++){
                float r=.006f*cosf(j*.52f);
                ring(start+back*(.006f*sinf(j*.52f)),right*r,up*r,m,{},j==3);
            }
        }
    }
    void cornerMarks(const UiLayout& ui,const RoomBoard& anchor,float aspect,
                     const UiHit& hit,RoomPoint head,const float* rotation){
        auto rect=ui.hit(hit.u,hit.v);
        if(!rect || rect->id!=hit.id)return;
        for(auto& tile:ui.panels){
            if(!tile.active())continue;
            if(hit.u<tile.l || hit.u>=tile.r || hit.v<tile.t || hit.v>=tile.b)continue;
            auto plane=tile.plane(anchor,aspect);
            RoomPoint x=plane.right.view(rotation),y=plane.up.view(rotation);
            float w=sqrtf(dotRoom(x,x)),h=sqrtf(dotRoom(y,y));
            float l=fmaxf(tile.l,rect->l),r=fminf(tile.r,rect->r);
            float t=fmaxf(tile.t,rect->t),b=fminf(tile.b,rect->b);
            RoomPoint X=x*(1/w),Y=y*(1/h),Z=X.cross(Y);
            RoomPoint center=(plane.center+head*(-1)).view(rotation)+Z*.002f;
            for(int i=0;i<4;i++){
                auto a=center+x*(2*(i&1?r:l)-1)+y*(1-2*(i&2?b:t));
                auto edge=[&](RoomPoint step,RoomPoint axis){
                    ring(a,axis*.0011f,Z*.0007f,4);
                    ring(a+step,axis*.0011f,Z*.0007f,4,{},true);
                };
                edge(X*((i&1?-1:1)*fminf(.012f,.43f*(r-l)*w)),Y);
                edge(Y*((i&2?1:-1)*fminf(.012f,.43f*(b-t)*h)),X);
            }
            return;
        }
    }
    void beam(RoomPoint from,RoomPoint to){
        auto z=to+from*(-1);
        float len=sqrtf(dotRoom(z,z));
        if(!(len>.0001f))return;
        z=z*(1/len);
        auto x=z.cross(fabsf(z.y)<.93f?RoomPoint{0,1,0}:RoomPoint{1,0,0});
        x=x*(1/sqrtf(dotRoom(x,x)));
        auto y=z.cross(x);
        {
            ring(from,x*.0007f,y*.0007f,3);
            ring(to,x*.00095f,y*.00095f,3,{},true);
        }
        for(int i=-3;i<=3;i++){
            float r=.0045f*cosf(i*.52f);
            ring(to+z*(.0045f*sinf(i*.52f)),x*r,y*r,4,{},i==3);
        }
    }
    void draw(ID3D11Device* device,ID3D11DeviceContext* ctx,ID3D11RenderTargetView* target,
              UINT w,UINT h,const float* fov,const float* offset){
        if(!count || !init(device,w,h))return;
        for(int i=0;i<4;++i)data.tangents[i]=tanf(fov[i]);
        memcpy(data.eye,offset,12);
        ctx->UpdateSubresource(constants,0,nullptr,&data,0,0);
        ctx->OMSetRenderTargets(1,&target,depth);
        ctx->ClearDepthStencilView(depth,D3D11_CLEAR_DEPTH,1,0);
        ctx->OMSetDepthStencilState(nullptr,0);
        ctx->RSSetState(raster);
        ctx->VSSetConstantBuffers(0,1,&constants);
        ctx->VSSetShader(vs,nullptr,0);ctx->PSSetShader(ps,nullptr,0);
        ctx->DrawInstanced(24*6,count-1,0,0);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->RSSetState(nullptr);
    }
};
static GloveDraw gloves;
