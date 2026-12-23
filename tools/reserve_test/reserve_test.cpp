// Reserve test: same frame loop as the headset program, small dark picture. Loses SteamVR's spare picture, tries ways back.
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_4.h>
#define XR_USE_GRAPHICS_API_D3D11
#define XR_USE_PLATFORM_WIN32
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>
#include <atomic>
#include <mmsystem.h>
static XrInstance I; static XrSession S; static XrSpace SP; static XrSwapchain SC; static std::vector<XrSwapchainImageD3D11KHR> IM;
static ID3D11Device* D; static ID3D11DeviceContext* C; static XrSystemId SY; static bool running=false; static int state=0;
static double F; static double Now(){LARGE_INTEGER c;QueryPerformanceCounter(&c);return c.QuadPart*1000.0/F;}
static void Spin(double ms){double t=Now()+ms;while(Now()<t)YieldProcessor();}
#define X(e) do{XrResult r_=(e);if(XR_FAILED(r_)){printf("FAIL %s = %d\n",#e,r_);fflush(stdout);}}while(0)
static void Poll(){XrEventDataBuffer e{XR_TYPE_EVENT_DATA_BUFFER};while(xrPollEvent(I,&e)==XR_SUCCESS){if(e.type==XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED){auto*s=(XrEventDataSessionStateChanged*)&e;state=s->state;printf("  state %d\n",state);
 if(state==XR_SESSION_STATE_READY){XrSessionBeginInfo b{XR_TYPE_SESSION_BEGIN_INFO};b.primaryViewConfigurationType=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;X(xrBeginSession(S,&b));running=true;}
 if(state==XR_SESSION_STATE_STOPPING){X(xrEndSession(S));running=false;}}
 e={XR_TYPE_EVENT_DATA_BUFFER};}}
static void MakeSession(){XrGraphicsBindingD3D11KHR g{XR_TYPE_GRAPHICS_BINDING_D3D11_KHR};g.device=D;XrSessionCreateInfo c{XR_TYPE_SESSION_CREATE_INFO};c.next=&g;c.systemId=SY;X(xrCreateSession(I,&c,&S));
 XrReferenceSpaceCreateInfo r{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};r.referenceSpaceType=XR_REFERENCE_SPACE_TYPE_LOCAL;r.poseInReferenceSpace.orientation.w=1;X(xrCreateReferenceSpace(S,&r,&SP));
 XrSwapchainCreateInfo s{XR_TYPE_SWAPCHAIN_CREATE_INFO};s.usageFlags=XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;s.format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;s.sampleCount=1;s.width=s.height=256;s.faceCount=s.arraySize=s.mipCount=1;X(xrCreateSwapchain(S,&s,&SC));
 uint32_t n=0;xrEnumerateSwapchainImages(SC,0,&n,nullptr);IM.assign(n,{XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR});xrEnumerateSwapchainImages(SC,n,&n,(XrSwapchainImageBaseHeader*)IM.data());}
static double share=0,period=13.9; static double lastEnd=0,lastWait=0; static XrTime lastDisp=0; static int skips=0; static double shift=0; static bool empty=false; static int trace=0;
static void Wait(XrFrameState&f){f={XR_TYPE_FRAME_STATE};XrFrameWaitInfo w{XR_TYPE_FRAME_WAIT_INFO};double t=Now();X(xrWaitFrame(S,&w,&f));lastWait=Now()-t;}
static void Begin(){XrFrameBeginInfo b{XR_TYPE_FRAME_BEGIN_INFO};X(xrBeginFrame(S,&b));}
static void End(XrFrameState&f,double pre=0){uint32_t i=0;X(xrAcquireSwapchainImage(SC,nullptr,&i));XrSwapchainImageWaitInfo w{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};w.timeout=XR_INFINITE_DURATION;X(xrWaitSwapchainImage(SC,&w));
 ID3D11RenderTargetView*v=nullptr;D3D11_RENDER_TARGET_VIEW_DESC d{};d.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;d.ViewDimension=D3D11_RTV_DIMENSION_TEXTURE2D;D->CreateRenderTargetView(IM[i].texture,&d,&v);float c[4]={0.02f,0.04f,0.02f,1};if(v){C->ClearRenderTargetView(v,c);v->Release();}C->Flush();
 X(xrReleaseSwapchainImage(SC,nullptr));if(pre>0)Spin(pre);
 XrCompositionLayerQuad q{XR_TYPE_COMPOSITION_LAYER_QUAD};q.space=SP;q.subImage.swapchain=SC;q.subImage.imageRect.extent={256,256};q.pose.orientation.w=1;q.pose.position={0,-0.3f,-2};q.size={0.3f,0.3f};
 const XrCompositionLayerBaseHeader*L[1]={(XrCompositionLayerBaseHeader*)&q};XrFrameEndInfo e{XR_TYPE_FRAME_END_INFO};e.displayTime=f.predictedDisplayTime+(XrDuration)(shift*f.predictedDisplayPeriod);e.environmentBlendMode=XR_ENVIRONMENT_BLEND_MODE_OPAQUE;e.layerCount=empty?0:1;e.layers=empty?nullptr:L;
 double t=Now();X(xrEndFrame(S,&e));lastEnd=Now()-t;}
