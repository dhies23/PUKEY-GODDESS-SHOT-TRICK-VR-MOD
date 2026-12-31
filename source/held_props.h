#pragma once
#include "pvr_paths.h"
#include <wincodec.h>
#include <wrl/client.h>
#include <vector>
#pragma comment(lib,"ole32.lib")
#pragma comment(lib,"windowscodecs.lib")

// Immutable Blender geometry shared by both eyes. Only a pose, a texture
// selection and a fill level change when a controller moves.
struct HeldProps {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    static constexpr UINT dollKind=42;
    enum Mode:UINT { Solid, Front, Glass, Wine, Flame, Decal, Plunger, Shard, Spill };
    struct Vertex {float p[3],n[3],uv[2];};
    struct Range {UINT kind,mode,image,first,num;};
    struct Axis {RoomPoint axis;float w;};
    struct Pose {Axis center,x,y,z;};
    struct Batch {float tangents[4],eye[4];Pose pose;float options[4];};
    static_assert(sizeof(Vertex)==32 && sizeof(Range)==20 && sizeof(Batch)==112,"table model formats");
    struct Instance {Pose pose;UINT kind,card;bool hot;float ripple;};
    Instance items[72]={};
    UINT count=0;
    bool tried=false,ready=false;
    std::vector<Range> pieces;
    std::vector<Ptr<ID3D11ShaderResourceView>> textures;
    Ptr<ID3D11VertexShader> vs;
    Ptr<ID3D11PixelShader> ps;
    Ptr<ID3D11InputLayout> layout;
    Ptr<ID3D11Buffer> mesh,constants;
    Ptr<ID3D11SamplerState> sampler;
    Ptr<ID3D11BlendState> blend;
#include "glass_shards.h"
    void release(){*this=HeldProps{};}
    void add(int kind,RoomPoint c,RoomPoint x,RoomPoint y,RoomPoint z,float value,bool hot,RoomPoint up,float ripple=0){
        if(kind==shardFirst){fracture(c,x,y,z,value,ripple);return;}
        if(kind<1 || (kind>10 && kind!=dollKind) || count>=_countof(items))return;
        unsigned card=kind==2 && value>=2 && value<=19?unsigned(value)-1:0;
        Pose pose={{c,fminf(1.f,fmaxf(0.f,value))},{x,dotRoom(up,x)},{y,dotRoom(up,y)},{z,dotRoom(up,z)}};
        items[count++]={pose,UINT(kind),card,hot,ripple};
    }
    bool upload(ID3D11Device* dev,ID3D11DeviceContext* ctx,IWICImagingFactory* factory,const char* name){
        std::wstring path=pvr_root()+L"\\art\\originals\\"+pvr_widen(name);
        Ptr<IWICBitmapDecoder> decoder;
        Ptr<IWICBitmapFrameDecode> frame;
        Ptr<IWICFormatConverter> rgba;
        UINT width=0,height=0;
        if(FAILED(factory->CreateDecoderFromFilename(path.c_str(),nullptr,GENERIC_READ,WICDecodeMetadataCacheOnLoad,&decoder)) ||
           FAILED(decoder->GetFrame(0,&frame)) || FAILED(frame->GetSize(&width,&height)) ||
           !width || !height || width>4096 || height>4096 || FAILED(factory->CreateFormatConverter(&rgba)) ||
           FAILED(rgba->Initialize(frame.Get(),GUID_WICPixelFormat32bppRGBA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom)))
            return false;
        std::vector<UINT> data(width*height);
        if(FAILED(rgba->CopyPixels(nullptr,width*4,width*height*4,(BYTE*)data.data())))return false;
        D3D11_TEXTURE2D_DESC td={};
        td.Width=width;td.Height=height;td.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        td.ArraySize=td.SampleDesc.Count=1;
        // Keep mipmaps for the hand and the sleeve-sized props, but
        // limit the footprint on tight UV islands inside animation frames.
        td.MipLevels=width>=256 && height>=256?5:1;
        td.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        td.MiscFlags=D3D11_RESOURCE_MISC_GENERATE_MIPS;
        Ptr<ID3D11Texture2D> tex;
        Ptr<ID3D11ShaderResourceView> view;
        if(FAILED(dev->CreateTexture2D(&td,nullptr,&tex)) ||
           FAILED(dev->CreateShaderResourceView(tex.Get(),nullptr,&view)))return false;
        ctx->UpdateSubresource(tex.Get(),0,nullptr,data.data(),4*width,0);
        if(td.MipLevels>1)ctx->GenerateMips(view.Get());
        textures.push_back(view);
        return true;
    }
    bool load(ID3D11Device* dev,ID3D11DeviceContext* ctx){
        struct File {FILE* f;~File(){if(f)fclose(f);}} file={_wfopen(pvr_path_w(L"art\\Table.pvm"),L"rb")};
        auto read=[&](void* data,size_t bytes){return file.f && fread(data,1,bytes,file.f)==bytes;};
        struct Header {char magic[4];UINT images,parts,verts;} h={};
        if(!read(&h,sizeof(h)) || memcmp(h.magic,"PVM2",4) || h.images<19 || h.images>64 ||
           !h.parts || h.parts>256 || !h.verts || h.verts>600000 || h.verts%3)return false;
        std::vector<char> names(112*h.images);
        pieces.resize(h.parts);
        std::vector<Vertex> vertices(h.verts);
        if(!read(names.data(),names.size()) || !read(pieces.data(),sizeof(Range)*h.parts) ||
           !read(vertices.data(),sizeof(Vertex)*h.verts) || fgetc(file.f)!=EOF)return false;
        UINT used=0;ULONGLONG seen=0;
        for(auto& p:pieces){
            if(!p.kind || p.kind>dollKind || (p.kind==dollKind && p.mode!=Solid) || p.mode>Spill ||
               (p.mode==Shard)!=(p.kind>=shardFirst && p.kind<dropKind) ||
               (p.mode==Spill)!=(p.kind>=dropKind && p.kind<=crownKind) || p.image>=h.images || p.first!=used ||
               !p.num || p.num%3 || p.num>h.verts-used || (p.mode==Front && p.kind!=2))return false;
            if(p.mode==Shard && !cell(p,vertices.data()))return false;
            seen|=1ull<<p.kind;used+=p.num;
        }
        if(seen!=(1ull<<(dollKind+1))-2 || used!=h.verts)return false;
        Ptr<IWICImagingFactory> factory;
        if(FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory))))return false;
        for(UINT i=0;i<h.images;++i){
            const char* name=&names[i*112];
            if(name[111] || !*name || strpbrk(name,"\\/:") || strstr(name,".."))return false;
            if(!upload(dev,ctx,factory.Get(),name)){
                LogLine("[table-art] texture unavailable: %s",name);return false;
            }
        }
        D3D11_BUFFER_DESC vb={};
        vb.ByteWidth=h.verts*sizeof(Vertex);vb.Usage=D3D11_USAGE_IMMUTABLE;vb.BindFlags=D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA init={vertices.data(),0,0};
        if(FAILED(dev->CreateBuffer(&vb,&init,&mesh)))return false;
        LogLine("[table-art] Blender triangles=%u parts=%u textures=%u\n",h.verts/3,h.parts,h.images);
        return true;
    }
    bool initialize(ID3D11Device* dev,ID3D11DeviceContext* ctx){
        if(tried)return ready;
        tried=true;
        HRESULT com=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        bool ok=(SUCCEEDED(com)||com==RPC_E_CHANGED_MODE) && pipeline(dev) && load(dev,ctx);
        if(SUCCEEDED(com))CoUninitialize();
        if(!ok){
            LogLine("[table-art] Missing or invalid model or original art in art/; hand input remains available");
            release();tried=true;
        }
        ready=ok;
        return ready;
    }
    bool pipeline(ID3D11Device* dev){
        const char shader[]=R"(
cbuffer Parameters:register(b0){float4 tanEye,eye,center,axisX,axisY,axisZ,options;};
Texture2D original:register(t6);
SamplerState paper:register(s6);
struct Input {float3 p:POSITION;float3 n:NORMAL;float2 uv:TEXCOORD;};
struct V {float4 pos:SV_POSITION;float2 uv:TEXCOORD0;float3 normal:NORMAL;float3 view:TEXCOORD1;};
float3 orient(float3 p){return p.x*axisX.xyz+p.y*axisY.xyz+p.z*axisZ.xyz;}
V vertex(Input a){
    float3 p=a.p;
    if(options.x==3){
        // Deform the closed Blender liquid mesh. Both eyes use the same
        // tracking-space plane. Clamp to the cavity even when inverted.
        float h=lerp(-.030,.029,center.w);
        float t=saturate((p.y+.030)/.059);
        float2 slope=-float2(axisX.w,axisZ.w)/max(axisY.w,.22);
        slope.x+=options.w;
        float radius=.016+.096*(h+.030);
        slope*=min(1,min(.035-h,h+.030)/max(1.e-6,length(slope)*radius));
        float scale=radius/.021664;
        float water=h+dot(slope,p.xz)*scale;
        float oldRadius=.016+.096*(p.y+.030);
        p.y=lerp(-.030,water,t);
        p.xz*=(.016+.096*(p.y+.030))/oldRadius;
    }
    if(options.x==4)p.y=.022+(p.y-.022)*center.w;
    if(options.x==6)p.y+=.012*(1-center.w);
    float3 q=center.xyz+orient(p)-eye.xyz;
    float d=-q.z;
    V o;
    o.pos=float4((2*q.x-(tanEye.y+tanEye.x)*d)/(tanEye.y-tanEye.x),
                 (2*q.y-(tanEye.z+tanEye.w)*d)/(tanEye.z-tanEye.w),d-.025,d);
    o.uv=a.uv;o.normal=orient(a.n);o.view=-q;
    if(options.x==8){
        float3 lengths=float3(dot(axisX.xyz,axisX.xyz),dot(axisY.xyz,axisY.xyz),dot(axisZ.xyz,axisZ.xyz));
        o.normal=orient(a.n/max(lengths,1e-8));
    }
    return o;
}
float4 pixel(V i):SV_Target{
    float4 raw=original.Sample(paper,i.uv);
    // Tight islands come from individual animation cels. Do not blend
    // the chroma key or neighbouring strokes into the artwork at a distance.
    if((options.z>=3 && options.z<=8) || options.z==10 || options.z==42)raw=original.SampleLevel(paper,i.uv,0);
    float3 n=normalize(i.normal);
    float3 v=normalize(i.view);
    float rim=1-saturate(abs(dot(n,v)));
    float3 c=raw.rgb;
    float alpha=1;
    if(options.x==2){
        // A single transparent wall on top of the liquid and the heavy base.
        if(dot(n,v)<0)discard;
        alpha=.23+.53*rim*rim;
    }else if(options.x==8){
        if(dot(n,v)<0)discard;
        float glint=pow(saturate(dot(reflect(-v,n),normalize(float3(-.24,.76,.61)))),18);
        c=lerp(c,float3(1,.91,.97),saturate(.35*rim*rim+glint));
        alpha=center.w;
    }else if(options.x==7){
        if(dot(n,v)<0)discard;
        float glint=pow(saturate(dot(reflect(-v,n),normalize(float3(.25,.72,.65)))),14);
        c=lerp(c,float3(1,.93,.99),saturate(.72*rim*rim+glint));
        alpha=center.w*(.49+.43*rim);
    }else if(options.x==5){
        clip(raw.a-.5);
    }else if(options.x!=4 && options.z!=2){
        float band=smoothstep(.11,.20,dot(n,normalize(float3(-.42,.78,.43))));
        c*=lerp(.74,1.06,band)+.12*rim*rim;
    }
    if(options.y>0 && options.z==1){
        // Linear light. Keep the original printed detail visible under the
        // pink wash, with a white sheen grazing the outer glass.
        float edge=smoothstep(.38,.94,rim);
        c=lerp(c,float3(1,.055,.40),.42);
        c+=float3(.28,.085,.14);
        if(options.x==2){
            alpha=.35+.54*edge;
            c=lerp(c,float3(1,.965,1),edge);
        }else c=lerp(c,float3(1,.87,.98),.68*edge);
    }else if(options.y>0 && options.x!=4)c*=1.10;
    // The source views are sRGB and are already linearized by the sampler.
    if(eye.w==0)c=lerp(12.92*c,1.055*pow(saturate(c),1./2.4)-.055,step(.0031308,c));
    return float4(c,alpha);
})";
        auto compile=[&](const char* entry,const char* target,ID3DBlob** bytecode){
            Ptr<ID3DBlob> notes;
            auto hr=D3DCompile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,entry,target,0,0,bytecode,&notes);
            if(notes)LogLine("[table-art] %s",(char*)notes->GetBufferPointer());
            return SUCCEEDED(hr);
        };
        D3D11_INPUT_ELEMENT_DESC attr[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,12,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,24,D3D11_INPUT_PER_VERTEX_DATA,0}
        };
        Ptr<ID3DBlob> vert,frag;
        if(!compile("vertex","vs_5_0",&vert) || !compile("pixel","ps_5_0",&frag) ||
           FAILED(dev->CreateVertexShader(vert->GetBufferPointer(),vert->GetBufferSize(),nullptr,&vs)) ||
           FAILED(dev->CreateInputLayout(attr,3,vert->GetBufferPointer(),vert->GetBufferSize(),&layout)) ||
           FAILED(dev->CreatePixelShader(frag->GetBufferPointer(),frag->GetBufferSize(),nullptr,&ps)))return false;
        D3D11_BUFFER_DESC cb={};cb.ByteWidth=sizeof(Batch);cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        D3D11_SAMPLER_DESC sd={};sd.Filter=D3D11_FILTER_ANISOTROPIC;sd.MaxAnisotropy=4;
        sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.MaxLOD=4;sd.ComparisonFunc=D3D11_COMPARISON_NEVER;
        D3D11_BLEND_DESC desc={};
        auto& b=desc.RenderTarget[0];b.BlendEnable=TRUE;
        b.BlendOp=b.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        b.SrcBlend=D3D11_BLEND_SRC_ALPHA;b.SrcBlendAlpha=D3D11_BLEND_ONE;
        b.DestBlend=b.DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;
        b.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        return SUCCEEDED(dev->CreateBuffer(&cb,nullptr,&constants)) &&
               SUCCEEDED(dev->CreateSamplerState(&sd,&sampler)) && SUCCEEDED(dev->CreateBlendState(&desc,&blend));
    }
    void draw(ID3D11Device* dev,ID3D11DeviceContext* ctx,const float* tangents,const float* eye){
        if(!count || !initialize(dev,ctx))return;
        Batch data={};memcpy(data.tangents,tangents,16);memcpy(data.eye,eye,16);
        UINT stride=sizeof(Vertex),offset=0;
        ctx->IASetInputLayout(layout.Get());ctx->IASetVertexBuffers(0,1,mesh.GetAddressOf(),&stride,&offset);
        ctx->VSSetShader(vs.Get(),nullptr,0);ctx->PSSetShader(ps.Get(),nullptr,0);
        ctx->VSSetConstantBuffers(0,1,constants.GetAddressOf());ctx->PSSetConstantBuffers(0,1,constants.GetAddressOf());
        ctx->PSSetSamplers(6,1,sampler.GetAddressOf());
        Ptr<ID3D11BlendState> previous;float factors[4];UINT mask;
        ctx->OMGetBlendState(&previous,factors,&mask);
        ctx->OMSetBlendState(nullptr,nullptr,UINT_MAX);
        // Water behind the broken shell must still show through translucent shards.
        const int passes=count>=shardCount?3:2;
        for(int pass=0;pass<passes;++pass){
            if(pass==1)ctx->OMSetBlendState(blend.Get(),nullptr,UINT_MAX);
            for(UINT i=0;i<count;i++){
                const auto& m=items[i];
                data.pose=m.pose;
                for(auto& p:pieces){
                    const int layer=p.mode==Shard?2:(p.mode==Glass || p.mode==Spill)?1:0;
                    if(p.kind!=m.kind || layer!=pass ||
                        (p.mode==Flame && !m.hot) || (p.mode==Wine && m.pose.center.w<.005f))continue;
                    UINT index=p.mode==Front?m.card:p.image;
                    data.options[0]=float(p.mode);data.options[1]=float(m.hot);data.options[2]=float(m.kind);data.options[3]=m.ripple;
                    ctx->UpdateSubresource(constants.Get(),0,nullptr,&data,0,0);
                    ctx->PSSetShaderResources(6,1,textures[index].GetAddressOf());
                    ctx->Draw(p.num,p.first);
                }
            }
        }
        ctx->OMSetBlendState(previous.Get(),factors,mask);
        ID3D11Buffer* empty=nullptr;
        ID3D11SamplerState* none=nullptr;
        ID3D11ShaderResourceView* unused=nullptr;
        ctx->PSSetShaderResources(6,1,&unused);ctx->PSSetSamplers(6,1,&none);
        ctx->IASetVertexBuffers(0,1,&empty,&offset,&offset);ctx->IASetInputLayout(nullptr);
    }
};
