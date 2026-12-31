#pragma once
// Title menus and story frames share the gloves' stereo projection. Movies use
// one authored picture, not two differently cropped images of the same frame.
struct MenuStereo {
    ID3D11PixelShader* shader=nullptr;
    ID3D11Buffer* constants=nullptr;
    ID3D11ShaderResourceView* background[2]={};
    bool tried=false,triedBackdrop=false;
    ColorSwap sharp;
    bool sharpUnavailable=false;
    struct Params {
        RoomPoint eye;float pad0;
        RoomPoint corner;float pad1;
        RoomPoint across;float pad2;
        RoomPoint down;float pad3;
        float panel[4];
        RoomPoint back;float distance;
        float frustum[4];
    };
    static_assert(sizeof(Params)==7*16,"PSMenu constants");

    void release(){
        ReleaseColorSwap(sharp);
        if(shader)shader->Release();
        if(constants)constants->Release();
        for(auto srv:background)if(srv)srv->Release();
        *this={};
    }
    // Only part of the full FOV covers the title. Increase the sampling density
    // without moving that plane or splitting the hands into separate layers.
    const ColorSwap& target(bool menuHands){
        if(!menuHands){
            if(g.panel.modeSwitched && sharp.handle)ReleaseColorSwap(sharp);
            return g.color;
        }
        if(sharpUnavailable)return g.color;
        if(sharp.handle)return sharp;
        const auto& base=g.color;
        uint32_t w=base.width*8/5,h=base.height*8/5;
        for(auto cap:{menuLimitW,3200u})if(w>cap)w=cap;
        for(auto cap:{menuLimitH,3456u})if(h>cap)h=cap;
        if(w>=base.width && h>=base.height && (w>base.width || h>base.height) &&
           CreateColorSwapchain(sharp,base.format,w,h) && gloves.init(g.device,w,h)){
            LogLine("[menu] sharp per eye %ux%u -> %ux%u",base.width,base.height,w,h);
            return sharp;
        }
        fallback();
        return base;
    }
    void fallback(){
        ReleaseColorSwap(sharp);
        sharpUnavailable=true;
        g_lastError[0]=0;
        LogLine("[menu] sharp unavailable, retaining %ux%u per eye",g.color.width,g.color.height);
    }
    bool initShader(){
        if(tried)return constants!=nullptr;
        tried=true;
        ID3DBlob* code=nullptr;
        if(!CompileStage("PSMenu","ps_5_0",&code))return false;
        auto hr=g.device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&shader);
        code->Release();
        if(FAILED(hr))return false;
        D3D11_BUFFER_DESC cb={};cb.ByteWidth=sizeof(Params);cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        return SUCCEEDED(g.device->CreateBuffer(&cb,nullptr,&constants));
    }
    bool init(){
        if(!initShader())return false;
        if(triedBackdrop)return background[1]!=nullptr;
        triedBackdrop=true;
        for(int i=0;i<2;i++){
            auto& bg=g_back[i];
            D3D11_TEXTURE2D_DESC d={};d.Width=bg.w;d.Height=bg.h;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
            d.Usage=D3D11_USAGE_IMMUTABLE;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            d.Format=IsSrgbFormat(DXGI_FORMAT(g.color.format))?DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:DXGI_FORMAT_B8G8R8A8_UNORM;
            D3D11_SUBRESOURCE_DATA data={bg.pixels,bg.w*4,0};
            ID3D11Texture2D* tex=nullptr;
            if(!bg.pixels || FAILED(g.device->CreateTexture2D(&d,&data,&tex)))return false;
            auto hr=g.device->CreateShaderResourceView(tex,nullptr,&background[i]);
            tex->Release();
            if(FAILED(hr))return false;
        }
        return true;
    }
    static RoomPoint toWorld(RoomPoint v){
        auto q=g.headQNow;
        float inverse[]={-q[0],-q[1],-q[2],q[3]};
        return v.view(inverse);
    }
    static RoomPoint eyePosition(int e){
        auto h=g.headPos,offset=g.headToEye[e];
        return RoomPoint{h[0],h[1],h[2]}+toWorld({offset[0],offset[1],offset[2]});
    }
    static Params params(int e,const RoomBoard* story=nullptr){
        const auto& p=g.panel;
        const auto a=p.anchor.position;
        RoomPoint middle=story?story->center:RoomPoint{a.x,a.y,a.z};
        float c=story?story->right.x:cosf(p.anchorYaw),s=story?-story->right.z:sinf(p.anchorYaw);
        auto local=[&](RoomPoint v){return RoomPoint{c*v.x-s*v.z,v.y,s*v.x+c*v.z};};
        auto relative=[&](RoomPoint v){return local(v+middle*(-1));};
        auto f=g.fov[e],offset=g.headToEye[e];
        float l=tanf(f[0]),t=tanf(f[2]),w=tanf(f[1])-l,h=tanf(f[3])-t;
        auto origin=p.anchorOrigin;
        float d=g_back[e].distM;
        // The original backdrop is fixed at the anchor's yaw and eye offsets.
        auto back=relative({origin[0],origin[1],origin[2]})+RoomPoint{offset[0],offset[1],offset[2]-d};
        bool decode=IsSrgbFormat(DXGI_FORMAT(g.color.format)) && !g.blit.srvIsSrgb;
        float width=story?storyWidth:menuWidth();
        return {relative(eyePosition(e)),0,local(toWorld({l,t,-1})),0,
                local(toWorld({w,0,0})),0,local(toWorld({0,h,0})),0,
                {width,-width*9/16,decode?1.f:0.f,story?1.f:0.f},back,d,{l,t,w,h}};
    }
    void draw(int e,ID3D11RenderTargetView* rtv,const ColorSwap& color,const RoomBoard* story=nullptr){
        auto ctx=g.context;
        const auto data=params(e,story);
        ctx->UpdateSubresource(constants,0,nullptr,&data,0,0);
        D3D11_VIEWPORT vp={0,0,float(color.width),float(color.height),0,1};
        ctx->RSSetViewports(1,&vp);
        ctx->RSSetState(nullptr);
        ctx->OMSetRenderTargets(1,&rtv,nullptr);
        ctx->OMSetBlendState(nullptr,nullptr,~0u);
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(g.blit.vs,nullptr,0);
        ctx->PSSetShader(shader,nullptr,0);
        ctx->PSSetSamplers(0,1,&g.blit.samp);
        ctx->PSSetConstantBuffers(1,1,&constants);
        ID3D11ShaderResourceView* textures[]={g.blit.srv,story?nullptr:background[e]};
        ctx->PSSetShaderResources(0,2,textures);
        ctx->Draw(3,0);
        ID3D11ShaderResourceView* none[2]={};
        ctx->PSSetShaderResources(0,2,none);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        gloves.draw(g.device,ctx,rtv,color.width,color.height,g.fov[e],g.headToEye[e]);
    }
    // Declare the head pose used by the two shaders, not a delayed game camera.
    static const XrCompositionLayerBaseHeader* projection(XrCompositionLayerProjection& layer,
                                                        XrCompositionLayerProjectionView (&views)[2]){
        layer.layerFlags=0;layer.viewCount=2;layer.views=views;
        for(int e=0;e<2;e++){
            auto& v=views[e];auto q=g.headQNow,f=g.fov[e];auto p=eyePosition(e);
            v.next=nullptr;v.subImage.imageArrayIndex=e;
            v.pose={{q[0],q[1],q[2],q[3]},{p.x,p.y,p.z}};
            v.fov={f[0],f[1],f[2],f[3]};
        }
        return reinterpret_cast<const XrCompositionLayerBaseHeader*>(&layer);
    }
};
static MenuStereo stereoMenu;
