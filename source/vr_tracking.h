#pragma once
#include "vr_preferences.h"
#include <cmath>
#include <openxr/openxr.h>

// Filter the source pose once, before deriving the beam, the hand mesh,
// tool contacts and the shared game camera. Large movements are 1:1.
struct VrFilter {
    XrTime last=0;
    XrPosef anchor={};
    int previous=-1;
    static bool normalise(XrQuaternionf& q){
        float n=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;
        if(!(n>.25f && n<4.f))return false;
        float s=1.f/sqrtf(n);q={q.x*s,q.y*s,q.z*s,q.w*s};return true;
    }
    bool apply(XrPosef& pose,XrTime stamp,int level,bool hmd=false){
        auto& p=pose.position;auto& q=pose.orientation;
        if(!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) || !normalise(q)){
            last=0;return false;
        }
        const auto& pos=anchor.position;auto rot=anchor.orientation;
        if(level>0 && level<=3 && previous==level && last>0 && stamp>last && stamp-last<100000000){
            float dt=float(stamp-last)*1.e-9f;
            const float hand[]={0,.024f,.048f,.076f},head[]={0,.008f,.015f,.023f};
            float low=1.f-expf(-dt/(hmd?head[level]:hand[level]));
            auto weight=[&](float delta,float stop){
                float t=fmaxf(0,fminf(1,(delta/stop-.20f)*1.25f));
                return low+(1.f-low)*t*t*(3.f-2.f*t);
            };
            float x=p.x-pos.x,y=p.y-pos.y,z=p.z-pos.z;
            float a=weight(sqrtf(x*x+y*y+z*z),hmd?.0027f:.009f);
            p={pos.x+x*a,pos.y+y*a,pos.z+z*a};
            if(q.x*rot.x+q.y*rot.y+q.z*rot.z+q.w*rot.w<0)
                rot={-rot.x,-rot.y,-rot.z,-rot.w};
            x=q.x-rot.x;y=q.y-rot.y;z=q.z-rot.z;float w=q.w-rot.w;
            // Chord distance avoids acos precision loss below 0.05 degrees.
            float b=weight(sqrtf(x*x+y*y+z*z+w*w),hmd?.0035f:.014f);
            q={rot.x+x*b,rot.y+y*b,rot.z+z*b,rot.w+w*b};
            normalise(q);
        }
        last=stamp;previous=level;anchor=pose;return true;
    }
};
struct VrTracking {
    VrFilter head,hand[2];
    int profiles[2]={};
    LONG center=0;
    void reset(){head.last=hand[0].last=hand[1].last=0;}
    void recenter(LONG serial){if(center!=serial){center=serial;reset();}}
    void profile(int h,const char* path){
        int id=strstr(path,"/index_controller")?2:
               strstr(path,"/touch_controller") || strstr(path,"/touch_pro_controller") ||
               strstr(path,"/touch_plus_controller")?3:
               strstr(path,"/vive_controller")?4:strstr(path,"/motion_controller")?5:
               strstr(path,"/simple_controller")?6:strstr(path,"/frame_controller")?1:0;
        if(profiles[h]!=id)hand[h].last=0;
        profiles[h]=id;
    }
    int selected(bool frame,int pointer)const{
        if(frame)return 1;
        int h=pointer==0?0:1;
        return profiles[h]?profiles[h]:profiles[1-h];
    }
};
static VrTracking vrTracking;
