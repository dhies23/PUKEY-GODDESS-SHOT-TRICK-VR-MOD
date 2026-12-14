// Standalone live Slate chain shim. No injector. Build with build_slatefix.bat.
// ABI model transcribed from UE_5.8 headers (not a proof of the game's ABI):
// SlateCore/Public/Rendering/{SlateRenderBatch.h,RenderingCommon.h}, Layout/Clipping.h;
// Core/Public/{Math/Vector4.h,Misc/Optional.h,Containers/ArrayView.h};
// SlateRHIRenderer/Private/SlateRHIRenderingPolicy.h; RHI/Public/RHIDefinitions.h.
// Dump first. Explicit abi=580 acknowledges external verification of this model.
// Immutable deep copies are retained until process exit, bounded by memory_mb.
// On exhaustion fail closed to one unchanged call. NEVER unload this chained DLL.
// Config: B:\vr demon\out\slatefix.ini, section [slatefix], hot read each second.
// mode=0 unchanged+dump, 1 duplicate unchanged matrix, 2 matrix-only, 3 matrix+clip.
// abi=580 width=3840 height=2160 memory_mb=256 dump_batches=32 dump_every_ms=5000
// eye0_sx=.5 eye0_sy=1 eye0_tx=-.5 eye0_ty=0 (clip-space affine); eye1_tx=.5.
// Width/height MUST be verified full ElementsTexture viewport dimensions.
// Nonzero ElementsOffset, custom drawers, instancing, PostProcess reject stereo.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdarg.h>
#include <math.h>
#include <string.h>
#include <vector>
#include <unordered_map>
#include <new>

