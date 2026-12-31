#include <windows.h>
#include <cassert>
#include <cstdio>
#include "fam_touch.h"

static void testPatReplay(FamMailbox* box, FamHands hands) {
    const RoomPoint head={0,-184,173};
    auto convert=[&](RoomPoint v){return head+RoomPoint{v.x,v.z,v.y}*100;};
    FamTouch gesture;
    auto draw=[&](ULONGLONG now) {
        FamHands snapshot={};
        bool enabled=box->read(snapshot,now);
        return gesture.update(enabled,head,snapshot,convert,now);
    };
    auto publish=[&](ULONGLONG time,unsigned tracked) {
        hands.tracked=tracked;
        box->send(hands,time);
        return draw(time);
    };

    // The same OpenXR pose may be consumed by several game frames.
    assert(publish(1000,1)==0);
    assert(draw(1032)==0 && draw(1048)==0);
    assert(publish(1050,1)==1);
    assert(publish(1060,3)==1);
    assert(publish(1080,2)==0);
    assert(publish(1092,2)==2);
    assert(publish(1094,0)==0);
    assert(publish(1100,2)==0);
    assert(publish(1132,2)==2);

    // Resume without a Draw during the gap: neither the latch nor the
    // enlarged keep volume may survive the tracking interval.
    assert(publish(1300,2)==0);
    assert(publish(1332,2)==2);
    hands.palm[1]={.17f,.20f,-.51f};
    assert(publish(1350,2)==2);
    assert(publish(1500,2)==0 && publish(1540,2)==0);
    assert(publish(1550,1)==0 && publish(1582,1)==1);
    assert(draw(1698)==0);
    assert(publish(1700,1)==0 && publish(1732,1)==1);

    // A brief genuine miss has a 75 ms grace period, measured from the
    // last fresh hit, not the last time the game polled its mailbox.
    assert(draw(1770)==1);
    hands.tip[0]={.24f,.20f,-.51f};
    assert(publish(1807,1)==1 && publish(1808,1)==0);
    hands.tip[0]={0,.20f,-.51f};
    assert(publish(1810,1)==0);
    hands.tip[0]={.24f,.20f,-.51f};
    assert(publish(1820,1)==0);
    hands.tip[0]={0,.20f,-.51f};
    assert(publish(1842,1)==0 && publish(1874,1)==1);
}

static void testPatRates(FamMailbox* box, FamHands hands) {
    const RoomPoint head={0,-184,173};
    auto convert=[&](RoomPoint v){return head+RoomPoint{v.x,v.z,v.y}*100;};
    for(int fps:{15,30,60,72,90,120,165,240})for(int hz:{60,72,90,120}){
        FamTouch gesture;
        int next=0,latest=0;
        for(int draw=0;draw<=fps;++draw){
            const int now=1000+draw*1000/fps;
            while(1000+next*1000/hz<=now){
                latest=1000+next++*1000/hz;
                box->send(hands,latest);
            }
            FamHands snapshot={};
            assert(box->read(snapshot,now));
            const unsigned expected=latest<1032?0u:3u;
            assert(gesture.update(true,head,snapshot,convert,now)==expected);
        }
    }
}

