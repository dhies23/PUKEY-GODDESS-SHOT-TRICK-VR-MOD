#define PVR_HEAD_SHM_NAME "Local\\pukevr_test_near_targets"
#include "pukevr.cpp"
#include <assert.h>

// A synthetic selector, live object table, Blueprint and SceneComponent.
// Class sizes and property positions are deliberately arbitrary.
static void testTarget(bool pickup){
    alignas(16) BYTE base[1024]={},names[1024]={},chunk[72]={},selector[256]={},slots[56]={},
        actor[1024]={},image[1024]={},blueprint[128]={},component[128]={},scene[128]={},
        fields[4][96]={},head[4096]={};
    GameBuild build={};
    build.names=64;build.objects=128;build.glass=256;build.selector=320;build.selectorClass=400;
    BYTE* chunks[]={chunk};
    *(BYTE***)(base+build.objects)=chunks;
    *(DWORD*)(base+build.objects+8)=3;
    *(BYTE**)(base+build.names)=names;
    *(BYTE**)(base+build.selectorClass)=blueprint;
    auto install=[&](int slot,BYTE* obj,BYTE* cls){
        *(BYTE**)(chunk+slot*24+8)=obj;
        *(DWORD*)(obj+12)=slot;*(BYTE**)(obj+16)=cls;
    };
    install(0,selector,blueprint);install(1,actor,blueprint);install(2,image,component);
    *(BYTE**)selector=base+build.selector;
    *(BYTE**)(selector+0x68)=slots;*(BYTE**)slots=actor;
    selector[0xfa]=selector[0x70]=selector[0x78]=selector[0x90]=1;
    if(!pickup)*(BYTE**)actor=base+build.glass;
    *(BYTE**)(actor+0x308)=image;*(BYTE**)(image+0xa8)=actor;
    *(BYTE**)(component+0x40)=scene;
    int nextName=0;
    auto name=[&](BYTE* dst,const char* s){
        *(DWORD*)dst=nextName/2;
        *(WORD*)(names+nextName)=WORD(strlen(s)<<6);
        memcpy(names+nextName+2,s,strlen(s));nextName+=64;
    };
    name(blueprint+24,pickup?"BP_EVE110_Key_Gold_C":"BP_Glass_C");
    name(component+24,pickup?"StaticMeshComponent":"PaperFlipbookComponent");
    name(scene+24,"SceneComponent");
    auto property=[&](int i,BYTE* cls,const char* s,int offset,int width){
        auto field=fields[i];
        *(int*)(cls+0x58)=1024;
        *(BYTE**)(field+0x18)=*(BYTE**)(cls+0x50);
        *(BYTE**)(cls+0x50)=field;
        name(field+0x20,s);field[0x30]=1;
        *(int*)(field+0x34)=width;*(int*)(field+0x44)=offset;
    };
    property(0,blueprint,pickup?"KeyImage":"PaperFlipbook_Glass",0x308,8);
    property(1,scene,"ClientAttachedChildren",0x110,16);
    property(2,scene,"RelativeLocation",0x160,24);
    property(3,scene,"RelativeRotation",0x178,24);
    FamCamera camera={{875.25,-122.34,172.45},{-20,41,-12},75,true};
    RoomPoint local={-.12f,-.18f,-.48f};
    auto v=toGame(local,camera.rot);
    double bounds[]={camera.pos.X+v.X*75,camera.pos.Y+v.Y*75,camera.pos.Z+v.Z*75,3,4,5,7};
    memcpy(image+0x128,bounds,sizeof(bounds));
    DWORD candidates[5]={};
    auto sample=sampleSelector(base,build,0,nullptr,&candidates);
    assert(sample.count==1 && candidates[0]==2 && sample.pickup==pickup);
    auto room=spatialControl(head);
    room->supported=sample.ray();
    glassMailbox(head)->send(sample,700);
    TargetFrame frame={};
    frame.collect(base,build,sample,candidates,701);
    assert(frame.count==1);
    frame.publish(room,camera);
    NearTarget out[5]={};
    assert(readNearTargets(room,out,705)==1 && out[0].id==2);
    auto delta=local+out[0].point*(-1.f);
    assert(dotRoom(delta,delta)<1e-10f);
    assert(!readNearTargets(room,out,802));
    glassMailbox(head)->send({},710);glassMailbox(head)->send(sample,720);
    assert(!readNearTargets(room,out,721));
    frame.tick=722;
    frame.publish(room,camera);
    auto box=nearMailbox(room);
    assert((BYTE*)box-head==3976 && (BYTE*)(box+1)-head==4072);
    ++box->seq;assert(!readNearTargets(room,out,724));++box->seq;
    box->count=6;assert(!readNearTargets(room,out,725));
    camera.valid=false;frame.publish(room,camera);assert(box->count==0);
    FVec3 p={};
    ++fields[2][0x44];assert(!targetCenter(base,build,2,pickup,p));--fields[2][0x44];
    *(BYTE**)(image+0xa8)=nullptr;assert(!targetCenter(base,build,2,pickup,p));
    if(!pickup){
        *(BYTE**)(actor+0x2f0)=image;
        assert(!sampleSelector(base,build,0,nullptr,&candidates).count);
    }
}
int main(){
    testTarget(false);testTarget(true);
    puts("PASS near glass and pickup bounds, camera transform, stale and invalid snapshots");
}
