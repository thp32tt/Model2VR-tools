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
public:
    DaytonaLiveRenderer(DaytonaSceneMailbox& m,DiagnosticD3D11Renderer& r):mailbox_(m),renderer_(r){}
    DaytonaSceneStatus RenderDetailed(std::uint64_t epoch,const DaytonaViewProfile& view,
        const std::array<DaytonaEye,2>& eyes,unsigned width,unsigned height,
        PreviewEyePair& out,bool composite_layers=false){
        return RenderDetailed(epoch,view,eyes,DaytonaEyeExtents{{{width,height},{width,height}}},out,composite_layers);
    }
    DaytonaSceneStatus RenderDetailed(std::uint64_t epoch,const DaytonaViewProfile& view,
        const std::array<DaytonaEye,2>& eyes,const DaytonaEyeExtents& extents,
        PreviewEyePair& out,bool composite_layers=false){
        auto snapshot=mailbox_.Acquire(epoch);
        if(!snapshot)return DaytonaSceneStatus::NoSnapshot;
        StereoPacket packet;
        if(!BuildLiveStereo(*snapshot,view,eyes,packet))return DaytonaSceneStatus::Rejected;
        return renderer_.Render(packet,extents,out,composite_layers)?
            DaytonaSceneStatus::Ready:DaytonaSceneStatus::RenderError;
    }
    bool Render(std::uint64_t epoch,const DaytonaViewProfile& view,const std::array<DaytonaEye,2>& eyes,
        unsigned width,unsigned height,PreviewEyePair& out,bool composite_layers=false){
        return RenderDetailed(epoch,view,eyes,width,height,out,composite_layers)==DaytonaSceneStatus::Ready;
    }
};
}
