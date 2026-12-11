// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "daytona_vr_menu.hpp"
#include "daytona_display_color.hpp"
#include <atomic>
#include <d3d11.h>
#include <wrl/client.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
namespace model2vr_mame {
struct DaytonaMenuXrCalls {
    PFN_xrCreateSwapchain create=xrCreateSwapchain;
    PFN_xrEnumerateSwapchainImages enumerate=xrEnumerateSwapchainImages;
    PFN_xrDestroySwapchain destroy=xrDestroySwapchain;
};
// The board palette has already gone through the original monitor gamma
// table. Prefer the OpenXR sRGB interpretation for these display bytes.
// On linear-only RGBA8 the game and menu explicitly decode RGB before copy.
inline bool DaytonaXrColorFormat(DXGI_FORMAT format) noexcept {
    return format==DXGI_FORMAT_R8G8B8A8_UNORM||format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
}
inline bool DaytonaXrColorResource(DXGI_FORMAT actual,DXGI_FORMAT selected) noexcept {
    return DaytonaXrColorFormat(selected)&&
        (actual==selected||actual==DXGI_FORMAT_R8G8B8A8_TYPELESS);
}
// Shared native D3D11 texture admission for game eyes and settings quads.
// Metadata checks never acquire an image; actual copies recheck the owner.
inline bool DaytonaXrTargetTexture(ID3D11Texture2D* texture,ID3D11Device* device,
    unsigned w,unsigned h,DXGI_FORMAT selected){
    if(!texture||!device||!w||!h||!DaytonaXrColorFormat(selected))return false;
    D3D11_TEXTURE2D_DESC desc{};texture->GetDesc(&desc);
    Microsoft::WRL::ComPtr<ID3D11Device> owner;texture->GetDevice(owner.GetAddressOf());
    return owner.Get()==device&&desc.Width==w&&desc.Height==h&&
        desc.MipLevels==1&&desc.ArraySize==1&&desc.SampleDesc.Count==1&&desc.SampleDesc.Quality==0&&
        desc.Usage==D3D11_USAGE_DEFAULT&&DaytonaXrColorResource(desc.Format,selected);
}
inline DXGI_FORMAT DaytonaSelectXrColorFormat(const std::vector<int64_t>& formats) {
    for(auto preferred:{DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,DXGI_FORMAT_R8G8B8A8_UNORM})
        for(auto available:formats)if(available==preferred)return preferred;
    return DXGI_FORMAT_UNKNOWN;
}
// Retry only XR_TIMEOUT_EXPIRED on the same already-acquired image.
// A timeout is not a successful wait; do not copy or release that image.
// Three finite waits replace an unbounded application-side wait. A runtime
// may exceed its requested timeout; this is not a hard wall-clock guarantee.
inline constexpr XrDuration DaytonaImageWaitNs=250000000;
inline constexpr unsigned DaytonaImageWaitAttempts=3;
inline bool DaytonaWaitImage(XrSwapchain chain,PFN_xrWaitSwapchainImage wait){
    if(!chain||!wait)return false;
    XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wi.timeout=DaytonaImageWaitNs;
    for(unsigned attempt=0;attempt<DaytonaImageWaitAttempts;++attempt){
        const auto result=wait(chain,&wi);
        if(result==XR_SUCCESS)return true;
        if(result!=XR_TIMEOUT_EXPIRED)return false;
    }
    return false; // caller must terminate the session, not acquire again
}
// Borrowed game swapchain metadata is used only during menu creation.
// The menu must never own an eye handle or write into an eye texture.
struct DaytonaMenuExcludedTarget {
    XrSwapchain chain=XR_NULL_HANDLE;
    const std::vector<XrSwapchainImageD3D11KHR>* images=nullptr;
};
enum class DaytonaMenuFrameResult { Unavailable, Ready, SessionError };
// Separate head-locked settings layer. Only the XR owner accesses this object.
class DaytonaXrMenu {
    DaytonaMenuXrCalls calls_{};
    XrSwapchain chain_=XR_NULL_HANDLE;
    XrSpace view_=XR_NULL_HANDLE;
    DXGI_FORMAT format_=DXGI_FORMAT_UNKNOWN;
    std::vector<XrSwapchainImageD3D11KHR> images_;
    bool uploaded_=false,flat_=false;
    DaytonaTouchChoice touch_choice_=DaytonaTouchChoice::Off,uploaded_touch_=DaytonaTouchChoice::Off;
    DaytonaMenuSize size_=DaytonaMenuSize::Standard,uploaded_size_=DaytonaMenuSize::Standard;
    DaytonaFlatLayers uploaded_layers_=DaytonaFlatLayers::Both;
    DaytonaForegroundOpacity opacity_=DaytonaForegroundOpacity::Full,uploaded_opacity_=DaytonaForegroundOpacity::Full;
    Microsoft::WRL::ComPtr<ID3D11Device> graphics_device_;
    DaytonaSceneStatus scene_status_=DaytonaSceneStatus::NotEvaluated;
    DaytonaMenuSettingsStatus settings_=DaytonaMenuSettingsStatus::SessionOnly;
    DaytonaMenuSettingsStatus uploaded_settings_=DaytonaMenuSettingsStatus::SessionOnly;
    DaytonaMenuRecenterStatus uploaded_recenter_=DaytonaMenuRecenterStatus::Unavailable;
    DaytonaMenuTracking uploaded_tracking_{};
    unsigned uploaded_predicted_hz_=0;
    DaytonaMenuWheelObservation wheel_observation_;
    DaytonaBridgeWheelTelemetry uploaded_wheel_=DaytonaMenuWheelEmpty();
    void Describe(XrCompositionLayerQuad& layer) const noexcept {
        layer={XR_TYPE_COMPOSITION_LAYER_QUAD};
        layer.space=view_;layer.eyeVisibility=XR_EYE_VISIBILITY_BOTH;
        layer.subImage.swapchain=chain_;
        layer.subImage.imageRect.extent={static_cast<int32_t>(DaytonaMenuWidth),static_cast<int32_t>(DaytonaMenuHeight)};
        layer.pose.orientation.w=1;layer.pose.position.z=-1.4f;
        const auto width=DaytonaMenuWidthMetres(size_);
        layer.pose.position.y=0.15f;layer.size={width,width*DaytonaMenuHeight/DaytonaMenuWidth};
    }
public:
    DaytonaXrMenu()=default;
    void SetTouchChoice(DaytonaTouchChoice c) noexcept {touch_choice_=c;}
    bool ReleasedTouchChoice(DaytonaTouchChoice c) const noexcept {
        return c!=DaytonaTouchChoice::Off&&uploaded_&&uploaded_touch_==c;
    }
    void SetSettingsStatus(DaytonaMenuSettingsStatus status) noexcept {settings_=status;}
    void SetWheelTelemetry(DaytonaBridgeWheelTelemetry wheel,DaytonaMenuWheelObservation::Clock::time_point began) noexcept {
        wheel_observation_.Observe(wheel,began);
    }
    // Size is both quad metadata and its visible current setting. Reupload
    // only when the actual preference changes; never submit stale size text.
    void SetSize(DaytonaMenuSize size) noexcept {if(DaytonaValidMenuSize(size))size_=size;}
    void SetForegroundOpacity(DaytonaForegroundOpacity opacity) noexcept {if(DaytonaValidOpacity(opacity))opacity_=opacity;}
    bool IsOpen()const noexcept{return chain_&&view_;}
    // A released image can outlive the remaining source lease while the
    // game eyes or final graphics checks run. Recheck its visible evidence
    // at the actual frame submission boundary, not just image preparation.
    bool ReleasedWheelCurrent() const noexcept {
        return uploaded_&&DaytonaMenuWheelEqual(uploaded_wheel_,wheel_observation_.Current());
    }
    // Session/focus/event-loss boundaries retire released-image evidence
    // without destroying the swapchain or changing user preferences.
    // The next admitted menu must acquire, copy and release fresh pixels.
    void InvalidateReleasedImage() noexcept {uploaded_=false;wheel_observation_.Clear();}
    DaytonaXrMenu(const DaytonaXrMenu&)=delete;
    DaytonaXrMenu& operator=(const DaytonaXrMenu&)=delete;
    bool Open(XrSession session,XrSpace view,ID3D11Device* device,DaytonaMenuXrCalls calls={},
              DXGI_FORMAT format=DXGI_FORMAT_R8G8B8A8_UNORM,
              const std::array<DaytonaMenuExcludedTarget,2>& excluded={},
              const std::atomic<bool>* stop_requested=nullptr){
        const auto cancelled=[&](){return stop_requested&&stop_requested->load();};
        if(cancelled()||chain_||!session||!view||!device||FAILED(device->GetDeviceRemovedReason())||
           !calls.create||!calls.enumerate||!calls.destroy||!DaytonaXrColorFormat(format))return false;
        calls_=calls;format_=format;
        try{
            XrSwapchainCreateInfo ci{XR_TYPE_SWAPCHAIN_CREATE_INFO};
            ci.usageFlags=XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT|XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
            ci.format=format_;ci.sampleCount=1;
            ci.width=DaytonaMenuWidth;ci.height=DaytonaMenuHeight;
            ci.faceCount=ci.arraySize=ci.mipCount=1;
            if(cancelled()){Close();return false;}
            const auto created=calls_.create(session,&ci,&chain_);
            // A broken runtime can return an existing game handle. It is
            // borrowed, not ours to destroy, even on a failed create.
            for(const auto& target:excluded)if(chain_&&chain_==target.chain){
                chain_=XR_NULL_HANDLE;Close();return false;
            }
            if(created!=XR_SUCCESS||!chain_||cancelled()){Close();return false;}
            std::uint32_t n=0;
            if(calls_.enumerate(chain_,0,&n,nullptr)!=XR_SUCCESS||!n||n>64){Close();return false;}
            if(cancelled()){Close();return false;}
            images_.resize(n);for(auto& i:images_)i.type=XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR;
            if(calls_.enumerate(chain_,n,&n,reinterpret_cast<XrSwapchainImageBaseHeader*>(images_.data()))!=XR_SUCCESS||
               !n||n>images_.size()){Close();return false;}
            if(cancelled()){Close();return false;}
            images_.resize(n);
            for(std::size_t i=0;i<images_.size();++i){
                const auto& image=images_[i];
                if(image.type!=XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR||
                   !DaytonaXrTargetTexture(image.texture,device,DaytonaMenuWidth,DaytonaMenuHeight,format_)){
                    Close();return false;
                }
                for(std::size_t j=0;j<i;++j)if(images_[j].texture==image.texture){Close();return false;}
                // Distinct handles are insufficient: do not let a menu copy
                // overwrite an image already owned by either projection eye.
                for(const auto& target:excluded)if(target.images)
                    for(const auto& eye:*target.images)if(image.texture==eye.texture){
                        Close();return false;
                    }
            }
            if(cancelled()){Close();return false;}
            graphics_device_=device;view_=view;return true;
        }catch(...){Close();return false;}
    }
    DaytonaMenuFrameResult Prepare(ID3D11DeviceContext* context,bool flat,
        PFN_xrAcquireSwapchainImage acquire,PFN_xrWaitSwapchainImage wait,
        PFN_xrReleaseSwapchainImage release,XrCompositionLayerQuad& layer,
        DaytonaSceneStatus status=DaytonaSceneStatus::NotEvaluated,
        DaytonaMenuRecenterStatus recenter=DaytonaMenuRecenterStatus::Unavailable,
        DaytonaMenuTracking tracking={},
        bool (*graphics_healthy)(ID3D11DeviceContext*)=nullptr,
        const std::atomic<bool>* stop_requested=nullptr,DaytonaFlatLayers layers=DaytonaFlatLayers::Both,
        unsigned predicted_hz=0){
        if(predicted_hz>1000)predicted_hz=0;
        if(!chain_||!view_||!context||!acquire||!wait||!release)return DaytonaMenuFrameResult::Unavailable;
        Microsoft::WRL::ComPtr<ID3D11Device> device;
        context->GetDevice(device.GetAddressOf());
        // A cached quad still belongs to the original session graphics device.
        // Reject a lost/replaced device before advertising the previous image.
        const auto healthy=[&](){return device&&SUCCEEDED(device->GetDeviceRemovedReason())&&
            graphics_device_.Get()==device.Get()&&(!graphics_healthy||graphics_healthy(context));};
        const auto cancelled=[&](){return stop_requested&&stop_requested->load();};
        if(!healthy())return DaytonaMenuFrameResult::SessionError;
        if(cancelled())return DaytonaMenuFrameResult::Unavailable;
        const auto wheel=wheel_observation_.Current();
        const auto wheel_current=[&](){return DaytonaMenuWheelEqual(wheel,wheel_observation_.Current());};
        if(uploaded_&&uploaded_touch_==touch_choice_&&flat_==flat&&uploaded_layers_==layers&&uploaded_size_==size_&&uploaded_opacity_==opacity_&&scene_status_==status&&uploaded_settings_==settings_&&uploaded_recenter_==recenter&&uploaded_tracking_==tracking&&uploaded_predicted_hz_==predicted_hz&&DaytonaMenuWheelEqual(uploaded_wheel_,wheel)){
            if(!wheel_current())return DaytonaMenuFrameResult::Unavailable;
            Describe(layer);return DaytonaMenuFrameResult::Ready;
        }
        Microsoft::WRL::ComPtr<ID3D11Texture2D> src;
        try{
            auto pixels=BuildDaytonaMenuPixels(flat,status,settings_,recenter,tracking,layers,opacity_,size_,predicted_hz,wheel,touch_choice_);
            if(format_==DXGI_FORMAT_R8G8B8A8_UNORM)DaytonaDecodeMenuRgb(pixels);
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width=DaytonaMenuWidth;desc.Height=DaytonaMenuHeight;desc.MipLevels=desc.ArraySize=1;
            desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.SampleDesc.Count=1;desc.Usage=D3D11_USAGE_IMMUTABLE;
            desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA init{};init.pSysMem=pixels.data();init.SysMemPitch=DaytonaMenuWidth*4;
            if(FAILED(device->CreateTexture2D(&desc,&init,src.GetAddressOf())))
                return FAILED(device->GetDeviceRemovedReason())?DaytonaMenuFrameResult::SessionError:DaytonaMenuFrameResult::Unavailable;
        }catch(...){return DaytonaMenuFrameResult::Unavailable;}
        // Texture allocation can outlive the graphics device. Do not begin
        // a new acquisition on a device already known to be removed.
        if(!healthy())return DaytonaMenuFrameResult::SessionError;
        if(cancelled()||!wheel_current())return DaytonaMenuFrameResult::Unavailable;
        // Once we acquire another image the last-released content cannot
        // be assumed to match the prior cache, even on cancellation.
        uploaded_=false;
        std::uint32_t index=0;
        XrSwapchainImageAcquireInfo ai{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
        if(acquire(chain_,&ai,&index)!=XR_SUCCESS)return DaytonaMenuFrameResult::SessionError;
        if(!DaytonaWaitImage(chain_,wait))return DaytonaMenuFrameResult::SessionError;
        bool ok=healthy()&&index<images_.size()&&images_[index].texture;
        // A successful wait transfers image ownership even when stop or
        // device loss occurs inside the runtime. Release without copying
        // on cancellation; the next usable frame must upload fresh pixels.
        if(ok&&!cancelled()&&wheel_current()){
            auto* dst=images_[index].texture;
            ok=DaytonaXrTargetTexture(dst,device.Get(),DaytonaMenuWidth,DaytonaMenuHeight,format_);
            if(ok)ok=healthy();
            if(ok&&!cancelled()&&wheel_current()){context->CopyResource(dst,src.Get());context->Flush();ok=SUCCEEDED(device->GetDeviceRemovedReason());}
        }
        XrSwapchainImageReleaseInfo ri{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
        if(release(chain_,&ri)!=XR_SUCCESS)ok=false;
        if(!ok||!healthy())return DaytonaMenuFrameResult::SessionError;
        // A lease may expire during wait/copy/release. Always balance a
        // successful image wait, but do not submit its expired diagnostics.
        if(cancelled()||!wheel_current())return DaytonaMenuFrameResult::Unavailable;
        uploaded_=true;uploaded_touch_=touch_choice_;flat_=flat;uploaded_layers_=layers;uploaded_size_=size_;uploaded_opacity_=opacity_;scene_status_=status;uploaded_settings_=settings_;uploaded_recenter_=recenter;uploaded_tracking_=tracking;uploaded_predicted_hz_=predicted_hz;uploaded_wheel_=wheel;Describe(layer);return DaytonaMenuFrameResult::Ready;
    }
    void Close() noexcept {
        if(chain_&&calls_.destroy)calls_.destroy(chain_);
        chain_=XR_NULL_HANDLE;view_=XR_NULL_HANDLE;images_.clear();uploaded_=false;graphics_device_.Reset();format_=DXGI_FORMAT_UNKNOWN;
        touch_choice_=uploaded_touch_=DaytonaTouchChoice::Off;
        size_=DaytonaMenuSize::Standard;opacity_=DaytonaForegroundOpacity::Full;
        wheel_observation_.Clear();uploaded_wheel_=DaytonaMenuWheelEmpty();
    }
};
}
