#include <windows.h>
#include <intrin.h>
#include <stdio.h>
#include <stdint.h>
struct V { double x,y,z; };
using Trace=bool(*)(void*,void*,const V*,const V*,const void*,int,const void*,const void*,const void*);
static Trace original;
static uintptr_t base;
static SRWLOCK lock=SRWLOCK_INIT;
static bool observe(void* w,void* hit,const V* a,const V* b,const void* rotation,int channel,const void* shape,const void* q,const void* response){
 uintptr_t caller=(uintptr_t)_ReturnAddress()-base;
 bool result=original(w,hit,a,b,rotation,channel,shape,q,response);
 if(TryAcquireSRWLockExclusive(&lock)){
  static uintptr_t callers[32]={};static ULONGLONG ticks[32]={};
  int slot=-1;for(int i=0;i<32;i++){if(callers[i]==caller||!callers[i]){slot=i;callers[i]=caller;break;}}
  auto now=GetTickCount64();
  if(slot>=0&&now-ticks[slot]>1000){ticks[slot]=now;FILE*f=nullptr;fopen_s(&f,"B:/vr demon/log/scene_sweep.log","a");if(f){
   fprintf(f,"%llu caller=%llx channel=%d hit=%d start=(%.1f,%.1f,%.1f) end=(%.1f,%.1f,%.1f)\n",now,(unsigned long long)caller,channel,result,a->x,a->y,a->z,b->x,b->y,b->z);fclose(f);}}
  ReleaseSRWLockExclusive(&lock);
 }
 return result;
}
static void jump(BYTE*p,void*t){p[0]=0xff;p[1]=0x25;*(DWORD*)(p+2)=0;*(void**)(p+6)=t;}
static DWORD WINAPI install(void*){
 base=(uintptr_t)GetModuleHandleW(nullptr);BYTE*entry=(BYTE*)base+0x2638680;
 BYTE expected[]={0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x74,0x24,0x10};
 if(memcmp(entry,expected,sizeof(expected)))return 1;
 BYTE*s=nullptr;uintptr_t start=((uintptr_t)entry+65535)&~uintptr_t(65535);
 for(uintptr_t n=0;n<0x70000000;n+=65536){s=(BYTE*)VirtualAlloc((void*)(start+n),4096,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE);if(s)break;}
 if(!s)return 2;jump(s,(void*)&observe);memcpy(s+16,entry,5);jump(s+21,entry+5);original=(Trace)(s+16);
 DWORD old;if(!VirtualProtect(entry,5,PAGE_EXECUTE_READWRITE,&old))return 3;
 BYTE patch[5]={0xe9,0,0,0,0};*(INT32*)(patch+1)=(INT32)(s-entry-5);
 FlushInstructionCache(GetCurrentProcess(),s,40);memcpy(entry,patch,5);FlushInstructionCache(GetCurrentProcess(),entry,5);VirtualProtect(entry,5,old,&old);
 return 0;
}
BOOL WINAPI DllMain(HINSTANCE h,DWORD r,LPVOID){if(r==DLL_PROCESS_ATTACH){DisableThreadLibraryCalls(h);HANDLE t=CreateThread(nullptr,0,install,nullptr,0,nullptr);if(t)CloseHandle(t);}return TRUE;}

