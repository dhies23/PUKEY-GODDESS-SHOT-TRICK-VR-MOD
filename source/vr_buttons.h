#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cmath>
#include <cstring>
#include <vector>

// Button silhouettes are rasterized from the very same paths as the
// game's native font. Free-hand motion arrows are independent of the device.
namespace VrButtonArt {
enum Profile {
    Universal=0, SteamFrame=1, Index=2, QuestTouch=3,
    ViveWand=4, WindowsMR=5, Simple=6
};
enum Action {
    None=0,
    Primary, PrimaryLeft, PrimaryRight,
    SecondaryRight,
    Grip, GripLeft, GripRight, GripRelease,
    GestureTouch, GestureLift, GestureTilt, GestureClink,
    GestureUp, GestureDown, GestureSideways, GestureOpen,
    GestureReach, GestureToss, GestureTwoHands, GestureApproach,
    GestureFlip, NavigateStick, MoveStick,
    GesturePointCard, GestureSeparateCups
};

inline int NormalizeProfile(int profile) {
    return profile>=Universal && profile<=Simple ? profile : Universal;
}
inline bool HasGrip(int profile) {
    // Khronos Simple has only select/menu clicks; no squeeze/grip path is bound.
    return NormalizeProfile(profile)!=Simple;
}
inline bool IsGripAction(int action) {
    return action==Grip || action==GripLeft || action==GripRight || action==GripRelease;
}
#include "vr_key_ink.inc"
static_assert(_countof(coverage)==7*10,"one row per device and control");
inline int Key(int action,int profile){
    int id=-1;
    switch(action){
    case Primary:id=0;break;
    case PrimaryLeft:id=1;break;
    case PrimaryRight:id=2;break;
    case GripRelease:case Grip:id=3;break;
    case GripLeft:id=4;break;
    case GripRight:id=5;break;
    case SecondaryRight:id=6;break;
    case MoveStick:id=8;break;
    case NavigateStick:id=9;break;
    default:return -1;
    }
    return 10*NormalizeProfile(profile)+id;
}
inline int IconWidth(int action,int profile,int height){
    if(height<=0 || action==None || (!HasGrip(profile) &&
        (IsGripAction(action) || action==NavigateStick || action==MoveStick)))return 0;
    int k=Key(action,profile);
    if(k<0)return height;
    return MulDiv(int(strlen(coverage[k])/keyHeight),height,keyHeight);
}
struct Canvas {
    HDC dc=nullptr;
    int left=0,top=0,pxHeight=0;
    float scale=0,designWidth=0;
    int X(float x) const { return left+int(std::floor(x*scale+.5f)); }
    int Y(float y) const { return top+int(std::floor(y*scale+.5f)); }
};

inline int Px(const Canvas& c,float units) {
    int n=int(std::floor(units*c.scale+.5f));
    return n>0?n:1;
}
inline POINT Pt(const Canvas& c,float x,float y) {
    POINT p={c.X(x),c.Y(y)};
    return p;
}
inline void Line(Canvas& c,float x1,float y1,float x2,float y2,float width) {
    HPEN pen=CreatePen(PS_SOLID,Px(c,width),RGB(255,255,255));
    if(!pen)return;
    HGDIOBJ old=SelectObject(c.dc,pen);
    MoveToEx(c.dc,c.X(x1),c.Y(y1),nullptr);
    LineTo(c.dc,c.X(x2),c.Y(y2));
    SelectObject(c.dc,old);
    DeleteObject(pen);
}
inline void Stroke(Canvas& c,const POINT* points,int count,float width) {
    if(!points || count<2)return;
    HPEN pen=CreatePen(PS_SOLID,Px(c,width),RGB(255,255,255));
    if(!pen)return;
    HGDIOBJ old=SelectObject(c.dc,pen);
    Polyline(c.dc,points,count);
    SelectObject(c.dc,old);
    DeleteObject(pen);
}
inline void Fill(Canvas& c,const POINT* points,int count) {
    if(!points || count<3)return;
    HBRUSH brush=CreateSolidBrush(RGB(255,255,255));
    if(!brush)return;
    HGDIOBJ old=SelectObject(c.dc,brush);
    Polygon(c.dc,points,count);
    SelectObject(c.dc,old);
    DeleteObject(brush);
}
inline void RRect(Canvas& c,float l,float t,float r,float b,float radius,
                  float width,bool filled=false) {
    HPEN pen=CreatePen(PS_SOLID,Px(c,width),RGB(255,255,255));
    HBRUSH brush=filled ? CreateSolidBrush(RGB(255,255,255))
                        : (HBRUSH)GetStockObject(HOLLOW_BRUSH);
    if(!pen || !brush) { if(pen)DeleteObject(pen); return; }
    HGDIOBJ oldPen=SelectObject(c.dc,pen);
    HGDIOBJ oldBrush=SelectObject(c.dc,brush);
    RoundRect(c.dc,c.X(l),c.Y(t),c.X(r),c.Y(b),Px(c,radius*2),Px(c,radius*2));
    SelectObject(c.dc,oldBrush);
    SelectObject(c.dc,oldPen);
    DeleteObject(pen);
    if(filled)DeleteObject(brush);
}
inline void Circle(Canvas& c,float cx,float cy,float radius,float width,bool filled=false) {
    HPEN pen=CreatePen(PS_SOLID,Px(c,width),RGB(255,255,255));
    HBRUSH brush=filled ? CreateSolidBrush(RGB(255,255,255))
                        : (HBRUSH)GetStockObject(HOLLOW_BRUSH);
    if(!pen || !brush) { if(pen)DeleteObject(pen); return; }
    HGDIOBJ oldPen=SelectObject(c.dc,pen);
    HGDIOBJ oldBrush=SelectObject(c.dc,brush);
    Ellipse(c.dc,c.X(cx-radius),c.Y(cy-radius),c.X(cx+radius),c.Y(cy+radius));
    SelectObject(c.dc,oldBrush);
    SelectObject(c.dc,oldPen);
    DeleteObject(pen);
    if(filled)DeleteObject(brush);
}
inline void ArcStroke(Canvas& c,float cx,float cy,float radius,
                      float a0,float a1,float width) {
    const float pi=3.14159265358979323846f;
    int steps=int(std::fabs(a1-a0)/7.f)+4;
    if(steps>64)steps=64;
    POINT points[65];
    for(int i=0;i<=steps;i++) {
        float a=(a0+(a1-a0)*float(i)/float(steps))*pi/180.f;
        points[i]=Pt(c,cx+std::cos(a)*radius,cy+std::sin(a)*radius);
    }
    Stroke(c,points,steps+1,width);
}
inline void ArrowHead(Canvas& c,float x,float y,float angle,float length) {
    POINT points[]={
        Pt(c,x,y),
        Pt(c,x-length*std::cos(angle-.55f),y-length*std::sin(angle-.55f)),
        Pt(c,x-length*std::cos(angle+.55f),y-length*std::sin(angle+.55f))
    };
    Fill(c,points,3);
}
inline void Arrow(Canvas& c,float x1,float y1,float x2,float y2,
                  float width=3.2f,float head=8.f) {
    Line(c,x1,y1,x2,y2,width);
    ArrowHead(c,x2,y2,std::atan2(y2-y1,x2-x1),head);
}
inline void OpenPalm(Canvas& c,bool reach) {
    RRect(c,18,27,46,57,8,2.0f,true);
    RRect(c,19,9,25,36,3,1.5f,true);
    RRect(c,27,4,33,34,3,1.5f,true);
    RRect(c,35,7,41,35,3,1.5f,true);
    RRect(c,43,14,48,37,3,1.5f,true);
    Line(c,21,47,10,34,5.2f);
    Circle(c,10,33,2.8f,1.0f,true);
    if(reach) {
        Line(c,52,18,61,18,2.4f);
        Line(c,52,29,62,29,2.4f);
        Line(c,52,40,61,40,2.4f);
    }
}

inline void Cup(Canvas& c,float cx,float cy,float degrees) {
    const float pi=3.14159265358979323846f;
    float a=degrees*pi/180.f,ca=std::cos(a),sa=std::sin(a);
    auto at=[&](float x,float y) {
        return Pt(c,cx+x*ca-y*sa,cy+x*sa+y*ca);
    };
    POINT outline[]={at(-11,-14),at(11,-14),at(8,15),at(-8,15),at(-11,-14)};
    Stroke(c,outline,5,2.8f);
    POINT liquid[]={at(-7,6),at(7,6)};
    Stroke(c,liquid,2,2.2f);
}

inline void Gesture(Canvas& c,int action) {
    switch(action) {
    case GestureTouch: {
        RRect(c,25,4,39,32,7,2.4f,true);
        Circle(c,32,46,12,3.0f,false);
        Circle(c,32,46,3.5f,1.0f,true);
        Line(c,14,46,19,46,2.2f);
        Line(c,45,46,50,46,2.2f);
        break;
    }
    case GestureLift: {
        ArcStroke(c,32,45,18,25,155,2.8f);
        Arrow(c,32,45,32,8,3.2f,9);
        break;
    }
    case GestureTilt: {
        Cup(c,32,36,24);
        ArcStroke(c,32,33,27,205,320,2.5f);
        float a=320.f*3.14159265358979323846f/180.f;
        ArrowHead(c,32+std::cos(a)*27,33+std::sin(a)*27,a+1.5707963f,6.5f);
        break;
    }
    case GestureClink: {
        POINT left[]={Pt(c,5,52),Pt(c,13,18),Pt(c,32,23),Pt(c,27,54),Pt(c,5,52)};
        POINT right[]={Pt(c,59,52),Pt(c,51,18),Pt(c,32,23),Pt(c,37,54),Pt(c,59,52)};
        Stroke(c,left,5,2.7f);
        Stroke(c,right,5,2.7f);
        Line(c,20,30,27,36,2.2f);
        Line(c,44,30,37,36,2.2f);
        Line(c,32,17,32,7,2.6f);
        Line(c,39,14,44,7,2.4f);
        Line(c,25,14,20,7,2.4f);
        break;
    }
    case GestureUp:
        Arrow(c,32,55,32,8,3.4f,10);
        break;
    case GestureDown:
        Arrow(c,32,8,32,55,3.4f,10);
        break;
    case GestureSideways:
        Arrow(c,32,32,7,32,3.2f,9);
        Arrow(c,32,32,57,32,3.2f,9);
        break;
    case GestureOpen:
        OpenPalm(c,false);
        break;
    case GestureReach:
        OpenPalm(c,true);
        break;
    case GestureToss: {
        POINT path[]={Pt(c,7,53),Pt(c,11,38),Pt(c,18,27),Pt(c,29,18),Pt(c,39,13)};
        Stroke(c,path,5,3.0f);
        ArrowHead(c,39,13,std::atan2(-5.f,10.f),7.5f);
        Circle(c,49,11,6,2.2f,true);
        break;
    }
    case GesturePointCard: {
        RRect(c,7,5,40,51,4,3.8f,false);
        POINT diamond[]={Pt(c,23,11),Pt(c,30,21),Pt(c,23,29),Pt(c,16,21)};
        Fill(c,diamond,4);
        // The cursor points at the print, not away from the hand.
        POINT cursor[]={Pt(c,28,30),Pt(c,59,37),Pt(c,48,43),Pt(c,59,54),
                        Pt(c,53,60),Pt(c,42,49),Pt(c,36,59)};
        Fill(c,cursor,7);
        break;
    }
    case GestureSeparateCups:
        Cup(c,16,41,0);Cup(c,48,41,0);
        Arrow(c,28,13,5,13,3.8f,9);
        Arrow(c,36,13,59,13,3.8f,9);
        break;
    case GestureTwoHands: {
        POINT left[]={Pt(c,8,52),Pt(c,16,20),Pt(c,28,5),Pt(c,32,11),
                      Pt(c,27,30),Pt(c,29,48),Pt(c,18,57)};
        POINT right[]={Pt(c,56,52),Pt(c,48,20),Pt(c,36,5),Pt(c,32,11),
                       Pt(c,37,30),Pt(c,35,48),Pt(c,46,57)};
        Fill(c,left,7);
        Fill(c,right,7);
        break;
    }
    case GestureApproach:
        Arrow(c,5,32,30,32,3.2f,8.5f);
        Circle(c,47,32,10,2.8f,false);
        Circle(c,47,32,2.5f,1.0f,true);
        break;
    case GestureFlip:
        RRect(c,24,19,40,47,4,2.6f,false);
        Arrow(c,8,13,56,13,2.8f,7);
        Arrow(c,56,51,8,51,2.8f,7);
        break;
    default:
        break;
    }
}

// Scale the antialiased native key mask. Gather integer texels only once,
// when a controller profile or a caption actually changes.
inline bool Rasterize(int action, int profile, int width, int height,
                      std::vector<unsigned char>& mask) {
    mask.clear();
    if(width<=0 || !IconWidth(action,profile,height))return false;
    int k=Key(action,profile);
    if(k>=0){
        const char* img=coverage[k];
        int stride=int(strlen(img))/keyHeight;
        mask.resize(size_t(width)*height);
        for(int y=0;y<height;++y)for(int x=0;x<width;++x){
            int u=(2*x+1)*stride/(2*width),v=(2*y+1)*keyHeight/(2*height);
            int nibble=img[v*stride+u];
            mask[size_t(y)*width+x]=BYTE(17*(nibble>='a'?nibble-'a'+10:nibble-'0'));
        }
        return true;
    }
    const int supersample=3;
    const int sw=width*supersample,sh=height*supersample;
    BITMAPINFO info={};
    info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth=sw;
    info.bmiHeader.biHeight=-sh;
    info.bmiHeader.biPlanes=1;
    info.bmiHeader.biBitCount=32;
    info.bmiHeader.biCompression=BI_RGB;
    HDC dc=CreateCompatibleDC(nullptr);
    if(!dc)return false;
    void* bits=nullptr;
    HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
    if(!bitmap || !bits) {
        if(bitmap)DeleteObject(bitmap);
        DeleteDC(dc);
        return false;
    }
    HGDIOBJ old=SelectObject(dc,bitmap);
    memset(bits,0,size_t(sw)*size_t(sh)*4u);
    Canvas c={dc,(sw-sh)/2,0,sh,float(sh)/64.f,64};
    Gesture(c,action);
    GdiFlush();
    mask.resize(size_t(width)*size_t(height));
    const BYTE* source=static_cast<const BYTE*>(bits);
    for(int y=0;y<height;y++) {
        for(int x=0;x<width;x++) {
            unsigned sum=0;
            for(int yy=0;yy<supersample;yy++) {
                const BYTE* row=source+(size_t(y*supersample+yy)*size_t(sw)+size_t(x*supersample))*4u;
                for(int xx=0;xx<supersample;xx++)
                    sum+=row[size_t(xx)*4u]; // white GDI pixels are equal in B/G/R
            }
            mask[size_t(y)*size_t(width)+size_t(x)]=
                static_cast<unsigned char>((sum+4u)/9u);
        }
    }
    SelectObject(dc,old);
    DeleteObject(bitmap);
    DeleteDC(dc);
    return true;
}
} // namespace VrButtonArt
