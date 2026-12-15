// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "daytona_live_stereo.hpp"
#include "diagnostic_d3d11_renderer.hpp"
#include "daytona_vr_menu.hpp"
namespace model2vr_mame {
// Render at the consumer's eye-pose cadence, not the emulator's frame cadence.
// The caller must provide current tracked views and enforce session validity.
inline DaytonaSceneStatus DaytonaStereoFailureStatus(DaytonaStereoBuildFailure failure) noexcept {
    switch(failure){
    case DaytonaStereoBuildFailure::ViewAbsent:return DaytonaSceneStatus::ViewAbsent;
    case DaytonaStereoBuildFailure::ViewMixed:return DaytonaSceneStatus::ViewMixed;
    case DaytonaStereoBuildFailure::Projection:return DaytonaSceneStatus::ProjectionRejected;
    case DaytonaStereoBuildFailure::DepthClipped:return DaytonaSceneStatus::DepthClipped;
    case DaytonaStereoBuildFailure::OutsideFov:return DaytonaSceneStatus::OutsideFov;
    default:return DaytonaSceneStatus::Rejected;
    }
}
class DaytonaLiveRenderer {
    DaytonaSceneMailbox& mailbox_;
    DiagnosticD3D11Renderer& renderer_;
    const std::chrono::milliseconds max_age_;
public:
    DaytonaLiveRenderer(DaytonaSceneMailbox& m,DiagnosticD3D11Renderer& r,
        std::chrono::milliseconds max_age=std::chrono::milliseconds(100)):
        mailbox_(m),renderer_(r),max_age_(max_age){}
    bool Valid(const DaytonaSceneLease& lease){return mailbox_.Valid(lease);}
    // Read-only metadata observation for the one-layer F11 runtime.
    // A matching key still means MENU ONLY, never a ready eye pair.
    DaytonaSceneStatus InspectMenuView(std::uint64_t epoch,const DaytonaViewProfile& view,
        const std::atomic<bool>* stop_requested=nullptr){
        const auto stopped=[&](){return stop_requested&&stop_requested->load();};
        if(stopped())return DaytonaSceneStatus::NotEvaluated;
        const auto lease=mailbox_.AcquireLease(epoch,max_age_);
        if(stopped())return DaytonaSceneStatus::NotEvaluated;
        if(!lease.scene)return DaytonaSceneStatus::NoSnapshot;
        const auto cancelled=[&](){return stopped()||!mailbox_.Valid(lease)||stopped();};
        unsigned selected=0;
        const auto result=PreflightDaytonaView(*lease.scene,view,cancelled,selected);
        if(stopped())return DaytonaSceneStatus::NotEvaluated;
        if(!mailbox_.Valid(lease))return DaytonaSceneStatus::Expired;
        if(stopped())return DaytonaSceneStatus::NotEvaluated;
        return result==DaytonaStereoBuildFailure::None?DaytonaSceneStatus::MenuExclusive:
            DaytonaStereoFailureStatus(result);
    }
    DaytonaSceneStatus RenderDetailed(std::uint64_t epoch,const DaytonaViewProfile& view,
        const std::array<DaytonaEye,2>& eyes,unsigned width,unsigned height,
        PreviewEyePair& out,bool composite_layers=false){
        return RenderDetailed(epoch,view,eyes,DaytonaEyeExtents{{{width,height},{width,height}}},out,composite_layers);
    }
    DaytonaSceneStatus RenderDetailed(std::uint64_t epoch,const DaytonaViewProfile& view,
        const std::array<DaytonaEye,2>& eyes,const DaytonaEyeExtents& extents,
        PreviewEyePair& out,bool composite_layers=false,DaytonaSceneLease* rendered_lease=nullptr,
        const std::atomic<bool>* stop_requested=nullptr,DaytonaFlatLayers layers=DaytonaFlatLayers::Both,
        DaytonaForegroundOpacity opacity=DaytonaForegroundOpacity::Full){
        if(rendered_lease)*rendered_lease={};
        const auto cancelled=[&](){return stop_requested&&stop_requested->load();};
        if(cancelled())return DaytonaSceneStatus::NotEvaluated;
        auto lease=mailbox_.AcquireLease(epoch,max_age_);
        if(cancelled())return DaytonaSceneStatus::NotEvaluated;
        if(!lease.scene)return DaytonaSceneStatus::NoSnapshot;
        DaytonaLeasedStereoPacket packet;
        const auto source_admitted=[&](){return mailbox_.Valid(lease);};
        DaytonaStereoBuildFailure failure{};
        if(!packet.Build(mailbox_,lease,view,eyes,stop_requested,&failure)){
            if(cancelled())return DaytonaSceneStatus::NotEvaluated;
            if(!source_admitted())return DaytonaSceneStatus::Expired;
            if(cancelled())return DaytonaSceneStatus::NotEvaluated;
            return DaytonaStereoFailureStatus(failure);
        }
        if(cancelled())return DaytonaSceneStatus::NotEvaluated;
        if(!mailbox_.Valid(lease))return DaytonaSceneStatus::Expired;
        PreviewEyePair candidate;
        const DaytonaRenderAdmission admit=[&](DaytonaRenderStage,unsigned){
            return !cancelled()&&mailbox_.Valid(lease)&&!cancelled();
        };
        if(!renderer_.Render(packet,extents,candidate,composite_layers,admit,layers,opacity)){
            if(cancelled())return DaytonaSceneStatus::NotEvaluated;
            if(!mailbox_.Valid(lease))return DaytonaSceneStatus::Expired;
            return DaytonaSceneStatus::RenderError;
        }
        // Keep the previous pair in candidate for destruction outside the
        // mailbox lock. Timeline reset cannot interleave between final
        // lease validation and the paired ownership transfer.
        if(!mailbox_.CommitLease(lease,[&](){
            if(cancelled())return false;
            using std::swap;
            swap(out,candidate);
            if(rendered_lease)*rendered_lease=lease;
            return true;
        }))return cancelled()?DaytonaSceneStatus::NotEvaluated:DaytonaSceneStatus::Expired;
        return DaytonaSceneStatus::Ready;
    }
    bool Render(std::uint64_t epoch,const DaytonaViewProfile& view,const std::array<DaytonaEye,2>& eyes,
        unsigned width,unsigned height,PreviewEyePair& out,bool composite_layers=false){
        return RenderDetailed(epoch,view,eyes,width,height,out,composite_layers)==DaytonaSceneStatus::Ready;
    }
};
}