static void testClapReplay(){
    const RoomPoint head={0,-179,173};
    auto convert=[&](RoomPoint v){return head+RoomPoint{v.x,v.z,v.y}*100;};
    FamTouch gesture;
    FamHands hands={};
    hands.tracked=2;
    const RoomPoint target={.32f,0,-.23f}, nearTarget={.32f,0,-.08f};
    auto draw=[&](ULONGLONG now,bool enabled=true) {
        return gesture.update(enabled,head,hands,convert,now);
    };
    hands.tip[1]=target;
    assert(!draw(850) && !draw(950)); // fingertip only
    hands.palm[1]=nearTarget;
    assert(!draw(1000));
    hands.ageMs=95;
    assert(!draw(1095));
    hands.ageMs=0;
    assert(draw(1095)==4 && !gesture.feedback(4));
    for(int t=1195;t<=1695;t+=100)assert(draw(t)==4);
    hands.palm[1]=target;
    assert(draw(1744)==4 && draw(1745)==4);
    hands.ageMs=32;
    assert(draw(1777)==4);
    hands.ageMs=0;
    hands.palm[1]=nearTarget;
    assert(draw(1777)==4); // one brief contact followed by a miss
    hands.palm[1]=target;
    assert(draw(1780)==4 && draw(1811)==4 && draw(1812)==12);
    assert(gesture.feedback(12)==2 && gesture.feedback(4)==0);
    hands.palm[1]=nearTarget;
    assert(draw(1880)==12); // don't buzz again while hovering
    hands.palm[1]={};
    assert(draw(1955)==12 && !draw(1956));
    hands.palm[1]=target;
    assert(!draw(2000) && draw(2095)==4 && !draw(2220)); // stale sample
    assert(draw(2320)==4 && !draw(2321,false));
    assert(!draw(2330) && draw(2430)==4);
    hands.tracked=1;hands.palm[0]=target;
    assert(!draw(2440) && !draw(2450) && draw(2550)==4);
    hands.tracked=3;
    hands.tip[1]={0,.20f,-.56f};
    assert(draw(2580)==4 && draw(2612)==2 && gesture.feedback(2)==2);
    assert(!draw(2613,false));
}

static void testClapRates(){
    for(int degrees=0;degrees<360;degrees+=15){
        const float a=degrees*.01745329f;
        const RoomPoint forward={sinf(a),cosf(a),0},right={cosf(a),-sinf(a),0};
        const RoomPoint head=RoomPoint{0,-244,173}+forward*65;
        auto convert=[&](RoomPoint v){return head+(right*v.x+forward*v.z+RoomPoint{0,0,v.y})*100;};
        for(int fps:{15,30,60,72,90,120,165,240})for(unsigned tracked:{1u,2u,3u}){
            FamTouch gesture;
            FamHands hands={};
            hands.tracked=tracked;
            hands.palm[0]=hands.palm[1]={.32f,0,-.23f};
            int raised=0,contact=0;
            for(int frame=0;frame<=2*fps;++frame){
                const int now=1000+frame*1000/fps;
                if(!raised && now>=1095)raised=now;
                if(raised && now-raised>=650 && !contact)contact=now;
                const bool struck=contact && now-contact>=32;
                unsigned mask=gesture.update(true,head,hands,convert,now);
                assert(mask==(struck?12u:raised?4u:0u));
                assert(gesture.feedback(mask)==(struck?(tracked==2?2u:1u):0u));
            }
            hands.tracked=0;
            assert(!gesture.update(true,head,hands,convert,3001));
        }
    }
}