static void Note(XrFrameState&f){if(trace>0){--trace;printf("   t %.1f wait %.2f end %.2f step %.2f\n",Now(),lastWait,lastEnd,lastDisp?(f.predictedDisplayTime-lastDisp)/1e6:0);}period=f.predictedDisplayPeriod/1e6;if(lastDisp&&(f.predictedDisplayTime-lastDisp)/1e6>period*1.5)skips++;lastDisp=f.predictedDisplayTime;share+=0.1*(lastEnd/period-share);}
static void Frame(double before=0,double pre=0){Poll();if(!running){Sleep(5);return;}if(before>0)Spin(before);XrFrameState f;Wait(f);Begin();Spin(0.4);End(f,pre);Note(f);}
static bool Held(){return share>0.45;}
static void Run(double s){double t=Now()+s*1000;while(Now()<t)Frame();}
// overlapped: next xrWaitFrame runs while this frame is not ended yet
static void Overlap(int n){XrFrameState a,b;Wait(a);for(int i=0;i<n;++i){Begin();std::thread w([&]{Wait(b);});Spin(0.4);End(a);Note(a);w.join();a=b;}Begin();End(a);Note(a);}
static void Discard(int n){for(int i=0;i<n;++i){XrFrameState f;Wait(f);Begin();Wait(f);Begin();End(f);Note(f);}}
static double gap=0;static void Restart(){X(xrRequestExitSession(S));double t=Now()+3000;while(running&&Now()<t){Frame();}for(int i=0;i<10&&state!=XR_SESSION_STATE_EXITING;++i){Poll();Sleep(5);}xrDestroySwapchain(SC);xrDestroySpace(SP);X(xrDestroySession(S));if(gap>0)Sleep((DWORD)gap);MakeSession();t=Now()+3000;while(!running&&Now()<t){Poll();Sleep(1);}}
static bool Lose(){for(int i=0;i<60;++i){if(!Held())break;Frame(0,period*(0.6+0.15*(i%8)));for(int k=0;k<45;++k)Frame();}Run(1.0);return !Held();}
int main(int ac,char**av){setvbuf(stdout,0,_IONBF,0);LARGE_INTEGER q;QueryPerformanceFrequency(&q);F=(double)q.QuadPart;timeBeginPeriod(1);SetPriorityClass(GetCurrentProcess(),HIGH_PRIORITY_CLASS);
 const char*ex[]={XR_KHR_D3D11_ENABLE_EXTENSION_NAME};XrInstanceCreateInfo ci{XR_TYPE_INSTANCE_CREATE_INFO};strcpy(ci.applicationInfo.applicationName,"reserve test");ci.applicationInfo.apiVersion=XR_API_VERSION_1_0;ci.enabledExtensionCount=1;ci.enabledExtensionNames=ex;X(xrCreateInstance(&ci,&I));if(!I)return 1;
 XrSystemGetInfo sg{XR_TYPE_SYSTEM_GET_INFO};sg.formFactor=XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;X(xrGetSystem(I,&sg,&SY));if(!SY)return 1;
 PFN_xrGetD3D11GraphicsRequirementsKHR gr;xrGetInstanceProcAddr(I,"xrGetD3D11GraphicsRequirementsKHR",(PFN_xrVoidFunction*)&gr);XrGraphicsRequirementsD3D11KHR rq{XR_TYPE_GRAPHICS_REQUIREMENTS_D3D11_KHR};gr(I,SY,&rq);
 IDXGIFactory1*fa;CreateDXGIFactory1(IID_PPV_ARGS(&fa));IDXGIAdapter1*ad=nullptr,*pick=nullptr;for(UINT i=0;fa->EnumAdapters1(i,&ad)==S_OK;++i){DXGI_ADAPTER_DESC1 d;ad->GetDesc1(&d);if(!memcmp(&d.AdapterLuid,&rq.adapterLuid,sizeof(LUID)))pick=ad;}
 D3D_FEATURE_LEVEL fl=D3D_FEATURE_LEVEL_11_0;D3D11CreateDevice(pick,D3D_DRIVER_TYPE_UNKNOWN,nullptr,0,&fl,1,D3D11_SDK_VERSION,&D,nullptr,&C);if(!D)return 1;
 trace=14;MakeSession();double t=Now()+6000;while(!running&&Now()<t){Poll();Sleep(5);}if(!running){printf("session did not start\n");return 1;}
 Run(4);printf("start: state %d share %.2f period %.2f wait %.2f end %.2f\n",state,share,period,lastWait,lastEnd);
 struct M{const char*n;int k;double v;};M m[]={{"nothing",0,0},{"overlap 1",1,1},{"overlap 3",1,3},{"overlap 10",1,10},{"discard 1",2,1},{"discard 3",2,3},{"pause 50 ms",3,50},{"pause 120 ms",3,120},{"pause 300 ms",3,300},{"pause 700 ms",3,700},{"session restart",4,0},{"display+1 x3",5,3},{"display+1 x40",5,40},{"display-1 x3",6,3},{"empty x5",7,5},{"empty x60",7,60},{"overlap+1 x5",8,5},{"no frames 2 s",9,2000},{"new instance",10,0},{"display+0.5 x40",11,40},{"stop 850",9,850},{"stop 1000",9,1000},{"stop 1150",9,1150},{"stop 1300",9,1300},{"stop 1600",9,1600},{"stop 720",9,720},{"stop 760",9,760},{"stop 800",9,800},{"session gap 100",12,100},{"session gap 300",12,300},{"end+begin only",13,0},{"instance fast",10,1}};
 if(ac>5){Run(1);auto seg=[&](const char*n,double pre,double jit){printf("SEG %.4f %s %.1f~%.1f\n",Now()/1000,n,pre,jit);double t=Now()+2300;int k=0;while(Now()<t){Frame(0,pre+((k*7)%5-2)*jit/2);++k;}printf("   share %.2f\n",share);};
   seg("held",0,0);seg("held",2,1);Lose();for(double p:{0.0,0.6,1.2,1.8,2.4,3.0,4.0,6.0,9.0,11.0})seg("lost",p<0.5?0.5:p,1);seg("lost",11,3);printf("END\n");return 0;}if(ac>4){Run(5);printf("HELD %.2f\n",share);Lose();printf("LOST %.2f\n",share);Run(6);return 0;}double end=Now()+(ac>1?atof(av[1]):55)*1000;int only=ac>2?atoi(av[2]):-1;int from=ac>3?atoi(av[3]):0;
 for(int r=0;Now()<end;++r)for(auto&x:m){if(Now()>end)break;if((only>=0&&&x!=&m[only])||&x-m<from)continue;
  if(Held()&&!Lose()){printf("could not lose it (share %.2f)\n",share);continue;}
  double a=share;double t0=Now();int s0=skips;if(x.k==1)Overlap((int)x.v);if(x.k==2)Discard((int)x.v);if(x.k==3)Frame(x.v);if(x.k==4)Restart();
  if(x.k==5||x.k==6||x.k==11){shift=x.k==5?1:x.k==6?-1:0.5;for(int i=0;i<x.v;++i)Frame();shift=0;}
  if(x.k==7){empty=true;for(int i=0;i<x.v;++i)Frame();empty=false;}
  if(x.k==8){shift=1;Overlap((int)x.v);shift=0;}
  if(x.k==12){gap=x.v;Restart();gap=0;}
  if(x.k==13){X(xrRequestExitSession(S));double q=Now()+2000;while(running&&Now()<q)Frame();q=Now()+1500;while(!running&&Now()<q){Poll();Sleep(1);}if(!running)Restart();}
  if(x.k==9){Poll();Sleep((int)x.v);}
  if(x.k==10){X(xrRequestExitSession(S));double q=Now()+2000;while(running&&Now()<q)Frame();xrDestroySwapchain(SC);xrDestroySpace(SP);X(xrDestroySession(S));X(xrDestroyInstance(I));I=0;X(xrCreateInstance(&ci,&I));X(xrGetSystem(I,&sg,&SY));xrGetInstanceProcAddr(I,"xrGetD3D11GraphicsRequirementsKHR",(PFN_xrVoidFunction*)&gr);gr(I,SY,&rq);MakeSession();q=Now()+4000;while(!running&&Now()<q){Poll();Sleep(1);}}double took=Now()-t0;Run(0.8);bool h1=Held();double s1=share;Run(1.0);
  {FILETIME ft;GetSystemTimeAsFileTime(&ft);}printf("%-16s before %.2f after %.2f / %.2f %s  took %.0f ms skips %d wait %.2f end %.2f\n",x.n,a,s1,share,h1&&Held()?"WON":"-",took,skips-s0,lastWait,lastEnd);}
 xrRequestExitSession(S);t=Now()+2000;while(running&&Now()<t)Frame();xrDestroyInstance(I);return 0;}
