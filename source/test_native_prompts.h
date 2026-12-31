#pragma once

// Test the actual UMG scan with two independent instances, no 2D geometry.
// Mock the engine's three owning APIs, leaving visibility and layout alone.
static void testNativePrompts(){
    using namespace NativePrompts;
    {
        const DWORD pid=GetCurrentProcessId();
        wchar_t key[80]={};
        swprintf_s(key,L"Local\\PukeVR_Prompts_0755_%lu",pid);
        HANDLE marker=CreateEventW(nullptr,TRUE,FALSE,key);
        assert(marker && !sessionReady(pid));
        assert(SetEvent(marker) && sessionReady(pid) && sessionReady(pid));
        assert(!sessionReady(pid+1));
        CloseHandle(marker);
        assert(!sessionReady(pid));
        puts("PASS prompt session follows the Steam window owner and expires on close");
    }
    struct alignas(8) View {
        BYTE obj[0x380],history[64],slate[320],refs[16];
        wchar_t text[8];
    };
    alignas(8) BYTE base[128]={},pool[96]={},cls[96]={},chunk[48]={};
    BYTE* chunks[]={chunk};
    GameBuild build={};build.names=32;
    *(BYTE***)base=chunks;*(DWORD*)(base+8)=2;*(BYTE**)(base+32)=pool;
    *(WORD*)pool=WORD(20<<6);
    memcpy(pool+2,"BCS_ButtonGuideGlyph",20);
    View v[2]={};
    assert(!adapter.init(nullptr,27430232));
    assert(!adapter.init(base,27263398));
    adapter.guideTable=base+96;
    adapter.plainText=base+112;
    adapter.chr=[](String* s,unsigned short c)->String*{
        static wchar_t text[2];text[0]=c;
        *s={text,2,2};return s;
    };
    adapter.convert=[](Text* t,String* s)->Text*{
        *t={s->data,0,0};*s={};return t;
    };
    adapter.set=[](BYTE* o,Text* t){
        View& a=*reinterpret_cast<View*>(o);
        a.text[0]=*(wchar_t*)t->history;a.text[1]=0;
        *(String*)(a.history+0x20)={a.text,2,8};
    };
    for(int i=0;i<2;i++){
        auto& a=v[i];auto o=a.obj;
        *(BYTE**)(chunk+24*i+8)=o;
        *(BYTE**)o=adapter.guideTable;*(DWORD*)(o+12)=i;*(BYTE**)(o+16)=cls;
        *(BYTE**)(o+0xf8)=a.slate;*(BYTE**)(o+0x100)=a.refs;
        *(BYTE**)(o+0x338)=a.slate;*(int*)(a.refs+8)=1;
        a.slate[0x31]=1;*(float*)(a.slate+0x11c)=.37f;
        *(BYTE**)(o+0x1a0)=a.history;*(BYTE**)a.history=adapter.plainText;
        o[0x348]=i?3:0;
        a.text[0]=i?0xff25:0x242f;
        *(String*)(a.history+0x20)={a.text,2,8};
    }
    auto scan=[&](int profile){
        scanScreens(base,build,nullptr,0,0,nullptr,nullptr,nullptr,false,nullptr,nullptr,nullptr,nullptr,false,profile);
    };
    for(int profile=0;profile<7;profile++){
        auto before=adapter.changed;
        scan(profile);
        assert(v[0].text[0]==First+profile*10+6 && v[1].text[0]==First+profile*10+7);
        assert(adapter.changed==before+2);
        scan(profile);assert(adapter.changed==before+2);
        for(auto& a:v)assert(a.slate[0x31]==1 && *(float*)(a.slate+0x11c)==.37f);
    }
    auto& a=v[0];
    for(BYTE act:{1,2,4,5}){
        a.obj[0x348]=act;
        scan(4);assert(a.text[0]==actionCode(4,act));
    }
    a.obj[0x348]=4;
    wcscpy_s(a.text,L"ＷＡＳＤ");
    *(String*)(a.history+0x20)={a.text,5,8};scan(3);
    assert(a.text[0]==First+38 && a.text[1]==0);
    // Widget refresh, stale data, unknown action/profile, expired weak ref.
    a.text[0]=0xff25;a.obj[0x348]=3;scan(3);assert(a.text[0]==First+37);
    auto before=adapter.changed;
    a.obj[0x348]=42;scan(3);a.obj[0x348]=1;
    scan(8);scan(-1);
    *(int*)(a.refs+8)=0;scan(3);*(int*)(a.refs+8)=1;
    *(DWORD*)(a.obj+8)=0x10;scan(3);*(DWORD*)(a.obj+8)=0;
    ((String*)(a.history+0x20))->count=1;scan(3);
    ((String*)(a.history+0x20))->count=2;*(BYTE**)a.history=nullptr;scan(3);
    assert(adapter.changed==before);
    adapter={};
    puts("PASS native UMG replacement, 7 profiles, Esc/E, WASD, refresh, no duplicate SetText or layout edits");
}
