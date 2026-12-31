#pragma once
// Offline regression for room UI laid flat on the table. No renderer, device or clock.
#include <cassert>
#include <cmath>
#include <cstdio>
#include "spatial_ui.h"

namespace desk_hits_regression {
constexpr double kPi=3.1415926535897932384626433832795;
constexpr double kUvTol=2e-4;
constexpr double kPointTol=5e-4;
constexpr double kAnchorTol=2e-5;

struct DVec {
    double x,y,z;
};
inline DVec operator+(DVec a,DVec b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
inline DVec operator-(DVec a,DVec b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
inline DVec operator*(DVec a,double s){return {a.x*s,a.y*s,a.z*s};}
inline double dot(DVec a,DVec b){return a.x*b.x+a.y*b.y+a.z*b.z;}
inline DVec cross(DVec a,DVec b){
    return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
}
inline DVec normalized(DVec v){return v*(1/std::sqrt(dot(v,v)));}
inline DVec asDouble(RoomPoint v){return {v.x,v.y,v.z};}
inline RoomPoint asRoom(DVec v){return {(float)v.x,(float)v.y,(float)v.z};}
inline bool closeTo(double actual,double expected,double tolerance){
    return std::fabs(actual-expected)<=tolerance;
}
inline bool closeTo(DVec actual,DVec expected,double tolerance){
    return closeTo(actual.x,expected.x,tolerance) &&
           closeTo(actual.y,expected.y,tolerance) &&
           closeTo(actual.z,expected.z,tolerance);
}
inline bool closeTo(RoomPoint actual,DVec expected,double tolerance){
    return closeTo(actual.x,expected.x,tolerance) &&
           closeTo(actual.y,expected.y,tolerance) &&
           closeTo(actual.z,expected.z,tolerance);
}

// Independent double-precision model, built from the fixture's heading/pitch and raw tile fields.
// It deliberately does not call Tile::plane, UiLayout::hit or UiHit::cast for an expected value.
struct DPlane {
    DVec center,right,up,normal;
};
inline DPlane modelPlane(RoomPoint anchorCenter,double heading,double pitch,
                         const Tile& tile,double aspect){
    assert(tile.active());
    assert(std::fabs((double)tile.yaw)<1e-6); // This fixture is a yaw-free plane.
    const DVec R{std::cos(heading),0,-std::sin(heading)};
    const DVec U{std::sin(heading)*std::sin(pitch),std::cos(pitch),
                 std::cos(heading)*std::sin(pitch)};
    const DVec B=cross(R,U);
    const double l=tile.l,t=tile.t,r=tile.r,b=tile.b,width=tile.width;
    const double halfSpan=.5*width/(r-l);
    const DVec axisX=R*halfSpan;                 // yaw is zero, so there is no cant into the table
    const DVec axisY=U*(halfSpan/aspect);
    const DVec mid=asDouble(anchorCenter)+R*(double)tile.x+U*(double)tile.y+B*(-(double)tile.z);
    const DVec center=mid+axisX*(1-l-r)+axisY*(t+b-1);
    return {center,axisX,axisY,cross(axisX,axisY)};
}
// Full-surface UV -> point on the plane. Values outside the tile still name a point on its extension.
inline DVec pointAt(const DPlane& p,double u,double v){
    return p.center+p.right*(2*u-1)+p.up*(1-2*v);
}
inline void uvAt(const DPlane& p,DVec point,double& u,double& v){
    const DVec delta=point-p.center;
    u=.5+.5*dot(delta,p.right)/dot(p.right,p.right);
    v=.5-.5*dot(delta,p.up)/dot(p.up,p.up);
}
inline DVec rotateAboutY(DVec v,double heading){
    return {v.x*std::cos(heading)+v.z*std::sin(heading),
            v.y,
            -v.x*std::sin(heading)+v.z*std::cos(heading)};
}
inline unsigned originalButtonAt(const UiLayout& ui,double u,double v){
    // The fixture has four disjoint, regular buttons; this reads only those original rectangles.
    for(unsigned i=0;i<ui.count;i++){
        const UiRect& b=ui.buttons[i];
        if(u>=b.l && u<b.r && v>=b.t && v<b.b)return b.id;
    }
    return 0;
}
inline void checkAnchorBasis(const RoomBoard& anchor,double heading,double pitch){
    assert(anchor.valid);
    const DVec r=asDouble(anchor.right),u=asDouble(anchor.up);
    const DVec expectedR{std::cos(heading),0,-std::sin(heading)};
    const DVec expectedU{std::sin(heading)*std::sin(pitch),std::cos(pitch),
                         std::cos(heading)*std::sin(pitch)};
    assert(closeTo(r,expectedR,kAnchorTol));
    assert(closeTo(u,expectedU,kAnchorTol));
    assert(closeTo(dot(r,r),1,kAnchorTol));
    assert(closeTo(dot(u,u),1,kAnchorTol));
    assert(closeTo(dot(r,u),0,kAnchorTol));
    assert(cross(r,u).y>0); // right x up is the UI-facing normal, and it faces upward.
}
inline DVec handStart(const DPlane& p,DVec target,double heading,int hand,
                      double lift,double sideways){
    const DVec normal=normalized(p.normal);
    const DVec right{std::cos(heading),0,-std::sin(heading)};
    // Hand 0 approaches from the local left, hand 1 from the local right, both above the plane.
    return target+normal*lift+right*(hand==0?-sideways:sideways);
}

// A real near-press through the pure fingertip sampler: hover, arm, then contact.
// Each hand gets its own Finger state. Expected id and UV come from the fixture/model.
inline void checkFingerPress(const RoomBoard& anchor,float aspect,const UiLayout& ui,
                             const DPlane& plane,DVec target,unsigned id,double u,double v){
    const DVec normal=normalized(plane.normal);
    auto tip=[&](double depth){return asRoom(target+normal*depth);};
    Finger finger;
    float gotU=0,gotV=0;
    bool inRange=false;
    bool tap=finger.sample(anchor,aspect,tip(.10f),100,gotU,gotV,inRange,ui.panels,&ui);
    assert(inRange && !tap);
    assert(closeTo((double)gotU,u,kUvTol) && closeTo((double)gotV,v,kUvTol));
    assert(!finger.onButton(id,tap,ui.panels));
    tap=finger.sample(anchor,aspect,tip(.026f),120,gotU,gotV,inRange,ui.panels,&ui);
    assert(inRange && !tap);
    assert(closeTo((double)gotU,u,kUvTol) && closeTo((double)gotV,v,kUvTol));
    assert(!finger.onButton(id,tap,ui.panels));
    tap=finger.sample(anchor,aspect,tip(.004f),140,gotU,gotV,inRange,ui.panels,&ui);
    assert(inRange && tap);
    assert(closeTo((double)gotU,u,kUvTol) && closeTo((double)gotV,v,kUvTol));
    assert(finger.onButton(id,tap,ui.panels)); // confirms the original id, not a synthetic one
}
inline void checkFingerMiss(const RoomBoard& anchor,float aspect,const UiLayout& ui,
                            const DPlane& plane,DVec target){
    const DVec normal=normalized(plane.normal);
    for(double depth:{.10,.026,.004}){
        Finger finger;
        float gotU=-1,gotV=-1;
        bool inRange=true;
        const bool tap=finger.sample(anchor,aspect,asRoom(target+normal*depth),100,
                                     gotU,gotV,inRange,ui.panels,&ui);
        assert(!inRange && !tap);
        assert(!finger.onButton(0,tap,ui.panels));
    }
}
inline void checkRayMiss(const RoomBoard& anchor,float aspect,const UiLayout& ui,
                         const DPlane& plane,DVec target,double heading,int hand){
    const DVec start=handStart(plane,target,heading,hand,.18,.055);
    const DVec direction=normalized(target-start);
    UiHit hit;
    const bool got=hit.cast(ui,anchor,aspect,asRoom(start),asRoom(direction));
    assert(!got && hit.id==0);
}
} // namespace desk_hits_regression

static void testDeskHits(){
    using namespace desk_hits_regression;
    UiLayout ui={};
    // Original, disjoint regular buttons. No arrange(): panels below are intentionally hand-built.
    ui.add(.08f,.56f,.38f,.68f,101);
    ui.add(.60f,.57f,.92f,.72f,207);
    ui.add(.18f,.80f,.44f,.95f,350);
    ui.add(.63f,.79f,.89f,.94f,489);
    assert(ui.count==4);
    ui.panels[0]={0,.5f,1,1, 0,0,0,.84f,0}; // only live panel: lower-half UV crop, level, no yaw
    assert(ui.activeCount()==1);
    for(int i=1;i<tileCount;i++)assert(!ui.panels[i].active());
    const Tile tile=ui.panels[0];
    assert(closeTo((double)tile.yaw,0,1e-6));
    for(unsigned i=0;i<ui.count;i++){
        assert(!ui.card[i]);
        assert(ui.buttons[i].l>=tile.l && ui.buttons[i].r<=tile.r);
        assert(ui.buttons[i].t>=tile.t && ui.buttons[i].b<=tile.b);
    }

    RoomBoard anchor={true,{.07f,.76f,-.46f},{1,0,0},{0,1,0}};
    const DVec pivot=asDouble(anchor.center);
    const float aspects[]={16.f/9.f,4.f/3.f};
    const float headings[]={0.f,.63f,-1.07f,(float)(kPi/2),2.45f};
    const float pitches[]={-(float)(kPi/2),-1.35f};
    const double inside[3][2]={{.5,.5},{.28,.30},{.72,.72}}; // centre and two off-centre interior UVs
    const double blank[][2]={{.49f,.59f},{.535f,.88f},{.035f,.975f}}; // inside tile, far from every button
    const double outside[][2]={{.5f,.25f},{.5f,.495f},{-.04f,.72f},{1.04f,.8f}}; // outside the UV crop
    int rayHits=0,presses=0,misses=0;

    for(int pi=0;pi<2;pi++){
        const float pitch=pitches[pi];
        const bool flat=pi==0;
        for(float af:aspects){
            const double aspect=(double)af;
            const DPlane base=modelPlane(anchor.center,0,(double)pitch,tile,aspect);
            for(float hf:headings){
                const double heading=(double)hf;
                anchor.orient(hf,pitch);
                checkAnchorBasis(anchor,heading,(double)pitch);
                if(flat){
                    const DVec r=asDouble(anchor.right),u=asDouble(anchor.up);
                    assert(std::fabs((double)anchor.up.y)<1e-5); // completely flat
                    assert(std::fabs((double)anchor.right.y)<1e-6);
                    assert(cross(r,u).y>1.0-1e-5);              // front normal points straight up
                }
                const DPlane plane=modelPlane(anchor.center,heading,(double)pitch,tile,aspect);

                for(unsigned bi=0;bi<ui.count;bi++){
                    const UiRect& button=ui.buttons[bi];
                    for(const auto& frac:inside){
                        const double u=(double)button.l+((double)button.r-(double)button.l)*frac[0];
                        const double v=(double)button.t+((double)button.b-(double)button.t)*frac[1];
                        assert(u>tile.l && u<tile.r && v>tile.t && v<tile.b);
                        assert(originalButtonAt(ui,u,v)==button.id);
                        const DVec target=pointAt(plane,u,v);
                        const DVec turnedTarget=rotateAboutY(pointAt(base,u,v)-pivot,heading)+pivot;
                        assert(closeTo(target,turnedTarget,1e-4));
                        for(int hand=0;hand<2;hand++){
                            // Ray from above, offset toward one hand, aimed at this original button point.
                            const DVec start=handStart(plane,target,heading,hand,.18,.055);
                            const DVec direction=normalized(target-start);
                            const RoomPoint rayStart=asRoom(start),rayDir=asRoom(direction);
                            const DVec s=asDouble(rayStart),d=asDouble(rayDir);
                            const double denom=dot(d,plane.normal);
                            assert(denom<-.001);
                            const double distance=dot(plane.center-s,plane.normal)/denom;
                            assert(distance>.005 && distance<1.8);
                            const DVec expectedPoint=s+d*distance;
                            double expectedU=0,expectedV=0;
                            uvAt(plane,expectedPoint,expectedU,expectedV);
                            assert(closeTo(expectedU,u,1e-3) && closeTo(expectedV,v,1e-3));

                            UiHit hit;
                            const bool got=hit.cast(ui,anchor,af,rayStart,rayDir);
                            assert(got);
                            assert(hit.id==button.id); // original id survives the projected hit
                            assert(closeTo((double)hit.u,u,kUvTol) && closeTo((double)hit.v,v,kUvTol));
                            assert(closeTo((double)hit.u,expectedU,kUvTol) &&
                                   closeTo((double)hit.v,expectedV,kUvTol));
                            assert(closeTo(hit.point,expectedPoint,kPointTol));
                            assert(closeTo((double)hit.d,distance,kPointTol));
                            // The same button point, turned horizontally, has the rotated world position.
                            const DVec rotated=rotateAboutY(pointAt(base,u,v)-pivot,heading)+pivot;
                            assert(closeTo(hit.point,rotated,kPointTol));
                            ++rayHits;

                            // Fingertip pressing near the table agrees with the ray about id and UV.
                            checkFingerPress(anchor,af,ui,plane,target,button.id,u,v);
                            ++presses;
                        }
                    }
                }

                for(const auto& uv:blank){
                    const double u=uv[0],v=uv[1];
                    assert(u>tile.l && u<tile.r && v>tile.t && v<tile.b);
                    assert(originalButtonAt(ui,u,v)==0);
                    const DVec target=pointAt(plane,u,v);
                    for(int hand=0;hand<2;hand++){
                        checkRayMiss(anchor,af,ui,plane,target,heading,hand);
                        ++misses;
                    }
                    checkFingerMiss(anchor,af,ui,plane,target);
                }
                for(const auto& uv:outside){
                    const double u=uv[0],v=uv[1];
                    assert(!(u>=tile.l && u<tile.r && v>=tile.t && v<tile.b));
                    const DVec target=pointAt(plane,u,v);
                    for(int hand=0;hand<2;hand++){
                        checkRayMiss(anchor,af,ui,plane,target,heading,hand);
                        ++misses;
                    }
                    checkFingerMiss(anchor,af,ui,plane,target);
                }
            }
        }
    }
    printf("PASS desk hits: %d L/R rays and %d L/R near presses keep original ids and UV; "
           "%d blank/outside rays miss\n",rayHits,presses,misses);
    puts("PASS desk hits: 16:9 and 4:3, turned headings, flat -pi/2 and -1.35 rad anchors, cropped UV");
}
