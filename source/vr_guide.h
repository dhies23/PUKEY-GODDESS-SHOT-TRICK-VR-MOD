#pragma once
// Illustrated controller sheets. The settings tab shares the game artwork and text helpers.
#ifndef PVR_VR_GUIDE_H
#define PVR_VR_GUIDE_H

#include "pvr_paths.h"
#include <windows.h>
#include <gdiplus.h>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <map>
#include <mutex>
#include <string>

#ifdef _MSC_VER
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#endif

namespace VrGuide {
namespace detail {

using Gdiplus::ARGB;
using Gdiplus::Bitmap;
using Gdiplus::Brush;
using Gdiplus::Color;
using Gdiplus::FontFamily;
using Gdiplus::FontStyleBold;
using Gdiplus::Graphics;
using Gdiplus::GraphicsPath;
using Gdiplus::GraphicsState;
using Gdiplus::ImageAttributes;
using Gdiplus::LinearGradientBrush;
using Gdiplus::Matrix;
using Gdiplus::MatrixOrderAppend;
using Gdiplus::PathGradientBrush;
using Gdiplus::Pen;
using Gdiplus::PointF;
using Gdiplus::RectF;
using Gdiplus::SolidBrush;
using Gdiplus::StringFormat;
using Gdiplus::StringFormatFlags;
using Gdiplus::StringFormatFlagsMeasureTrailingSpaces;
using Gdiplus::StringFormatFlagsNoClip;
using Gdiplus::StringFormatFlagsNoWrap;
using Gdiplus::StringAlignment;
using Gdiplus::StringAlignmentCenter;
using Gdiplus::StringAlignmentFar;
using Gdiplus::StringAlignmentNear;

constexpr int kSize = 1024;
constexpr float kPi = 3.14159265358979323846f;

constexpr ARGB MakeArgb(unsigned a, unsigned r, unsigned g, unsigned b) {
    return (ARGB)((a << 24) | (r << 16) | (g << 8) | b);
}

constexpr ARGB kBgTop      = MakeArgb(255, 23, 13, 32);
constexpr ARGB kBgBottom   = MakeArgb(255, 11, 7, 18);
constexpr ARGB kBgGlow     = MakeArgb(255, 62, 20, 57);
constexpr ARGB kBgOuter    = MakeArgb(255, 15, 9, 23);
constexpr ARGB kInk        = MakeArgb(255, 10, 6, 16);
constexpr ARGB kInkSoft    = MakeArgb(255, 18, 10, 27);
constexpr ARGB kCream      = MakeArgb(255, 255, 246, 235);
constexpr ARGB kCreamDim   = MakeArgb(255, 228, 207, 222);
constexpr ARGB kMist       = MakeArgb(255, 202, 177, 199);
constexpr ARGB kMuted      = MakeArgb(255, 157, 124, 155);
constexpr ARGB kGold       = MakeArgb(255, 220, 172, 103);
constexpr ARGB kGoldDim    = MakeArgb(255, 137, 97, 74);
constexpr ARGB kRose       = MakeArgb(255, 255, 43, 126);
constexpr ARGB kRoseHot    = MakeArgb(255, 255, 105, 172);
constexpr ARGB kRoseDeep   = MakeArgb(255, 185, 23, 92);
constexpr ARGB kRoseDark   = MakeArgb(255, 104, 24, 67);
constexpr ARGB kPlum       = MakeArgb(255, 64, 28, 66);
constexpr ARGB kPanel      = MakeArgb(255, 27, 16, 39);
constexpr ARGB kPanelHi    = MakeArgb(255, 35, 18, 49);
constexpr ARGB kFrameLine  = MakeArgb(255, 102, 43, 78);
constexpr ARGB kFrameSoft  = MakeArgb(255, 58, 30, 53);

inline int ClampInt(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

inline float ClampF(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

inline Color C(ARGB argb) { return Color(argb); }

inline void AddRoundRect(GraphicsPath& path, const RectF& r, float radius) {
    float d = radius * 2.f;
    if (d > r.Width) d = r.Width;
    if (d > r.Height) d = r.Height;
    if (d < 0.f) d = 0.f;
    if (d <= 0.f) {
        path.AddRectangle(r);
        return;
    }
    path.AddArc(r.X, r.Y, d, d, 180.f, 90.f);
    path.AddArc(r.X + r.Width - d, r.Y, d, d, 270.f, 90.f);
    path.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0.f, 90.f);
    path.AddArc(r.X, r.Y + r.Height - d, d, d, 90.f, 90.f);
    path.CloseFigure();
}

inline void FillRound(Graphics& g, const RectF& r, float radius, ARGB fill,
                      ARGB border = 0, float borderW = 0.f) {
    GraphicsPath p;
    AddRoundRect(p, r, radius);
    SolidBrush b(C(fill));
    g.FillPath(&b, &p);
    if (borderW > 0.f && (border >> 24)) {
        Pen pen(C(border), borderW);
        g.DrawPath(&pen, &p);
    }
}

inline void FillCircle(Graphics& g, float x, float y, float r, ARGB fill,
                       ARGB border = 0, float borderW = 0.f) {
    SolidBrush b(C(fill));
    g.FillEllipse(&b, x - r, y - r, r * 2.f, r * 2.f);
    if (borderW > 0.f && (border >> 24)) {
        Pen pen(C(border), borderW);
        g.DrawEllipse(&pen, x - r, y - r, r * 2.f, r * 2.f);
    }
}

inline void DrawLine(Graphics& g, float x1, float y1, float x2, float y2,
                     ARGB col, float width) {
    Pen pen(C(col), width);
    g.DrawLine(&pen, x1, y1, x2, y2);
}

// ---------- GDI+ lifetime and original artwork ----------

struct GdipStart {
    ULONG_PTR token = 0;
    GdipStart() {
        Gdiplus::GdiplusStartupInput input;
        Gdiplus::GdiplusStartup(&token, &input, nullptr);
    }
};

inline void EnsureGdiplus() {
    static GdipStart start;
    (void)start;
}

inline FontFamily& UiFamily() {
    static FontFamily* family = []() -> FontFamily* {
        static const wchar_t* names[] = {
            L"Microsoft YaHei UI", L"Microsoft YaHei", L"SimHei", L"Segoe UI"
        };
        for (int i = 0; i < 4; ++i) {
            FontFamily* f = new FontFamily(names[i]);
            if (f && f->GetLastStatus() == Gdiplus::Ok && f->IsAvailable()) return f;
            delete f;
        }
        return new FontFamily(L"Microsoft YaHei UI");
    }();
    return *family;
}

inline Bitmap* Original(const wchar_t* name) {
    std::wstring path=pvr_root()+L"\\art\\originals\\"+name;
    Bitmap* b=new Bitmap(path.c_str());
    if(b->GetLastStatus()==Gdiplus::Ok)return b;
    delete b;
    return nullptr;
}

// The sheet's artwork is scaled by GDI+ on the CPU. HighQualityBilinear of a
// 1918x533 PNG cost ~43 ms per paint on the hot path, and the ten row/button
// skins another ~39 ms, although their destination rectangles never change.
// Scale each source once into a destination-sized bitmap and blit it 1:1.
// The map is process-lifetime: callers only ever read the returned Bitmap.
inline int& ArtBuildCount() { static int n = 0; return n; }

inline Bitmap* ArtFit(const wchar_t* name, float width, float height) {
    if (!name || !*name || !(width >= 1.f) || !(height >= 1.f)) return nullptr;
    const int w = int(width + .5f), h = int(height + .5f);
    std::wstring key = std::wstring(name) + L"|" + std::to_wstring(w) + L"x" + std::to_wstring(h);
    static std::mutex guard;
    static std::map<std::wstring, Bitmap*> cache;
    std::lock_guard<std::mutex> lock(guard);
    auto found = cache.find(key);
    if (found != cache.end()) return found->second;
    ++ArtBuildCount();
    Bitmap* src = Original(name);
    if (!src) return cache[key] = nullptr;
    if (w == int(src->GetWidth()) && h == int(src->GetHeight())) {
        cache[key] = src;
        return src;
    }
    Bitmap* dst = new Bitmap(w, h, PixelFormat32bppPARGB);
    bool ok = dst && dst->GetLastStatus() == Gdiplus::Ok;
    if (ok) {
        Graphics g(dst);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBilinear);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        g.Clear(C(0));
        ok = g.DrawImage(src, 0, 0, w, h) == Gdiplus::Ok;
        g.Flush();
    }
    delete src;
    if (!ok) { delete dst; dst = nullptr; }
    cache[key] = dst;
    return dst;
}

// Guide sheets are 1536x1536 PNGs drawn into a 1024x1024 quad. Re-reading
// and resampling one on every repaint stalled the render thread when a
// controller profile changed.
inline Bitmap* GuideSheet(int profile) {
    profile = ClampInt(profile, 0, 6);
    static std::mutex guard;
    static Bitmap* cache[7] = {};
    static bool tried[7] = {};
    std::lock_guard<std::mutex> lock(guard);
    if (tried[profile]) return cache[profile];
    tried[profile] = true;
    const std::wstring dir = pvr_root() + L"\\art\\guides\\";
    for (int id : { profile, 0 }) {
        const std::wstring path = dir + std::to_wstring(id) + L".png";
        Bitmap* src = new Bitmap(path.c_str());
        if (src->GetLastStatus() == Gdiplus::Ok) {
            // Source sheets are 1536x1536. Scale once to the 1024x1024 quad
            // instead of resampling them on every controller-profile repaint.
            Bitmap* sheet = new Bitmap(kSize, kSize, PixelFormat32bppPARGB);
            bool ok = sheet && sheet->GetLastStatus() == Gdiplus::Ok;
            if (ok) {
                Graphics g(sheet);
                g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
                g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
                g.Clear(C(kInk));
                ok = g.DrawImage(src, 0, 0, kSize, kSize) == Gdiplus::Ok;
                g.Flush();
            }
            delete src;
            if (ok) { cache[profile] = sheet; break; }
            delete sheet;
            if (!id) break;
            continue;
        }
        delete src;
        if (!id) break;
    }
    return cache[profile];
}
// ---------- Text ----------

enum TextAlign { AlignLeft = 0, AlignCenter = 1, AlignRight = 2 };

inline void DrawText(Graphics& g, const wchar_t* text, float x, float y, float size,
                     ARGB fill, ARGB stroke = 0, float strokeW = 0.f,
                     int align = AlignLeft, float maxW = 0.f, float shadow = 0.f) {
    if (!text || !*text) return;
    FontFamily& family = UiFamily();
    StringFormat fmt;
    fmt.SetFormatFlags(StringFormatFlagsNoWrap | StringFormatFlagsNoClip |
                       StringFormatFlagsMeasureTrailingSpaces);
    fmt.SetAlignment(StringAlignmentNear);
    fmt.SetLineAlignment(StringAlignmentNear);
    PointF origin(0.f, 0.f);
    GraphicsPath path;
    path.AddString(text, -1, &family, FontStyleBold, size, origin, &fmt);
    RectF b;
    path.GetBounds(&b);
    if (maxW > 0.f && b.Width > maxW && b.Width > .01f) {
        size = size * maxW / b.Width;
        path.Reset();
        path.AddString(text, -1, &family, FontStyleBold, size, origin, &fmt);
        path.GetBounds(&b);
    }
    if (b.Width <= 0.f || b.Height <= 0.f) return;

    float tx = x - b.X;
    if (align == AlignCenter) tx -= b.Width * .5f;
    else if (align == AlignRight) tx -= b.Width;
    float ty = y - b.Y - b.Height * .5f;
    Matrix move;
    move.Translate(tx, ty);
    path.Transform(&move);

    if (shadow > 0.f) {
        GraphicsPath* sh = path.Clone();
        if (sh) {
            Matrix sm;
            sm.Translate(0.f, shadow);
            sh->Transform(&sm);
            SolidBrush shadowBrush(C(MakeArgb(225, 7, 4, 12)));
            g.FillPath(&shadowBrush, sh);
            delete sh;
        }
    }
    if (strokeW > 0.f && (stroke >> 24)) {
        Pen pen(C(stroke), strokeW);
        pen.SetLineJoin(Gdiplus::LineJoinRound);
        g.DrawPath(&pen, &path);
    }
    SolidBrush brush(C(fill));
    g.FillPath(&brush, &path);
}

inline const wchar_t* DeviceName(int profile) {
    static const wchar_t* names[7] = {
        L"其他通用", L"STEAM FRAME", L"VALVE INDEX", L"QUEST TOUCH",
        L"VIVE WAND", L"WINDOWS MR", L"SIMPLE"
    };
    return names[ClampInt(profile, 0, 6)];
}

// The artwork is supplied by art/guide_art.py. The numeric id matches
// vrTracking.selected(). A missing specific sheet falls back to OpenXR.
inline void DrawGuide(Graphics& g,int profile) {
    g.Clear(C(kInk));
    if (Bitmap* sheet = GuideSheet(profile)) {
        if (g.DrawImage(sheet, 0, 0, kSize, kSize) == Gdiplus::Ok) return;
    }
    DrawText(g,L"手柄指南图片缺失",512.f,446.f,43.f,kCream,kInk,4.f,AlignCenter,850.f,2.f);
    DrawText(g,L"请检查 art/guides 文件夹",512.f,525.f,32.f,kCream,kInk,3.f,AlignCenter,850.f,1.f);
}

} // namespace detail
inline bool paint(BYTE* pixels,int pitch,int profile){
    using namespace detail;
    EnsureGdiplus();
    Bitmap bmp(kSize,kSize,pitch,PixelFormat32bppPARGB,pixels);
    if(bmp.GetLastStatus()!=Gdiplus::Ok)return false;
    Graphics g(&bmp);
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    DrawGuide(g,ClampInt(profile,0,6));
    g.Flush();
    return true;
}
} // namespace VrGuide
#endif