namespace abi58 {
struct V2 { float x,y; };
struct alignas(16) V4 { float x,y,z,w; };
struct Shader { V4 a,b,c; };
struct Zone { V2 tl,tr,bl,br; uint8_t bits; uint8_t pad[3]; };
struct Array { Zone* data; int32_t num,max; };
struct OptionalZone { Zone value; uint8_t set; uint8_t pad[3]; };
// WITH_SLATE_DEBUGGING=0 model. Debug fields follow Flags when enabled.
struct Clip { Array stencil; OptionalZone scissor; uint8_t flags; uint8_t pad[7]; };
struct Batch {
 Shader shader; V2 dynamic; const Clip* clip; const void* resource;
 void* instance; void* vertices; void* indices; void* custom;
 int32_t layer,vo,io,nv,ni,next,instanceCount,instanceOffset;
 uint16_t flags; uint8_t shaderType,primitive,effects,post; int8_t scene; uint8_t bits;
};
struct View { const Batch* data; int32_t num; int32_t pad; };
struct Range { int32_t min,max; };
struct alignas(16) Matrix { float m[16]; };
struct Rect { int32_t x0,y0,x1,y1; };
struct Time { double real,world; float deltaReal,deltaWorld; };
struct Inputs {
 void* stencil; void* elements; void* scene; uint8_t load;
 void* vb; void* ib; Matrix matrix; V2 offset; Rect rect;
 int32_t cursor[2]; Time time; int32_t gamut; float paperWhite;
 uint8_t post; float scale; bool wire,hdr,gamma,deficiency;
};
static_assert(sizeof(Zone)==36 && sizeof(OptionalZone)==40 && sizeof(Clip)==64,"clip ABI");
static_assert(sizeof(Batch)==144 && offsetof(Batch,clip)==56 && offsetof(Batch,nv)==116 && offsetof(Batch,next)==124,"batch ABI");
static_assert(sizeof(Inputs)==192 && offsetof(Inputs,matrix)==48 && offsetof(Inputs,load)==24 && offsetof(Inputs,scale)==180,"input ABI");
static_assert(sizeof(View)==16 && sizeof(Range)==8,"Win64 indirect view ABI");
}
using namespace abi58;
using Pass = void (*)(void*,const void*,const void*,const void*,int,Range);
static Pass previous=nullptr;
static SRWLOCK lock=SRWLOCK_INIT;
static HANDLE logfile=INVALID_HANDLE_VALUE;
static const char* ini="B:\\vr demon\\out\\slatefix.ini";
static uint64_t calls=0,lastDump=0,retained=0;
static bool capReported=false;
struct Eye { float sx,sy,tx,ty; };
struct Config { int mode=0,abi=0,w=0,h=0,dump=32,period=5000; uint64_t cap=256ull<<20; Eye e[2]={{.5f,1,-.5f,0},{.5f,1,.5f,0}}; };
static Config cfg;
static void logline(const char* f,...) {
 char b[2048]; va_list a; va_start(a,f); int n=vsnprintf(b,sizeof(b)-3,f,a); va_end(a);
 if(n<0)return; if(n>2044)n=2044; b[n++]='\r';b[n++]='\n';DWORD out; if(logfile!=INVALID_HANDLE_VALUE)WriteFile(logfile,b,n,&out,nullptr);
}
static bool readmem(const void* p,void* dst,size_t n) {
 if(!p)return false; SIZE_T got=0;return ReadProcessMemory(GetCurrentProcess(),p,dst,n,&got)&&got==n;
}
static bool exists(const char* p) { DWORD a=GetFileAttributesA(p);return a!=INVALID_FILE_ATTRIBUTES && !(a&FILE_ATTRIBUTE_DIRECTORY); }
static int integer(const char* k,int d) {return (int)GetPrivateProfileIntA("slatefix",k,d,ini);}
static float real(const char* k,float d) {char def[32],out[64];snprintf(def,sizeof(def),"%.9g",d);GetPrivateProfileStringA("slatefix",k,def,out,sizeof(out),ini);return (float)atof(out);}
static void config() {
 static uint64_t at=0;uint64_t now=GetTickCount64();if(at&&now-at<1000)return;at=now;
 cfg.mode=integer("mode",0);cfg.abi=integer("abi",0);cfg.w=integer("width",0);cfg.h=integer("height",0);
 cfg.dump=integer("dump_batches",32);if(cfg.dump<0)cfg.dump=0;if(cfg.dump>256)cfg.dump=256;
 cfg.period=integer("dump_every_ms",5000);if(cfg.period<1000)cfg.period=1000;
 int mb=integer("memory_mb",256);if(mb<16)mb=16;if(mb>1024)mb=1024;cfg.cap=(uint64_t)mb<<20;
 for(int e=0;e<2;e++){char k[32];snprintf(k,sizeof(k),"eye%d_sx",e);cfg.e[e].sx=real(k,.5f);snprintf(k,sizeof(k),"eye%d_sy",e);cfg.e[e].sy=real(k,1);snprintf(k,sizeof(k),"eye%d_tx",e);cfg.e[e].tx=real(k,e?.5f:-.5f);snprintf(k,sizeof(k),"eye%d_ty",e);cfg.e[e].ty=real(k,0);}
}
static bool validZone(const Zone& z) {
 const V2 p[]={z.tl,z.tr,z.bl,z.br}; for(auto v:p)if(!isfinite(v.x)||!isfinite(v.y)||fabsf(v.x)>1e7f||fabsf(v.y)>1e7f)return false;
 return (z.bits&~7)==0;
}
static void zoneTransform(Zone& z,const Eye& e,int w,int h) {
 // NDC x=2*x/W-1, y=1-2*y/H; apply same affine as Matrix.
 const float dx=(1-e.sx+e.tx)*w*.5f,dy=(1-e.sy-e.ty)*h*.5f;
 V2* p[]={&z.tl,&z.tr,&z.bl,&z.br};for(auto v:p){v->x=e.sx*v->x+dx;v->y=e.sy*v->y+dy;}
}
struct ClipCopy { Clip state{}; std::vector<Zone> zones; };
static bool snapshot(View v,std::vector<Batch>& batches,std::unordered_map<const Clip*,ClipCopy>& clips,int first,bool dump) {
 if(v.num<0||v.num>8192||first<0||first>=v.num)return false;
 batches.resize(v.num); if(!readmem(v.data,batches.data(),batches.size()*sizeof(Batch)))return false;
 std::vector<uint8_t> seen(v.num,0);int count=0;
 for(int i=first;i!=-1;) {
  if(i<0||i>=v.num||seen[i])return false; seen[i]=1;const Batch& b=batches[i];
  if(b.nv<0||b.ni<0||b.vo<0||b.io<0||b.nv>10000000||b.ni>10000000||b.shaderType>10||b.primitive>2)return false;
  bool valid=(b.nv>0&&b.ni>0)||b.custom||b.shaderType==6;
  if(valid&&dump&&count<cfg.dump)logline("batch[%d] layer=%d shader=%u vertices=%d indices=%d next=%d clip=%p resource=%p dyn=%.3f,%.3f valid=1",i,b.layer,b.shaderType,b.nv,b.ni,b.next,b.clip,b.resource,b.dynamic.x,b.dynamic.y);
  if(valid&&b.clip&&clips.find(b.clip)==clips.end()) {
   ClipCopy c;if(!readmem(b.clip,&c.state,sizeof(c.state)))return false;
   if(c.state.scissor.set>1||c.state.flags>1||c.state.stencil.num<0||c.state.stencil.num>256||c.state.stencil.max<c.state.stencil.num)return false;
   if(c.state.scissor.set&&!validZone(c.state.scissor.value))return false;
   c.zones.resize(c.state.stencil.num);if(!c.zones.empty()&&!readmem(c.state.stencil.data,c.zones.data(),c.zones.size()*sizeof(Zone)))return false;
   for(auto& z:c.zones)if(!validZone(z))return false;
   if(dump&&count<cfg.dump) {
    logline(" clip=%p method=%s stencil=%d flags=%u",b.clip,c.state.scissor.set?"scissor":"stencil",c.state.stencil.num,c.state.flags);
    auto print=[](const Zone& z){logline("  zone TL=%.3f,%.3f TR=%.3f,%.3f BL=%.3f,%.3f BR=%.3f,%.3f bits=%u",z.tl.x,z.tl.y,z.tr.x,z.tr.y,z.bl.x,z.bl.y,z.br.x,z.br.y,z.bits);};
    if(c.state.scissor.set)print(c.state.scissor.value); for(auto& z:c.zones)print(z);
   }
   clips.emplace(b.clip,std::move(c));
  }
  if(valid)++count;i=b.next;
 }
 if(dump)logline("active_valid=%d view_num=%d unique_clips=%zu model=UE58 candidate_not_binary_proof",count,v.num,clips.size());
 return count>0;
}
// Each retained blob includes inputs, view, batch array, all clips and all stencil quads.
// No frame-count retirement: no proven RDG/RHI completion callback exists in this shim.
struct alignas(16) Saved { Inputs in; View view; };
static Saved* copyEye(const Inputs& in,const std::vector<Batch>& b,const std::unordered_map<const Clip*,ClipCopy>& clips,const Eye& e,bool transform,bool clipFix,bool dump) {
 size_t bytes=sizeof(Saved)+b.size()*sizeof(Batch); for(auto& c:clips)bytes+=sizeof(Clip)+c.second.zones.size()*sizeof(Zone)+15;
 const size_t committed=(bytes+4095)&~size_t(4095);
 if(retained+committed>cfg.cap)return nullptr;
 BYTE* mem=(BYTE*)VirtualAlloc(nullptr,bytes,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);if(!mem)return nullptr;
 retained+=((bytes+4095)&~size_t(4095));auto s=(Saved*)mem;s->in=in;s->view={reinterpret_cast<Batch*>(mem+sizeof(Saved)),(int)b.size(),0};
 Batch* dst=(Batch*)s->view.data;memcpy(dst,b.data(),b.size()*sizeof(Batch));BYTE* p=(BYTE*)(dst+b.size());
 std::unordered_map<const Clip*,const Clip*> mapping;
 for(auto& kv:clips){p=(BYTE*)(((uintptr_t)p+7)&~uintptr_t(7));auto c=(Clip*)p;p+=sizeof(Clip);*c=kv.second.state;
  c->stencil.data=(Zone*)p;c->stencil.max=c->stencil.num=(int)kv.second.zones.size();
  if(!kv.second.zones.empty())memcpy(p,kv.second.zones.data(),kv.second.zones.size()*sizeof(Zone));p+=kv.second.zones.size()*sizeof(Zone);
  if(clipFix){if(c->scissor.set)zoneTransform(c->scissor.value,e,cfg.w,cfg.h);for(int j=0;j<c->stencil.num;j++)zoneTransform(c->stencil.data[j],e,cfg.w,cfg.h);}
  if(dump&&c->scissor.set)logline("eye clip old=%p new=%p TL=%.3f,%.3f BR=%.3f,%.3f",kv.first,c,c->scissor.value.tl.x,c->scissor.value.tl.y,c->scissor.value.br.x,c->scissor.value.br.y);
  mapping.emplace(kv.first,c);
 }
 for(size_t i=0;i<b.size();i++){auto it=mapping.find(b[i].clip);if(it!=mapping.end())dst[i].clip=it->second;}
 if(transform)for(int r=0;r<4;r++){s->in.matrix.m[r*4]=in.matrix.m[r*4]*e.sx+in.matrix.m[r*4+3]*e.tx;s->in.matrix.m[r*4+1]=in.matrix.m[r*4+1]*e.sy+in.matrix.m[r*4+3]*e.ty;}
 return s;
}
static void detour(void* gb,const void* policy,const void* input,const void* view,int first,Range range) {
 // Serialize state, not the downstream render function. All published buffers immutable.
 AcquireSRWLockExclusive(&lock);++calls;config();bool dump=GetTickCount64()-lastDump>=(uint64_t)cfg.period;
 if(dump)lastDump=GetTickCount64();Inputs in{};View v{};Saved* eyes[2]={};bool ok=false;
 try {
  bool readable=readmem(input,&in,sizeof(in))&&readmem(view,&v,sizeof(v));
  if(dump)logline("call=%llu mode=%d abi=%d inputs=%p view=%p first=%d layer=[%d,%d] load=%u rect=%d,%d,%d,%d offset=%.3f,%.3f M00=%.9g M11=%.9g M30=%.9g M31=%.9g retained=%llu readable=%d",calls,cfg.mode,cfg.abi,input,view,first,range.min,range.max,in.load,in.rect.x0,in.rect.y0,in.rect.x1,in.rect.y1,in.offset.x,in.offset.y,in.matrix.m[0],in.matrix.m[5],in.matrix.m[12],in.matrix.m[13],retained,readable);
  std::vector<Batch> batches;std::unordered_map<const Clip*,ClipCopy> clips;
  bool model=readable&&snapshot(v,batches,clips,first,dump);
  bool once=exists("B:\\vr demon\\hud_dup_once");
  // The old layer polls once per second; require marker continuously seen for >2s.
  static uint64_t onceSince=0;if(!once)onceSince=0;else if(!onceSince)onceSince=GetTickCount64();
  ok=model&&cfg.mode>=1&&cfg.mode<=3&&cfg.abi==580&&onceSince&&GetTickCount64()-onceSince>2500&&in.load<=2&&in.offset.x==0&&in.offset.y==0;
  for(float x:in.matrix.m)if(!isfinite(x))ok=false;
  if(cfg.mode>=2&&(cfg.w<2||cfg.h<2||cfg.w>32768||cfg.h>32768))ok=false;
  for(auto e:cfg.e)if(!isfinite(e.sx)||!isfinite(e.sy)||!isfinite(e.tx)||!isfinite(e.ty)||e.sx<=0||e.sy<=0||e.sx>2||e.sy>2||fabsf(e.tx)>2||fabsf(e.ty)>2)ok=false;
  // Require affine orthographic pixel mapping: homogeneous w=1, z-independent xy.
  if(cfg.mode>=2&&(fabsf(in.matrix.m[3])>1e-6f||fabsf(in.matrix.m[7])>1e-6f||fabsf(in.matrix.m[11])>1e-6f||fabsf(in.matrix.m[15]-1)>1e-6f))ok=false;
  if(ok)for(auto& b:batches)if(b.custom||b.instance||b.shaderType==6)ok=false;
  if(ok) {
   eyes[0]=copyEye(in,batches,clips,cfg.e[0],cfg.mode>=2,cfg.mode==3,dump);
   eyes[1]=copyEye(in,batches,clips,cfg.e[1],cfg.mode>=2,cfg.mode==3,dump);
   ok=eyes[0]&&eyes[1];if(ok)eyes[1]->in.load=1; // RHIDefinitions.h ELoad; first remains incoming.
   if(!ok&&!capReported){logline("allocation/cap reached; SINGLE unchanged fallback. No retained storage freed.");capReported=true;}
  }
  if(dump)logline("decision=%s model_valid=%d marker=%d first_load=%u second_load=1",ok?"TWO_EYES":"SINGLE",model,once,in.load);
 }catch(...){ok=false;logline("snapshot allocation failure; SINGLE fallback");}
 ReleaseSRWLockExclusive(&lock);
 if(ok){previous(gb,policy,&eyes[0]->in,&eyes[0]->view,first,range);previous(gb,policy,&eyes[1]->in,&eyes[1]->view,first,range);}else previous(gb,policy,input,view,first,range);
}
static DWORD WINAPI start(void*) {
 CreateDirectoryA("B:\\vr demon\\log",nullptr);
 logfile=CreateFileA("B:\\vr demon\\log\\slatefix.log",FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
 logline("slatefix: UE58 header model batch=%zu clip=%zu zone=%zu inputs=%zu; default DIAGNOSTIC; no runtime ABI proof",sizeof(Batch),sizeof(Clip),sizeof(Zone),sizeof(Inputs));
 BYTE* base=(BYTE*)GetModuleHandleW(nullptr);BYTE* fn=base+0x31BB800;BYTE head[5],stub[14];
 if(!exists("B:\\vr demon\\hud_dup_once")){logline("REFUSE: hud_dup_once missing");return 1;}
 if(!readmem(fn,head,sizeof(head))||head[0]!=0xE9){logline("REFUSE: expected existing E9 chain only");return 2;}
 int32_t rel;memcpy(&rel,head+1,4);BYTE* relay=fn+5+rel;
 if(!readmem(relay,stub,sizeof(stub))||stub[0]!=0xff||stub[1]!=0x25||memcmp(stub+2,"\0\0\0\0",4)){logline("REFUSE: unsupported relay (requires FF25 rip+0)");return 3;}
 void* prev;memcpy(&prev,stub+6,8);MEMORY_BASIC_INFORMATION mbi{};
 if(!VirtualQuery(prev,&mbi,sizeof(mbi))||mbi.State!=MEM_COMMIT||!(mbi.Protect&(PAGE_EXECUTE|PAGE_EXECUTE_READ|PAGE_EXECUTE_READWRITE|PAGE_EXECUTE_WRITECOPY))){logline("REFUSE: previous target non-executable");return 4;}
 // Locked CMPXCHG64 supports the unaligned +6 relay slot on x64. Refuse cache-line split.
 if(((uintptr_t)(relay+6)&63)>56){logline("REFUSE: relay pointer spans cache lines");return 5;}
 HMODULE pin; if(!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,(LPCSTR)&detour,&pin))return 6;
 previous=(Pass)prev;MemoryBarrier();DWORD old;
 if(!VirtualProtect(relay+6,8,PAGE_EXECUTE_READWRITE,&old))return 7;
 void* found=InterlockedCompareExchangePointer((PVOID volatile*)(relay+6),(void*)&detour,prev);
 DWORD ignored;VirtualProtect(relay+6,8,old,&ignored);FlushInstructionCache(GetCurrentProcess(),relay,14);
 logline("chain fn=%p relay=%p previous=%p new=%p installed=%d PINNED; mode=0 rollback only",fn,relay,prev,&detour,found==prev);
 return found==prev?0:8;
}
extern "C" __declspec(dllexport) int SlateFixSelfTest() {
 Zone original{{0,0},{3840,0},{0,2160},{3840,2160},7,{}};
 Zone z=original;zoneTransform(z,Eye{.5f,1,.5f,0},3840,2160);
 if(z.tl.x!=1920||z.br.x!=3840||z.tl.y!=0||z.br.y!=2160||z.bits!=7)return 1;
 z=original;zoneTransform(z,Eye{.5f,1,-.5f,0},3840,2160);
 if(z.tl.x!=0||z.br.x!=1920)return 2;
 z=original;zoneTransform(z,Eye{.75f,.5f,.1f,.2f},3840,2160);
 if(fabsf(z.tl.x-672)>0.01f||fabsf(z.tl.y-324)>0.01f)return 3;
 Clip clip{};clip.scissor.set=1;clip.scissor.value=original;clip.stencil={&original,1,1};
 Batch b{};b.nv=4;b.ni=6;b.next=-1;b.primitive=2;b.shaderType=2;b.clip=&clip;
 View v{&b,1,0};std::vector<Batch> batches;std::unordered_map<const Clip*,ClipCopy> clips;
 if(!snapshot(v,batches,clips,0,false))return 4;
 b.next=0;if(snapshot(v,batches,clips,0,false))return 5;b.next=-1;
 batches.clear();clips.clear();if(!snapshot(v,batches,clips,0,false))return 6;
 Inputs in{};in.load=2;in.matrix.m[0]=2.f/3840;in.matrix.m[5]=-2.f/2160;in.matrix.m[12]=-1;in.matrix.m[13]=1;in.matrix.m[15]=1;
 cfg.w=3840;cfg.h=2160;
 Saved* s=copyEye(in,batches,clips,Eye{.5f,1,.5f,0},true,true,false);
 if(!s||s->in.load!=2||s->view.data[0].clip==&clip)return 7;
 clip.scissor.value.tl.x=999;original.tl.x=888;b.nv=999;
 if(s->view.data[0].nv!=4||s->view.data[0].clip->scissor.value.tl.x!=1920||s->view.data[0].clip->stencil.data[0].tl.x!=1920)return 8;
 if(fabsf(s->in.matrix.m[12])>1e-6f||fabsf(s->in.matrix.m[0]-1.f/3840)>1e-6f)return 9;
 return 0;
}
#ifdef SLATEFIX_TEST_MAIN
int main() {int r=SlateFixSelfTest();printf("SlateFix ABI/affine/scissor/stencil/deep-copy/cycle tests: %s (%d)\n",r?"FAIL":"PASS",r);return r;}
#endif
BOOL WINAPI DllMain(HINSTANCE mod,DWORD reason,LPVOID) {
 if(reason==DLL_PROCESS_ATTACH){DisableThreadLibraryCalls(mod);
  // Test harness can suppress hooking before LoadLibrary; normal loader does not set this.
  if(GetEnvironmentVariableA("SLATEFIX_SELFTEST",nullptr,0)==0){HANDLE h=CreateThread(nullptr,0,start,nullptr,0,nullptr);if(h)CloseHandle(h);}
 }return TRUE;
}
