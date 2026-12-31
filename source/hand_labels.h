#pragma once
#include <cmath>
#include <float.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <vector>
#include "pvr_paths.h"
#include "vr_buttons.h"
#pragma comment(lib,"gdi32.lib")
#pragma comment(lib,"user32.lib")
#pragma comment(lib,"windowscodecs.lib")
#pragma comment(lib,"ole32.lib")

// Palm and table ribbons share the glove pass's eye projection and depth buffer.
// The last two rows change only when the native choice captions or fees do.
struct HandLabels {
    // Row 70 is a procedural check. Live captions always occupy the last two rows.
    static constexpr int firstChoice=77,atlasRows=firstChoice+2,atlasWidth=256,atlasRowHeight=64;
    static constexpr int atlasHeight=atlasRows*atlasRowHeight;
    static constexpr int coinSize=40;
    UINT coin[coinSize*coinSize]={};
    struct Choice {
        std::wstring caption;
        int cost=-1;
        bool dirty=false;
    } choices[2];
    struct Ribbon {
        RoomPoint center;
        float width;
        float cs,sn,height,hot;
        float row,progress,flat,pad;
    };
    struct Batch {
        float tangents[4],eye[4];
        Ribbon items[20];
        RoomPoint deskRight;float pad0;
        RoomPoint deskForward;float pad1;
    } data={};
    static_assert(sizeof(Batch)==64+48*20,"hand labels shader constants");
    unsigned count=0;
    ID3D11ShaderResourceView* atlas=nullptr;
    ID3D11ShaderResourceView* original=nullptr;
    ID3D11BlendState* coverage=nullptr;
    ID3D11SamplerState* sampler=nullptr;
    ID3D11VertexShader* vs=nullptr;
    ID3D11PixelShader* ps=nullptr;
    ID3D11Buffer* constants=nullptr;
    bool tried=false;
    int profile=0;
    bool profileDirty=false;

