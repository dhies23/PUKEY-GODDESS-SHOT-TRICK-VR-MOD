#pragma once
#include <windows.h>
#include <cmath>
#include <cwchar>

// An absent or invalid profile means the first-run guide is still due.
// A manual fit has eyeCm=0. Never pass an estimated height off as a measurement.
struct VrFit {
    enum { Seated=1, Standing=2 };
    int posture=0,bodyCm=175,eyeCm=0;
    bool valid()const{
        return (posture==Seated || posture==Standing) && bodyCm>=120 && bodyCm<=220 &&
               (!eyeCm || (eyeCm>=60 && eyeCm<=225));
    }
    bool operator==(const VrFit& b)const{
        return posture==b.posture && bodyCm==b.bodyCm && eyeCm==b.eyeCm;
    }
    static VrFit read(const wchar_t* file){
        wchar_t line[48]={},extra=0;VrFit result;
        DWORD n=GetPrivateProfileStringW(L"VR",L"CalibrationV1",L"",line,_countof(line),file);
        if(!n || n>=_countof(line)-1 || swscanf_s(line,L"%1d,%3d,%3d%c",
            &result.posture,&result.bodyCm,&result.eyeCm,&extra,1u)!=3 || !result.valid())return {};
        return result;
    }
    bool write(const wchar_t* file)const{
        if(!valid())return false;
        wchar_t value[48]={};
        swprintf_s(value,L"%d,%d,%d",posture,bodyCm,eyeCm);
        return WritePrivateProfileStringW(L"VR",L"CalibrationV1",value,file)!=0;
    }
    static int even(float cm,int lo,int hi){
        int value=2*int(roundf(cm*.5f));
        return value<lo?lo:value>hi?hi:value;
    }
    struct Offsets { int view,seat,reach; };
    Offsets propose()const{
        // The level already puts the viewer in front of the table. Suggest
        // small deltas from that rig, never an absolute floor translation.
        bool seated=posture==Seated;
        int stature=bodyCm-175;
        float eyeDelta=eyeCm?float(eyeCm-(seated?120:165)):stature*(seated?.50f:1.f);
        return {even(seated?float(stature):eyeDelta,-40,40),
                even(seated?eyeDelta:8.f+eyeDelta*.5f,-14,14),
                even(stature*.20f-(seated?0.f:4.f),-10,6)};
    }
};

// Measure floor-relative HMD height over a continuous, level, tracked
// interval. An OpenXR LOCAL origin does not establish a physical floor.
struct VrEyeSample {
    enum Phase { Idle, Measuring, HoldStill, Lost, NoFloor, Mismatch, TimedOut, Manual, Ready };
    Phase phase=Idle;
    int progress=0,count=0;
    ULONGLONG started=0,since=0,last=0;
    float origin[3]={};
    double sum=0.;
    bool busy()const{return phase==Measuring || phase==HoldStill || phase==Lost;}
    void restart(ULONGLONG now){
        *this={};started=now;phase=Measuring;
    }
    void clearWindow(Phase why){
        phase=why;count=progress=0;sum=0.;since=last=0;
    }
    int sample(ULONGLONG now,bool floor,bool tracked,bool level,const float* p,const VrFit& fit){
        if(!busy())return 0;
        if(!floor){clearWindow(NoFloor);return 0;}
        if(now-started>6500){clearWindow(TimedOut);return 0;}
        if(!tracked || !p || !std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2]) ||
           p[1]<.60f || p[1]>2.25f){clearWindow(Lost);return 0;}
        if(!level){clearWindow(HoldStill);return 0;}
        if(count){
            if(now==last)return 0;
            float x=p[0]-origin[0],y=p[1]-origin[1],z=p[2]-origin[2];
            if(now-last>150 || x*x+y*y+z*z>.035f*.035f)clearWindow(HoldStill);
        }
        if(!count){
            for(int j=0;j<3;j++)origin[j]=p[j];
            since=now;
        }
        last=now;sum+=p[1];++count;
        if(count>=4)phase=Measuring;
        // Render ten progress increments, avoiding a texture upload every frame.
        progress=int((now-since)/100);
        if(progress>9)progress=9;
        if(now-since<1000 || count<12)return 0;
        int cm=int(round(sum*100./count));
        int estimate=fit.posture==VrFit::Seated?120+(fit.bodyCm-175)/2:fit.bodyCm-10;
        if(cm>fit.bodyCm+3 || abs(cm-estimate)>(fit.posture==VrFit::Seated?30:20)){
            clearWindow(Mismatch);return 0;
        }
        progress=10;phase=Ready;
        return cm;
    }
};
