#pragma once
#include "cinema_widgets.h"

// UE 5.8 x64 Shipping. The cooked WB_MainGame_SkillCard_C declares
// ObjectProperty SkillData (one reference) and BoolProperty bDiscardMode.
// Only read the current card, never the skill library or the inactive decks.
namespace card_identity {
inline bool nameIs(BYTE** pool, const BYTE* name, const char* value) {
    DWORD key = *(const DWORD*)name;
    unsigned block = key >> 16;
    if (block >= 8192 || !pool[block] || *(const DWORD*)(name+4)) return false;
    auto entry = pool[block] + 2*(key & 65535);
    WORD header = *(WORD*)entry;
    return !(header & 1) && (header >> 6) == strlen(value) &&
           !_strnicmp((char*)entry + 2, value, header >> 6);
}

inline unsigned readSkill(BYTE* base, const GameBuild& build, BYTE* card, BYTE* cls,BYTE** identity=nullptr) {
    auto pool = (BYTE**)(base + build.names);
    // UStruct::ChildProperties and PropertiesSize, with FStructBaseChain.
    auto field = *(BYTE**)(cls + 0x50);
    DWORD bytes = *(DWORD*)(cls + 0x58);
    if (bytes < 0x128 || bytes > 0x10000) return 0;
    unsigned skillOffset = 0;
    bool discard = false;
    for (int n = 0; field; field = *(BYTE**)(field + 0x18)) {
        // FFieldVariant marks a UObject owner with the low bit.
        if (++n > 64 || *(uintptr_t*)(field+0x10) != (uintptr_t(cls) | 1)) return 0;
        bool skill = nameIs(pool, field+0x20, "SkillData");
        if (!skill && !nameIs(pool, field+0x20, "bDiscardMode")) continue;
        auto type = *(BYTE**)(field+8);
        if (!type || !nameIs(pool, type+8, skill ? "ObjectProperty" : "BoolProperty")) return 0;
        // FProperty layout recorded in backup_ue4ss/ue4ss/UE4SS.log.
        unsigned size = skill ? 8u : 1u;
        if (*(DWORD*)(field+0x30) != 1 || *(DWORD*)(field+0x34) != size) return 0;
        DWORD off = *(DWORD*)(field+0x44);
        if (off < 0x128 || off > bytes-size || off%size) return 0;
        if (skill) {
            if (skillOffset) return 0;
            skillOffset = off;
        } else discard = card[off]!=0;
    }
    if (!skillOffset) return 0;
    auto asset = *(BYTE**)(card + skillOffset);
    if (!asset || (uintptr_t(asset) & 7)) return 0;
    auto entry = liveEntry(base, build, *(DWORD*)(asset+12));
    if (!entry || *(BYTE**)(entry+8) != asset) return 0;
    if(identity)*identity=asset;
    // The progress subsystem duplicates dealt cards under generic,
    // numbered names. Resolve the reflected integer on the live instance,
    // never infer its face from the position or from the last hand.
    auto dataClass=*(BYTE**)(asset+16);
    if(dataClass && namedWidget(pool,dataClass,"BCS_SkillItemDataAsset")){
        auto at=NativeCoinScan::property(pool,dataClass,"SkillItemID",4,0x28);
        if(at){
            auto id=*(DWORD*)(asset+at);
            if(id>=101 && id<=104)id-=90;
            else if(id>=201 && id<=204)id-=186;
            else if(id<1 || id>10)return 0;
            return id|(discard?32u:0u);
        }
    }
    static const char* const skills[] = {
        "DA_SkillItemV2_0001", "DA_SkillItemV2_0002", "DA_SkillItemV2_0003",
        "DA_SkillItemV2_0004", "DA_SkillItemV2_0005", "DA_SkillItemV2_0006",
        "DA_SkillItemV2_0007", "DA_SkillItemV2_0008", "DA_SkillItemV2_0009",
        "DA_SkillItemV2_0010",
        "DA_SkillItemV2_0101", "DA_SkillItemV2_0102", "DA_SkillItemV2_0103", "DA_SkillItemV2_0104",
        "DA_SkillItemV2_0201", "DA_SkillItemV2_0202", "DA_SkillItemV2_0203", "DA_SkillItemV2_0204"
    };
    for (unsigned i=0; i<sizeof(skills)/sizeof(*skills); ++i)
        // SkillData can be an instanced copy with a numbered FName. Check
        // its exact base name, retaining the face even on a discard page.
        if (namedWidget(pool, asset, skills[i])) return (i+1) | (discard ? 32u : 0u);
    return 0;
}
}

// Call on the Draw thread for a button already in the visible hand. IDs are
// one-based. Bit 5 denotes discard mode. Zero denotes an unknown or stale slot.
inline unsigned cardSkill(BYTE* base, const GameBuild& build, unsigned buttonID,BYTE** identity=nullptr) {
    if(identity)*identity=nullptr;
    if (!base || !buttonID) return 0;
    __try {
        auto entry = liveEntry(base, build, buttonID-1);
        if (!entry) return 0;
        auto pool = (BYTE**)(base + build.names);
        auto node = *(BYTE**)(entry+8);
        if (!namedWidget(pool, node, "NavButton")) return 0;
        for (int depth=0; depth<28 && node; ++depth) {
            if (*(DWORD*)(node+8) & 0x38030) return 0;
            auto cls = *(BYTE**)(node+16);
            if (namedWidget(pool, cls, "WB_MainGame_SkillCard_C"))
                return card_identity::readSkill(base, build, node, cls,identity);
            if (node[0xd9] & 0x20) return 0;
            auto slot = *(BYTE**)(node+0x30);
            if (slot) {
                if (*(BYTE**)(slot+0x30) != node) return 0;
                node = *(BYTE**)(slot+0x28);
            } else {
                auto tree = *(BYTE**)(node+32);
                if (!tree) return 0;
                node = *(BYTE**)(tree+32);
            }
        }
    } __except(EXCEPTION_EXECUTE_HANDLER) { return 0; }
    return 0;
}
