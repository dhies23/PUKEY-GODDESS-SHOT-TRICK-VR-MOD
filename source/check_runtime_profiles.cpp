#include "pvr_controller.h"
static XrResult XRAPI_PTR skipSession(XrSession,const XrSessionActionSetsAttachInfo*){return XR_ERROR_SESSION_NOT_READY;}
static XrResult XRAPI_PTR skipSpace(XrSession,const XrActionSpaceCreateInfo*,XrSpace*){return XR_ERROR_SESSION_NOT_READY;}
int main(){
 auto loader=LoadLibraryW(pvr_path_w(L"build/openxr_loader.dll"));
 if(!loader)return 2;
 auto create=(PFN_xrCreateInstance)GetProcAddress(loader,"xrCreateInstance");
 auto destroy=(PFN_xrDestroyInstance)GetProcAddress(loader,"xrDestroyInstance");
 if(!create||!destroy)return 3;
 XrInstanceCreateInfo info={XR_TYPE_INSTANCE_CREATE_INFO};
 strcpy_s(info.applicationInfo.applicationName,"PukeVR Binding Check");
 info.applicationInfo.apiVersion=XR_MAKE_VERSION(1,0,0);
 XrInstance inst{};
 auto r=create(&info,&inst);
 if(XR_FAILED(r)){printf("create instance failed %d\n",r);return 4;}
 #define LOAD(fn) p_##fn=(PFN_##fn)GetProcAddress(loader,#fn)
 LOAD(xrStringToPath);LOAD(xrCreateActionSet);LOAD(xrCreateAction);LOAD(xrSuggestInteractionProfileBindings);
 p_xrAttachSessionActionSets=skipSession;p_xrCreateActionSpace=skipSpace;
 PvrInitControllers(inst,(XrSession)1);
 printf("Runtime suggestions Index Touch Vive Motion Simple: %s\n",g_pvrCtrl.suggestLog);
 destroy(inst);
 return g_pvrCtrl.suggestCount==5?0:5;
}
