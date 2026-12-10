// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "daytona_live_renderer.hpp"
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include "daytona_xr_menu.hpp"
#include "daytona_recenter_schedule.hpp"
#include <atomic>
namespace model2vr_mame {
// The default is the actual D3D11 context owner. The function table permits
// deterministic loss injection in the same production frame transaction.
inline bool DaytonaXrGraphicsHealthy(ID3D11DeviceContext* context){
    if(!context)return false;
    ComPtr<ID3D11Device> device;context->GetDevice(device.GetAddressOf());
    return device&&SUCCEEDED(device->GetDeviceRemovedReason());
}
// A positive non-success result is not creation admission. A returned
// alias is borrowed and must never become a second teardown owner.
template<class Handle>
inline bool DaytonaXrCreatedHandle(XrResult result,Handle& handle,Handle borrowed={}) noexcept {
    if(handle&&handle==borrowed){handle={};return false;}
    return result==XR_SUCCESS&&handle!=Handle{};
}
struct DaytonaXrCalls {
    PFN_xrWaitFrame wait_frame=xrWaitFrame;
    PFN_xrBeginFrame begin_frame=xrBeginFrame;
    PFN_xrLocateViews locate=xrLocateViews;
    PFN_xrAcquireSwapchainImage acquire=xrAcquireSwapchainImage;
    PFN_xrWaitSwapchainImage wait_image=xrWaitSwapchainImage;
    PFN_xrReleaseSwapchainImage release=xrReleaseSwapchainImage;
    PFN_xrEndFrame end_frame=xrEndFrame;
    PFN_xrLocateSpace locate_space=xrLocateSpace;
    bool (*graphics_healthy)(ID3D11DeviceContext*)=DaytonaXrGraphicsHealthy;
};
struct DaytonaXrTarget {
    XrSwapchain chain=XR_NULL_HANDLE;
    std::vector<XrSwapchainImageD3D11KHR> images;
    unsigned width=0,height=0;
    // Must be the actual format selected at swapchain creation.
    DXGI_FORMAT format=DXGI_FORMAT_UNKNOWN;
};
// Submitted always means the complete two-eye game projection reached xrEndFrame.
// A settings-only quad must never be counted as a game projection.
enum class DaytonaXrResult {Submitted,MenuOnly,Empty,SessionError};
inline bool XrCameraLocal(const XrPosef& anchor,const XrView& view,DaytonaEye& e){
    DaytonaEye a;
    a.position_m={anchor.position.x,anchor.position.y,anchor.position.z};
    a.orientation_xyzw={anchor.orientation.x,anchor.orientation.y,anchor.orientation.z,anchor.orientation.w};
    a.fov_tangents={-1,1,-1,1};
    if(!NormalizeEye(a))return false;
    const auto& q=a.orientation_xyzw;
    const std::array<double,3> u{-q[0],-q[1],-q[2]};
    std::array<double,3> delta{view.pose.position.x-a.position_m[0],
        view.pose.position.y-a.position_m[1],view.pose.position.z-a.position_m[2]};
    auto t=Cross(u,delta);for(auto& x:t)x*=2;
    const auto c=Cross(u,t);
    for(unsigned i=0;i<3;++i)e.position_m[i]=delta[i]+q[3]*t[i]+c[i];
    const auto& b=view.pose.orientation;
    const std::array<double,3> bv{b.x,b.y,b.z};
    const auto cross=Cross(u,bv);
    for(unsigned i=0;i<3;++i)e.orientation_xyzw[i]=q[3]*bv[i]+double(b.w)*u[i]+cross[i];
    e.orientation_xyzw[3]=q[3]*b.w-(u[0]*bv[0]+u[1]*bv[1]+u[2]*bv[2]);
    const auto& f=view.fov;
    constexpr double half_pi=1.5707963267948966;
    for(double x:{f.angleLeft,f.angleRight,f.angleDown,f.angleUp})
        if(!std::isfinite(x)||std::abs(x)>=half_pi)return false;
    e.fov_tangents={std::tan(double(f.angleLeft)),std::tan(double(f.angleRight)),
                    std::tan(double(f.angleDown)),std::tan(double(f.angleUp))};
    return NormalizeEye(e);
}
inline bool DaytonaXrTargetPairValid(const std::array<DaytonaXrTarget,2>& targets,ID3D11Device* device){
    if(!device||FAILED(device->GetDeviceRemovedReason())||!targets[0].chain||!targets[1].chain||
       targets[0].chain==targets[1].chain)return false;
    // At most 64 runtime images per eye, already bounded by enumeration.
    std::array<ID3D11Texture2D*,128> seen{};std::size_t used=0;
    for(const auto& target:targets){
        if(target.images.empty()||target.images.size()>64)return false;
        for(const auto& image:target.images){
            if(image.type!=XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR||
               !DaytonaXrTargetTexture(image.texture,device,target.width,target.height,target.format))return false;
            for(std::size_t i=0;i<used;++i)if(seen[i]==image.texture)return false;
            seen[used++]=image.texture;
        }
    }
    return true;
}
inline bool XrCopyCompatible(ID3D11Texture2D* src,ID3D11Texture2D* dst,
                            ID3D11DeviceContext* context,unsigned w,unsigned h,DXGI_FORMAT selected){
    if(!src||!dst||!context||src==dst)return false;
    D3D11_TEXTURE2D_DESC a{};src->GetDesc(&a);
    auto size=[&](const D3D11_TEXTURE2D_DESC& d){
        return d.Width==w&&d.Height==h&&d.MipLevels==1&&d.ArraySize==1&&
            d.SampleDesc.Count==1&&d.SampleDesc.Quality==0;
    };
    if(!size(a)||a.Format!=DXGI_FORMAT_R8G8B8A8_UNORM)return false;
    ComPtr<ID3D11Device> ad,cd;
    src->GetDevice(ad.GetAddressOf());context->GetDevice(cd.GetAddressOf());
    return cd&&ad.Get()==cd.Get()&&DaytonaXrTargetTexture(dst,cd.Get(),w,h,selected);
}
// WaitFrame succeeded, so balance Begin/End even for an invalid returned
// structure. Never use malformed runtime state for view/scene admission.
inline bool DaytonaXrFrameStateValid(const XrFrameState& state) noexcept {
    // Core OpenXR XrTime: zero/negative times are not valid. Do not
    // manufacture a timestamp or locate/render using an invalid prediction.
    // After Wait/Begin, End is best-effort zero-layer retirement.
    return state.type==XR_TYPE_FRAME_STATE&&state.predictedDisplayTime>0&&
        (state.shouldRender==XR_TRUE||state.shouldRender==XR_FALSE);
}
// A single native session owner shares this across game, menu and drain.
class DaytonaXrFrameTimeline {
    XrTime previous_=0;
public:
    void Reset() noexcept {previous_=0;}
    bool Observe(const XrFrameState& state) noexcept {
        if(!DaytonaXrFrameStateValid(state)||state.predictedDisplayTime<previous_)return false;
        previous_=state.predictedDisplayTime;return true;
    }
};
inline bool DaytonaXrAdmitFrameState(const XrFrameState& state,DaytonaXrFrameTimeline* timeline) noexcept {
    return timeline?timeline->Observe(state):DaytonaXrFrameStateValid(state);
}
// Call only on the XR render thread with a running primary stereo session.
// The lifecycle owner must recreate/stop on SessionError, and must not call
// this function again on an acquired image whose wait/release failed.
// After xrRequestExitSession the session can still be running until
// STOPPING. Balance the frame protocol without accessing camera, scene,
// menu or swapchains. A pending exit must not publish another projection.
inline DaytonaXrResult SubmitDaytonaXrDrainFrame(const DaytonaXrCalls& xr,XrSession session,
    ID3D11DeviceContext* context,DaytonaXrFrameTimeline* timeline=nullptr){
    if(!session||!xr.graphics_healthy||!xr.graphics_healthy(context))return DaytonaXrResult::SessionError;
    XrFrameWaitInfo wi{XR_TYPE_FRAME_WAIT_INFO};XrFrameState state{XR_TYPE_FRAME_STATE};
    if(xr.wait_frame(session,&wi,&state)!=XR_SUCCESS)return DaytonaXrResult::SessionError;
    XrFrameBeginInfo bi{XR_TYPE_FRAME_BEGIN_INFO};const auto begin=xr.begin_frame(session,&bi);
    if(XR_FAILED(begin))return DaytonaXrResult::SessionError;
    XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
    end.displayTime=state.predictedDisplayTime;end.environmentBlendMode=XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    const bool valid=DaytonaXrAdmitFrameState(state,timeline);
    const auto result=xr.end_frame(session,&end);
    // Even a zero-layer drain can block inside the native runtime.
    // Balance a successful Wait/Begin, then retire the owner immediately
    // on graphics loss rather than returning another usable drain tick.
    return result==XR_SUCCESS&&xr.graphics_healthy(context)&&valid&&
        (begin==XR_SUCCESS||begin==XR_FRAME_DISCARDED)?
        DaytonaXrResult::Empty:DaytonaXrResult::SessionError;
}
// Both game and menu-only frames report the separation of already
// validated runtime view origins. A rigid recenter does not change it.
inline DaytonaMenuTracking DaytonaObservedEyeGap(const std::array<DaytonaEye,2>& eyes){
    double squared=0;
    for(unsigned i=0;i<3;++i){
        const auto delta=eyes[1].position_m[i]-eyes[0].position_m[i];squared+=delta*delta;
    }
    const auto mm=std::sqrt(squared)*1000.0;
    if(!std::isfinite(mm)||mm>9999.0)return {DaytonaMenuTrackingStatus::Unavailable,0};
    return {DaytonaMenuTrackingStatus::Tracked,static_cast<unsigned>(std::lround(mm))};
}
// The same raw runtime observation is used in both game and menu-only
// frames. It does not depend on a valid or committed game anchor.
inline bool DaytonaLocatedViewsValid(const XrViewState& state,const std::array<XrView,2>& views) noexcept {
    return state.type==XR_TYPE_VIEW_STATE&&views[0].type==XR_TYPE_VIEW&&views[1].type==XR_TYPE_VIEW;
}
inline DaytonaMenuTracking DaytonaRawViewGap(const std::array<XrView,2>& views){
    const XrPosef identity{{0,0,0,1},{0,0,0}};
    std::array<DaytonaEye,2> eyes{};
    for(unsigned e=0;e<2;++e)if(!XrCameraLocal(identity,views[e],eyes[e]))
        return {DaytonaMenuTrackingStatus::Unavailable,0};
    return DaytonaObservedEyeGap(eyes);
}
// The menu-only runtime can observe native tracked view poses without a
// calibrated game camera. Never build a game projection or infer physical IPD.
inline bool ObserveDaytonaMenuTracking(const DaytonaXrCalls& xr,XrSession session,XrSpace local,
    XrTime display_time,DaytonaMenuTracking& observation){
    observation={};
    if(!session||!local||!xr.locate)return false;
    XrViewLocateInfo li{XR_TYPE_VIEW_LOCATE_INFO};
    li.viewConfigurationType=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    li.displayTime=display_time;li.space=local;
    XrViewState vs{XR_TYPE_VIEW_STATE};std::array<XrView,2> views{};
    for(auto& v:views)v.type=XR_TYPE_VIEW;
    std::uint32_t n=0;
    if(xr.locate(session,&li,&vs,2,&n,views.data())!=XR_SUCCESS||n!=2||
       !DaytonaLocatedViewsValid(vs,views))return false;
    observation.status=DaytonaMenuTrackingStatus::Unavailable;
    constexpr XrViewStateFlags required=XR_VIEW_STATE_POSITION_VALID_BIT|XR_VIEW_STATE_ORIENTATION_VALID_BIT|
        XR_VIEW_STATE_POSITION_TRACKED_BIT|XR_VIEW_STATE_ORIENTATION_TRACKED_BIT;
    if((vs.viewStateFlags&required)!=required)return true;
    observation=DaytonaRawViewGap(views);
    return true;
}
// Explicit settings-only frame. The LOCAL locate is read-only; no game
// profile, scene, recenter, or game eye targets can enter this path.
inline DaytonaXrResult SubmitDaytonaXrMenuFrame(const DaytonaXrCalls& xr,XrSession session,XrSpace local,
    DaytonaXrMenu& menu,ID3D11DeviceContext* context,bool flat,bool show,
    const std::atomic<bool>* stop_requested=nullptr,DaytonaMenuTracking* observed=nullptr,
    DaytonaFlatLayers layers=DaytonaFlatLayers::Both,bool* menu_submitted=nullptr,
    DaytonaXrFrameTimeline* timeline=nullptr){
    if(menu_submitted)*menu_submitted=false;
    if(observed)*observed={};
    if(!session||!local||!xr.graphics_healthy||!xr.graphics_healthy(context))return DaytonaXrResult::SessionError;
    const auto cancelled=[&](){return stop_requested&&stop_requested->load();};
    // Stop observed before WaitFrame owns no frame. Let the runtime owner
    // request session exit; only an already-started wait needs Begin/End.
    if(cancelled())return DaytonaXrResult::Empty;
    XrFrameWaitInfo wi{XR_TYPE_FRAME_WAIT_INFO};XrFrameState state{XR_TYPE_FRAME_STATE};
    if(xr.wait_frame(session,&wi,&state)!=XR_SUCCESS)return DaytonaXrResult::SessionError;
    XrFrameBeginInfo bi{XR_TYPE_FRAME_BEGIN_INFO};const auto begin=xr.begin_frame(session,&bi);
    if(XR_FAILED(begin))return DaytonaXrResult::SessionError;
    XrCompositionLayerQuad quad{XR_TYPE_COMPOSITION_LAYER_QUAD};
    auto result=begin==XR_SUCCESS||begin==XR_FRAME_DISCARDED?DaytonaXrResult::Empty:DaytonaXrResult::SessionError;
    DaytonaMenuTracking tracking;
    if(!xr.graphics_healthy(context)||!DaytonaXrAdmitFrameState(state,timeline))result=DaytonaXrResult::SessionError;
    if(result!=DaytonaXrResult::SessionError&&begin==XR_SUCCESS&&state.shouldRender&&show&&!cancelled()){
        if(!ObserveDaytonaMenuTracking(xr,session,local,state.predictedDisplayTime,tracking))
            result=DaytonaXrResult::SessionError;
        else if(!xr.graphics_healthy(context))result=DaytonaXrResult::SessionError;
        else if(!cancelled()){
            const auto prepared=menu.Prepare(context,flat,xr.acquire,xr.wait_image,xr.release,quad,
                DaytonaSceneStatus::CalibrationRequired,DaytonaMenuRecenterStatus::Unavailable,tracking,xr.graphics_healthy,stop_requested,layers,
                DaytonaPredictedDisplayHz(state.predictedDisplayPeriod));
            if(prepared==DaytonaMenuFrameResult::SessionError)result=DaytonaXrResult::SessionError;
            else if(prepared==DaytonaMenuFrameResult::Ready&&!cancelled())result=DaytonaXrResult::MenuOnly;
        }
    }
    XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
    end.displayTime=state.predictedDisplayTime;end.environmentBlendMode=XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    const XrCompositionLayerBaseHeader* layer=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&quad);
    // Loss may occur during a blocking locate or release, including a cached quad.
    if(!xr.graphics_healthy(context))result=DaytonaXrResult::SessionError;
    if(result==DaytonaXrResult::MenuOnly){
        if(cancelled()||!menu.ReleasedWheelCurrent())result=DaytonaXrResult::Empty;
        else {end.layerCount=1;end.layers=&layer;}
    }
    if(xr.end_frame(session,&end)!=XR_SUCCESS)return DaytonaXrResult::SessionError;
    // EndFrame may block while the graphics owner is lost. Do not return
    // menu/control evidence to an owner that must tear down the session.
    if(!xr.graphics_healthy(context))return DaytonaXrResult::SessionError;
    if(menu_submitted&&result==DaytonaXrResult::MenuOnly&&!cancelled())*menu_submitted=true;
    if(observed&&result!=DaytonaXrResult::SessionError&&!cancelled())*observed=tracking;
    return result;
}
inline DaytonaXrResult SubmitDaytonaXrFrame(const DaytonaXrCalls& xr,XrSession session,XrSpace space,
    const XrPosef& camera_anchor,const std::array<DaytonaXrTarget,2>& targets,
    DaytonaLiveRenderer& live,ID3D11DeviceContext* context,std::uint64_t epoch,
    const DaytonaViewProfile& profile,bool flat_tiles=false,
    XrSpace recenter_view=XR_NULL_HANDLE,XrPosef* recentered_anchor=nullptr,DaytonaRecenterSchedule* recenter_pending=nullptr,
    DaytonaXrMenu* menu=nullptr,bool show_menu=false,DaytonaSceneStatus* observation=nullptr,
    const std::atomic<bool>* stop_requested=nullptr,bool exclusive_menu=false,
    DaytonaFlatLayers layers=DaytonaFlatLayers::Both,DaytonaForegroundOpacity opacity=DaytonaForegroundOpacity::Full,
    bool* menu_submitted=nullptr,DaytonaSceneLease* menu_scene=nullptr,
    DaytonaXrFrameTimeline* timeline=nullptr){
    if(menu_submitted)*menu_submitted=false;
    if(menu_scene)*menu_scene={};
    const auto cancelled=[&](){return stop_requested&&stop_requested->load();};
    if(observation)*observation=DaytonaSceneStatus::NotEvaluated;
    if(!session||!space||!xr.graphics_healthy||!xr.graphics_healthy(context)||!epoch||!targets[0].chain||!targets[1].chain||
        targets[0].chain==targets[1].chain)return DaytonaXrResult::SessionError;
    DaytonaEyeExtents extents{};
    for(unsigned e=0;e<2;++e){
        const auto& target=targets[e];
        if(!target.width||!target.height||
           target.width>DiagnosticD3D11Renderer::MaxEyeDimension||
           target.height>DiagnosticD3D11Renderer::MaxEyeDimension||target.images.empty()||
           !DaytonaXrColorFormat(target.format))return DaytonaXrResult::SessionError;
        extents[e]={target.width,target.height};
    }
    // Initial graphics/target admission can overlap owner shutdown.
    // Never start a new potentially blocking WaitFrame after cancellation.
    if(cancelled())return DaytonaXrResult::Empty;
    XrFrameWaitInfo wi{XR_TYPE_FRAME_WAIT_INFO};XrFrameState state{XR_TYPE_FRAME_STATE};
    if(xr.wait_frame(session,&wi,&state)!=XR_SUCCESS)return DaytonaXrResult::SessionError;
    XrFrameBeginInfo bi{XR_TYPE_FRAME_BEGIN_INFO};const auto begin=xr.begin_frame(session,&bi);
    if(XR_FAILED(begin))return DaytonaXrResult::SessionError;
    XrCompositionLayerProjection layer{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    std::array<XrCompositionLayerProjectionView,2> projection{};
    XrCompositionLayerQuad menu_layer{XR_TYPE_COMPOSITION_LAYER_QUAD};
    bool menu_ready=false;
    DaytonaSceneLease lease;
    auto end=[&](bool submit,DaytonaXrResult result){
        XrFrameEndInfo info{XR_TYPE_FRAME_END_INFO};
        info.displayTime=state.predictedDisplayTime;info.environmentBlendMode=XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
        const XrCompositionLayerBaseHeader* layers[2]{};
        // A stop may arrive during a blocking wait, render or release. No
        // projection OR settings quad may escape that cancelled frame.
        if(cancelled()){
            submit=false;menu_ready=false;
            if(result!=DaytonaXrResult::SessionError)result=DaytonaXrResult::Empty;
            if(observation)*observation=DaytonaSceneStatus::NotEvaluated;
        }
        // Recheck after assembling projection poses as well. An invalidation
        // already in xrEndFrame cannot be retracted, but never knowingly
        // send a revoked lease or a Ready quad describing that lease.
        // Device removal can occur after the copy, while releasing runtime images.
        // Balance xrEndFrame, but never submit any layer or Ready evidence.
        if(!xr.graphics_healthy(context)){
            submit=false;menu_ready=false;result=DaytonaXrResult::SessionError;
        }
        if(submit&&!live.Valid(lease)){
            submit=false;menu_ready=false;result=DaytonaXrResult::Empty;
            if(observation)*observation=DaytonaSceneStatus::Expired;
        }
        if(submit)layers[info.layerCount++]=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&layer);
        bool quad_included=menu_ready&&result!=DaytonaXrResult::SessionError;
        if(quad_included){
            layers[info.layerCount++]=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&menu_layer);
            if(result==DaytonaXrResult::Empty)result=DaytonaXrResult::MenuOnly;
        }
        info.layers=info.layerCount?layers:nullptr;
        // The graphics-health query and lease mutex above may themselves
        // outlive a stop request. Check again at the last call boundary,
        // clearing both layer pointers and Ready evidence. An xrEndFrame
        // already in progress is not retractable.
        // Menu diagnostics are independent of the game projection lease.
        // If input evidence expires after image release, drop only the
        // last (quad) layer, preserving any already-admitted stereo pair.
        if(quad_included&&(!menu||!menu->ReleasedWheelCurrent())){
            quad_included=false;layers[--info.layerCount]=nullptr;
            info.layers=info.layerCount?layers:nullptr;
            if(result==DaytonaXrResult::MenuOnly)result=DaytonaXrResult::Empty;
        }
        if(cancelled()){
            info.layerCount=0;info.layers=nullptr;quad_included=false;
            if(result!=DaytonaXrResult::SessionError)result=DaytonaXrResult::Empty;
            if(observation)*observation=DaytonaSceneStatus::NotEvaluated;
        }
        if(xr.end_frame(session,&info)!=XR_SUCCESS)result=DaytonaXrResult::SessionError;
        // A successful end call may already have submitted both layers when
        // stop arrives inside it. Preserve that historical result, but do
        // not expose stale Ready or control-admission evidence to the owner.
        // Device loss is terminal even if EndFrame accepted the layers.
        // A reset during EndFrame cannot retract that historical projection,
        // but must retire its Ready observation and associated control gate.
        if(!xr.graphics_healthy(context))result=DaytonaXrResult::SessionError;
        const bool expired_after_end=result==DaytonaXrResult::Submitted&&!live.Valid(lease);
        const bool stopped_after_end=cancelled();
        if(stopped_after_end&&observation)*observation=DaytonaSceneStatus::NotEvaluated;
        else if(expired_after_end&&observation)*observation=DaytonaSceneStatus::Expired;
        if(quad_included&&result!=DaytonaXrResult::SessionError&&!stopped_after_end&&!expired_after_end){
            if(menu_submitted)*menu_submitted=true;
            // A Ready quad describes this exact projection lease. Keep its
            // original deadline for the next owner's control admission.
            // Independent menu-only quads do not depend on game geometry.
            if(menu_scene&&result==DaytonaXrResult::Submitted)*menu_scene=lease;
        }
        // A ready render is not a usable projection after a fatal XR
        // acquire/release/end error. Do not log Ready on that failed frame.
        if(result==DaytonaXrResult::SessionError&&observation&&
           *observation==DaytonaSceneStatus::Ready)*observation=DaytonaSceneStatus::NotEvaluated;
        return result;
    };
    if(!DaytonaXrAdmitFrameState(state,timeline))return end(false,DaytonaXrResult::SessionError);
    if(begin!=XR_SUCCESS)return end(false,begin==XR_FRAME_DISCARDED?DaytonaXrResult::Empty:DaytonaXrResult::SessionError);
    if(!xr.graphics_healthy(context))return end(false,DaytonaXrResult::SessionError);
    if(!state.shouldRender||cancelled())return end(false,DaytonaXrResult::Empty);
    // A VIEW-space settings quad is independent of LOCAL game tracking.
    // Do not submit stale world poses or commit a pending recenter on loss.
    DaytonaMenuTracking tracking{DaytonaMenuTrackingStatus::Unavailable,0};
    auto prepare_menu=[&](DaytonaSceneStatus status){
        if(observation)*observation=status;
        // Rendering or a previous release may have removed the device.
        // Never acquire a menu image after a known graphics failure.
        if(!xr.graphics_healthy(context))return false;
        if(!show_menu||!menu||cancelled())return true;
        const auto recenter_status=!recenter_pending?DaytonaMenuRecenterStatus::Unavailable:
            recenter_pending->Pending()?DaytonaMenuRecenterStatus::Pending:DaytonaMenuRecenterStatus::Anchored;
        const auto result=menu->Prepare(context,flat_tiles,xr.acquire,xr.wait_image,xr.release,menu_layer,status,recenter_status,tracking,xr.graphics_healthy,stop_requested,layers,
            DaytonaPredictedDisplayHz(state.predictedDisplayPeriod));
        menu_ready=result==DaytonaMenuFrameResult::Ready;
        return result!=DaytonaMenuFrameResult::SessionError;
    };
    auto tracking_unavailable=[&](DaytonaSceneStatus status=DaytonaSceneStatus::TrackingUnavailable){
        const bool ok=prepare_menu(status);
        return end(false,ok?DaytonaXrResult::Empty:DaytonaXrResult::SessionError);
    };
    XrViewLocateInfo li{XR_TYPE_VIEW_LOCATE_INFO};li.viewConfigurationType=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    li.displayTime=state.predictedDisplayTime;li.space=space;
    XrViewState vs{XR_TYPE_VIEW_STATE};std::array<XrView,2> views{};
    for(auto& v:views)v.type=XR_TYPE_VIEW;
    std::uint32_t n=0;
    if(xr.locate(session,&li,&vs,2,&n,views.data())!=XR_SUCCESS)return end(false,DaytonaXrResult::SessionError);
    constexpr XrViewStateFlags required=XR_VIEW_STATE_POSITION_VALID_BIT|XR_VIEW_STATE_ORIENTATION_VALID_BIT|
        XR_VIEW_STATE_POSITION_TRACKED_BIT|XR_VIEW_STATE_ORIENTATION_TRACKED_BIT;
    if(n!=2||!DaytonaLocatedViewsValid(vs,views))return end(false,DaytonaXrResult::SessionError);
    // Stop may arrive inside LocateViews. Do not start another runtime
    // locate or mutate recenter state after the owner has been cancelled.
    if(cancelled())return end(false,DaytonaXrResult::Empty);
    if(!xr.graphics_healthy(context))return end(false,DaytonaXrResult::SessionError);
    // The graphics query can itself block. Do not start a second native
    // locate if stop arrived after the first locate returned.
    if(cancelled())return end(false,DaytonaXrResult::Empty);
    if((vs.viewStateFlags&required)!=required)return tracking_unavailable();
    // Valid runtime eyes remain observable even if the VIEW-space anchor
    // locate fails its tracking flags. Keep projection/recenter admission
    // separate from the read-only F11 runtime eye-origin observation.
    // Validate the original LOCAL poses and signed FOV before calling a
    // second native locate. Camera-local subtraction must not hide an
    // invalid raw pose, or commit recenter from an unusable observation.
    tracking=DaytonaRawViewGap(views);
    if(tracking.status!=DaytonaMenuTrackingStatus::Tracked)return tracking_unavailable();
    XrPosef anchor=camera_anchor;
    const bool recenter_due=recenter_pending&&recenter_pending->Due(state.predictedDisplayTime);
    if(recenter_due){
        if(!recenter_view||!recentered_anchor||!xr.locate_space)return end(false,DaytonaXrResult::SessionError);
        if(cancelled())return end(false,DaytonaXrResult::Empty);
        XrSpaceLocation location{XR_TYPE_SPACE_LOCATION};
        constexpr XrSpaceLocationFlags required_space=XR_SPACE_LOCATION_POSITION_VALID_BIT|
            XR_SPACE_LOCATION_ORIENTATION_VALID_BIT|XR_SPACE_LOCATION_POSITION_TRACKED_BIT|XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
        if(xr.locate_space(recenter_view,space,state.predictedDisplayTime,&location)!=XR_SUCCESS)
            return end(false,DaytonaXrResult::SessionError);
        if(cancelled())return end(false,DaytonaXrResult::Empty);
        if(!xr.graphics_healthy(context))return end(false,DaytonaXrResult::SessionError);
        if(location.type!=XR_TYPE_SPACE_LOCATION)return end(false,DaytonaXrResult::SessionError);
        if((location.locationFlags&required_space)!=required_space)return tracking_unavailable();
        anchor=location.pose;
    }
    std::array<DaytonaEye,2> eyes{};
    for(unsigned e=0;e<2;++e)if(!XrCameraLocal(anchor,views[e],eyes[e]))return tracking_unavailable();
    if(cancelled())return end(false,DaytonaXrResult::Empty);
    // The game renderer already rejects unsupported eye separation.
    // Do not commit a new anchor from that same unusable stereo pair,
    // including when F11 is the only layer. Keep recenter pending.
    if(!DaytonaStereoBaselineValid(eyes))
        return tracking_unavailable(DaytonaSceneStatus::StereoBaselineUnsupported);
    if(recenter_due){*recentered_anchor=anchor;recenter_pending->Commit(state.predictedDisplayTime);}
    // On a one-layer runtime prefer a visible F11 quad to game projection.
    // Recenter is still processed above. If the optional menu is unavailable,
    // preserve gameplay and do not attempt a second layer later in this frame.
    if(exclusive_menu&&show_menu&&menu){
        // The exclusive quad can inspect a current source lease without
        // preparing GPU game targets or claiming projection readiness.
        const auto metadata=live.InspectMenuView(epoch,profile,stop_requested);
        if(cancelled())return end(false,DaytonaXrResult::Empty);
        if(!prepare_menu(metadata))return end(false,DaytonaXrResult::SessionError);
        if(menu_ready||cancelled())return end(false,DaytonaXrResult::Empty);
        show_menu=false;
    }
    PreviewEyePair pair;
    auto scene_status=live.RenderDetailed(epoch,profile,eyes,extents,pair,flat_tiles,&lease,stop_requested,layers,opacity);
    if(scene_status==DaytonaSceneStatus::Ready&&!live.Valid(lease))scene_status=DaytonaSceneStatus::Expired;
    if(observation)*observation=scene_status;
    // A lost D3D11 device cannot recover by retrying the same renderer.
    // End this frame without layers and let the owner revoke the scene epoch.
    if(scene_status==DaytonaSceneStatus::RenderError){
        ComPtr<ID3D11Device> device;context->GetDevice(device.GetAddressOf());
        if(!device||FAILED(device->GetDeviceRemovedReason()))
            return end(false,DaytonaXrResult::SessionError);
    }
    if(!prepare_menu(scene_status))return end(false,DaytonaXrResult::SessionError);
    if(!xr.graphics_healthy(context))return end(false,DaytonaXrResult::SessionError);
    if(scene_status!=DaytonaSceneStatus::Ready||cancelled())return end(false,DaytonaXrResult::Empty);
    // Preparing a settings quad can block independently of the game eyes.
    // Do not acquire either eye if the original scene expired in that wait.
    if(!live.Valid(lease)){
        menu_ready=false;
        const bool menu_ok=prepare_menu(DaytonaSceneStatus::Expired);
        return end(false,menu_ok?DaytonaXrResult::Empty:DaytonaXrResult::SessionError);
    }
    std::array<unsigned,2> index{};std::array<bool,2> waited{};
    bool ok=true,interrupted=false,expired=false;
    // Both images must be acquired and waited before copying either eye.
    for(unsigned e=0;e<2;++e){
        if(!xr.graphics_healthy(context)){ok=false;break;}
        if(cancelled()){interrupted=true;break;}
        if(!live.Valid(lease)){expired=true;break;}
        // Lease validation takes the scene mailbox mutex. A stop arriving
        // during that wait must not start another native image acquisition.
        // Previously waited images are still released by the common cleanup.
        if(cancelled()){interrupted=true;break;}
        XrSwapchainImageAcquireInfo ai{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
        if(xr.acquire(targets[e].chain,&ai,&index[e])!=XR_SUCCESS){ok=false;break;}
        if(!DaytonaWaitImage(targets[e].chain,xr.wait_image)){ok=false;break;}
        waited[e]=true;
        // Once acquired, finish the successful wait/release protocol even
        // if graphics was removed during that wait. Do not acquire the
        // other eye or copy either image on the failed device.
        if(!xr.graphics_healthy(context)||index[e]>=targets[e].images.size()){ok=false;break;}
    }
    // A successful wait can take longer than the original scene lifetime.
    // Release the waited images normally but do not copy or submit old pixels.
    interrupted=interrupted||cancelled();
    expired=expired||(ok&&!interrupted&&!live.Valid(lease));
    if(!xr.graphics_healthy(context))ok=false;
    if(ok&&!expired&&!interrupted){
        auto* l=targets[0].images[index[0]].texture;auto* r=targets[1].images[index[1]].texture;
        ok=l!=r&&XrCopyCompatible(pair.colors[0].Get(),l,context,extents[0].width,extents[0].height,targets[0].format)&&
            XrCopyCompatible(pair.colors[1].Get(),r,context,extents[1].width,extents[1].height,targets[1].format);
        // Descriptor/owner queries can outlive the source lease. Recheck
        // after both queries, at the last admission point before starting
        // the atomic pair copy. Never stop between the two CopyResource calls.
        if(ok){
            ok=xr.graphics_healthy(context);
            interrupted=cancelled();
            expired=!interrupted&&!live.Valid(lease);
            // Valid() takes the mailbox mutex; cancellation may have
            // arrived while waiting. Recheck before the atomic GPU pair.
            interrupted=interrupted||cancelled();
        }
        if(ok&&!interrupted&&!expired){
            context->CopyResource(l,pair.colors[0].Get());context->CopyResource(r,pair.colors[1].Get());
            context->Flush();
            ComPtr<ID3D11Device> device;context->GetDevice(device.GetAddressOf());
            ok=device&&SUCCEEDED(device->GetDeviceRemovedReason());
        }
    }
    for(unsigned e=0;e<2;++e)if(waited[e]){
        XrSwapchainImageReleaseInfo ri{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
        if(xr.release(targets[e].chain,&ri)!=XR_SUCCESS)ok=false;
    }
    if(!ok||!xr.graphics_healthy(context))return end(false,DaytonaXrResult::SessionError);
    if(interrupted||cancelled())return end(false,DaytonaXrResult::Empty);
    // Release may also block. Never advertise the earlier Ready menu on an
    // expired scene; refresh it independently after both releases.
    if(expired||!live.Valid(lease)){
        menu_ready=false;
        const bool menu_ok=prepare_menu(DaytonaSceneStatus::Expired);
        return end(false,menu_ok?DaytonaXrResult::Empty:DaytonaXrResult::SessionError);
    }
    for(unsigned e=0;e<2;++e){
        auto& p=projection[e];p.type=XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
        // Submit the ORIGINAL runtime poses, not the camera-local transform.
        p.pose=views[e].pose;p.fov=views[e].fov;p.subImage.swapchain=targets[e].chain;
        p.subImage.imageRect.extent={static_cast<int32_t>(extents[e].width),static_cast<int32_t>(extents[e].height)};
    }
    layer.space=space;layer.viewCount=2;layer.views=projection.data();
    return end(true,DaytonaXrResult::Submitted);
}
}
