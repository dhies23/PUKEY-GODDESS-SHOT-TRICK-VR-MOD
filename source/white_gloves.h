#pragma once
#include "finger_input.h"
#include "tailored.h"
#include "hand_labels.h"
#include "held_props.h"
#include "coin_pose.h"
#include "tool_grip.h"
#include "vr_panel.h"
#include <string>
// The pointer and hover markers use small ring segments, separate from the cloth.
struct GloveDraw : CoinPose {
    struct Part { RoomPoint center; float material; RoomPoint x;float pad0;RoomPoint y;float pad1;RoomPoint z;float pad2; };
    static constexpr int maxParts=384;
    struct Batch {float tangents[4],eye[4]; Part parts[maxParts];} data={};
    static_assert(sizeof(Batch)==32+64*maxParts && sizeof(Batch)<=65536,"D3D11 constant buffer");
    int count=0;
    TailoredHands suit;
    HandLabels labels;
    VrPanel panel;
    HeldProps props;
    RoomPoint worldUp={0,1,0};
    void begin(){ panel.begin();count=0; suit.tracked=0; labels.count=props.count=0; }
    void label(RoomPoint c,int textId,float width,bool hot,float angle){
        labels.add(c,textId,width,hot,angle);
    }
    void choice(RoomPoint c,int id,float width,bool hot,float angle,const wchar_t* caption,int cost){
        labels.choice(c,id,width,hot,angle,caption,cost);
    }
    void revealProgress(RoomPoint c,float fraction){
        labels.add(c,43,.118f,true,0,fraction);
    }
    void progress(RoomPoint c,float fraction){
        labels.add(c,19,.118f,true,0,fraction);
    }
    ID3D11VertexShader* vs=nullptr;
    ID3D11PixelShader* ps=nullptr;
    ID3D11Buffer* constants=nullptr;
    ID3D11DepthStencilView* depth=nullptr;
    UINT depthW=0,depthH=0;
    ID3D11RasterizerState* raster=nullptr;
    bool tried=false;
    void release(){
        suit.release();
        labels.release();
        props.release();
        if(vs)vs->Release(); if(ps)ps->Release(); if(constants)constants->Release();
        if(depth)depth->Release(); if(raster)raster->Release();
        *this=GloveDraw{};
    }
    bool init(ID3D11Device* device,UINT w,UINT h){
        if(tried)return raster && ensureDepth(device,w,h);
        tried=true;
        if(!suit.init(device)){LogLine("[tailor] initialization failed");return false;}
        const std::string shader=std::string(R"(
struct Part {float4 center,x,y,z;};
cbuffer Model:register(b0){float4 tangents,eye; Part parts[)")+std::to_string(maxParts)+R"(];};
struct V{float4 pos:SV_Position;nointerpolation float mat:TEXCOORD0;float3 uv:TEXCOORD1;float3 n:TEXCOORD2;float3 view:TEXCOORD3;};
V vertex(uint i:SV_VertexID,uint instance:SV_InstanceID){
    uint k=i%6;
    uint j=instance+((k==2||k==3||k==5)?1:0);
    float phi=(i/6+((k==1||k==4||k==5)?1:0))*.261799388;
    Part root=parts[instance];
    Part p=parts[j];
    float2 a=float2(cos(phi),sin(phi));
    float3 offset=p.x.xyz*a.x+p.y.xyz*a.y;
    float3 pos=p.center.xyz+offset-eye.xyz;
    float d=-pos.z;
    V o;
    o.pos=float4((2*pos.x-(tangents.y+tangents.x)*d)/(tangents.y-tangents.x),
        (2*pos.y-(tangents.z+tangents.w)*d)/(tangents.z-tangents.w),d-.025,d);
    if(root.x.w<0)o.pos=float4(0,0,0,1);
    o.mat=root.center.w;
    o.uv=float3(a,p.y.w);
    o.n=offset*rsqrt(max(dot(offset,offset),1e-12));
    o.view=-pos;
    return o;
}

float4 pixel(V i):SV_Target{
    // title03_Button_Pressed, Hand_normal_obi, glove highlight, T_CardCheck.
    float3 rgb=(i.mat>6.5?float3(96,10,57):i.mat>5.5?float3(35,31,32):
                i.mat>4.5?float3(255,255,255):i.mat>3.5?float3(255,245,247):float3(255,0,90));
    rgb/=255.;
    if(eye.w>0)rgb=lerp(rgb/12.92,pow(saturate((rgb+.055)/1.055),2.4),step(.04045,rgb));
    return float4(rgb,1);
})";
        ID3DBlob* bin=nullptr;
        auto compile=[&](const char* name,const char* target){
            ID3DBlob* msg=nullptr;
            HRESULT hr=D3DCompile(shader.data(),shader.size(),nullptr,nullptr,nullptr,name,target,0,0,&bin,&msg);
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
        return ensureDepth(device,w,h);
    }
    bool ensureDepth(ID3D11Device* device,UINT w,UINT h){
        if(depth && depthW==w && depthH==h)return true;
        D3D11_TEXTURE2D_DESC td={};td.Width=w;td.Height=h;td.MipLevels=td.ArraySize=td.SampleDesc.Count=1;
        td.Format=DXGI_FORMAT_D16_UNORM;td.BindFlags=D3D11_BIND_DEPTH_STENCIL;
        ID3D11Texture2D* texture=nullptr;
        if(FAILED(device->CreateTexture2D(&td,nullptr,&texture)))return false;
        ID3D11DepthStencilView* next=nullptr;
        auto hr=device->CreateDepthStencilView(texture,nullptr,&next);
        texture->Release();
        if(FAILED(hr))return false;
        if(depth)depth->Release();
        depth=next;depthW=w;depthH=h;
        return true;
    }
    void ring(RoomPoint c,RoomPoint x,RoomPoint y,float m,RoomPoint normal={},bool end=false,float v=0){
        if(count>=maxParts)return;
        data.parts[count++]={c,m,x,end?-1.f:0.f,y,v,normal,0};
    }
    void prop(int kind,RoomPoint c,RoomPoint x,RoomPoint y,RoomPoint z,float fill,bool hot,float ripple=0){
        props.add(kind,c,x,y,z,fill,hot,worldUp,ripple);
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
    // The index axis is the tracking reference. The open hand spans 81 mm
    // across the palm in the original Twohand pose, before thumb abduction.
    static constexpr float thickness=.81f,breadth=.985f,baseShift=-.000055f;
    static RoomPoint fingertip(const FingerPose& pose,int side){
        auto a=digit(pose,0,12);auto end=a.center+a.forward*a.radius;
        end.x*=side?thickness:-thickness; end.y=end.y*breadth+baseShift;
        return end;
    }
    static RoomPoint aimOrigin(int side){
        return fingertip(FingerPose{},side);
    }
    static FingerPose holding(int kind){
        // Pose 9 pinches the coin between the thumb and index pads. The
        // other fingers stay curled out of the coin's display plane.
        if(kind==9)return {{.44f,.82f,.90f,.90f,.92f},{.30f,.12f,.10f,.12f},-1};
        if(kind==11)return {{.92f,.94f,.94f,.94f,.94f},{.25f,.10f,.08f,.08f},-1};
        if(kind==12)return {{.06f,.06f,.07f,.08f,.10f},{.70f,.30f,.25f,.30f},-1};
        // Thumb opposition and individual finger flexion for the actual
        // shaft widths. The short little finger reaches a smaller arc.
        if(kind==42)return {{.49f,.60f,.68f,.70f,.69f},{.32f,.16f,.16f,.13f},-1};
        if(kind==7)return {{.58f,.97f,.98f,.93f,.77f},{.22f,.12f,.07f,.08f},-1};
        if(kind==8)return {{.73f,.969f,1.025f,.959f,.743f},{.16f,.05f,.05f,.06f},-1};
        if(kind==3)return {{.72f,.94f,.984f,.924f,.739f},{.16f,.05f,.05f,.06f},-1};
        if(kind==4)return {{.60f,.997f,1.f,.99f,.83f},{.20f,.08f,.06f,.10f},-1};
        if(kind==5)return {{.30f,.78f,.80f,.82f,.76f},{.29f,.12f,.08f,.07f},-1};
        if(kind==6)return {{.63f,.91f,.95f,.89f,.715f},{.22f,.12f,.07f,.08f},-1};
        if(kind==10)return {{.57f,.64f,.91f,.88f,.72f},{.21f,.09f,.08f,.06f},-1};
        bool pinch=kind==2;
        return pinch?FingerPose{{.45f,.058f,.06f,.09f,.14f},{.28f,.18f,.12f,.15f},-1}
                    :FingerPose{{.71f,.61f,.63f,.67f,.72f},{.30f,.15f,.12f,.12f},-1};
    }
    // Coin placement feedback for table_play, in controller-axis metres after
    // hand()'s fit: +X is dorsal, +Y is up, -Z runs down the fingers. These
    // already include the lateral and vertical fit and tracking origin shift.
    // Mirror X for the left hand (as hand() does); the normals are unit length.
    // A 30 mm coin with its local +Z face normal aligned to palmNormal() has
    // its centre at palmOffset() when lying on the open palm (pose 12).
    // Pose 9 coin centre, with the coin face presented along palmNormal().
    // The thumb and index pads both reach this outer support plane.
    // Matching thumb pad contact point on the glove surface, for debugging.
    static RoomPoint thumbPadPoint(){return {-.04865f,-.00314f,-.03268f};}
    void hand(RoomPoint origin,RoomPoint right,RoomPoint up,RoomPoint back,int side,
              const FingerPose& pose,bool ray,bool hit,bool contact=false,const ToolGrip& grip={}){
        if(grip.valid){origin=grip.origin;right=grip.right;up=grip.up;back=grip.back;}
        auto curled=pose;
        if(grip.prop==1){
            float s=grip.glass;
            curled={{.55f,.64f-.17f*s,.68f-.17f*s,.64f-.16f*s,.55f-.14f*s},{.23f,.10f,.08f,.07f},-1};
        }
        origin=origin+up*baseShift;
        right=right*(side?thickness:-thickness);
        up=up*breadth;
        auto vec=[&](RoomPoint v){return right*v.x+up*v.y+back*v.z;};
        auto point=[&](RoomPoint v){return origin+vec(v);};
        suit.tracked|=1u<<side;
        auto& skin=suit.poses[side];
        skin.origin={origin,dotRoom(right.cross(up),back)};
        skin.right={right,1.f/dotRoom(right,right)};
        skin.up={up,1.f/dotRoom(up,up)};
        skin.back={back,1.f/dotRoom(back,back)};
        auto thumb=[&](const FingerPose& p,int i,RoomPoint& center,int tool=0){
            float c=p.curl[0],abduct=p.spread[0]*(1-c);
            float t=i*.1f,theta=.58f+.32f*abduct-.51f*t;
            float pitch=.80f+.29f*abduct-.84f*t-1.12f*c*t;
            pitch+=.30f*p.spread[0]*fmaxf(0.f,1.f-c/.44f);
            // Wrap over the curled index and middle fingers, leaving an open palm unchanged.
            float oppose=fminf(1.f,1.25f*c)*fminf(1.f,1.15f*fminf(p.curl[1],p.curl[2]));
            theta+=oppose*(.48f+.08f*t);
            pitch+=oppose*(-.24f+.44f*t);
            if(tool==1){
                theta=1.53f+.25f*grip.glass-.52f*t;
                pitch=.48f-.74f*t;
            }else if(tool==8 || tool==3 || tool==6 || tool==5 || tool==7){
                // Oppose the thumb above the index knuckle. Curl its distal
                // phalanx back toward the handle instead of pointing past it.
                float base=tool==8?1.24f:tool==3?1.28f:tool==6?1.30f:1.28f;
                theta=base-.70f*t-.94f*t*t*t*t;
                pitch=.655f-.62f*t;
            }
            RoomPoint x={cosf(theta),0,-sinf(theta)};
            RoomPoint f={-sinf(theta)*cosf(pitch),sinf(pitch),-cosf(theta)*cosf(pitch)};
            if(i)center=center+f*.009f;
            return Joint{center,x,x.cross(f),f,0};
        };
        RoomPoint rest={-.001f,-.014f,.037f},bent=rest;
        for(int i=0;i<=10;i++)
            skin.bones[i]=suit.transform(thumb({},i,rest),thumb(curled,i,bent,grip.prop));
        for(int j=0;j<4;j++)for(int i=0;i<=12;i++)
            skin.bones[13*(j+1)+i]=suit.transform(digit({},j,i),digit(curled,j,i));
        auto index=digit(curled,0,12);auto tip=index.center+index.forward*index.radius;
        if(ray || contact){
            auto straight=digit(FingerPose{},0,12);
            auto start=point(ray?straight.center+straight.forward*straight.radius:tip);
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
            if(!ui.owns(tile,hit.u,hit.v))continue;
            auto plane=tile.plane(anchor,aspect);
            RoomPoint x=plane.right.view(rotation),y=plane.up.view(rotation);
            float w=sqrtf(dotRoom(x,x)),h=sqrtf(dotRoom(y,y));
            float l=fmaxf(tile.l,rect->l),r=fminf(tile.r,rect->r);
            float t=fmaxf(tile.t,rect->t),b=fminf(tile.b,rect->b);
            RoomPoint X=x*(1/w),Y=y*(1/h),Z=X.cross(Y);
            auto card=ui.card[rect-ui.buttons];
            if(card){l=rect->l;r=rect->r;t=rect->t;b=rect->b;}
            RoomPoint center=(plane.center+head*(-1)).view(rotation)+Z*.002f+x*(l+r-1)+y*(1-t-b);
            if(card){
                float angle=(int(card)-90)*.017453293f;
                auto right=X*cosf(angle)+Y*(-sinf(angle));
                Y=X*sinf(angle)+Y*cosf(angle);X=right;
            }
            float hw=(r-l)*w,hh=(b-t)*h;
            for(int i=0;i<4;i++){
                auto U=X*(i&1?-1.f:1.f),V=Y*(i&2?1.f:-1.f);
                auto a=center+U*(-hw)+V*(-hh);
                auto edge=[&](RoomPoint axis,RoomPoint cross,float length){
                    auto tip=a+axis*length+cross*(-.0014f);
                    // Tapered brush tips with an offset ink keyline.
                    ring(a+axis*(-.0028f),cross*.0032f,Z*.0003f,6);
                    ring(tip+axis*.002f,cross*.0004f,Z*.0003f,6,{},true);
                    ring(a+axis*(-.0016f)+Z*.0008f,cross*.0021f,Z*.0003f,3);
                    ring(tip+Z*.0008f,cross*.00018f,Z*.0003f,3,{},true);
                };
                edge(U,V,fminf(.022f,.62f*hw));edge(V,U,fminf(.018f,.62f*hh));
                auto glint=a+Z*.00155f;
                ring(glint+U*(-.00065f)+V*.0026f,(U+V)*.00055f,Z*.00025f,4);
                ring(glint+U*.0026f+V*(-.00065f),(U+V)*.00025f,Z*.00025f,4,{},true);
            }
            return;
        }
    }
    void handle(const MoveBar& bar,RoomPoint head,const float* rotation,bool hot,bool held){
        auto c=(bar.center+head*(-1)).view(rotation);
        auto x=bar.right.view(rotation),y=bar.up.view(rotation),z=bar.normal.view(rotation);
        auto capsule=[&](float radius,float material,float offset){
            for(int side:{-1,1})for(int j=0;j<=4;j++){
                int k=side<0?4-j:j;
                float angle=k*.3926f;
                auto p=c+x*(side*(.055f+radius*sinf(angle)))+z*offset;
                float r=radius*cosf(angle);
                ring(p,y*r,z*(r*.22f),material,{},side>0 && k==4);
            }
        };
        capsule(hot?.008f:.0065f,6,0);
        capsule(hot?.0057f:.0044f,held?7.f:hot?3.f:5.f,.002f);
        if(held)capsule(.0022f,4,.0035f);
    }
    void beam(RoomPoint from,RoomPoint to,bool glass=false,bool hit=true){
        auto z=to+from*(-1);
        float len=sqrtf(dotRoom(z,z));
        if(!(len>.0001f))return;
        z=z*(1/len);
        RoomPoint face=dotRoom(to,to)>.00001f?unitRoom(to)*(-1):RoomPoint{0,0,1};
        RoomPoint line=z.cross(face);
        if(dotRoom(line,line)<.0001f)line=z.cross(fabsf(z.y)<.93f?RoomPoint{0,1,0}:RoomPoint{1,0,0});
        line=unitRoom(line);
        const float beamScale=vrSettings.values[VrPreferences::Beam]*.01f;
        auto stroke=[&](float radius,float mat,float lift){
            radius*=beamScale;
            ring(from+face*lift,line*(radius*.64f),face*.00012f,mat);
            ring(to+face*lift,line*radius,face*.00012f,mat,{},true);
        };
        stroke(.00235f,6,0);stroke(.0015f,3,.00065f);
        if(glass && hit)stroke(.00058f,4,.0013f);
        auto x=unitRoom((fabsf(face.y)<.95f?RoomPoint{0,1,0}:RoomPoint{0,0,1}).cross(face));
        auto y=face.cross(x);
        auto diamond=[&](float size,float m,float lift){
            auto p=to+face*lift;
            ring(p+y*size,x*.00002f,face*.0001f,m);
            ring(p,x*(size*.72f),face*.0001f,m);
            ring(p+y*(-size),x*.00002f,face*.0001f,m,{},true);
        };
        float size=(glass?(hit?.016f:.009f):.009f)*sqrtf(beamScale);
        diamond(size,6,.002f);diamond(size*.79f,3,.0026f);
        if(hit)diamond(size*.44f,4,.0032f);
    }
    bool draw(ID3D11Device* device,ID3D11DeviceContext* ctx,ID3D11RenderTargetView* target,
              UINT w,UINT h,const float* fov,const float* offset){
        if((!count && !suit.tracked && !labels.count && !props.count && !panel.visible) || !init(device,w,h))return false;
        for(int i=0;i<4;++i)data.tangents[i]=tanf(fov[i]);
        memcpy(data.eye,offset,12);
        D3D11_RENDER_TARGET_VIEW_DESC td={};target->GetDesc(&td);
        data.eye[3]=(td.Format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || td.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || td.Format==DXGI_FORMAT_B8G8R8X8_UNORM_SRGB)?1.f:0.f;
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->OMSetRenderTargets(1,&target,depth);
        ctx->ClearDepthStencilView(depth,D3D11_CLEAR_DEPTH,1,0);
        ctx->OMSetDepthStencilState(nullptr,0);
        ctx->RSSetState(raster);
        panel.draw(device,ctx,data.tangents,data.eye);
        suit.draw(ctx,target,data.tangents,offset);
        if(count>1){
            ctx->UpdateSubresource(constants,0,nullptr,&data,0,0);
            ctx->VSSetConstantBuffers(0,1,&constants);
            ctx->PSSetConstantBuffers(0,1,&constants);
            ctx->VSSetShader(vs,nullptr,0);ctx->PSSetShader(ps,nullptr,0);
            ctx->DrawInstanced(24*6,count-1,0,0);
        }
        props.draw(device,ctx,data.tangents,data.eye);
        labels.draw(device,ctx,data.tangents,data.eye);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->RSSetState(nullptr);
        return true;
    }
};
static GloveDraw gloves;
