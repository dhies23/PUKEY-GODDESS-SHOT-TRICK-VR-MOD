// Read-only physical action probe. Background application: never starts SteamVR.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include "pvr_paths.h"
#include <cstdlib>
#include "third_party/openvr.h"
#include "frame_input_state.h"
#include "finger_input.h"
int main(int argc,char**argv) {
 setvbuf(stdout,nullptr,_IONBF,0);
 HMODULE dll=nullptr;
 wchar_t runtime[32768]={};
 DWORD len=GetEnvironmentVariableW(L"PUKEVR_OPENVR_DLL",runtime,32768);
 if(len && len<32768) dll=LoadLibraryW(runtime);
 if(!dll){printf("OpenVR DLL unavailable\n");return 2;}
 auto init=(uint32_t(*)(vr::EVRInitError*,vr::EVRApplicationType,const char*))GetProcAddress(dll,"VR_InitInternal2");
 auto get=(void*(*)(const char*,vr::EVRInitError*))GetProcAddress(dll,"VR_GetGenericInterface");
 auto stop=(void(*)())GetProcAddress(dll,"VR_ShutdownInternal");
 if(!init||!get||!stop)return 2;
 vr::EVRInitError err=vr::VRInitError_None;
 init(&err,vr::VRApplication_Background,nullptr);
 if(err){printf("OpenVR error %d: %s\n",int(err),int(err)==215?"Wireless headset not connected. Connect it to SteamVR, then retry.":"Check SteamVR and headset connection, then retry.");return 3;}
 auto system=(vr::IVRSystem*)get(vr::IVRSystem_Version,&err);
 if(!system||err){printf("IVRSystem unavailable %d\n",err);stop();return 4;}
 auto input=(vr::IVRInput*)get(vr::IVRInput_Version,&err);
 if(!input||err){printf("IVRInput unavailable %d\n",err);stop();return 4;}
 auto e=input->SetActionManifestPath(pvr_path("frame_input\\actions.json"));
 printf("SetActionManifestPath=%d\n",e);
 if(e){stop();return 5;}
 const char* names[]={"a","b","x","y","up","down","left","right","back","start","lb","rb","ls","rs","lg","rg","lstick","rstick","lt","rt"};
 vr::VRActionHandle_t handles[20]={};
 for(int i=0;i<20;i++){char path[128];sprintf_s(path,"/actions/frame/in/%s",names[i]);e=input->GetActionHandle(path,&handles[i]);if(e){printf("handle %s=%d\n",names[i],e);stop();return 6;}}
 vr::VRActiveActionSet_t set={};e=input->GetActionSetHandle("/actions/frame",&set.ulActionSet);if(e){stop();return 6;}
 bool handsOnly=argc>1 && strcmp(argv[1],"--fingers-only")==0;
 bool bridge=argc>1 && strcmp(argv[1],"--bridge")==0;
 HANDLE map=bridge?CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,48,PVR_FRAME_NAME):nullptr;
 PvrFrameInput* shared=map?(PvrFrameInput*)MapViewOfFile(map,FILE_MAP_WRITE,0,0,48):nullptr;
 if(bridge&&!shared){stop();return 9;}
 int seconds=(bridge||handsOnly)?(argc>2?atoi(argv[2]):86400):(argc>1?atoi(argv[1]):15);if(seconds<1)seconds=15;
 HANDLE parent=(bridge&&argc>3)?OpenProcess(SYNCHRONIZE,FALSE,(DWORD)strtoul(argv[3],nullptr,10)):nullptr;
 if(bridge&&argc>3&&!parent){stop();return 10;}
 ULONGLONG end=GetTickCount64()+seconds*1000;unsigned activeSeen=0,previous=~0u;int frames=0;
 vr::VRActionHandle_t skeleton[2]={};
 for(int h=0;h<2;h++){
    auto err=input->GetActionHandle(h?"/actions/frame/in/right_hand":"/actions/frame/in/left_hand",&skeleton[h]);
    if(err){printf("skeleton handle %d error=%d\n",h,err);skeleton[h]=0;}
 }
 HANDLE fingerMap=(bridge||handsOnly)?CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(FingerPacket),fingerMapName):nullptr;
 auto hands=fingerMap?(FingerPacket*)MapViewOfFile(fingerMap,FILE_MAP_WRITE,0,0,sizeof(FingerPacket)):nullptr;
 unsigned lastHands=~0u,seenHands=0;
 unsigned connected=0;
 bool frameDevice=false;
 std::string previousTypes;
 while(GetTickCount64()<end){
  if(frames%25==0){
   std::string types;
   int count=0,matched=0;connected=0;
   for(int hand=0;hand<2;hand++){
    auto idx=system->GetTrackedDeviceIndexForControllerRole(hand?vr::TrackedControllerRole_RightHand:vr::TrackedControllerRole_LeftHand);
    char type[256]={},model[256]={};
    if(idx!=vr::k_unTrackedDeviceIndexInvalid && system->IsTrackedDeviceConnected(idx)){
     ++count; connected|=1u<<hand;
     system->GetStringTrackedDeviceProperty(idx,vr::Prop_ControllerType_String,type,sizeof(type));
     system->GetStringTrackedDeviceProperty(idx,vr::Prop_ModelNumber_String,model,sizeof(model));
     if(!_stricmp(type,"frame_controller")) ++matched;
    }
    types+=hand?" right=":"left=";
    types+=std::string(type)+"("+model+")";
   }
   bool detected=count && matched==count;
   if(frameDevice && !detected && shared){
    // Stop publishing old held inputs immediately on a role change.
    InterlockedExchange(&shared->seq,shared->seq|1);
    shared->active=shared->buttons=0;
    memset(shared->axes,0,sizeof(shared->axes));
    MemoryBarrier();
    InterlockedIncrement(&shared->seq);
   }
   frameDevice=detected;
   if(types!=previousTypes){
    printf("%s route=%s\n",types.c_str(),frameDevice?"Steam Frame":"OpenXR");
    previousTypes=types;
   }
  }
  if(parent && WaitForSingleObject(parent,0)!=WAIT_TIMEOUT)break;
  e=input->UpdateActionState(&set,sizeof(set),1);if(e){printf("sync=%d\n",e);stop();return 7;}
  FingerPacket packet={};
  for(int h=0;h<2;h++){
    vr::InputSkeletalActionData_t data={};
    if(!(connected&(1u<<h)) || !skeleton[h] || input->GetSkeletalActionData(skeleton[h],&data,sizeof(data)) || !data.bActive)continue;
    vr::VRSkeletalSummaryData_t summary={};
    vr::EVRSkeletalTrackingLevel level=vr::VRSkeletalTracking_Estimated;
    input->GetSkeletalTrackingLevel(skeleton[h],&level);
    if(input->GetSkeletalSummaryData(skeleton[h],vr::VRSummaryType_FromAnimation,&summary))continue;
    auto& pose=packet.hand[h];pose.level=(int)level;
    memcpy(pose.curl,summary.flFingerCurl,sizeof(pose.curl));
    memcpy(pose.spread,summary.flFingerSplay,sizeof(pose.spread));
    if(cleanPose(pose))packet.valid|=1u<<h;
  }
  if(hands){
    InterlockedExchange(&hands->seq,hands->seq|1);
    hands->tick=GetTickCount64();hands->valid=packet.valid;
    memcpy(hands->hand,packet.hand,sizeof(packet.hand));
    InterlockedIncrement(&hands->seq);
  }
  if(packet.valid!=lastHands || (!bridge && frames%25==0)){
    printf("[fingers] valid=%u",packet.valid);
    for(int h=0;h<2;h++)if(packet.valid&(1<<h)){
        auto& f=packet.hand[h];
        printf(" %c level=%d curl",h?'R':'L',f.level);
        for(float x:f.curl)printf(" %.2f",x);
        printf(" spread");for(float x:f.spread)printf(" %.2f",x);
    }
    puts("");lastHands=packet.valid;
  }
  seenHands|=packet.valid;
  if(!frameDevice){++frames;Sleep(packet.valid?10:40);continue;}
  unsigned bits=0,active=0;float axes[6]={};
  for(int i=0;i<16;i++){vr::InputDigitalActionData_t d={};e=input->GetDigitalActionData(handles[i],&d,sizeof(d),vr::k_ulInvalidInputValueHandle);if(!e&&d.bActive){active|=1u<<i;if(d.bState)bits|=1u<<i;}}
  for(int i=16;i<20;i++){vr::InputAnalogActionData_t d={};e=input->GetAnalogActionData(handles[i],&d,sizeof(d),vr::k_ulInvalidInputValueHandle);if(!e&&d.bActive){active|=1u<<i;if(i<18){axes[(i-16)*2]=d.x;axes[(i-16)*2+1]=d.y;}else axes[i-14]=d.x;}}
  if(shared){InterlockedExchange(&shared->seq,shared->seq|1);shared->magic=0x4652414d;shared->tick=GetTickCount64();shared->active=active;shared->buttons=bits;memcpy(shared->axes,axes,sizeof(axes));MemoryBarrier();InterlockedIncrement(&shared->seq);}
  activeSeen|=active;
  static unsigned lastActive=0,lastTriggers=0;
  unsigned triggers=(axes[4]>=((lastTriggers&1)?.25f:.55f)?1:0)|(axes[5]>=((lastTriggers&2)?.25f:.55f)?2:0);
  if(bits!=previous||active!=lastActive||triggers!=lastTriggers||frames%100==0){printf("active=%05x buttons=%04x L=(%.3f,%.3f) R=(%.3f,%.3f) triggers=(%.3f,%.3f) pressed=",active,bits,axes[0],axes[1],axes[2],axes[3],axes[4],axes[5]);for(int i=0;i<16;i++)if(bits&(1u<<i))printf("%s ",names[i]);if(triggers&1)printf("lt ");if(triggers&2)printf("rt ");puts("");previous=bits;lastActive=active;lastTriggers=triggers;}
  ++frames;Sleep(10);
 }
 stop();printf("frames=%d activeSeen=%05x\n",frames,activeSeen);return (activeSeen||seenHands)?0:8;
}
