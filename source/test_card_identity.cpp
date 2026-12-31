#include <windows.h>
#include <cassert>
#include <cstdio>
#include "card_identity.h"

int main() {
    GameBuild build = {};
    build.names = 32;
    alignas(8) BYTE base[64]={}, pool[2048]={}, slots[96]={}, button[512]={},
        slot[64]={}, card[1024]={}, tree[64]={}, asset[320]={}, dataClass[128]={}, number[96]={}, intType[64]={}, cls[128]={},
        skill[96]={}, discard[96]={}, objType[64]={}, boolType[64]={};
    BYTE* chunks[] = {slots};
    *(BYTE***)base = chunks;
    *(DWORD*)(base+8) = 4;
    *(BYTE**)(base+build.names) = pool;
    auto name = [&](BYTE* dest, unsigned key, const char* val) {
        *(DWORD*)dest = key;
        *(WORD*)(pool+2*key) = WORD(strlen(val) << 6);
        memcpy(pool+2*key+2, val, strlen(val));
    };
    name(button+24, 20, "NavButton");
    name(cls+24, 40, "WB_MainGame_SkillCard_C");
    name(skill+32, 60, "SkillData");
    name(discard+32, 80, "bDiscardMode");
    name(objType+8, 100, "ObjectProperty");
    name(boolType+8, 120, "BoolProperty");
    *(DWORD*)(button+12) = 1;
    *(BYTE**)(slots+24+8) = button;
    *(DWORD*)(asset+12) = 2;
    *(BYTE**)(slots+48+8) = asset;
    *(BYTE**)(button+0x30) = slot;
    *(BYTE**)(slot+0x28) = card;
    *(BYTE**)(slot+0x30) = button;
    *(BYTE**)(card+16) = cls;
    *(BYTE**)(cls+0x50) = skill;
    *(DWORD*)(cls+0x58) = sizeof(card);
    *(BYTE**)(skill+8) = objType;
    *(BYTE**)(discard+8) = boolType;
    *(uintptr_t*)(skill+16) = *(uintptr_t*)(discard+16) = uintptr_t(cls) | 1;
    *(BYTE**)(skill+24) = discard;
    *(BYTE**)(card+0x340) = asset;
    auto get = [&](){ return cardSkill(base,build,2); };
    {
        constexpr int dim = 0x30;
        *(DWORD*)(skill+dim) = *(DWORD*)(discard+dim) = 1;
        *(DWORD*)(skill+dim+4) = 8;
        *(DWORD*)(discard+dim+4) = 1;
        *(DWORD*)(skill+dim+0x14) = 0x340;
        *(DWORD*)(discard+dim+0x14) = 0x370;
        name(asset+24,140,"DA_SkillItemV2_0001");
        *(DWORD*)(skill+dim+4) = 4;
        assert(!get());
        *(DWORD*)(skill+dim+4) = 8;
        for (unsigned i=1; i<=10; ++i) {
            char id[40];
            sprintf_s(id,"DA_SkillItemV2_%04u",i);
            name(asset+24,140,id);
            BYTE* identity=nullptr;
            assert(cardSkill(base,build,2,&identity)==i && identity==asset);
            assert(!cardSkill(base,build,0,&identity) && identity==nullptr);
        }
        for(unsigned family:{1u,2u})for(unsigned level=1;level<=4;++level){
            char id[40];sprintf_s(id,"DA_SkillItemV2_%02u%02u",family,level);
            name(asset+24,140,id);
            assert(get()==10+(family-1)*4+level);
        }
        // The second and later cards of a real deal are cloned instances.
        name(asset+24,140,"BCS_SkillItemDataAsset");
        *(DWORD*)(asset+28)=2147481056;
        name(dataClass+24,180,"BCS_SkillItemDataAsset");
        *(BYTE**)(asset+16)=dataClass;
        *(DWORD*)(dataClass+0x58)=0x138;
        *(BYTE**)(dataClass+0x50)=number;
        *(uintptr_t*)(number+16)=uintptr_t(dataClass)|1;
        *(BYTE**)(number+8)=intType;
        name(intType+8,210,"IntProperty");
        name(number+32,230,"SkillItemID");
        *(DWORD*)(number+0x30)=1;*(DWORD*)(number+0x34)=4;
        *(DWORD*)(number+0x44)=0x34;
        for(unsigned n=1;n<=18;++n){
            *(DWORD*)(asset+0x34)=n<=10?n:n<=14?n+90:n+186;
            assert(get()==n);
        }
        *(DWORD*)(asset+0x34)=11;assert(!get());
        *(DWORD*)(asset+0x34)=7;
        *(DWORD*)(number+0x44)=0x20;assert(!get());
        *(DWORD*)(number+0x44)=0x34;
        *(DWORD*)(number+0x34)=8;assert(!get());
        *(BYTE**)(asset+16)=nullptr;
        *(DWORD*)(asset+28)=0;
        name(asset+24,140,"DA_SkillItemV2_0105");
        assert(!get());
        name(asset+24,140,"DA_SkillItemV2_0005");
        *(DWORD*)(asset+28)=7;
        assert(get()==5);
        *(DWORD*)(asset+28)=0;
        card[0x370]=1;
        assert(get()==(32|5));
        card[0x370]=0;
        *(BYTE**)(discard+24)=skill;
        assert(!get());
        *(BYTE**)(discard+24)=nullptr;
        *(DWORD*)(skill+dim+0x14)=0x400;
        assert(!get());
        *(DWORD*)(skill+dim+0x14)=0x340;
        assert(get()==5);
    }
    assert(!cardSkill(base,build,0) && !cardSkill(base,build,3) && !cardSkill(base,build,10));
    *(BYTE**)(slot+0x30)=nullptr;
    assert(!get());
    *(BYTE**)(button+0x30)=nullptr;
    *(BYTE**)(button+32)=tree;
    *(BYTE**)(tree+32)=card;
    assert(get()==5);
    *(BYTE**)(slots+48+8)=nullptr;
    assert(!get());
    *(BYTE**)(slots+48+8)=asset;
    name(skill+32,60,"SkillDataMap");
    assert(!get());
    puts("PASS card identity: 10 active skills, 8 effect cards, numbered assets, unknown assets, discard, invalid references");
}
