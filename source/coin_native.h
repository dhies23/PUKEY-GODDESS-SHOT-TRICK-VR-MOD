#pragma once

// Included by cinema_widgets.h after liveEntry and the Slate visibility helpers.
// WB_CoinFlip is also used to decide who starts. Accept only a live reference
// held by the glass-changing ability after it has acquired its selected glass.
struct NativeCoinScan {
    BYTE state;
    bool ambiguous;

    static bool name(BYTE** pool,const BYTE* id,const char* value){
        DWORD key=*(const DWORD*)id;
        if((key>>16)>=8192 || !pool[key>>16] || *(const DWORD*)(id+4))return false;
        const BYTE* entry=pool[key>>16]+2*(key&65535);
        WORD header=*(const WORD*)entry;
        return !(header&1) && (header>>6)==strlen(value) &&
               !_strnicmp((const char*)entry+2,value,header>>6);
    }
    // Same cooked FProperty layout as card_identity.h. A Blueprint BoolProperty
    // has one byte of storage and need not start on a pointer boundary.
    static DWORD property(BYTE** pool,BYTE* cls,const char* key,DWORD size,DWORD minOffset=0x128){
        if(!cls)return 0;
        DWORD bytes=*(DWORD*)(cls+0x58);
        if(bytes<minOffset || bytes>65536)return 0;
        DWORD found=0;
        int count=0;
        for(auto f=*(BYTE**)(cls+0x50);f;f=*(BYTE**)(f+0x18)){
            if(++count>96 || *(uintptr_t*)(f+0x10)!=(uintptr_t(cls)|1))return 0;
            if(!name(pool,f+0x20,key))continue;
            auto type=*(BYTE**)(f+8);
            if(found || !type || !name(pool,type+8,size==1?"BoolProperty":size==4?"IntProperty":size==16?"TextProperty":"ObjectProperty") ||
               *(DWORD*)(f+0x30)!=1 || *(DWORD*)(f+0x34)!=size)return 0;
            found=*(DWORD*)(f+0x44);
            if(found<minOffset || found>bytes-size || found%(size>8?8:size))return 0;
        }
        return found;
    }
    static bool alive(BYTE* base,const GameBuild& build,BYTE* o){
        if(!o || (uintptr_t(o)&7))return false;
        auto entry=liveEntry(base,build,*(DWORD*)(o+12));
        return entry && *(BYTE**)(entry+8)==o;
    }
    static BYTE read(BYTE* base,const GameBuild& build,BYTE* o){
        if(!alive(base,build,o))return 0;
        auto pool=(BYTE**)(base+build.names);
        auto cls=*(BYTE**)(o+16);
        auto glassOff=property(pool,cls,"Selected Glass",8);
        if(!glassOff)return 0;
        auto glass=*(BYTE**)(o+glassOff);
        if(!alive(base,build,glass) || *(BYTE**)glass!=base+build.glass)return 0;
        auto inputOff=property(pool,cls,"WB CoinFlip",8);
        auto resultOff=property(pool,cls,"WB CoinFlip Result",8);
        if(!inputOff || !resultOff || inputOff==resultOff)return 0;
        // A fade can briefly leave both widgets attached. The result always
        // outranks the input widget so an old prompt cannot receive a new press.
        for(int result=1;result>=0;--result){
            auto w=*(BYTE**)(o+(result?resultOff:inputOff));
            if(!alive(base,build,w) || !(w[0xd9]&0x20))continue;
            auto wc=*(BYTE**)(w+16);
            if(!namedWidget(pool,wc,result?"WB_CoinFlipResult_C":"WB_CoinFlip_C") ||
               !pageVisible(w,liveSlate(w,0x118),1))continue;
            if(!result)return 1;
            auto front=property(pool,wc,"IsFront",1);
            if(!front || w[front]>1)return 0;
            // BCS_CoinFlipAssetSettings: TYPEA = front, TYPEB = back.
            return w[front]?2:3;
        }
        return 0;
    }
    void feed(BYTE* base,const GameBuild& build,BYTE* o,const char* cls,unsigned len){
        static const char ability[]="GA_SkillEffect_SelectGlass_ChangeDrinkByCoinflip_C";
        if(ambiguous || len!=sizeof(ability)-1 || memcmp(cls,ability,len))return;
        __try{
            BYTE current=read(base,build,o);
            if(current){
                if(state)ambiguous=true;
                else state=current;
            }
        }__except(EXCEPTION_EXECUTE_HANDLER){ambiguous=true;}
    }
    BYTE finish()const{return ambiguous?0:state;}
};
