#pragma once
#include "vr_comfort.h"
// Embedded after the UE types and the XR pose reader in pukevr.cpp.
// Only the live main-game widget establishes a seat. A choice or interaction
// page in exploration can advertise Match to the controller code as well.
static bool seatStage(ScreenKind raw,const UiLayout& ui,bool coin,bool seated){
    if(ui.exploring || ui.itemPage || ui.story)return false;
    if(raw==Match)return true;
    return seated && raw==Normal && (coin || ui.skill || ui.cardPage || ui.checkPage);
}

// Slate can run on a different thread. Hand it only the level XR reference
// of this seat, never the head-relative pose or an engine object.
static SRWLOCK seatLock=SRWLOCK_INIT;
static RoomBoard seatBoard={};
static RoomBoard seatHome(){
    AcquireSRWLockShared(&seatLock);
    auto copy=seatBoard;
    ReleaseSRWLockShared(&seatLock);
    return copy;
}
static void publishSeatHome(RoomBoard value){
    AcquireSRWLockExclusive(&seatLock);
    seatBoard=value;
    ReleaseSRWLockExclusive(&seatLock);
}

struct MatchSeat {
    bool active,anchored;
    LONG serial;
    RoomPoint origin;
    double neutralYaw;
    float stickYaw;
    PvrHeadFrame pose;
    FRot rotation;
    FVec3 shift;
    VrComfort comfort;
    FamCamera rendered;
    ULONGLONG tick;
    bool tracked;

    // Both eyes use one pose sample, even if OpenXR publishes between eyes.
    void begin(bool enabled,LONG center,ULONGLONG now){
        if(!enabled){
            if(active)publishSeatHome({});
            *this={};
            return;
        }
        if(!active || serial!=center)anchored=false;
        active=true;
        serial=center;
        tracked=false;
        rendered.valid=false;
        PvrHeadFrame next;
        PvrUeRotator head;
        if(!g_headView || !g_ap || !pvr_head_read(g_headView,&next) || !next.valid ||
           !(next.time_s>=now*.001-PVR_HEAD_STALE_S && next.time_s<=now*.001+.25) ||
           !pvr_quat_to_ue_rotator(next.q,&head) ||
           !_finite(next.p[0]) || !_finite(next.p[1]) || !_finite(next.p[2])){
            publishSeatHome({});
            return;
        }
        pose=next;
        comfort=VrComfort::read(g_headView);
        RoomPoint p={pose.p[0],pose.p[1],pose.p[2]};
        // The presenter reports (0,0,0) when the runtime has orientation
        // but no position. A tracked pose can also be the LOCAL origin.
        // Preserve rotation and ignore a spurious return from floor height.
        if(anchored && !p.x && !p.y && !p.z && dotRoom(origin,origin)>1.f){
            p=origin;
            pose.p[0]=p.x;pose.p[1]=p.y;pose.p[2]=p.z;
        }else if(anchored && !origin.x && !origin.y && !origin.z && dotRoom(p,p)>1.f){
            origin=p;
        }
        if(!anchored){
            origin=p;
            neutralYaw=head.yaw;
            stickYaw=g_turnYaw;
            anchored=true;
        }
        // XR -Z maps to UE -Y in this level. Translate in the level tracking
        // basis: looking left must never rotate a lean around the player's head.
        const double heading=g_turnYaw-stickYaw-neutralYaw;
        const double yaw=heading-90.;
        shift=toGame(p+origin*(-1),{0,yaw,0});
        // Keep the virtual horizon level with the tracked desk. Physical head pitch is unrestricted.
        rotation={fmax(-89.,fmin(89.,head.pitch)),
                  remainder(yaw+head.yaw,360.),head.roll};
        RoomBoard board={true,origin};
        board.orient(float(heading*.0174532925199433),0);
        // Moving the virtual eye up/back puts the felt down/forward in tracking
        // space. All labels, contact tests and cup centres use this same sample.
        board.center=origin+board.right.cross({0,1,0})*(-comfort.distanceM())+
                     RoomPoint{0,-comfort.heightM(),0};
        tick=now;tracked=true;
        publishSeatHome(board);
    }
    // The backing camera moves exactly as far as the tracked felt.
    // A zero trim keeps the original 44.9 cm eye height.
    FamCamera camera(double units)const{
        return {{shift.X*units,-100.+(comfort.distanceM()+shift.Y)*units,165.+(comfort.heightM()+shift.Z)*units},rotation,units,tracked};
    }
    bool fresh(ULONGLONG now,LONG center)const{
        return active && rendered.valid && serial==center && now-tick<120 &&
               pose.time_s>=now*.001-PVR_HEAD_STALE_S;
    }
};
static __declspec(thread) MatchSeat g_seat={};
