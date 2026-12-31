#pragma once
#include "vr_preferences.h"
#include "vr_guide.h"
#include <vector>

// All rectangles use the original 1920 x 1080 settings canvas. The native
// heading, bottom buttons and all three original pages stay on that canvas.
struct VrSettingsSheet {
    using V=VrPreferences;
    enum Target { Empty=-1,General=32,Audio,Language,VR,ViewGroup,HandsGroup,Reset,Save,Back,
                  Recalibrate,ChooseSeat,ChooseStand,Height,Measure,Estimate,Previous,Next,Later };
    struct Hit {
        int id=Empty,part=0; // -1/+1 step, 2 slider, 0 cycle
        float ratio=0;
    };
    static bool numeric(int i){
        switch(i){
            case V::EyeHeight:case V::SeatHeight:case V::SeatDistance:case V::MenuScale:
            case V::TurnSpeed:case V::SnapAngle:case V::Deadzone:case V::Vibration:
            case V::Beam:case V::Trigger:case V::Grip:return true;
            default:return false;
        }
    }
    static constexpr int vrX=1380,vrY=48;
    static int rowX(int slot){return slot<5?150:980;}
    static int rowY(int slot){return 451+68*(slot%5);}
    static int setupField(int step,int slot){
        const int fields[]={V::EyeHeight,V::SeatHeight,V::SeatDistance,
            V::Pointer,V::MenuScale,V::Vibration,V::TurnMode,V::SnapAngle,V::Hands};
        return fields[(step==1?0:3)+slot];
    }
    static float setupX(int step,int slot){return step==1?944.f:slot<3?170.f:1000.f;}
    static float setupY(int step,int slot){return (step==1?389.f:394.f)+116*(slot%3);}
    static Hit pickSetup(float x,float y,const VrOptions::Setup& w){
        if(y>=895 && y<995){
            if(x>=180 && x<606)return {Later};
            if(w.step && x>=748 && x<1172)return {Previous};
            if(x>=1316 && x<1740 && !(w.step==1 && w.eyes.busy()))return {Next};
        }
        if(!w.step){
            if(y>=388 && y<518){
                if(x>=224 && x<920)return {ChooseSeat};
                if(x>=1000 && x<1696)return {ChooseStand};
            }
            if(y>=616 && y<733){
                if(x>=550 && x<692)return {Height,-1};
                if(x>=692 && x<1492)return {Height,2,(x-692)/800};
                if(x>=1492 && x<1650)return {Height,1};
            }
            return {};
        }
        if(w.step==1 && x>=236 && x<798){
            if(y>=615 && y<705 && w.eyes.phase!=VrEyeSample::NoFloor)return {Measure};
            if(y>=720 && y<810)return {Estimate};
        }
        if(w.eyes.busy())return {};
        for(int k=0;k<(w.step==1?3:6);k++){
            float dx=x-setupX(w.step,k),dy=y-setupY(w.step,k);
            if(dx<0 || dx>=750 || dy<0 || dy>=92)continue;
            return {setupField(w.step,k),dx<500?-1:1};
        }
        return {};
    }
    static Hit pick(float u,float v,const VrOptions& o){
        float x=u*1920,y=v*1080;
        if(o.setup.active)return pickSetup(x,y,o.setup);
        if(x>=vrX && x<vrX+386 && y>=vrY && y<vrY+83)return {VR};
        if(!o.open)return {};
        // The native tab buttons remain visible at their original positions.
        // While editing only, forward a hit there to the real UMG target.
        if(y>=270 && y<352){
            for(int i=0;i<3;++i)if(x>=171+i*533 && x<683+i*533)return {General+i};
        }
        if(y>=364 && y<437){
            if(x>=150 && x<448)return {ViewGroup};
            if(x>=459 && x<765)return {HandsGroup};
            if(x>=1110 && x<1440)return {Recalibrate};
            if(x>=1460 && x<1770)return {Reset};
        }
        if(y>=862 && y<=935){
            if(x>=730 && x<=1190)return {Save};
            if(x>=1460 && x<=1780)return {Back};
        }
        for(int slot=0;slot<10;++slot){
            float dx=x-rowX(slot),dy=y-rowY(slot);
            if(dx<0 || dx>=790 || dy<0 || dy>=60)continue;
            int i=VrOptions::field(o.group,slot);
            if(i==V::Recenter)return {i};
            if(numeric(i)){
                if(dx>=505 && dx<721)return {i,2,(dx-505)/216.f};
                return {i,dx>=721?1:dx>=426?-1:0};
            }
            return {i,dx>=410 && dx<530?-1:1};
        }
        return {};
    }
    static int adjust(Hit h,int value){
        auto& s=V::spec(h.id);
        if(h.part==2){
            float units=(s.hi-s.lo)*h.ratio/s.step;
            return s.lo+int(floorf(units+.5f))*s.step;
        }
        bool strict=numeric(h.id);
        int next=value+(h.part<0?-s.step:s.step);
        if(next>s.hi)return strict?s.hi:s.lo;
        if(next<s.lo)return strict?s.lo:s.hi;
        return next;
    }
    static void display(int i,int v,wchar_t (&out)[64]){
        const wchar_t *on[]={L"关闭",L"开启"},*strength[]={L"关闭",L"轻",L"标准",L"强"},
            *turn[]={L"关闭",L"平滑",L"分段"},*pitch[]={L"关闭",L"正常",L"反向"},
            *hand[]={L"自动",L"左手",L"右手"};
        switch(i){
            case V::Hands:case V::Head:wcscpy_s(out,strength[v]);break;
            case V::TurnMode:wcscpy_s(out,turn[v]);break;
            case V::Pitch:wcscpy_s(out,pitch[v]);break;
            case V::Pointer:wcscpy_s(out,hand[v]);break;
            case V::Recenter:wcscpy_s(out,L"立即回正");break;
            case V::EyeHeight:case V::SeatHeight:case V::SeatDistance:
                swprintf_s(out,v?L"%+d cm":L"%d cm",v);break;
            case V::SnapAngle:swprintf_s(out,L"%d°",v);break;
            case V::TurnSpeed:swprintf_s(out,L"%d°/s",v);break;
            default:if(numeric(i))swprintf_s(out,L"%d%%",v);else wcscpy_s(out,on[v]);break;
        }
    }
    // Build the expensive, destination-sized artwork at presentation start
    // instead of on the first frame that opens a tab or calibration step.
    static void warm(){
        using namespace VrGuide::detail;
        EnsureGdiplus();
        UiFamily();
        static const wchar_t *buttons[]={L"Base_Button_Normal_.uasset.png",L"Base_Button_Hovered_.uasset.png"};
        static const wchar_t *rows[]={L"zabuton_Normal.uasset.png",L"zabuton_Hover.uasset.png"};
        for (const wchar_t* name:buttons) {
            ArtFit(name,386,83);
            ArtFit(name,696,130);
            ArtFit(name,562,90);
            ArtFit(name,424,100);
            ArtFit(name,426,100);
        }
        for (const wchar_t* name:rows) {
            ArtFit(name,790,60);
            ArtFit(name,300,63);
            ArtFit(name,750,92);
        }
        ArtFit(L"DialogueBox_sub.uasset.png",1918,533);
        ArtFit(L"DialogueBox_sub.uasset.png",1746,625);
        ArtFit(L"FRAME_HEADING_SERIF.uasset.png",804,155);
        // Warm the glyph path/font cache too (the first AddString would
        // otherwise be paid inside the first hover repaint).
        Bitmap probe(64,64,PixelFormat32bppPARGB);
        if(probe.GetLastStatus()==Gdiplus::Ok){
            Graphics g(&probe);
            DrawText(g,L"VR 设置",8.f,24.f,24.f,0xffffffff,0,0.f,AlignLeft,200.f);
            g.Flush();
        }
        // Run one paint for every page shape so GDI+ has rasterised the glyphs
        // before a hover or step change asks for them mid-frame.
        std::vector<BYTE> scratch(size_t(1920)*1080*4);
        VrOptions o;VrPreferences p;
        auto sample=[&](Hit hit){
            paint(scratch.data(),1920*4,3,hit,o,p);
        };
        sample({});                               // original three tabs
        o.enter();sample({V::SeatHeight,-1});     // two-page sheet, left group
        o.group=1;sample({V::Pointer,1});         // right group
        o.group=0;o.calibrate(false);
        sample({ChooseStand,0});                  // calibration step 0
        o.setup.step=1;sample({Measure,0});        // eye measurement
        o.setup.eyes.phase=VrEyeSample::Ready;
        sample({V::EyeHeight,0});
        o.setup.step=2;sample({Save,0});          // preferences step
    }
    static bool paint(BYTE* pixels,int pitch,int profile,Hit hot,const VrOptions& o,const VrPreferences& prefs){
        using namespace VrGuide::detail;
        EnsureGdiplus();
        Bitmap bitmap(1920,1080,pitch,PixelFormat32bppPARGB,pixels);
        if(bitmap.GetLastStatus()!=Gdiplus::Ok)return false;
        Graphics g(&bitmap);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBilinear);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        g.Clear(C(0));
        static const wchar_t *plain=L"Base_Button_Normal_.uasset.png",
                             *focus=L"Base_Button_Hovered_.uasset.png",
                             *base=L"DialogueBox_sub.uasset.png",
                             *row=L"zabuton_Normal.uasset.png",
                             *active=L"zabuton_Hover.uasset.png";
        const ARGB off=0xffd0cbd0,white=0xfffffbfc,teal=0xff00e4b4,pink=0xffff0060;
        auto text=[&](const wchar_t* label,float x,float y,float size,ARGB color,float width,int align=AlignCenter){
            DrawText(g,label,x,y,size,color,0,0,align,width,0);
        };
        auto bg=[&](const wchar_t* name,RectF rect,ARGB fallback){
            Bitmap* art=name?ArtFit(name,rect.Width,rect.Height):nullptr;
            if(art)g.DrawImage(art,int(rect.X),int(rect.Y));
            else FillRound(g,rect,7.f,fallback);
        };
        auto arrow=[&](float x,float y,int dir,bool lit){
            PointF pts[]={PointF(x-dir*10,y-13),PointF(x-dir*10,y+13),PointF(x+dir*11,y)};
            SolidBrush pen(C(lit?teal:white));g.FillPolygon(&pen,pts,3);
        };
        if(o.setup.active){
#include "vr_calibration_draw.inc"
            g.Flush();return true;
        }
        // The strip and footer belong to the game. Leave every native
        // tab pixel transparent, including its selected state and shadows.
        bool highlighted=o.open || hot.id==VR;
        bg(highlighted?focus:plain,RectF(vrX,vrY,386,83),highlighted?pink:off);
        text(L"VR 设置",vrX+193,vrY+39,33,white,325);
        if(!o.open){g.Flush();return true;}
        FillRound(g,RectF(6,356,1908,496),11,0xff161116);
        g.SetClip(RectF(0,356,1920,497));
        bg(base,RectF(1,316,1918,533),0xff211b20);
        g.ResetClip();
        for(int i=0;i<2;i++){
            float x=i?462.f:150.f;
            bool chosen=o.group==i,over=hot.id==ViewGroup+i;
            bg(over?active:row,RectF(x,369,300,63),0xff040307);
            text(i?L"手柄与显示":L"视角与转向",x+150,400,29,chosen?teal:white,255);
            if(chosen)DrawLine(g,x+56,430,x+244,430,teal,4);
        }
        text(DeviceName(profile),937,400,25,off,290);
        FillRound(g,RectF(1110,369,330,62),11,0xff151016,hot.id==Recalibrate?pink:teal,2.f);
        text(L"重新校准",1275,400,29,teal,305);
        FillRound(g,RectF(1462,369,306,62),11,0xff151016,hot.id==Reset?pink:off,2.f);
        text(L"恢复 VR 默认值",1615,400,28,white,280);
        for(int slot=0;slot<10;slot++){
            int i=VrOptions::field(o.group,slot);
            auto& s=V::spec(i);int value=i==V::Recenter?0:prefs.values[i];
            bool over=hot.id==i;
            float x=float(rowX(slot)),y=float(rowY(slot)),cy=y+30;
            bg(over?active:row,RectF(x,y,790,60),0xff040307);
            text(s.title,x+21,cy,30,white,300,AlignLeft);
            wchar_t buf[64];display(i,value,buf);
            if(i==V::Recenter){text(buf,x+610,cy,29,teal,302);continue;}
            bool slider=numeric(i);
            text(buf,x+(slider?359:610),cy,29,over?teal:white,slider?139.f:196.f);
            arrow(x+464,cy,-1,over && hot.part<0);
            arrow(x+750,cy,1,over && hot.part==1);
            if(!slider)continue;
            float pos=x+505+216.f*(value-s.lo)/(s.hi-s.lo);
            DrawLine(g,x+505,cy,x+721,cy,0xff78747a,7);
            DrawLine(g,x+505,cy,pos,cy,0xffe3dfe3,7);
            if(s.lo<0){
                float origin=x+505-216.f*s.lo/(s.hi-s.lo);
                DrawLine(g,origin,cy-10,origin,cy+10,off,2);
            }
            SolidBrush knob(C(teal));g.FillRectangle(&knob,RectF(pos-7,cy-14,14,28));
        }
        const wchar_t* hint=o.error?L"保存失败，请检查安装目录写入权限":
            hot.id==Recalibrate?L"重新选择姿势、身高和操作偏好":
            o.pendingCenter?L"已应用校准预览，面向前方点「确定」保存并回正，点「返回」撤销":
            hot.id>=0 && hot.id<=V::Recenter?V::spec(hot.id).tip:
            hot.id==Reset?L"恢复两页 VR 默认值，按返回可撤销":
            hot.id==Back?L"放弃本次修改，返回原设置":
            hot.id==Save?L"保存两页 VR 设置":
            L"点箭头微调或点滑条定位　确定保存　返回或切换标签撤销";
        text(hint,960,815,26,o.error?0xffff7097:off,1590);
        if(hot.id==Save || hot.id==Back){
            bool save=hot.id==Save;
            FillRound(g,save?RectF(735,864,450,65):RectF(1466,871,310,55),14,0,pink,4.f);
        }
        g.Flush();return true;
    }
};
