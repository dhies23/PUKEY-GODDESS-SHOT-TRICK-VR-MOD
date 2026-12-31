#pragma once
// Included after liveEntry and the reflection helpers. Read-only snapshots,
// never call a game function and never retain a game pointer between draws.
namespace HandScan {
struct Items { BYTE** data; int n,capacity; };
inline bool valid(Items a){
    return a.n>=0 && a.n<=12 && a.capacity>=a.n && a.capacity<=256 &&
           (!a.n || (a.data && !(uintptr_t(a.data)&7)));
}
inline DWORD arrayOffset(BYTE** names,BYTE* cls,const char* key){
    if(!cls)return 0;
    auto size=*(DWORD*)(cls+0x58);
    if(size<0x38 || size>65536)return 0;
    int n=0;
    for(auto f=*(BYTE**)(cls+0x50);f;f=*(BYTE**)(f+0x18)){
        if(++n>256 || *(uintptr_t*)(f+16)!=(uintptr_t(cls)|1))return 0;
        if(!NativeCoinScan::name(names,f+32,key))continue;
        auto t=*(BYTE**)(f+8);
        DWORD off=*(DWORD*)(f+0x44);
        return t && NativeCoinScan::name(names,t+8,"ArrayProperty") &&
               *(DWORD*)(f+0x30)==1 && *(DWORD*)(f+0x34)==sizeof(Items) &&
               off>=0x28 && !(off&7) && off<=size-sizeof(Items)?off:0;
    }
    return 0;
}
inline BYTE face(unsigned id){
    if(id>=101 && id<=104)return BYTE(id-90);
    if(id>=201 && id<=204)return BYTE(id-186);
    return id>=1 && id<=10?BYTE(id):0;
}
// Local to one Draw scan. Only the resulting bit mask crosses processes.
// AvailableItems, widget enumeration and the fan's screen order can differ.
struct DiscardMarks {
    BYTE* picked[12]={};
    unsigned button[12]={},count=0;
    void observe(unsigned id,BYTE* asset){
        if(!id || !asset)return;
        for(unsigned i=0;i<count;i++)if(picked[i]==asset){
            // During a page rebuild two buttons can temporarily refer to one asset.
            if(!button[i])button[i]=id;
            else if(button[i]!=id)button[i]=~0u;
        }
    }
    DWORD inFan(const UiLayout& ui)const{
        DWORD bits=0;
        for(unsigned k=0;k<count;k++){
            if(!button[k] || button[k]==~0u)continue;
            for(unsigned i=0;i<ui.count;i++)if(ui.card[i] && ui.buttons[i].id==button[k]){
                auto& b=ui.buttons[i];
                unsigned slot=0;
                for(unsigned j=0;j<ui.count;j++)if(ui.card[j]){
                    auto& a=ui.buttons[j];
                    if(a.l+a.r<b.l+b.r || (a.l+a.r==b.l+b.r && j<i))slot++;
                }
                if(slot<12)bits|=1u<<slot;
                break;
            }
        }
        return bits;
    }
};
inline HandInfo read(BYTE* base,const GameBuild& build,BYTE* progress,BYTE* page,DiscardMarks* marks=nullptr){
    if(marks)*marks={};
    HandInfo info={};
    auto pool=(BYTE**)(base+build.names);
    __try{
        if(progress && NativeCoinScan::alive(base,build,progress)){
            auto cls=*(BYTE**)(progress+16);
            auto off=arrayOffset(pool,cls,"CurrentSkillItems");
            if(off){
                auto items=*(Items*)(progress+off);
                if(valid(items)){
                    for(int j=0;j<items.n;++j){
                        auto obj=items.data[j];
                        if(!NativeCoinScan::alive(base,build,obj))break;
                        auto type=*(BYTE**)(obj+16);
                        if(!namedWidget(pool,type,"BCS_SkillItemDataAsset"))break;
                        DWORD field=NativeCoinScan::property(pool,type,"SkillItemID",4,0x28);
                        if(!field || !(info.faces[j]=face(*(DWORD*)(obj+field))))break;
                        if(j+1==items.n)info.count=BYTE(items.n);
                    }
                }
            }
        }
    }__except(EXCEPTION_EXECUTE_HANDLER){info.count=0;}
    __try{
        if(!page || !NativeCoinScan::alive(base,build,page))return info;
        auto cls=*(BYTE**)(page+16);
        // DiscardSelection is inherited by the V2 Blueprint.
        for(int i=0;cls && i<12;i++,cls=*(BYTE**)(cls+0x40)){
            if(!namedWidget(pool,cls,"BCS_HandCardsWidget"))continue;
            auto prop=NativeCoinScan::property(pool,cls,"DiscardSelection",8);
            if(!prop)break;
            auto selection=*(BYTE**)(page+prop);
            if(!NativeCoinScan::alive(base,build,selection))break;
            auto type=*(BYTE**)(selection+16);
            // Verified for the current build against both read-only count
            // accessors. Reject a changed layout instead of guessing a limit.
            if(!namedWidget(pool,type,"BCS_HandDiscardSelection") || *(DWORD*)(type+0x58)<0x5c ||
               arrayOffset(pool,type,"AvailableItems")!=0x38 || arrayOffset(pool,type,"SelectedItems")!=0x48)break;
            auto all=*(Items*)(selection+0x38),chosen=*(Items*)(selection+0x48);
            int need=*(int*)(selection+0x58);
            if(!valid(all) || !valid(chosen) || need<=0 || need>all.n || chosen.n>all.n)break;
            DWORD mask=0;
            for(int j=0;j<chosen.n;j++){
                int k=0;
                while(k<all.n && all.data[k]!=chosen.data[j])++k;
                if(!chosen.data[j] || k>=all.n || (mask&(1u<<k)))return info;
                if(marks)marks->picked[j]=chosen.data[j];
                mask|=1u<<k;
            }
            if(marks)marks->count=chosen.n;
            info.marked=mask;info.required=BYTE(need);info.selected=BYTE(chosen.n);
            break;
        }
    }__except(EXCEPTION_EXECUTE_HANDLER){info.marked=info.required=info.selected=0;}
    return info;
}
}
