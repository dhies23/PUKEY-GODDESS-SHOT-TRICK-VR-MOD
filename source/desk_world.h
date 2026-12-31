#pragma once
#include "desk_glass.h"

// APlayerController::HiddenPrimitiveComponents is a per-view weak list.
// Borrow an empty list only over synchronous Draw, restoring it before
// returning to the game. Do not touch actor visibility, focus or collision.
struct DeskWorld {
    struct Weak { DWORD index,serial; };
    struct Hidden { Weak* data; int n,cap; };
    Hidden* owner;
    Hidden prior;
    Weak weak[5];
    FVec3 world[5];
    DeskGlassFrame f;
    void prepare(SpatialControl* room,const GlassRoster& roster,DWORD hot,bool keepSelected,DWORD carried,DWORD broken=0){
        if(!room || !roster.n)return;
        __try{
            auto base=(BYTE*)g_base;
            auto names=(BYTE**)(base+g_build->names);
            auto ref=g_viewOwner.index?g_viewOwner:g_cursorOwner;
            auto entry=liveEntry(base,*g_build,ref.index);
            if(!entry || !ref.index || *(DWORD*)(entry+16)!=ref.serial)return;
            auto pc=*(BYTE**)(entry+8);
            auto cls=*(BYTE**)(pc+16);
            for(int j=0;j<12 && cls && !namedWidget(names,cls,"PlayerController");j++)
                cls=*(BYTE**)(cls+0x40);
            if(!namedWidget(names,cls,"PlayerController"))return;
            int off=targetProperty(names,cls,"HiddenPrimitiveComponents",16);
            if(off<0 || targetProperty(names,cls,"HiddenActors",16)+16!=off)return;
            auto list=(Hidden*)(pc+off);
            if(list->n || list->cap<0 || list->cap>1024 || (list->cap && !list->data))return;
            unsigned hidden=0;
            for(unsigned i=0;i<roster.n && hidden<_countof(weak);i++){
                DWORD id=roster.id[i];
                auto obj=liveEntry(base,*g_build,id-1);
                if(!obj)continue;
                auto actor=*(BYTE**)(obj+8);
                BYTE* part=nullptr;
                FVec3 c;
                if(!targetCenter(base,*g_build,id,false,c,&part) || !part)continue;
                bool replaced=(carried && id==carried) || (broken && id==broken);
                if(!replaced && !keepSelected && *(BYTE**)(actor+0x2f0))continue;
                // The native flipbook rises and bounces well outside its
                // resting bounds on entry. Replace it throughout that motion.
                if(!replaced && (fabs(c.X)>62 || c.Y>-110 || c.Y<-182 || c.Z<97 || c.Z>182))continue;
                const auto key=*(DWORD*)(part+12);
                auto item=liveEntry(base,*g_build,key);
                if(!item || !key || !*(DWORD*)(item+16))continue;
                weak[hidden++]={key,*(DWORD*)(item+16)};
                // Hide the selected native sprite even while it leaves the desk.
                // A broken cup keeps its gameplay collider for the native acknowledgement.
                if(replaced)continue;
                world[f.count]=c;
                f.id[f.count++]=id;
            }
            if(!hidden)return;
            f.hot=hot;
            if(!deskGlassBus(room)->available(GetTickCount()))return;
            prior=*list;owner=list;
            *list={weak,int(hidden),5};
        }__except(EXCEPTION_EXECUTE_HANDLER){f.count=0;}
    }
    void finish(SpatialControl* room,const FamCamera& camera){
        if(owner && owner->data==weak)*owner=prior;
        if(!room)return;
        if(!camera.valid || camera.units<10 || camera.units>1000)f.count=0;
        if(f.count){
            auto x=toGame({1,0,0},camera.rot),y=toGame({0,1,0},camera.rot),z=toGame({0,0,1},camera.rot);
            f.up={float(x.Z),float(y.Z),float(z.Z)};
            f.right={float(x.X),float(y.X),float(z.X)};
            // Match the 9.85 uu illustrated mouth while grounding the solid foot.
            f.scale=float(9.85/(.051*camera.units));
            for(unsigned i=0;i<f.count;i++){
                auto c=world[i];
                c.Z+=120.1-127.2+f.scale*.04*camera.units;
                auto axis=[&](FVec3 v){return float(((c.X-camera.pos.X)*v.X+(c.Y-camera.pos.Y)*v.Y+
                                                    (c.Z-camera.pos.Z)*v.Z)/camera.units);};
                f.point[i]={axis(x),axis(y),axis(z)};
            }
        }
        f.seat=seatHome();
        deskGlassBus(room)->send(f,GetTickCount64());
        static unsigned last=0;
        if(last!=f.count){
            last=f.count;
            logf("[desk-glass] active=%u head=%.3f,%.3f,%.3f world=%.1f,%.1f,%.1f scale=%.3f",f.count,
                 f.point[0].x,f.point[0].y,f.point[0].z,world[0].X,world[0].Y,world[0].Z,f.scale);
        }
    }
};

