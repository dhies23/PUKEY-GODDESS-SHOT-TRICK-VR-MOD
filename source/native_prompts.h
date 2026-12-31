#pragma once
#include <windows.h>
#include <cstring>
#include <cwchar>

// The stock UMG guide is a UTextBlock. Let it own layout, fallback font,
// clipping, tint, animation and invalidation in both eyes and the mirror.
// This is a game-thread-only adapter to the 27430232 UMG/Slate build.
namespace NativePrompts {
constexpr unsigned First=0xe700, PerDevice=10, Profiles=7;
inline unsigned actionCode(int profile,unsigned action){
    // Menu, Confirm, Select, Interact, Move, Back. No text is added to
    // widgets that the game itself has collapsed or intentionally cleared.
    constexpr unsigned glyph[]={6,0,9,7,8,6};
    if(profile<0 || profile>=int(Profiles) || action>=_countof(glyph))return 0;
    return First+profile*PerDevice+glyph[action];
}
struct String {wchar_t* data;int count,capacity;};
struct Text {void* history;unsigned flags,padding;};
// The final Steam window can belong to a fresh process with no launcher
// environment. A live, PID-specific signal lasts only for the mounted session.
inline bool sessionReady(DWORD pid){
    wchar_t eventName[80]={};
    swprintf_s(eventName,L"Local\\PukeVR_Prompts_0755_%lu",pid);
    HANDLE event=OpenEventW(SYNCHRONIZE,FALSE,eventName);
    if(!event)return false;
    const bool ready=WaitForSingleObject(event,0)==WAIT_OBJECT_0;
    CloseHandle(event);
    return ready;
}
static_assert(sizeof(String)==16 && sizeof(Text)==16,"UE Win64 strings");
struct Adapter {
    using Chr=String* (*)(String*,unsigned short);
    using FromString=Text* (*)(Text*,String*);
    using SetText=void (*)(BYTE*,Text*);
    Chr chr=nullptr;
    FromString convert=nullptr;
    SetText set=nullptr;
    BYTE* guideTable=nullptr;
    BYTE* plainText=nullptr;
    unsigned changed=0;
    bool init(BYTE* base,DWORD steam){
        *this={};
        wchar_t mounted[4]={};
        if(!base || steam!=27430232)return false;
        const bool inherited=GetEnvironmentVariableW(L"PUKEVR_PROMPTS_0755",mounted,4)==1 && mounted[0]==L'1';
        if(!inherited && !sessionReady(GetCurrentProcessId()))return false;
        const BYTE fchr[]={0x48,0x89,0x5c,0x24,8,0x48,0x89,0x6c,0x24,0x18,0x56,0x57,0x41,0x56};
        const BYTE ftext[]={0x40,0x53,0x57,0x48,0x83,0xec,0x38,0x48,0x89,0x6c,0x24,0x58};
        const BYTE setBlock[]={0x48,0x8b,0x9f,0xa0,1,0,0,0x48,0x3b,0xd9};
        const BYTE readAction[]={0x44,0x0f,0xb6,0x83,0x48,3,0,0};
        if(memcmp(base+0x1162cb0,fchr,sizeof(fchr)) || memcmp(base+0x11fdc50,ftext,sizeof(ftext)) ||
           memcmp(base+0x3d9eed8,setBlock,sizeof(setBlock)) || memcmp(base+0x4e4a1e5,readAction,sizeof(readAction)) ||
           *(BYTE**)(base+0x785d198+0x350)!=base+0x3d9eec0)return false;
        guideTable=base+0x785d198;
        plainText=base+0x6942860;
        chr=Chr(base+0x1162cb0);convert=FromString(base+0x11fdc50);set=SetText(base+0x3d9eec0);
        return true;
    }
    bool update(BYTE* widget,int profile){
        if(!set || !widget || *(BYTE**)widget!=guideTable || !*(void**)(widget+0x338))return false;
        const unsigned code=actionCode(profile,widget[0x348]);
        if(!code)return false;
        // The original RefreshGlyph uses a plain, invariant FText. Never
        // mutate shared text histories or reassign a bound/localized caption.
        auto history=*(BYTE**)(widget+0x1a0);
        if(!history || *(BYTE**)history!=plainText)return false;
        const String& old=*(const String*)(history+0x20);
        if(!old.data || old.count<2 || old.count>8 || old.capacity<old.count ||
           old.data[old.count-1] || (old.count==2 && old.data[0]==code))return false;
        String value={};
        Text result={};
        // Same ownership transfer as RefreshGlyph: FText::FromString moves
        // the UE string and SetText(FText) consumes the by-value temporary.
        chr(&value,(unsigned short)code);
        convert(&result,&value);
        set(widget,&result);
        ++changed;
        return true;
    }
};
static Adapter adapter;
}

