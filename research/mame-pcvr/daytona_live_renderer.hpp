// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "daytona_live_stereo.hpp"
#include "diagnostic_d3d11_renderer.hpp"
#include "daytona_vr_menu.hpp"
namespace model2vr_mame {
// Render at the consumer's eye-pose cadence, not the emulator's frame cadence.
// The caller must provide current tracked views and enforce session validity.
class DaytonaLiveRenderer {
    DaytonaSceneMailbox& mailbox_;
    DiagnosticD3D11Renderer& renderer_;
    const std::chrono::milliseconds max_age_;
public:
    DaytonaLiveRenderer(DaytonaSceneMailbox& m,DiagnosticD3D11Renderer& r,
        std::chrono::milliseconds max_age=std::chrono::milliseconds(100)):
        mailbox_(m),renderer_(r),max_age_(max_age){}
    bool Valid(const DaytonaSceneLease& lease){return mailbox_.Valid(lease);}
    DaytonaSceneStatus RenderDetailed(std::uint64_t epoch,const DaytonaViewProfile& view,
        const std::array<DaytonaEye,2>& eyes,unsigned width,unsigned height,
        PreviewEyePair& out,bool composite_layers=false){
        return RenderDetailed(epoch,view,eyes,DaytonaEyeExtents{{{width,height},{width,height}}},out,composite_layers);
    }
    DaytonaSceneStatus RenderDetailed(std::uint64_t epoch,const DaytonaViewProfile& view,
        const std::array<DaytonaEye,2>& eyes,const DaytonaEyeExtents& extents,
        PreviewEyePair& out,bool composite_layers=false,DaytonaSceneLease* rendered_lease=nullptr){
        if(rendered_lease)*rendered_lease={};
        auto lease=mailbox_.AcquireLease(epoch,max_age_);
        if(!lease.scene)return DaytonaSceneStatus::NoSnapshot;
        StereoPacket packet;
        if(!BuildLiveStereo(*lease.scene,view,eyes,packet))return DaytonaSceneStatus::Rejected;
        if(!renderer_.Render(packet,extents,out,composite_layers))return DaytonaSceneStatus::RenderError;
        if(rendered_lease)*rendered_lease=std::move(lease);
        return DaytonaSceneStatus::Ready;
    }
    bool Render(std::uint64_t epoch,const DaytonaViewProfile& view,const std::array<DaytonaEye,2>& eyes,
        unsigned width,unsigned height,PreviewEyePair& out,bool composite_layers=false){
        return RenderDetailed(epoch,view,eyes,width,height,out,composite_layers)==DaytonaSceneStatus::Ready;
    }
};
}