int main(){
    alignas(8) BYTE bytes[4096]={};
    auto m=famMailbox(spatialControl(bytes));
    FamHands hands={},copy={};
    assert(!m->read(copy,200));
    hands.tracked=3;
    hands.tip[0]={0,.20f,-.51f};
    hands.palm[1]={.031f,.24f,-.43f};
    m->send(hands,200);
    assert(m->read(copy,315) && copy.tracked==3);
    assert(!m->read(copy,316) && !copy.tracked);
    ++m->seq;
    assert(!m->read(copy,205));
    ++m->seq;
    m->send({},300);
    assert(m->read(copy,301) && !copy.tracked);
    assert(!glassMailbox(bytes)->tick);
    testPatReplay(m,hands);
    testPatRates(m,hands);
    testClapReplay();
    testClapRates();

    UiLayout ui={};
    assert(!famExplore(ui));
    ui.exploring=true;
    assert(famExplore(ui));
    ui.choice[1]=23;
    assert(!famExplore(ui));
    ui.choice[1]=0;ui.skill=1;
    assert(!famExplore(ui));
    ui.skill=0;ui.battle=true;
    assert(!famExplore(ui));
    ui.battle=false;ui.itemPage=true;
    assert(!famExplore(ui));

    for(int degrees=0;degrees<360;degrees+=15){
        const float a=degrees*.01745329f;
        const RoomPoint forward={sinf(a),cosf(a),0};
        const RoomPoint right={cosf(a),-sinf(a),0};
        const RoomPoint up={0,0,1};
        const RoomPoint head=RoomPoint{0,-244,173}+forward*60;
        auto convert=[&](RoomPoint v){return head+(right*v.x+forward*v.z+up*v.y)*100;};
        FamTouch gesture;
        FamHands sample=hands;
        assert(!gesture.update(true,head,sample,convert,1000));
        assert(!gesture.update(true,head,sample,convert,1020));
        assert(gesture.update(true,head,sample,convert,1032)==3);
        sample.tracked=2;
        assert(gesture.update(true,head,sample,convert,1040)==2);
        sample.palm[1]={.20f,.23f,-.52f};
        assert(gesture.update(true,head,sample,convert,1050)==2);
        assert(gesture.update(true,head,sample,convert,1120)==0);
        assert(!gesture.update(true,head,hands,convert,1200));
        assert(gesture.update(true,head,hands,convert,1240)==3);
        assert(!gesture.update(false,head,hands,convert,1241));
        for(auto bad: {RoomPoint{0,-244,145},RoomPoint{0,-244,166},RoomPoint{0,-244,220},
                 RoomPoint{50,-244,191},RoomPoint{NAN,-244,190}})
            assert(!FamTouch::hit(bad,head,false));
        assert(!FamTouch::hit({0,-244,197},{0,-405,173},false));
    }
    wchar_t dir[MAX_PATH]={},work[MAX_PATH]={},pack[MAX_PATH]={};
    assert(GetTempPathW(MAX_PATH,dir));
    swprintf_s(work,L"%sPukeVR_FamTest_%lu",dir,GetCurrentProcessId());
    assert(CreateDirectoryW(work,nullptr));
    FamFlags flags;
    assert(!flags.openFolder(work));
    swprintf_s(pack,L"%s\\PukeVR_Fam_084_P.utoc",work);
    auto create=[](const wchar_t* path){
        HANDLE h=CreateFileW(path,GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        assert(h!=INVALID_HANDLE_VALUE);CloseHandle(h);
    };
    create(pack);
    assert(flags.openFolder(work));
    assert(flags.set(1)==1);
    assert(GetFileAttributesW(flags.names[0])!=INVALID_FILE_ATTRIBUTES);
    assert(flags.set(3)==3 && flags.set(2)==2);
    assert(GetFileAttributesW(flags.names[0])==INVALID_FILE_ATTRIBUTES);
    assert(!flags.set(0));
    assert(GetFileAttributesW(flags.names[1])==INVALID_FILE_ATTRIBUTES);
    create(flags.names[0]);
    assert(!flags.set(1) && flags.error);
    assert(!flags.set(0) && DeleteFileW(flags.names[0]));
    assert(!flags.set(8)); // no contact without an active invitation
    assert(flags.set(4)==4 && flags.set(12)==12);
    assert(GetFileAttributesW(flags.names[2])!=INVALID_FILE_ATTRIBUTES);
    assert(GetFileAttributesW(flags.names[3])!=INVALID_FILE_ATTRIBUTES);
    assert(!flags.set(0));
    assert(GetFileAttributesW(flags.names[2])==INVALID_FILE_ATTRIBUTES);
    assert(GetFileAttributesW(flags.names[3])==INVALID_FILE_ATTRIBUTES);
    create(flags.names[2]);
    assert(!flags.set(12) && flags.error);
    assert(!flags.set(0) && DeleteFileW(flags.names[2]));
    assert(DeleteFileW(pack) && RemoveDirectoryW(work));
    puts("PASS Fam hands: 24 angles, 32 pat rate pairs, 576 high-five replays, stalled poses, haptics, LRHC file lifetime");
}
