// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "daytona_xr_frame.hpp"
#include "daytona_touch_actions.hpp"
#include <dxgi1_2.h>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <memory>
#include <iostream>
#include <thread>
#include <functional>
#include <string_view>

namespace model2vr_mame {
// Pure transition policy is shared with the headless test. Session methods
// are invoked by one XR thread, never by the MAME screen-update thread.
enum class DaytonaSessionAction {None,Begin,End,Exit,Lost};
inline DaytonaSessionAction SessionAction(XrSessionState s,bool running){
    switch(s){
    case XR_SESSION_STATE_READY: return running?DaytonaSessionAction::None:DaytonaSessionAction::Begin;
    case XR_SESSION_STATE_STOPPING: return running?DaytonaSessionAction::End:DaytonaSessionAction::None;
    case XR_SESSION_STATE_EXITING:return DaytonaSessionAction::Exit;
    case XR_SESSION_STATE_LOSS_PENDING:return DaytonaSessionAction::Lost;
    default:return DaytonaSessionAction::None;
    }
}
inline constexpr const char* DaytonaXrSessionStateLabel(XrSessionState state) noexcept {
    switch(state){
    case XR_SESSION_STATE_IDLE:return "IDLE";
    case XR_SESSION_STATE_READY:return "READY";
    case XR_SESSION_STATE_SYNCHRONIZED:return "SYNCHRONIZED";
    case XR_SESSION_STATE_VISIBLE:return "VISIBLE";
    case XR_SESSION_STATE_FOCUSED:return "FOCUSED";
    case XR_SESSION_STATE_STOPPING:return "STOPPING";
    case XR_SESSION_STATE_LOSS_PENDING:return "LOSS_PENDING";
    case XR_SESSION_STATE_EXITING:return "EXITING";
    default:return "UNKNOWN";
    }
}
// UNKNOWN is the owner's initial state, not a usable session-state
// transition. Unrecognized session states must not retain a running epoch.
inline constexpr bool DaytonaXrSessionEventValid(XrSessionState state) noexcept {
    switch(state){
    case XR_SESSION_STATE_IDLE:case XR_SESSION_STATE_READY:
    case XR_SESSION_STATE_SYNCHRONIZED:case XR_SESSION_STATE_VISIBLE:
    case XR_SESSION_STATE_FOCUSED:case XR_SESSION_STATE_STOPPING:
    case XR_SESSION_STATE_LOSS_PENDING:case XR_SESSION_STATE_EXITING:return true;
    default:return false;
    }
}
// Active states require a successful xrBeginSession; IDLE must follow
// xrEndSession. Contradictory native events must not retain scene leases.
inline constexpr bool DaytonaXrSessionRunningConsistent(XrSessionState state,bool running) noexcept {
    switch(state){
    case XR_SESSION_STATE_IDLE:return !running;
    case XR_SESSION_STATE_SYNCHRONIZED:case XR_SESSION_STATE_VISIBLE:
    case XR_SESSION_STATE_FOCUSED:return running;
    default:return true; // READY/STOPPING and terminal states have their own actions.
    }
}
inline constexpr bool DaytonaXrEventEnvelopeValid(XrStructureType type) noexcept {
    // A successful poll must replace the input buffer tag. Unknown future
    // event types can still be ignored by the owner as before.
    return type!=XR_TYPE_EVENT_DATA_BUFFER&&type!=XR_TYPE_UNKNOWN;
}
// Session-state events carry their own XrTime, independent of predicted
// display times. Reject stale or invalid lifecycle observations before
// changing focus, granting a producer epoch or beginning/ending a session.
// Equal timestamps are allowed (runtime clock resolution).
class DaytonaXrSessionEventTimeline {
    XrTime previous_=0;
public:
    bool Observe(XrTime time) noexcept {
        if(time<=0||time<previous_)return false;
        previous_=time;return true;
    }
};
enum class DaytonaRuntimeTick {Idle,Frame,MenuOnly,Empty,Exit,Error};
// Invoked on the XR owner only AFTER event polling. The caller may update
// settings and request recenter using the freshly observed focus state.
using DaytonaFrameControls=std::function<void(bool,bool&,bool&)>;
// A loss and regain can both be drained in one Poll. Final FOCUSED alone
// must not preserve the F11 arm/visible state across that boundary.
class DaytonaControlBoundary {
    bool reset_pending_=false;
public:
    void Invalidate() noexcept {reset_pending_=true;}
    void Observe(XrSessionState state) noexcept {
        if(state!=XR_SESSION_STATE_FOCUSED)Invalidate();
    }
    bool Dispatch(bool focused,bool& flat,bool& visible,const DaytonaFrameControls& controls,
                  const std::atomic<bool>* stop_requested=nullptr){
        const auto cancelled=[&](){return focused&&stop_requested&&stop_requested->load();};
        if(cancelled())return false;
        if(!controls)return true;
        if(reset_pending_&&focused){
            controls(false,flat,visible);
            // The boundary callback can block on the external settings
            // owner. A stop during that call must not grant focus again.
            if(cancelled())return false;
        }
        reset_pending_=false;
        controls(focused,flat,visible);
        return !cancelled();
    }
};
// A READY event alone is not enough: drain the entire bounded event queue
// before granting a fresh scene epoch. A pending exit never grants one.
inline bool DaytonaMayGrantSceneEpoch(bool running,bool events_pending,bool exiting,std::uint64_t epoch,bool menu_only=false) noexcept {
    return !menu_only&&running&&!events_pending&&!exiting&&!epoch;
}
// READY is not permission to start a session once cancellation was observed.
inline bool DaytonaMayBeginSession(bool exiting,const std::atomic<bool>* stop_requested) noexcept {
    return !exiting&&!(stop_requested&&stop_requested->load());
}
// The native READY handler must check the graphics owner before calling
// xrBeginSession, not only after the entire event queue has been drained.
// A stop arriving during the device query still cancels the begin.
enum class DaytonaXrBeginAdmission {Ready,Cancelled,GraphicsLost};
template<class Healthy>
inline DaytonaXrBeginAdmission DaytonaXrAdmitBegin(bool exiting,const std::atomic<bool>* stop_requested,Healthy healthy){
    if(!DaytonaMayBeginSession(exiting,stop_requested))return DaytonaXrBeginAdmission::Cancelled;
    if(!healthy())return DaytonaXrBeginAdmission::GraphicsLost;
    return DaytonaMayBeginSession(exiting,stop_requested)?DaytonaXrBeginAdmission::Ready:DaytonaXrBeginAdmission::Cancelled;
}
// Fixed-size runtime text is untrusted metadata. Never scan past the
// OpenXR array even when a malformed runtime omits its terminator.
template<std::size_t N> inline bool DaytonaXrText(const char (&text)[N],std::string_view& out) noexcept {
    const auto* end=static_cast<const char*>(std::memchr(text,0,N));
    if(!end||end==text){out={};return false;}
    out=std::string_view(text,static_cast<std::size_t>(end-text));return true;
}
inline bool DaytonaXrD3D11Extension(const std::vector<XrExtensionProperties>& ext) noexcept {
    bool found=false;
    for(const auto& e:ext){
        std::string_view name;
        if(e.type!=XR_TYPE_EXTENSION_PROPERTIES||!DaytonaXrText(e.extensionName,name))return false;
        if(name==XR_KHR_D3D11_ENABLE_EXTENSION_NAME)found=true;
    }
    return found;
}
inline bool DaytonaXrEyeExtent(const XrViewConfigurationView& v,const XrSystemGraphicsProperties& limits,
                               unsigned& w,unsigned& h) noexcept {
    w=h=0;
    if(v.type!=XR_TYPE_VIEW_CONFIGURATION_VIEW||!v.recommendedImageRectWidth||!v.recommendedImageRectHeight||
       v.recommendedImageRectWidth>v.maxImageRectWidth||v.recommendedImageRectHeight>v.maxImageRectHeight||
       !v.recommendedSwapchainSampleCount||v.recommendedSwapchainSampleCount>v.maxSwapchainSampleCount)return false;
    // Single-sample D3D11 copy path remains unchanged; never assume a
    // larger recommendation is supported by the runtime or renderer.
    w=std::min({v.recommendedImageRectWidth,limits.maxSwapchainImageWidth,DiagnosticD3D11Renderer::MaxEyeDimension});
    h=std::min({v.recommendedImageRectHeight,limits.maxSwapchainImageHeight,DiagnosticD3D11Renderer::MaxEyeDimension});
    return w&&h;
}
class DaytonaXrRuntime {
    DaytonaSceneMailbox& mailbox_;
    std::thread::id owner_=std::this_thread::get_id();
    XrInstance instance_=XR_NULL_HANDLE;
    XrSystemId system_=XR_NULL_SYSTEM_ID;
    XrSession session_=XR_NULL_HANDLE;
    XrSpace local_=XR_NULL_HANDLE,view_=XR_NULL_HANDLE;
    XrSessionState state_=XR_SESSION_STATE_UNKNOWN;
    bool running_=false,exit_=false,exit_requested_=false,error_=false,events_pending_=false;
    bool menu_only_=false,exclusive_menu_=false,last_menu_submitted_=false,startup_cancelled_=false;
    DaytonaSceneLease last_menu_scene_{};
    DaytonaFlatLayers flat_layers_=DaytonaFlatLayers::Both;
    DaytonaForegroundOpacity foreground_opacity_=DaytonaForegroundOpacity::Full;
    DaytonaRecenterSchedule recenter_;
    DaytonaXrFrameTimeline frame_timeline_;
    DaytonaXrSessionEventTimeline session_events_;
    DaytonaControlBoundary controls_boundary_;
    std::uint64_t epoch_=0;
    XrPosef anchor_{{0,0,0,1},{0,0,0}};
    DaytonaViewProfile profile_{};
    std::array<DaytonaXrTarget,2> targets_{};
    DXGI_FORMAT color_format_=DXGI_FORMAT_UNKNOWN;
    DaytonaXrMenu menu_;
    DaytonaTouchActions touch_;
    DaytonaSceneStatus last_scene_status_=DaytonaSceneStatus::NotEvaluated;
    DaytonaMenuTrackingStatus last_menu_tracking_=DaytonaMenuTrackingStatus::Unobserved;
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> context_;
    std::unique_ptr<DiagnosticD3D11Renderer> renderer_;
    std::unique_ptr<DaytonaLiveRenderer> live_;
    bool Owner()const{return std::this_thread::get_id()==owner_;}
    void ClearMenuEvidence(){last_menu_submitted_=false;last_menu_scene_={};}
    void RevokeScene(){ClearMenuEvidence();if(epoch_){mailbox_.Unsubscribe(epoch_);epoch_=0;}}
    bool Fail(){
        error_=true;controls_boundary_.Invalidate();menu_.InvalidateReleasedImage();
        RevokeScene();return false;
    }
    bool CreateGraphics(const std::atomic<bool>* stop_requested){
        const auto proceed=[&](){return DaytonaMayBeginSession(false,stop_requested);};
        if(!proceed())return false;
        PFN_xrGetD3D11GraphicsRequirementsKHR requirements=nullptr;
        if(xrGetInstanceProcAddr(instance_,"xrGetD3D11GraphicsRequirementsKHR",
               reinterpret_cast<PFN_xrVoidFunction*>(&requirements))!=XR_SUCCESS||!requirements)return false;
        XrGraphicsRequirementsD3D11KHR req{XR_TYPE_GRAPHICS_REQUIREMENTS_D3D11_KHR};
        if(!proceed()||requirements(instance_,system_,&req)!=XR_SUCCESS||!proceed()||
           req.type!=XR_TYPE_GRAPHICS_REQUIREMENTS_D3D11_KHR)return false;
        ComPtr<IDXGIFactory1> factory;
        if(FAILED(CreateDXGIFactory1(IID_PPV_ARGS(factory.GetAddressOf()))))return false;
        ComPtr<IDXGIAdapter1> adapter;
        for(UINT i=0;;++i){
            if(!proceed())return false;
            ComPtr<IDXGIAdapter1> candidate;
            const auto hr=factory->EnumAdapters1(i,candidate.GetAddressOf());
            if(hr==DXGI_ERROR_NOT_FOUND)break;
            if(FAILED(hr))return false;
            DXGI_ADAPTER_DESC1 desc{};
            if(FAILED(candidate->GetDesc1(&desc)))return false;
            if(desc.AdapterLuid.HighPart==req.adapterLuid.HighPart&&desc.AdapterLuid.LowPart==req.adapterLuid.LowPart){
                adapter=candidate;break;
            }
        }
        if(!adapter)return false;
        constexpr D3D_FEATURE_LEVEL all[]={D3D_FEATURE_LEVEL_11_1,D3D_FEATURE_LEVEL_11_0};
        std::vector<D3D_FEATURE_LEVEL> allowed;
        for(auto level:all)if(level>=req.minFeatureLevel)allowed.push_back(level);
        if(allowed.empty()||!proceed())return false;
        D3D_FEATURE_LEVEL chosen{};
        if(FAILED(D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT,allowed.data(),static_cast<UINT>(allowed.size()),
            D3D11_SDK_VERSION,device_.GetAddressOf(),&chosen,context_.GetAddressOf())))return false;
        return proceed()&&device_&&context_&&chosen>=req.minFeatureLevel;
    }
    bool SelectColorFormat(const XrSystemGraphicsProperties& limits,const std::atomic<bool>* stop_requested){
        const auto proceed=[&](){return DaytonaMayBeginSession(false,stop_requested);};
        if(!proceed())return false;
        std::uint32_t count=0;
        if(xrEnumerateSwapchainFormats(session_,0,&count,nullptr)!=XR_SUCCESS||!count||count>1024)return false;
        if(!proceed())return false;
        std::vector<int64_t> formats(count);
        if(xrEnumerateSwapchainFormats(session_,count,&count,formats.data())!=XR_SUCCESS||count>formats.size())return false;
        formats.resize(count);
        color_format_=DaytonaSelectXrColorFormat(formats);
        if(!DaytonaXrColorFormat(color_format_)||!limits.maxLayerCount)return false;
        return proceed();
    }
    bool CreateTargets(const XrSystemGraphicsProperties& limits,const std::atomic<bool>* stop_requested){
        const auto proceed=[&](){return DaytonaMayBeginSession(false,stop_requested);};
        if(!proceed())return false;
        std::uint32_t count=0;
        if(xrEnumerateViewConfigurationViews(instance_,system_,XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,0,&count,nullptr)!=XR_SUCCESS||count!=2)return false;
        if(!proceed())return false;
        std::array<XrViewConfigurationView,2> views{};
        for(auto& v:views)v.type=XR_TYPE_VIEW_CONFIGURATION_VIEW;
        if(xrEnumerateViewConfigurationViews(instance_,system_,XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,2,&count,views.data())!=XR_SUCCESS||count!=2)return false;
        // Validate both eyes before allocating either swapchain.
        std::array<unsigned,2> widths{},heights{};
        for(unsigned e=0;e<2;++e)if(!DaytonaXrEyeExtent(views[e],limits,widths[e],heights[e]))return false;
        if(!SelectColorFormat(limits,stop_requested))return false;
        for(unsigned e=0;e<2;++e){
            if(!proceed())return false;
            auto& t=targets_[e];
            const auto w=widths[e],h=heights[e];
            XrSwapchainCreateInfo ci{XR_TYPE_SWAPCHAIN_CREATE_INFO};
            ci.usageFlags=XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT|XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
            ci.format=color_format_;ci.sampleCount=1;ci.width=w;ci.height=h;
            ci.faceCount=1;ci.arraySize=1;ci.mipCount=1;
            const auto created=xrCreateSwapchain(session_,&ci,&t.chain);
            // A repeated handle has only one owner. Reject before enumeration
            // and leave teardown to the original eye, not both targets.
            if(!DaytonaXrCreatedHandle(created,t.chain,e?targets_[0].chain:XrSwapchain{}))return false;
            if(!proceed())return false;
            t.width=w;t.height=h;t.format=color_format_;
            if(xrEnumerateSwapchainImages(t.chain,0,&count,nullptr)!=XR_SUCCESS||!count||count>64)return false;
            if(!proceed())return false;
            t.images.resize(count);
            for(auto& i:t.images)i.type=XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR;
            if(xrEnumerateSwapchainImages(t.chain,count,&count,
                reinterpret_cast<XrSwapchainImageBaseHeader*>(t.images.data()))!=XR_SUCCESS||!count||count>t.images.size())return false;
            t.images.resize(count);
        }
        // Do not create a live renderer or grant a producer epoch for
        // incompatible, aliased or wrong-device runtime eye images.
        return proceed()&&DaytonaXrTargetPairValid(targets_,device_.Get());
    }
    bool Poll(const std::atomic<bool>* stop_requested){
        // Never submit using stale lifecycle/space state if a bounded poll
        // pass stops before the runtime reports an empty event queue.
        events_pending_=true;
        for(unsigned i=0;i<64;++i){
            XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};
            const auto r=xrPollEvent(instance_,&event);
            if(r==XR_EVENT_UNAVAILABLE){events_pending_=false;return true;}
            if(r!=XR_SUCCESS||!DaytonaXrEventEnvelopeValid(event.type))return Fail();
            if(event.type==XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING){
                std::cerr<<"DaytonaVR: OpenXR instance loss pending\n";return Fail();
            }
            // A dropped lifecycle or reference-space event invalidates the
            // recenter/session history. Do not continue with a stale anchor.
            if(event.type==XR_TYPE_EVENT_DATA_EVENTS_LOST){
                std::cerr<<"DaytonaVR: OpenXR event loss; stopping projection\n";
                return Fail();
            }
            if(event.type==XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING){
                const auto& e=*reinterpret_cast<const XrEventDataReferenceSpaceChangePending*>(&event);
                if(!menu_only_&&e.session==session_&&e.referenceSpaceType==XR_REFERENCE_SPACE_TYPE_LOCAL&&
                   !recenter_.Schedule(e.changeTime))return Fail();
            }
            if(event.type==XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED){
                const auto& e=*reinterpret_cast<const XrEventDataInteractionProfileChanged*>(&event);
                if(e.session==session_)touch_.ProfileChanged();
            }
            if(event.type!=XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED)continue;
            const auto& e=*reinterpret_cast<const XrEventDataSessionStateChanged*>(&event);
            if(e.session!=session_)continue;
            if(!DaytonaXrSessionEventValid(e.state)||!DaytonaXrSessionRunningConsistent(e.state,running_)||
               !session_events_.Observe(e.time)){
                std::cerr<<"DaytonaVR: inconsistent OpenXR session event; retiring owner\n";
                return Fail();
            }
            if(state_!=e.state)
                std::cerr<<"DaytonaVR: XR session state "<<DaytonaXrSessionStateLabel(state_)
                         <<" -> "<<DaytonaXrSessionStateLabel(e.state)<<"; software evidence only\n";
            state_=e.state;
            controls_boundary_.Observe(state_);
            if(state_!=XR_SESSION_STATE_FOCUSED){
                ClearMenuEvidence();menu_.InvalidateReleasedImage();
            }
            switch(SessionAction(state_,running_)){
            case DaytonaSessionAction::Begin:{
                // A late READY after an explicit shutdown must never create
                // a new producer epoch. The session is not running here.
                const auto admission=DaytonaXrAdmitBegin(exit_requested_||exit_,stop_requested,
                    [&](){return DaytonaXrGraphicsHealthy(context_.Get());});
                if(admission==DaytonaXrBeginAdmission::GraphicsLost)return Fail();
                if(admission==DaytonaXrBeginAdmission::Cancelled){
                    RevokeScene();exit_requested_=true;exit_=true;return true;
                }
                XrSessionBeginInfo bi{XR_TYPE_SESSION_BEGIN_INFO};
                bi.primaryViewConfigurationType=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                if(xrBeginSession(session_,&bi)!=XR_SUCCESS)return Fail();
                running_=true;frame_timeline_.Reset();if(!menu_only_)recenter_.Request();
                // Scene ownership is granted only after Poll reports the
                // entire event queue drained, not in this READY handler.
                break;
            }
            case DaytonaSessionAction::End:
                RevokeScene();
                if(xrEndSession(session_)!=XR_SUCCESS)return Fail();
                running_=false;frame_timeline_.Reset();break;
            case DaytonaSessionAction::Exit:RevokeScene();exit_=true;return true;
            case DaytonaSessionAction::Lost:
                std::cerr<<"DaytonaVR: OpenXR session loss pending\n";return Fail();
            default:break;
            }
        }
        // Bounded polling stopped with unknown pending lifecycle/space
        // events. Revoke all current DLL snapshots and leases before retry.
        RevokeScene();controls_boundary_.Invalidate();last_menu_submitted_=false;
        menu_.InvalidateReleasedImage();
        return true;
    }
