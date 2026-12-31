#pragma once
// Positions in metres. Joint IDs and local coordinates come from art/tailor.py.
struct TailorVertex {
    float x,y,z,nx,ny,nz;
    int material,digit;
    float t,weight;
};
#include "tailored_mesh.inc"

struct TailoredHands {
    struct Row {RoomPoint v;float w;};
    struct Bone {Row x,y,z;};
    struct Pose {
        Row origin,right,up,back;
        Bone bones[5*13];
    } poses[2]={};
    struct View {
        float tanFov[4],eye[4];
        float lit[7][4],shade[7][4];
    } view={};
    static_assert(sizeof(Pose)==16*(4+3*65) && sizeof(TailorVertex)==40,"shader layout");
    unsigned tracked=0;
    ID3D11VertexShader* vs=nullptr;
    ID3D11PixelShader* ps=nullptr;
    ID3D11InputLayout* layout=nullptr;
    ID3D11Buffer *mesh=nullptr,*joints=nullptr,*camera=nullptr;

    void release(){
        if(vs)vs->Release();
        if(ps)ps->Release();
        if(layout)layout->Release();
        if(mesh)mesh->Release();
        if(joints)joints->Release();
        if(camera)camera->Release();
    }
    // Map the rest frame at each joint into its current pose. Both eyes use the same transforms.
    template<typename Joint> static Bone transform(const Joint& a,const Joint& b){
        auto row=[&](float x,float y,float z,float offset){
            RoomPoint r=a.x*x+a.y*y+a.forward*z;
            return Row{r,offset-dotRoom(r,a.center)};
        };
        return {row(b.x.x,b.y.x,b.forward.x,b.center.x),
                row(b.x.y,b.y.y,b.forward.y,b.center.y),
                row(b.x.z,b.y.z,b.forward.z,b.center.z)};
    }
    bool init(ID3D11Device* dev){
        static const char shader[]=R"(
struct Bone {float4 x,y,z;};
cbuffer Hand:register(b0){float4 origin,right,up,back; Bone bones[65];};
cbuffer Camera:register(b1){float4 tangents,eye; float4 lit[7],shade[7];};
struct Input {
    float3 pos:POSITION;
    float3 n:NORMAL;
    int2 id:BLENDINDICES;
    float2 blend:BLENDWEIGHT;
};
struct V {
    float4 pos:SV_Position;
    float3 n:NORMAL;
    nointerpolation int mat:TEXCOORD0;
    float stripe:TEXCOORD1;
    nointerpolation float hull:TEXCOORD2;
};
V vertex(Input i,uint passID:SV_InstanceID){
    float3 p=i.pos,n=i.n;
    int digit=i.id.y;
    if(digit>=0){
        int last=digit==0?10:12;
        float step=saturate(i.blend.x)*last;
        int k=min((int)step,last-1);
        int j=13*digit+k;
        Bone a=bones[j],b=bones[j+1];
        float4 x=lerp(a.x,b.x,step-k),y=lerp(a.y,b.y,step-k),z=lerp(a.z,b.z,step-k);
        float4 q=float4(p,1);
        p=lerp(p,float3(dot(x,q),dot(y,q),dot(z,q)),i.blend.y);
        n=lerp(n,float3(dot(x.xyz,n),dot(y.xyz,n),dot(z.xyz,n)),i.blend.y);
    }
    V o;
    o.mat=i.id.x;
    o.n=normalize(right.xyz*(n.x*right.w)+up.xyz*(n.y*up.w)+back.xyz*(n.z*back.w));
    float3 v=origin.xyz+right.xyz*p.x+up.xyz*p.y+back.xyz*p.z-eye.xyz;
    // Project the expanded back-facing shell in each eye, including mirrored left hands.
    o.hull=passID==0?origin.w:0;
    if(passID==0)v+=o.n*lit[o.mat].w;
    float d=-v.z;
    o.pos=float4((2*v.x-(tangents.y+tangents.x)*d)/(tangents.y-tangents.x),
        (2*v.y-(tangents.z+tangents.w)*d)/(tangents.z-tangents.w),d-.025,d);
    o.stripe=dot(i.pos,float3(114,-185,389));
    return o;
}
float4 pixel(V i,bool front:SV_IsFrontFace):SV_Target{
    float light=dot(normalize(i.n),normalize(float3(-.49,.79,.19)));
    float slope=fwidth(light);
    float aa=clamp(.46*slope,.017,.11);
    float width=fwidth(i.stripe);
    float3 c=lit[3].rgb;
    if(i.hull!=0){
        if(i.mat==3 || front!=(i.hull>0))discard;
    }else if(i.mat!=3){
        float band=smoothstep(.242-aa,.242+aa,light);
        c=lerp(shade[i.mat].rgb,lit[i.mat].rgb,band);
        // Fine strokes cling to the fabric. Fade them out before they alias in the headset.
        float stroke=1-smoothstep(.115,.205+.16*width,abs(frac(i.stripe)-.5));
        float reach=clamp(10*slope/max(.15,width*8),.05,.24);
        float fringe=1-smoothstep(reach*.62,reach,abs(light-.242));
        if(i.mat<=1)c=lerp(c,shade[i.mat].rgb,fringe*stroke*(1-smoothstep(.21,.45,width)));
    }
    if(eye.w>0)c=lerp(c/12.92,pow(saturate((c+.055)/1.055),2.4),step(.04045,c));
    return float4(c,1);
})";
        ID3DBlob* bin=nullptr;
        auto compile=[&](const char* entry,const char* profile){
            ID3DBlob* err=nullptr;
            HRESULT hr=D3DCompile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,entry,profile,0,0,&bin,&err);
            if(err){LogLine("[tailor] %s",(char*)err->GetBufferPointer());err->Release();}
            return SUCCEEDED(hr);
        };
        if(!compile("vertex","vs_5_0"))return false;
        D3D11_INPUT_ELEMENT_DESC desc[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,12,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"BLENDINDICES",0,DXGI_FORMAT_R32G32_SINT,0,24,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"BLENDWEIGHT",0,DXGI_FORMAT_R32G32_FLOAT,0,32,D3D11_INPUT_PER_VERTEX_DATA,0}
        };
        HRESULT hr=dev->CreateVertexShader(bin->GetBufferPointer(),bin->GetBufferSize(),nullptr,&vs);
        if(SUCCEEDED(hr))hr=dev->CreateInputLayout(desc,4,bin->GetBufferPointer(),bin->GetBufferSize(),&layout);
        bin->Release();bin=nullptr;
        if(FAILED(hr)||!compile("pixel","ps_5_0"))return false;
        hr=dev->CreatePixelShader(bin->GetBufferPointer(),bin->GetBufferSize(),nullptr,&ps);
        bin->Release();
        if(FAILED(hr))return false;
        D3D11_BUFFER_DESC buf={};
        buf.Usage=D3D11_USAGE_IMMUTABLE;buf.ByteWidth=sizeof(tailorMesh);buf.BindFlags=D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA data={tailorMesh,0,0};
        if(FAILED(dev->CreateBuffer(&buf,&data,&mesh)))return false;
        buf.Usage=D3D11_USAGE_DEFAULT;buf.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        buf.ByteWidth=sizeof(Pose);
        if(FAILED(dev->CreateBuffer(&buf,nullptr,&joints)))return false;
        buf.ByteWidth=sizeof(View);
        if(FAILED(dev->CreateBuffer(&buf,nullptr,&camera)))return false;
        const float ink[]={.00129f,.00099f,.0011f,0,.00056f,.00041f,.00022f};
        for(int i=0;i<7;i++){
            memcpy(view.lit[i],tailorColors[i],12);
            memcpy(view.shade[i],tailorShadows[i],12);
            view.lit[i][3]=ink[i];
        }
        return true;
    }
    void draw(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* target,const float* tangents,const float* offset){
        if(!tracked)return;
        D3D11_RENDER_TARGET_VIEW_DESC td={};target->GetDesc(&td);
        memcpy(view.tanFov,tangents,16);memcpy(view.eye,offset,12);
        view.eye[3]=(td.Format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB ||
            td.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || td.Format==DXGI_FORMAT_B8G8R8X8_UNORM_SRGB)?1.f:0.f;
        ctx->UpdateSubresource(camera,0,nullptr,&view,0,0);
        ctx->VSSetConstantBuffers(0,1,&joints);ctx->VSSetConstantBuffers(1,1,&camera);
        ctx->PSSetConstantBuffers(1,1,&camera);
        ctx->VSSetShader(vs,nullptr,0);ctx->PSSetShader(ps,nullptr,0);
        UINT stride=sizeof(TailorVertex),zero=0;
        ctx->IASetInputLayout(layout);ctx->IASetVertexBuffers(0,1,&mesh,&stride,&zero);
        for(int side=0;side<2;side++)if(tracked&(1u<<side)){
            ctx->UpdateSubresource(joints,0,nullptr,&poses[side],0,0);
            ctx->DrawInstanced(UINT(sizeof(tailorMesh)/sizeof(*tailorMesh)),2,0,0);
        }
        ID3D11Buffer* empty=nullptr;
        ctx->IASetVertexBuffers(0,1,&empty,&zero,&zero);ctx->IASetInputLayout(nullptr);
        ctx->PSSetConstantBuffers(1,1,&empty);ctx->VSSetConstantBuffers(1,1,&empty);
    }
};
