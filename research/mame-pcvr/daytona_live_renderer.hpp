// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "daytona_live_stereo.hpp"
#include "diagnostic_d3d11_renderer.hpp"
namespace model2vr_mame {
// Render at the consumer's eye-pose cadence, not the emulator's frame cadence.
// The caller must provide current tracked views and enforce session validity.
class DaytonaLiveRenderer {
    DaytonaSceneMailbox& mailbox_;
    DiagnosticD3D11Renderer& renderer_;
public:
    DaytonaLiveRenderer(DaytonaSceneMailbox& m,DiagnosticD3D11Renderer& r):mailbox_(m),renderer_(r){}
    bool Render(std::uint64_t epoch,const DaytonaViewProfile& view,const std::array<DaytonaEye,2>& eyes,
        unsigned width,unsigned height,PreviewEyePair& out,bool composite_layers=false){
        auto snapshot=mailbox_.Acquire(epoch);
        StereoPacket packet;
        if(!snapshot||!BuildLiveStereo(*snapshot,view,eyes,packet))return false;
        return renderer_.Render(packet,width,height,out,composite_layers);
    }
};
}