    static const wchar_t* text(int id){
        static const wchar_t* const names[]={
            L"",L"左侧",L"右侧",L"对决",L"抽出",L"横移出牌",L"向上提",L"举杯倾斜",L"碰杯",L"松手取消",
            L"",L"",L"",L"",L"",L"",L"",L"",L"右手握杯",L"握住确认",
            L"已提交",L"点火",L"左手握杯",L"向虚拟左掌下刺",L"双手合十",L"左右摇铃",L"向下敲",L"向虚拟左腕下压",L"向上抛",L"靠近嘴边",L"瞄准发射",L"已取消",
            L"用硬币触杯",L"松手再抓",L"伸手抓币",L"摊掌揭晓",L"取消",L"等待选杯",L"调试 · 不结算",
            L"松开握把",L"握住抽出",L"等候翻面",L"举手抛币",L"摊掌确认",L"重抓",L"碰触酒杯",L"握住抽牌",L"松开再握",L"牌面同步中",L"已举杯",
            L"手牌超出",L"手牌超出，再弃1张",L"手牌超出，再弃2张",L"手牌超出，再弃3张",L"手牌超出，再弃4张",L"手牌超出，再弃5张",L"手牌超出，再弃6张",L"手牌超出，再弃7张",L"手牌超出，再弃8张",L"手牌超出，再弃9张",L"手牌超出，再弃10张",L"手牌超出，再弃11张",L"手牌超出，再弃12张",
            L"弃牌已选齐",L"确认弃牌",L"选择 / 撤销",L"放到杯口上方",L"已选",L"先分开双手",L"松开一只手",L"",
            L"右手指向牌",L"握另一杯",L"双手各握一杯",L"已选两杯",L"松开再握",L"双手松开再握"
        };
        static_assert(_countof(names)==firstChoice,"keep caption atlas and dynamic rows in sync");
        return id>0 && id<int(sizeof(names)/sizeof(*names))?names[id]:L"";
    }
    static VrButtonArt::Action labelAction(int id){
        using namespace VrButtonArt;
        switch(id){
        case 1: return PrimaryLeft;
        case 2: case 3: case 64: return PrimaryRight;
        case 4: return GestureLift;
        case 5: case 25: case 68: return GestureSideways;
        case 6: return GestureUp;
        case 7: return GestureTilt;
        case 8: return GestureClink;
        case 9: case 39: case 47: return GripRelease;
        case 19: case 40: return Grip;
        case 18: return GripRight;
        case 22: return GripLeft;
        case 21: case 30: return PrimaryRight;
        case 23: case 26: case 27: return GestureDown;
        case 24: return GestureTwoHands;
        case 28: case 42: return GestureToss;
        case 29: return GestureApproach;
        case 32: case 45: return GestureTouch;
        case 33: case 34: return GestureReach;
        case 71: return GesturePointCard;
        case 72: case 73: return GestureSeparateCups;
        case 75: return GripLeft;
        case 76: return GestureOpen;
        case 35: case 43: case 69: return GestureOpen;
        case 36: case 44: return SecondaryRight;
        case 41: return GestureFlip;
        case 46: case 65: return GripRight;
        default: return None;
        }
    }
    // 0 generic, 1 Steam Frame, 2 Index, 3 Quest Touch, 4 Vive Wand,
    // 5 Windows MR, 6 Simple. Invalid values fall back to the generic set.
    void setProfile(int value){
        int next=VrButtonArt::NormalizeProfile(value);
        if(profile==next)return;
        profile=next;
        profileDirty=true;
        choices[0].dirty=choices[1].dirty=true;
    }
    static HFONT labelFont(int px){
        return CreateFontW(-px,0,0,0,FW_BOLD,FALSE,FALSE,FALSE,GB2312_CHARSET,
            OUT_TT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,
            DEFAULT_PITCH,L"Microsoft YaHei UI");
    }
    static void blendMask(UINT* pixels,int stride,int x,int y,int width,int height,
                          const std::vector<unsigned char>& mask){
        if(!pixels || width<=0 || height<=0 || mask.size()<size_t(width)*size_t(height))return;
        for(int j=0;j<height;j++){
            UINT* row=pixels+size_t(y+j)*stride+x;
            for(int i=0;i<width;i++){
                unsigned add=mask[size_t(j)*width+i];
                if(!add)continue;
                unsigned old=row[i]&255u;
                unsigned mixed=255u-((255u-old)*(255u-add)+127u)/255u;
                row[i]=mixed*0x00010101u;
            }
        }
    }
    bool paintLabel(HDC dc,UINT* pixels,int top,int id,HFONT baseFont){
        const wchar_t* value=text(id);
        if(profile==6){
            if(id==46)value=L"按住抽牌";
            if(id==65)value=L"选 / 撤";
            if(id==39)value=L"松开";
            if(id==21)value=L"点火";
            if(id==22)value=L"左手握杯";
            if(id==18)value=L"右手握杯";
            if(id==30)value=L"发射";
        }
        if(!value[0])return true;
        constexpr int w=atlasWidth,rowHeight=atlasRowHeight,pad=10;
        // Static ribbons were authored at 44 px in the original atlas; shrink
        // only when the new vector badge needs room.
        constexpr int basePx=44,minPx=18,iconHeight=48;
        VrButtonArt::Action action=labelAction(id);
        if(profile==6 && VrButtonArt::IsGripAction(action))
            action=VrButtonArt::PrimaryRight;
        if(profile==6 && (id==22 || id==21 || id==30 || id==65 || id==75))action=VrButtonArt::PrimaryLeft;
        int iconWidth=VrButtonArt::IconWidth(action,profile,iconHeight);
        int iconGap=iconWidth?8:0;
        HGDIOBJ oldFont=SelectObject(dc,baseFont);
        SIZE extent={};
        GetTextExtentPoint32W(dc,value,int(wcslen(value)),&extent);
        int available=w-2*pad-iconWidth-iconGap;
        if(available<32)available=32;
        HFONT fit=nullptr;
        if(extent.cx>available){
            // Hinting rounds each CJK glyph separately. Verify the whole
            // run in the actual fallback font, including two-digit counts.
            int px=basePx*available/extent.cx;
            if(px<minPx)px=minPx;
            for(;px>=minPx;--px){
                HFONT next=labelFont(px);
                if(!next)break;
                SelectObject(dc,next);
                if(fit)DeleteObject(fit);
                fit=next;
                GetTextExtentPoint32W(dc,value,int(wcslen(value)),&extent);
                if(extent.cx<=available)break;
            }
        }
        bool clipped=extent.cx>available;
        int shown=clipped?available:extent.cx;
        int total=iconWidth+iconGap+shown;
        int left=(w-total)/2;
        if(left<pad)left=pad;
        if(left+total>w-pad && total<=w-2*pad)left=w-pad-total;
        RECT rect={left+iconWidth+iconGap,top,left+iconWidth+iconGap+shown,top+rowHeight};
        UINT flags=DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX;
        if(clipped)flags|=DT_END_ELLIPSIS;
        if(shown>0)DrawTextW(dc,value,-1,&rect,flags);
        GdiFlush();
        if(iconWidth){
            std::vector<unsigned char> mask;
            if(VrButtonArt::Rasterize(action,profile,iconWidth,iconHeight,mask))
                blendMask(pixels,w,left,(rowHeight-iconHeight)/2,iconWidth,iconHeight,mask);
        }
        SelectObject(dc,oldFont);
        if(fit)DeleteObject(fit);
        return !clipped;
    }
    void add(RoomPoint c,int id,float width,bool hot,float angle,float progress=0){
        const bool digit=id>=10 && id<=17;
        const bool tick=id==70;
        if(count>=_countof(data.items) || (!digit && !tick && !text(id)[0]) || !(c.z<-.025f) || !std::isfinite(angle) ||
           !std::isfinite(dotRoom(c,c)))return;
        if(digit)width=.027f;
        if(!(width>0 && width<1))return;
        // Keep the authored aspect ratio for both normal and focused brush strokes.
        float height=tick?width:digit?.011f:width*(hot?224.f/992.f:228.f/(id==1?996.f:992.f));
        if(id==64 || id==65){
            // The wrist can sweep across the top of the fan. Reserve the
            // projected check marks and the count in both eyes, even when
            // one hand is much closer to the viewer than the other.
            for(unsigned j=0;j<count;j++){
                const auto& v=data.items[j];
                if(v.row!=70 && !(v.row>=50 && v.row<=63))continue;
                float ratio=c.z/v.center.z;
                float dx=fabsf(c.x-v.center.x*ratio);
                float limit=.5f*(width+v.width*ratio)+.040f*fabsf(1-ratio)+.006f;
                if(dx>limit)continue;
                float top=v.center.y*ratio;
                float gap=(height+v.height*ratio)*.5f+.006f;
                if(c.y>top-gap && c.y<top+gap)c.y=top+gap;
            }
        }
        data.items[count++]={c,width,cosf(angle),sinf(angle),height,hot?1.f:0.f,float(id),progress,0,0};
    }
    void choice(RoomPoint c,int id,float width,bool hot,float angle,const wchar_t* caption,int cost){
        if(id!=1 && id!=2)return;
        auto& item=choices[id-1];
        if(!caption || !*caption)caption=text(id);
        if(item.caption!=caption || item.cost!=cost){
            item.caption=caption;
            item.cost=cost;
            item.dirty=true;
        }
        // Negative progress selects the live, full-colour row for this side.
        add(c,id,width,hot,angle,-1);
    }
    // Once per frame after the last gesture, before either eye. Leave the
    // two palm choices, duel and hand-card numbers in their tracked poses.
    void onFelt(const RoomBoard& seat,RoomPoint head,const float* q){
        if(!seat.valid || !count || !q)return;
        RoomPoint across={seat.right.x,0,seat.right.z};
        if(!(dotRoom(across,across)>.5f && dotRoom(across,across)<1.5f))return;
        Ribbon* hints[_countof(data.items)]={};
        // Side-specific grip cues stay with their own wrists.
        unsigned n=0;
        for(unsigned i=0;i<count;i++){
            int id=int(data.items[i].row);
            if(id==68 || (id>=4 && id<46 && (id<10 || id>18) && id!=22))
                hints[n++]=&data.items[i];
        }
        if(!n)return;
        const auto right=unitRoom(across);
        const auto forward=RoomPoint{0,1,0}.cross(right);
        const auto center=(seat.center+head*(-1)+RoomPoint{0,-.442f,0}+forward*.304f).view(q);
        if(!std::isfinite(dotRoom(center,center)))return;
        data.deskRight=right.view(q);
        data.deskForward=forward.view(q);
        // Fit the complete row between the two native keys, even for two cups.
        constexpr float gap=.017f;
        const float width=fminf(.188f,(.393f-gap*(n-1))/n);
        for(unsigned i=0;i<n;i++){
            auto& v=*hints[i];
            v.center=center+data.deskRight*((i-.5f*(n-1))*(width+gap));
            v.height*=width/v.width;
            v.width=width;
            v.flat=1;
        }
    }
    void release(){
        if(atlas)atlas->Release();
        if(original)original->Release();
        if(coverage)coverage->Release();
        if(sampler)sampler->Release();
        if(vs)vs->Release();
        if(ps)ps->Release();
        if(constants)constants->Release();
        int keepProfile=profile;
        *this=HandLabels{};
        // Keep the selected controller across a device/atlas reinitialisation;
        // the next draw repaints all glyph rows for it.
        profile=keepProfile;
        profileDirty=true;
    }
    // Four full-width HandUI brush strokes, then 4x4 square cells for N2 and
    // N3. The original PNG alpha is premultiplied before scaling/mip filtering.
    // The fee icon is composited with the live caption before uploading its row.
    bool loadOriginals(UINT* pixels){
        using Microsoft::WRL::ComPtr;
        ComPtr<IWICImagingFactory> factory;
        if(FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,
                                   IID_PPV_ARGS(&factory))))return false;
        for(int i=0;i<=20;i++){
            bool icon=i==20,digit=i>=4 && !icon;
            wchar_t file[144];
            if(icon)wcscpy_s(file,L"art/originals/Bacchus_GUI_06_HandUI_OK-Cancel-01_normal_Hand_money_coin.uasset.png");
            else if(digit)swprintf_s(file,i<12?L"art/originals/N2_%d_Number_blackborder.uasset.png":
                                          L"art/originals/N3_%d_Number_focus.uasset.png",(i-4)%8+1);
            else swprintf_s(file,L"art/originals/Bacchus_GUI_06_HandUI_OK-Cancel-%s_obi_1W_Dup_%d.uasset.png",
                i<2?L"01_normal_Hand_normal":L"02_Focus_Hand_focus",i%2);
            ComPtr<IWICBitmapDecoder> decoder;
            ComPtr<IWICBitmapFrameDecode> frame;
            ComPtr<IWICFormatConverter> rgba;
            ComPtr<IWICBitmapScaler> scaler;
            UINT w=0,h=0;
            if(FAILED(factory->CreateDecoderFromFilename(pvr_path_w(file),nullptr,GENERIC_READ,
                WICDecodeMetadataCacheOnLoad,&decoder)) ||
               FAILED(decoder->GetFrame(0,&frame)) || FAILED(frame->GetSize(&w,&h)) ||
               !w || !h || w>1024 || h>512 || (digit && w>h) ||
               FAILED(factory->CreateFormatConverter(&rgba)) || FAILED(rgba->Initialize(frame.Get(),
                GUID_WICPixelFormat32bppPBGRA,
                WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom)) ||
               FAILED(factory->CreateBitmapScaler(&scaler))){
                LogLine("[labels] failed to load %ls",file);
                if(icon)continue;
                return false;
            }
            if(icon){
                if(FAILED(scaler->Initialize(rgba.Get(),coinSize,coinSize,WICBitmapInterpolationModeFant)) ||
                   FAILED(scaler->CopyPixels(nullptr,coinSize*4,sizeof(coin),reinterpret_cast<BYTE*>(coin))))
                    memset(coin,0,sizeof(coin));
                continue;
            }
            UINT height=digit?120:128,width=digit?(height*w+h/2)/h:512;
            UINT x=digit?128*(i%4)+(128-width)/2:0,y=digit?512+128*((i-4)/4)+4:128*i;
            if(FAILED(scaler->Initialize(rgba.Get(),width,height,WICBitmapInterpolationModeFant)) ||
               FAILED(scaler->CopyPixels(nullptr,512*4,((height-1)*512+width)*4,
                  reinterpret_cast<BYTE*>(pixels+y*512+x))))return false;
        }
        return true;
    }
    bool makeOriginals(ID3D11Device* device,ID3D11DeviceContext* ctx){
        std::vector<UINT> pixels(512*1024);
        HRESULT hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        if(FAILED(hr) && hr!=RPC_E_CHANGED_MODE)return false;
        bool loaded=loadOriginals(pixels.data());
        if(SUCCEEDED(hr))CoUninitialize();
        if(!loaded)return false;
        D3D11_TEXTURE2D_DESC td={};
        td.Width=512;td.Height=1024;td.ArraySize=td.SampleDesc.Count=1;
        td.MipLevels=5;td.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        td.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        td.MiscFlags=D3D11_RESOURCE_MISC_GENERATE_MIPS;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
        if(FAILED(device->CreateTexture2D(&td,nullptr,&texture)) ||
           FAILED(device->CreateShaderResourceView(texture.Get(),nullptr,&original)))return false;
        ctx->UpdateSubresource(texture.Get(),0,nullptr,pixels.data(),512*4,0);
        ctx->GenerateMips(original);
        return true;
    }
    void paintChoice(HDC dc,UINT* pixels,int top,const Choice& item,int id,HFONT baseFont){
        if(item.caption.empty())return;
        constexpr int w=atlasWidth,h=atlasRowHeight,pad=8;
        constexpr int basePx=37,minPx=17,iconHeight=48;
        wchar_t fee[16]={};
        if(item.cost>=0)swprintf_s(fee,L"%d",item.cost);
        const bool hasCoin=*fee && coin[(coinSize+1)*coinSize/2]!=0;
        // The two tracked palm choices use the same primary action as the
        // physical trigger (or the corresponding Select on Khronos Simple).
        VrButtonArt::Action action=id==1?VrButtonArt::PrimaryLeft:VrButtonArt::PrimaryRight;
        int iconWidth=VrButtonArt::IconWidth(action,profile,iconHeight);
        int iconGap=iconWidth?8:0;
        HGDIOBJ oldFont=SelectObject(dc,baseFont);
        SIZE title={},price={};
        GetTextExtentPoint32W(dc,item.caption.c_str(),int(item.caption.size()),&title);
        if(*fee)GetTextExtentPoint32W(dc,fee,int(wcslen(fee)),&price);
        int after=0;
        if(*fee){
            after=8;
            if(hasCoin)after+=coinSize+5;
            after+=price.cx;
        }
        int available=w-2*pad-iconWidth-iconGap-after;
        if(available<24)available=24;
        HFONT fit=nullptr;
        if(title.cx>available){
            int size=MulDiv(basePx,available,title.cx);
            if(size<minPx)size=minPx;
            fit=labelFont(size);
            if(fit){
                SelectObject(dc,fit);
                GetTextExtentPoint32W(dc,item.caption.c_str(),int(item.caption.size()),&title);
            }
        }
        bool clipped=title.cx>available;
        int shown=clipped?available:title.cx;
        int total=iconWidth+iconGap+shown+after;
        int left=(w-total)/2;
        if(left<pad)left=pad;
        if(left+total>w-pad && total<=w-2*pad)left=w-pad-total;
        if(left<0)left=0;
        int textX=left+iconWidth+iconGap;
        RECT titleRect={textX,top,textX+shown,top+h};
        UINT style=DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX;
        if(shown>0)DrawTextW(dc,item.caption.c_str(),-1,&titleRect,
            clipped?(style|DT_END_ELLIPSIS):style);
        int coinX=-1;
        if(*fee){
            int x=textX+shown+8;
            if(hasCoin){coinX=x;x+=coinSize+5;}
            RECT value={x,top,w-pad,top+h};
            DrawTextW(dc,fee,-1,&value,style);
        }
        GdiFlush();
        if(iconWidth){
            std::vector<unsigned char> mask;
            if(VrButtonArt::Rasterize(action,profile,iconWidth,iconHeight,mask))
                blendMask(pixels,w,left,(h-iconHeight)/2,iconWidth,iconHeight,mask);
        }
        SelectObject(dc,oldFont);
        if(fit)DeleteObject(fit);
        // Keep the WIC scaler, GDI masks and atlas in premultiplied BGRA.
        for(int i=0;i<w*h;i++)pixels[i]=(pixels[i]&255)*0x01010101u;
        if(hasCoin && coinX>=0 && coinX+coinSize<=w)for(int j=0;j<coinSize;j++)
            memcpy(pixels+((h-coinSize)/2+j)*w+coinX,coin+j*coinSize,coinSize*4);
    }
    bool makeAtlas(ID3D11Device* device,ID3D11DeviceContext* ctx){
        constexpr int w=atlasWidth,rowHeight=atlasRowHeight,h=atlasHeight;
        const bool full=!atlas || profileDirty;
        const int paintRows=full?atlasRows:2;
        const int paintHeight=paintRows*rowHeight;
        BITMAPINFO info={};
        info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth=w;info.bmiHeader.biHeight=-paintHeight;
        info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;
        HDC dc=CreateCompatibleDC(nullptr);
        if(!dc)return false;
        void* bits=nullptr;
        HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
        HFONT staticFont=full?labelFont(44):nullptr;
        HFONT choiceFont=labelFont(37);
        bool ok=false;
        if(bitmap && choiceFont && (!full || staticFont) && bits && SelectObject(dc,bitmap)){
            memset(bits,0,size_t(w)*paintHeight*4u);
            SetBkMode(dc,TRANSPARENT);
            SetTextColor(dc,RGB(255,255,255));
            UINT* pixels=static_cast<UINT*>(bits);
            const int choiceRow=full?atlasRows-2:0;
            if(full)for(int i=1;i<firstChoice;i++)if(text(i)[0])
                paintLabel(dc,pixels+i*rowHeight*w,i*rowHeight-3,i,staticFont);
            for(int i=0;i<2;i++)
                paintChoice(dc,pixels+(choiceRow+i)*rowHeight*w,
                    (choiceRow+i)*rowHeight,choices[i],i+1,choiceFont);
            if(atlas){
                Microsoft::WRL::ComPtr<ID3D11Resource> texture;
                atlas->GetResource(&texture);
                if(texture){
                    if(full){
                        ctx->UpdateSubresource(texture.Get(),0,nullptr,bits,w*4,0);
                    }else{
                        D3D11_BOX box={0,atlasHeight-2*rowHeight,0,w,atlasHeight,1};
                        ctx->UpdateSubresource(texture.Get(),0,&box,bits,w*4,0);
                    }
                    ctx->GenerateMips(atlas);
                    ok=true;
                }
            }else{
                D3D11_TEXTURE2D_DESC td={};
                td.Width=w;td.Height=h;td.ArraySize=td.SampleDesc.Count=1;
                td.MipLevels=5;td.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
                td.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
                td.MiscFlags=D3D11_RESOURCE_MISC_GENERATE_MIPS;
                Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
                if(SUCCEEDED(device->CreateTexture2D(&td,nullptr,&texture))){
                    ok=SUCCEEDED(device->CreateShaderResourceView(texture.Get(),nullptr,&atlas));
                    if(ok){
                        ctx->UpdateSubresource(texture.Get(),0,nullptr,bits,w*4,0);
                        ctx->GenerateMips(atlas);
                    }
                }
            }
            if(ok){
                choices[0].dirty=choices[1].dirty=false;
                profileDirty=false;
            }
        }
        DeleteDC(dc);
        if(staticFont)DeleteObject(staticFont);
        if(choiceFont)DeleteObject(choiceFont);
        if(bitmap)DeleteObject(bitmap);
        return ok;
    }
    bool init(ID3D11Device* device,ID3D11DeviceContext* ctx){
        static const char shader[]=R"(
struct Ribbon {float4 center,axis,row;};
cbuffer Labels:register(b0){float4 tangent,eye;Ribbon ribbons[20];float4 deskRight,deskForward;};
Texture2D glyphs:register(t7);
Texture2D originals:register(t6);
SamplerState linearClamp:register(s7);
struct V{float4 pos:SV_Position;float2 p:TEXCOORD0;nointerpolation float4 tag:TEXCOORD1;};
V vertex(uint i:SV_VertexID,uint instance:SV_InstanceID){
    Ribbon r=ribbons[instance];
    float2 unit=float2((i==1||i==4||i==5)?1:-1,(i==2||i==3||i==5)?1:-1);
    float2 local=.5*unit*float2(r.center.w,r.axis.z);
    float3 pos=r.center.xyz-eye.xyz;
    if(r.row.z>0)pos+=deskRight.xyz*local.x+deskForward.xyz*local.y;
    else pos.xy+=r.axis.xy*local.x+float2(-r.axis.y,r.axis.x)*local.y;
    float depth=-pos.z;
    V o;
    o.pos=float4((2*pos.x-(tangent.y+tangent.x)*depth)/(tangent.y-tangent.x),
        (2*pos.y-(tangent.z+tangent.w)*depth)/(tangent.z-tangent.w),depth-.025,depth);
    o.tag=float4(r.center.w/r.axis.z,r.axis.w,r.row.xy);
    o.p=unit*float2(o.tag.x,1);
    return o;
}
float4 pixel(V i):SV_Target{
    int id=int(i.tag.z),hot=int(i.tag.y);
    bool digit=id>=10 && id<=17;
    float2 uv;
    float glyph=0;
    float4 caption=0;
    if(id==70){
        // High-contrast tick with a dark outer keyline. The quad stays
        // square as the fan turns. Smooth only the contour, in pixel units.
        float radius=length(i.p);
        float aa=clamp(fwidth(radius),.015,.18);
        clip(1-radius);
        float2 a=float2(-.47,-.01),b=float2(-.13,-.34),c=float2(.46,.35);
        float2 ab=b-a,bc=c-b;
        float d=min(length(i.p-a-ab*saturate(dot(i.p-a,ab)/dot(ab,ab))),
                    length(i.p-b-bc*saturate(dot(i.p-b,bc)/dot(bc,bc))));
        float3 pink=float3(1,.005,.103);
        float3 ring=lerp(pink,float3(.046,.009,.025),smoothstep(.76-aa,.76+aa,radius));
        float3 rgb=lerp(ring,1,1-smoothstep(.129-aa*.5,.129+aa*.5,d));
        if(eye.w<=0)rgb=1.055*pow(saturate(rgb),1/2.4)-.055;
        return float4(rgb,1-smoothstep(1-aa,1,radius));
    }
    if(digit){
        uint n=uint(id-10+hot*8);
        float2 q=i.p*float2(.5,-.5)+.5;
        clip(min(q.x,1-q.x));
        uv=(float2(n&3u,4u+(n>>2u))+q)/float2(4,8);
    }else{
        int left=id==1?1:0;
        uv=float2(.5+.5*i.p.x/i.tag.x,(left+2*hot+.5-.5*i.p.y)/8);
        // Match the two opposite slopes in the game's one-line ribbons.
        float slope=left?-.073:.073;
        float2 t=float2(i.p.x+slope*i.p.y,i.p.y-slope*i.p.x);
        bool live=(id==1 || id==2) && i.tag.w<0;
        uint w,h;
        glyphs.GetDimensions(w,h);
        float rows=h/64.0;
        float row=live?rows-3+id:id;
        float4 ink=glyphs.Sample(linearClamp,float2(.5+.16*t.x,(row+.5-clamp(.69*t.y,-.48,.48))/rows));
        if(live)caption=ink;
        else glyph=ink.r;
    }
    float4 sampleArt=originals.Sample(linearClamp,uv);
    // The normal brush fills left to right with the original focus art.
    if(id==19 || id==43){
        float4 normalArt=originals.Sample(linearClamp,uv-float2(0,.25));
        sampleArt=lerp(normalArt,sampleArt,smoothstep(-.01,.01,i.tag.w-uv.x));
    }
    clip(sampleArt.a-.035);
    float3 col=lerp(sampleArt.rgb/sampleArt.a,1,saturate(1.14*glyph));
    col=caption.rgb+(1-caption.a)*col;
    if(eye.w>0)col=lerp(col/12.92,pow(saturate((col+.055)/1.055),2.4),step(.04045,col));
    return float4(col,sampleArt.a);
})";
        auto compile=[&](bool vertex){
            ID3DBlob *code=nullptr,*msg=nullptr;
            HRESULT hr=D3DCompile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,
                vertex?"vertex":"pixel",vertex?"vs_5_0":"ps_5_0",0,0,&code,&msg);
            if(msg){LogLine("[labels] %s",(char*)msg->GetBufferPointer());msg->Release();}
            if(FAILED(hr))return false;
            if(vertex)hr=device->CreateVertexShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&vs);
            else hr=device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&ps);
            code->Release();
            return SUCCEEDED(hr);
        };
        if(!compile(true) || !compile(false))return false;
        D3D11_BUFFER_DESC cb={};cb.ByteWidth=sizeof(data);cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        if(FAILED(device->CreateBuffer(&cb,nullptr,&constants)))return false;
        D3D11_SAMPLER_DESC sd={};
        sd.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.MaxLOD=4;sd.ComparisonFunc=D3D11_COMPARISON_NEVER;
        D3D11_BLEND_DESC bd={};
        auto& target=bd.RenderTarget[0];
        target.BlendEnable=TRUE;target.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        target.SrcBlend=D3D11_BLEND_SRC_ALPHA;target.DestBlend=D3D11_BLEND_INV_SRC_ALPHA;
        target.SrcBlendAlpha=D3D11_BLEND_ONE;target.DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;
        target.BlendOp=target.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        return SUCCEEDED(device->CreateSamplerState(&sd,&sampler)) &&
            SUCCEEDED(device->CreateBlendState(&bd,&coverage)) && makeOriginals(device,ctx) && makeAtlas(device,ctx);
    }
    void draw(ID3D11Device* device,ID3D11DeviceContext* ctx,const float* tangents,const float* eye){
        if(!count)return;
        if(!tried){
            tried=true;
            if(!init(device,ctx))LogLine("[labels] atlas or shader unavailable");
        }
        if(!atlas)return;
        if((profileDirty || choices[0].dirty || choices[1].dirty) && !makeAtlas(device,ctx))return;
        memcpy(data.tangents,tangents,16);memcpy(data.eye,eye,16);
        ctx->UpdateSubresource(constants,0,nullptr,&data,0,0);
        ctx->VSSetConstantBuffers(0,1,&constants);
        ctx->PSSetConstantBuffers(0,1,&constants);
        ctx->VSSetShader(vs,nullptr,0);ctx->PSSetShader(ps,nullptr,0);
        ID3D11ShaderResourceView* views[]={original,atlas};
        ctx->PSSetShaderResources(6,2,views);
        ctx->PSSetSamplers(7,1,&sampler);
        ID3D11BlendState* prior=nullptr;
        float factor[4];UINT mask;
        ctx->OMGetBlendState(&prior,factor,&mask);
        ctx->OMSetBlendState(coverage,nullptr,~0u);
        ctx->DrawInstanced(6,count,0,0);
        ctx->OMSetBlendState(prior,factor,mask);
        if(prior)prior->Release();
        ID3D11ShaderResourceView* none[2]={};
        ID3D11SamplerState* empty=nullptr;
        ctx->PSSetShaderResources(6,2,none);
        ctx->PSSetSamplers(7,1,&empty);
    }
};