public:
    explicit DaytonaXrRuntime(DaytonaSceneMailbox& box=DaytonaScenes()):mailbox_(box){}
    DaytonaXrRuntime(const DaytonaXrRuntime&)=delete;
    DaytonaXrRuntime& operator=(const DaytonaXrRuntime&)=delete;
    ~DaytonaXrRuntime(){Close();}
private:
    // Cancellation is not an XR failure. Destroy partial startup resources
    // on the same owner; do not begin a session just to drain it.
    bool CancelStartup(const std::atomic<bool>* stop_requested){
        if(DaytonaMayBeginSession(false,stop_requested))return false;
        startup_cancelled_=true;Close();return true;
    }
    bool OpenInternal(const DaytonaViewProfile* p,const std::atomic<bool>* stop_requested){
        if(!Owner()||instance_||error_||exit_||(p&&!ValidateView(*p)))return false;
        if(CancelStartup(stop_requested))return false;
        menu_only_=p==nullptr;
        if(p)profile_=*p;
        try{
            std::uint32_t n=0;
            if(xrEnumerateInstanceExtensionProperties(nullptr,0,&n,nullptr)!=XR_SUCCESS||!n||n>4096)return Fail();
            if(CancelStartup(stop_requested))return false;
            std::vector<XrExtensionProperties> ext(n);
            for(auto& e:ext)e.type=XR_TYPE_EXTENSION_PROPERTIES;
            if(xrEnumerateInstanceExtensionProperties(nullptr,n,&n,ext.data())!=XR_SUCCESS||n>ext.size())return Fail();
            if(CancelStartup(stop_requested))return false;
            ext.resize(n);
            if(!DaytonaXrD3D11Extension(ext))return Fail();
            const char* extensions[]={XR_KHR_D3D11_ENABLE_EXTENSION_NAME};
            XrInstanceCreateInfo ii{XR_TYPE_INSTANCE_CREATE_INFO};
            std::strcpy(ii.applicationInfo.applicationName,"DaytonaVR");
            std::strcpy(ii.applicationInfo.engineName,"MAME Daytona PCVR");
            ii.applicationInfo.applicationVersion=1;ii.applicationInfo.engineVersion=1;
            ii.applicationInfo.apiVersion=XR_MAKE_VERSION(1,0,0);
            ii.enabledExtensionCount=1;ii.enabledExtensionNames=extensions;
            if(CancelStartup(stop_requested))return false;
            const auto created_instance=xrCreateInstance(&ii,&instance_);
            if(!DaytonaXrCreatedHandle(created_instance,instance_))return Fail();
            if(CancelStartup(stop_requested))return false;
            XrSystemGetInfo si{XR_TYPE_SYSTEM_GET_INFO};si.formFactor=XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
            if(xrGetSystem(instance_,&si,&system_)!=XR_SUCCESS||system_==XR_NULL_SYSTEM_ID)return Fail();
            if(CancelStartup(stop_requested))return false;
            if(xrEnumerateEnvironmentBlendModes(instance_,system_,XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,0,&n,nullptr)!=XR_SUCCESS||!n||n>64)return Fail();
            if(CancelStartup(stop_requested))return false;
            std::vector<XrEnvironmentBlendMode> modes(n);
            if(xrEnumerateEnvironmentBlendModes(instance_,system_,XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,n,&n,modes.data())!=XR_SUCCESS||n>modes.size())return Fail();
            modes.resize(n);
            if(std::find(modes.begin(),modes.end(),XR_ENVIRONMENT_BLEND_MODE_OPAQUE)==modes.end())return Fail();
            if(CancelStartup(stop_requested))return false;
            if(!CreateGraphics(stop_requested)){
                if(CancelStartup(stop_requested))return false;
                return Fail();
            }
            if(CancelStartup(stop_requested))return false;
            XrGraphicsBindingD3D11KHR binding{XR_TYPE_GRAPHICS_BINDING_D3D11_KHR};binding.device=device_.Get();
            XrSessionCreateInfo ci{XR_TYPE_SESSION_CREATE_INFO};ci.next=&binding;ci.systemId=system_;
            const auto created_session=xrCreateSession(instance_,&ci,&session_);
            if(!DaytonaXrCreatedHandle(created_session,session_))return Fail();
            if(CancelStartup(stop_requested))return false;
            XrReferenceSpaceCreateInfo ref{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
            ref.poseInReferenceSpace.orientation.w=1;
            ref.referenceSpaceType=XR_REFERENCE_SPACE_TYPE_LOCAL;
            const auto created_local=xrCreateReferenceSpace(session_,&ref,&local_);
            if(!DaytonaXrCreatedHandle(created_local,local_))return Fail();
            if(CancelStartup(stop_requested))return false;
            ref.referenceSpaceType=XR_REFERENCE_SPACE_TYPE_VIEW;
            const auto created_view=xrCreateReferenceSpace(session_,&ref,&view_);
            if(!DaytonaXrCreatedHandle(created_view,view_,local_))return Fail();
            if(CancelStartup(stop_requested))return false;
            XrSystemProperties props{XR_TYPE_SYSTEM_PROPERTIES};
            if(xrGetSystemProperties(instance_,system_,&props)!=XR_SUCCESS||
               props.type!=XR_TYPE_SYSTEM_PROPERTIES||props.systemId!=system_||
               !(menu_only_?SelectColorFormat(props.graphicsProperties,stop_requested):CreateTargets(props.graphicsProperties,stop_requested))){
                if(CancelStartup(stop_requested))return false;
                return Fail();
            }
            if(CancelStartup(stop_requested))return false;
            // Single-layer runtimes can still present F11 by temporarily
            // replacing the game projection with the settings quad.
            exclusive_menu_=!menu_only_&&props.graphicsProperties.maxLayerCount==1;
            const bool menu_supported=props.graphicsProperties.maxLayerCount>=1u&&
               props.graphicsProperties.maxSwapchainImageWidth>=DaytonaMenuWidth&&
               props.graphicsProperties.maxSwapchainImageHeight>=DaytonaMenuHeight;
            const std::array<DaytonaMenuExcludedTarget,2> excluded{{
                {targets_[0].chain,&targets_[0].images},{targets_[1].chain,&targets_[1].images}}};
            if(!menu_supported||!menu_.Open(session_,view_,device_.Get(),{},color_format_,excluded,stop_requested)){
                if(CancelStartup(stop_requested))return false;
                if(menu_only_)return Fail();
                std::cerr<<"DaytonaVR: F11 compositor menu unavailable; game projection retained\n";
            }
            if(CancelStartup(stop_requested))return false;
            if(!menu_only_){
                renderer_=std::make_unique<DiagnosticD3D11Renderer>(device_.Get(),context_.Get());
                if(!renderer_->Initialize(color_format_==DXGI_FORMAT_R8G8B8A8_UNORM))return Fail();
                live_=std::make_unique<DaytonaLiveRenderer>(mailbox_,*renderer_);
            }
            if(CancelStartup(stop_requested))return false;
            // Attach once, before READY/begin. An unsupported Touch profile
            // cannot prevent a keyboard-only or wheel-only session.
            if(menu_.IsOpen()&&!touch_.Open(instance_,session_,stop_requested)){
                if(CancelStartup(stop_requested))return false;
                std::cerr<<"DaytonaVR: Touch menu controls unavailable; use F11\n";
            }
            if(CancelStartup(stop_requested))return false;
            XrInstanceProperties instance_props{XR_TYPE_INSTANCE_PROPERTIES};
            std::string_view runtime_name,system_name;
            if(xrGetInstanceProperties(instance_,&instance_props)==XR_SUCCESS&&
               instance_props.type==XR_TYPE_INSTANCE_PROPERTIES&&DaytonaXrText(instance_props.runtimeName,runtime_name))
                std::cerr<<"DaytonaVR: OpenXR runtime="<<runtime_name
                         <<"; runtime version="<<XR_VERSION_MAJOR(instance_props.runtimeVersion)
                         <<'.'<<XR_VERSION_MINOR(instance_props.runtimeVersion)
                         <<'.'<<XR_VERSION_PATCH(instance_props.runtimeVersion)<<"\n";
            if(!DaytonaXrText(props.systemName,system_name))system_name="unknown";
            std::cerr<<"DaytonaVR: OpenXR system="<<system_name
                     <<"; max layers="<<props.graphicsProperties.maxLayerCount
                     <<"; max swapchain="<<props.graphicsProperties.maxSwapchainImageWidth
                     <<"x"<<props.graphicsProperties.maxSwapchainImageHeight<<"\n";
            if(menu_only_)
                std::cerr<<"DaytonaVR: menu-only OpenXR session created; no camera, scene epoch or eye targets\n";
            else
                std::cerr<<"DaytonaVR: D3D11 eye targets="<<targets_[0].width<<"x"<<targets_[0].height
                         <<" / "<<targets_[1].width<<"x"<<targets_[1].height
                         <<"; DXGI format="<<static_cast<int>(color_format_)
                         <<"; session created, projection not yet verified\n";
            // Instance property queries and logging can block after the
            // earlier resource-creation check. Never publish startup success
            // when cancellation or device removal occurred in that interval.
            if(CancelStartup(stop_requested))return false;
            if(!DaytonaXrGraphicsHealthy(context_.Get()))return Fail();
            return !CancelStartup(stop_requested);
        }catch(...){return Fail();}
    }
public:
    bool Open(const DaytonaViewProfile& p,const std::atomic<bool>* stop_requested=nullptr){return OpenInternal(&p,stop_requested);}
    bool OpenMenuOnly(const std::atomic<bool>* stop_requested=nullptr){return OpenInternal(nullptr,stop_requested);}
    bool StartupCancelled()const noexcept{return Owner()&&startup_cancelled_;}
    // Instance/session creation alone is not readiness. Only a running
    // game session with an owned scene epoch may request live producer work.
    bool SceneReady()const{return !menu_only_&&Owner()&&!error_&&!exit_&&!exit_requested_&&!events_pending_&&running_&&epoch_!=0;}
    bool MenuReady()const{return menu_only_&&Owner()&&!error_&&!exit_&&!exit_requested_&&!events_pending_&&running_;}
    bool Focused()const{return (SceneReady()||MenuReady())&&state_==XR_SESSION_STATE_FOCUSED;}
    // Called by the existing sole XR owner before frame submission.
    std::optional<unsigned> ReadMenuTouch(bool eligible,const std::atomic<bool>* stop){
        if(!Owner())return std::nullopt;
        return touch_.Read(eligible&&Focused()&&menu_.IsOpen(),stop);
    }
    void SetMenuTouchChoice(DaytonaTouchChoice choice) noexcept {if(Owner())menu_.SetTouchChoice(choice);}
    bool MenuTouchSubmitted(DaytonaTouchChoice choice)const{
        return MenuSubmitted()&&menu_.ReleasedTouchChoice(choice);
    }
    void SetMenuSettingsStatus(DaytonaMenuSettingsStatus status) noexcept {
        if(Owner())menu_.SetSettingsStatus(status);
    }
    void SetMenuWheelTelemetry(DaytonaBridgeWheelTelemetry wheel,DaytonaMenuWheelObservation::Clock::time_point began) noexcept {
        if(Owner())menu_.SetWheelTelemetry(wheel,began);
    }
    void SetFlatLayers(DaytonaFlatLayers layers) noexcept {if(Owner())flat_layers_=layers;}
    void SetMenuSize(DaytonaMenuSize size) noexcept {if(Owner())menu_.SetSize(size);}
    bool MenuAvailable()const noexcept{return Owner()&&menu_.IsOpen();}
    // Software end-frame evidence only; never a physical headset PASS.
    bool MenuSubmitted()const{
        // The machine may reset after EndFrame returned but before F11
        // consumes that prior-frame evidence. A newer scene must not
        // renew the original quad's lease. Menu-only quads remain usable.
        return Focused()&&last_menu_submitted_&&
            (!last_menu_scene_.scene||mailbox_.Valid(last_menu_scene_));
    }
    void SetForegroundOpacity(DaytonaForegroundOpacity opacity) noexcept {
        if(Owner()&&DaytonaValidOpacity(opacity)){foreground_opacity_=opacity;menu_.SetForegroundOpacity(opacity);}
    }
    bool RequestRecenter(){if(menu_only_||!Owner()||error_||exit_requested_||exit_||!session_)return false;recenter_.Request();return true;}
    bool RequestExit(){
        if(!Owner()||!session_||error_)return false;
        if(exit_requested_||exit_)return true;
        exit_requested_=true;last_menu_submitted_=false;
        // Revoke scene ownership before the runtime exit call, not after
        // STOPPING. Tick drains the still-running session with zero layers.
        RevokeScene();
        if(!running_){exit_=true;return true;}
        if(xrRequestExitSession(session_)!=XR_SUCCESS)return Fail();
        return true;
    }
private:
    DaytonaRuntimeTick StopTick(bool& flat_tiles,bool& show_menu,const DaytonaFrameControls& controls){
        last_menu_tracking_=DaytonaMenuTrackingStatus::Unobserved;
        last_scene_status_=DaytonaSceneStatus::NotEvaluated;
        // Revoke scene leases and prior quad admission before any external
        // control callback, which can itself block on settings or focus.
        const bool requested=RequestExit();
        controls_boundary_.Dispatch(false,flat_tiles,show_menu,controls);
        return requested?DaytonaRuntimeTick::Idle:DaytonaRuntimeTick::Error;
    }
public:
    DaytonaRuntimeTick Tick(bool flat_tiles=false,bool show_menu=false,const DaytonaFrameControls& controls={},
        const std::atomic<bool>* stop_requested=nullptr){
        if(!Owner()||!instance_||(!menu_only_&&!live_)||error_)return DaytonaRuntimeTick::Error;
        if(!exit_&&!Poll(stop_requested))return DaytonaRuntimeTick::Error;
        // No fresh producer epoch on a lost device, including idle/menu-only sessions.
        if(!exit_&&!DaytonaXrGraphicsHealthy(context_.Get())){Fail();return DaytonaRuntimeTick::Error;}
        if(stop_requested&&stop_requested->load()&&!exit_&&!exit_requested_){
            if(!RequestExit())return DaytonaRuntimeTick::Error;
        }
        if(exit_||events_pending_||!running_||exit_requested_){
            ClearMenuEvidence();
            controls_boundary_.Dispatch(false,flat_tiles,show_menu,controls);
            last_menu_tracking_=DaytonaMenuTrackingStatus::Unobserved;
        }
        if(exit_)return DaytonaRuntimeTick::Exit;
        if(events_pending_||!running_)return DaytonaRuntimeTick::Idle;
        if(exit_requested_){
            if(SubmitDaytonaXrDrainFrame(DaytonaXrCalls{},session_,context_.Get(),&frame_timeline_)==DaytonaXrResult::SessionError){
                Fail();return DaytonaRuntimeTick::Error;
            }
            return DaytonaRuntimeTick::Empty;
        }
        if(DaytonaMayGrantSceneEpoch(running_,events_pending_,exit_requested_||exit_,epoch_,menu_only_)){
            epoch_=mailbox_.Subscribe();
            if(!epoch_){
                // Stop closes mailbox admission concurrently. This is a
                // requested exit, not a renderer fault.
                if(stop_requested&&stop_requested->load())
                    return StopTick(flat_tiles,show_menu,controls);
                Fail();return DaytonaRuntimeTick::Error;
            }
            last_scene_status_=DaytonaSceneStatus::NotEvaluated;
        }
        // Subscribe can block behind a producer. Do not dispatch focused
        // settings or recenter controls after that cancellation boundary.
        if(stop_requested&&stop_requested->load())
            return StopTick(flat_tiles,show_menu,controls);
        if(!controls_boundary_.Dispatch(Focused(),flat_tiles,show_menu,controls,stop_requested))
            return StopTick(flat_tiles,show_menu,controls);
        // The preceding controls consumed only the previous successful quad.
        // Every new frame starts without admission, including hidden/empty frames.
        ClearMenuEvidence();
        // A settings save or foreground query can block. Honour a stop before
        // starting another game frame or allowing new producer work.
        if(stop_requested&&stop_requested->load())
            return StopTick(flat_tiles,show_menu,controls);
        DaytonaSceneStatus observation{};
        DaytonaMenuTracking menu_tracking{};
        const auto result=menu_only_?
            SubmitDaytonaXrMenuFrame(DaytonaXrCalls{},session_,local_,menu_,context_.Get(),
                flat_tiles,show_menu&&Focused(),stop_requested,&menu_tracking,flat_layers_,&last_menu_submitted_,&frame_timeline_):
            SubmitDaytonaXrFrame(DaytonaXrCalls{},session_,local_,anchor_,targets_,
                *live_,context_.Get(),epoch_,profile_,flat_tiles,view_,&anchor_,&recenter_,
                &menu_,show_menu&&Focused(),&observation,stop_requested,exclusive_menu_,flat_layers_,foreground_opacity_,&last_menu_submitted_,&last_menu_scene_,&frame_timeline_);
        // xrEndFrame may have blocked while the bridge requested stop.
        // Revoke the producer and control admission on this owner tick,
        // before logging or returning a newly usable frame to the caller.
        // A native frame failure remains a failure, even during shutdown.
        if(result==DaytonaXrResult::SessionError){Fail();return DaytonaRuntimeTick::Error;}
        if(stop_requested&&stop_requested->load())
            return StopTick(flat_tiles,show_menu,controls);
        if(menu_only_&&menu_tracking.status!=last_menu_tracking_){
            last_menu_tracking_=menu_tracking.status;
            if(menu_tracking.status==DaytonaMenuTrackingStatus::Tracked)
                std::cerr<<"DaytonaVR: XR menu tracked view origins; gap_mm="<<menu_tracking.gap_mm
                         <<"; no game projection; physical HMD UNTESTED\n";
            else if(menu_tracking.status==DaytonaMenuTrackingStatus::Unavailable)
                std::cerr<<"DaytonaVR: XR menu tracking unavailable; no game projection\n";
        }
        if(observation!=DaytonaSceneStatus::NotEvaluated&&observation!=last_scene_status_){
            last_scene_status_=observation;
            std::cerr<<"DaytonaVR: "<<DaytonaSceneStatusLabel(observation)<<"; software evidence only\n";
        }
        if(result==DaytonaXrResult::Submitted)return DaytonaRuntimeTick::Frame;
        if(result==DaytonaXrResult::MenuOnly)return DaytonaRuntimeTick::MenuOnly;
        return DaytonaRuntimeTick::Empty;
    }
    // Caller joins/stops the XR thread before destroying the object. Never
    // destroy session from a different thread or during an active frame.
    void Close(){
        if(!Owner())return;
        RevokeScene();
        live_.reset();renderer_.reset();
        menu_.Close();
        if(context_)context_->ClearState();
        for(auto& t:targets_){if(t.chain)xrDestroySwapchain(t.chain);t={};}
        if(view_)xrDestroySpace(view_);
        if(local_)xrDestroySpace(local_);
        view_=local_=XR_NULL_HANDLE;
        if(session_)xrDestroySession(session_);
        session_=XR_NULL_HANDLE;
        touch_.Close(); // after session teardown, before destroying its instance
        context_.Reset();device_.Reset();
        if(instance_)xrDestroyInstance(instance_);
        instance_=XR_NULL_HANDLE;system_=XR_NULL_SYSTEM_ID;
        running_=false;frame_timeline_.Reset();state_=XR_SESSION_STATE_UNKNOWN;exit_=true;last_menu_submitted_=false;
    }
};
}
