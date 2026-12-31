#pragma once

// Minimal in-memory UE class, field and viewport fixtures. Exercise the actual
// scanScreens loop, including the case where no card ability owns the coin.
static void testNativeCoin(){
    struct alignas(8) Obj { BYTE data[512],cls[112],paint[320],refs[16]; };
    Obj skill={},glass={},input={},result={},other={},movie={};
    alignas(8) BYTE base[128]={},pool[2048]={},chunk[6*24]={},fields[4][80]={};
    BYTE* chunks[]={chunk};
    GameBuild build={};build.names=32;build.glass=64;
    *(BYTE***)base=chunks;*(DWORD*)(base+8)=6;*(BYTE**)(base+32)=pool;
    DWORD next=4;
    auto name=[&](BYTE* dest,const char* value){
        *(DWORD*)dest=next;
        DWORD n=DWORD(strlen(value));
        assert((next+1)*2+n<=sizeof(pool));
        *(WORD*)(pool+next*2)=WORD(n<<6);
        memcpy(pool+next*2+2,value,n);
        next+=1+(n+1)/2;
    };
    auto init=[&](Obj& o,int index,const char* cls){
        name(o.cls+24,cls);
        *(BYTE**)(chunk+24*index+8)=o.data;
        *(BYTE**)(o.data+16)=o.cls;
        *(DWORD*)(o.data+12)=index;
        *(DWORD*)(o.cls+0x58)=sizeof(o.data);
    };
    static const char ability[]="GA_SkillEffect_SelectGlass_ChangeDrinkByCoinflip_C";
    init(skill,0,ability);init(glass,1,"BP_Glass_C");init(input,2,"WB_CoinFlip_C");
    init(result,3,"WB_CoinFlipResult_C");init(other,4,ability);init(movie,5,"WB_Ending_C");
    *(BYTE**)glass.data=base+build.glass;
    for(auto w:{&input,&result,&movie}){
        *(int*)(w->refs+8)=1;
        for(int k:{0xf8,0x118}){
            *(BYTE**)(w->data+k)=w->paint;*(BYTE**)(w->data+k+8)=w->refs;
        }
        w->paint[0x31]=1;
        *(float*)(w->paint+0x11c)=1;
    }
    alignas(8) BYTE objectType[24]={},boolType[24]={};
    name(objectType+8,"ObjectProperty");name(boolType+8,"BoolProperty");
    auto field=[&](Obj& o,int i,const char* key,DWORD off,bool flag=false){
        auto f=fields[i];
        *(BYTE**)(f+8)=flag?boolType:objectType;
        *(uintptr_t*)(f+0x10)=uintptr_t(o.cls)|1;
        *(BYTE**)(f+0x18)=*(BYTE**)(o.cls+0x50);
        *(BYTE**)(o.cls+0x50)=f;
        name(f+0x20,key);
        *(DWORD*)(f+0x30)=1;*(DWORD*)(f+0x34)=flag?1:8;*(DWORD*)(f+0x44)=off;
    };
    field(skill,0,"Selected Glass",0x148);
    field(skill,1,"WB CoinFlip",0x150);
    field(skill,2,"WB CoinFlip Result",0x158);
    field(result,3,"IsFront",0x16d,true); // Deliberately unaligned bool.
    auto scan=[&](){
        BYTE state=99;
        scanScreens(base,build,nullptr,1920,1080,nullptr,nullptr,&state);
        return state;
    };
    input.data[0xd9]=0x20;
    assert(!scan()); // Ordinary opening coin without a skill.
    *(BYTE**)(skill.data+0x150)=input.data;
    assert(!scan()); // No selected glass yet.
    *(BYTE**)(skill.data+0x148)=glass.data;
    assert(scan()==1);
    input.paint[0x31]=2;assert(!scan());input.paint[0x31]=1;
    *(int*)(input.refs+8)=0;assert(!scan());*(int*)(input.refs+8)=1;
    *(DWORD*)(chunk+24+4)=0x10000000;assert(!scan());*(DWORD*)(chunk+24+4)=0;
    *(DWORD*)(input.data+12)=3;assert(!scan());*(DWORD*)(input.data+12)=2;
    *(BYTE**)(skill.data+0x158)=result.data;
    assert(scan()==1);
    result.data[0xd9]=0x20;assert(scan()==3);
    result.data[0x16d]=1;assert(scan()==2); // Result wins during overlap.
    input.data[0xd9]=0;assert(scan()==2);
    result.data[0x16d]=2;assert(!scan());result.data[0x16d]=0;
    *(DWORD*)(fields[3]+0x34)=8;assert(!scan());*(DWORD*)(fields[3]+0x34)=1;
    *(DWORD*)(fields[3]+0x44)=512;assert(!scan());*(DWORD*)(fields[3]+0x44)=0x16d;
    *(BYTE**)(fields[0]+0x18)=fields[0];assert(!scan());*(BYTE**)(fields[0]+0x18)=nullptr;
    *(BYTE**)(other.data+16)=skill.cls;
    memcpy(other.data+0x148,skill.data+0x148,24);
    assert(!scan()); // Two live owners, don't resolve by scan order.
    other.data[8]=0x10;assert(scan()==3);
    movie.data[0xd9]=0x20;movie.paint[0x31]=0x19;assert(!scan());
    movie.data[0xd9]=0;assert(scan()==3);
    result.data[0xd9]=0;assert(!scan());
    puts("PASS skill-owned coin input, both face values, stale slots, hidden/overlapping views, malformed fields and unrelated coins");
}
