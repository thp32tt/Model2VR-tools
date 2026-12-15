// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_vr_menu.hpp"
#include "daytona_recenter_schedule.hpp"
using namespace model2vr_mame;
#define CHECK(x) do{if(!(x))return __LINE__;}while(false)
int main(){
    // A successfully opened swapchain is not evidence that its quad was
    // actually submitted. No hidden change, reset or save retry.
    using A=DaytonaMenuAction;
    // Native right-controller buttons: only a released, eligible input and
    // a previously submitted selection are authority to change preferences.
    using Choice=DaytonaTouchChoice;
    DaytonaVrMenuState touch;
    CHECK(touch.PollTouch(1,false)==A::None&&!touch.Visible()); // held at startup
    touch.PollTouch(0,false);
    CHECK(touch.PollTouch(1,false)==A::Changed&&touch.Visible());
    CHECK(touch.TouchChoice()==Choice::Size);
    touch.PollTouch(0,true);
    CHECK(touch.PollTouch(4,false)==A::None&&touch.MenuSize()==DaytonaMenuSize::Standard);
    CHECK(touch.PollTouch(4,true)==A::None); // no delayed replay
    touch.PollTouch(0,true);
    CHECK(touch.PollTouch(4,true)==A::Changed&&touch.MenuSize()==DaytonaMenuSize::Large);
    touch.PollTouch(0,true);
    CHECK(touch.PollTouch(2,true)==A::Changed&&touch.TouchChoice()==Choice::Tiles);
    touch.PollTouch(0,true);
    CHECK(touch.PollTouch(6,true)==A::None&&!touch.FlatTiles());
    CHECK(touch.PollTouch(4,true)==A::None&&!touch.FlatTiles());
    touch.PollTouch(0,true);
    CHECK(touch.PollTouch(4,true,true)==A::None&&!touch.FlatTiles()); // F11 wins
    touch.PollTouch(std::nullopt,false);
    CHECK(touch.TouchChoice()==Choice::Off&&touch.PollTouch(4,true)==A::None);
    touch.PollTouch(0,true);
    CHECK(touch.PollTouch(4,true)==A::Changed&&touch.FlatTiles());
    for(auto choice:{Choice::Layers,Choice::Opacity,Choice::Recenter}){
        touch.PollTouch(0,true);touch.PollTouch(2,true);CHECK(touch.TouchChoice()==choice);
        touch.PollTouch(0,true);
        CHECK(touch.PollTouch(4,true)==(choice==Choice::Recenter?A::Recenter:A::Changed));
    }
    CHECK(touch.FlatLayers()==DaytonaFlatLayers::Foreground&&touch.ForegroundOpacity()==DaytonaForegroundOpacity::Half);
    touch.PollTouch(0,true);touch.PollTouch(1,true);CHECK(!touch.Visible());
    touch.PollTouch(0,true);CHECK(touch.PollTouch(4,true)==A::None); // invisible
    DaytonaVrMenuState vr_menu(false,true);
    vr_menu.Poll(true,false,false,false); // F11 preflight automatic opening
    for(int i=0;i<8;++i){
        vr_menu.PollTouch(0,true);vr_menu.PollTouch(2,true);
        CHECK(vr_menu.TouchChoice()!=Choice::Recenter);
    }
    const auto bitmap=[&](Choice c){return BuildDaytonaMenuPixels(false,DaytonaSceneStatus::Ready,
        DaytonaMenuSettingsStatus::SessionOnly,DaytonaMenuRecenterStatus::Unavailable,{},
        DaytonaFlatLayers::Both,DaytonaForegroundOpacity::Full,DaytonaMenuSize::Standard,0,DaytonaMenuWheelEmpty(),c);};
    CHECK(bitmap(Choice::Size)!=bitmap(Choice::Tiles)&&bitmap(Choice::Off)!=bitmap(Choice::Size));
    DaytonaVrMenuState gate(false);
    gate.Poll(true,false,false,false,false,true,false);
    CHECK(gate.Poll(true,true,false,false,false,true,false)==A::Changed&&gate.Visible());
    gate.Poll(true,false,false,false,false,true,false);
    CHECK(gate.Poll(true,true,false,true,false,true,false)==A::None&&!gate.FlatTiles());
    CHECK(gate.Poll(true,true,false,true,false,true,true)==A::None&&!gate.FlatTiles());
    gate.Poll(true,false,false,false,false,true,true);
    CHECK(gate.Poll(true,true,false,true,false,true,true)==A::Changed&&gate.FlatTiles());
    gate.Poll(true,false,false,false,false,true,false);
    CHECK(gate.Poll(true,true,true,true,true,true,false)==A::None&&gate.FlatTiles());
    gate.Poll(true,false,false,false,false,true,false);
    CHECK(gate.Poll(true,true,true,true,false,true,false)==A::None);
    gate.Poll(true,false,false,false,false,true,false);
    CHECK(gate.Poll(true,true,true,false,false,true,false)==A::Recenter);
    gate.Poll(true,false,false,false,false,true,false);
    CHECK(gate.Poll(true,true,false,false,false,true,false)==A::Changed&&!gate.Visible());
    gate.Poll(false,false,false,false,false,true,true);
    CHECK(gate.Poll(true,true,false,true,false,true,true)==A::None&&gate.FlatTiles());
    gate.Poll(true,false,false,false,false,true,false);
    CHECK(gate.Poll(true,true,false,false,false,true,false)==A::Changed&&gate.Visible());
    gate.Poll(true,false,false,false,false,true,false);
    CHECK(gate.Poll(true,true,false,false,true,true,false)==A::None&&gate.FlatLayers()==DaytonaFlatLayers::Both);
    DaytonaVrMenuState persisted(true);
    CHECK(persisted.FlatTiles()&&!persisted.Visible());
    DaytonaVrMenuState m;
    CHECK(m.Poll(true,true,false,false,false,true,true)==DaytonaMenuAction::None);
    m.Poll(true,false,false,false,false,true,true);
    CHECK(m.Poll(true,true,false,false,false,true,true)==DaytonaMenuAction::Changed&&m.Visible());
    CHECK(m.Poll(true,true,false,true,false,true,true)==DaytonaMenuAction::None&&!m.FlatTiles());
    m.Poll(true,false,false,false,false,true,true);
    CHECK(m.Poll(true,true,false,true,false,true,true)==DaytonaMenuAction::Changed&&m.FlatTiles());
    m.Poll(true,false,false,false,false,true,true);
    CHECK(m.Poll(true,true,true,false,false,true,true)==DaytonaMenuAction::Recenter&&m.Visible());
    m.Poll(false,true,false,false,false,true,true);CHECK(!m.Visible()&&m.FlatTiles());
    CHECK(m.Poll(true,true,false,false,false,true,true)==DaytonaMenuAction::None);
    m.Poll(true,false,false,false,false,true,true);
    CHECK(m.Poll(true,true,true,true,false,true,true)==DaytonaMenuAction::None&&!m.Visible());
    DaytonaVrMenuState preflight(false,true);
    CHECK(preflight.Poll(false,true,false,false,false,true,true)==DaytonaMenuAction::None&&!preflight.Visible());
    CHECK(preflight.Poll(true,true,false,false,false,true,true)==DaytonaMenuAction::Changed&&preflight.Visible());
    CHECK(preflight.Poll(true,true,false,false,false,true,true)==DaytonaMenuAction::None&&preflight.Visible());
    preflight.Poll(true,false,false,false,false,true,true);
    CHECK(preflight.Poll(true,true,true,false,false,true,true)==DaytonaMenuAction::None&&preflight.Visible());
    preflight.Poll(true,false,false,false,false,true,true);
    CHECK(preflight.Poll(true,true,false,true,false,true,true)==DaytonaMenuAction::Changed&&preflight.FlatTiles());
    preflight.Poll(false,false,false,false,false,true,true);
    CHECK(preflight.Poll(true,true,false,false,false,true,true)==DaytonaMenuAction::None&&!preflight.Visible());
    preflight.Poll(true,false,false,false,false,true,true);
    CHECK(preflight.Poll(true,true,false,false,false,true,true)==DaytonaMenuAction::Changed&&preflight.Visible());
    DaytonaVrMenuState released(false,true);
    CHECK(released.Poll(true,false,false,false,false,true,true)==DaytonaMenuAction::Changed&&released.Visible());
    CHECK(released.Poll(true,true,false,false,false,true,true)==DaytonaMenuAction::Changed&&!released.Visible());
    // Retry is an explicit, focus-gated single press and never toggles HUD.
    DaytonaVrMenuState retry(true);
    retry.Poll(true,false,false,false,false,true,true);
    CHECK(retry.Poll(true,true,false,false,false,true,true)==DaytonaMenuAction::Changed&&retry.Visible());
    retry.Poll(true,false,false,false,false,true,true);
    CHECK(retry.Poll(true,true,true,true,false,true,true)==DaytonaMenuAction::RetrySave&&retry.FlatTiles()&&retry.Visible());
    CHECK(retry.Poll(true,true,true,true,false,true,true)==DaytonaMenuAction::None);
    retry.Poll(false,true,true,true,false,true,true);
    CHECK(!retry.Visible()&&retry.Poll(true,true,true,true,false,true,true)==DaytonaMenuAction::None);
    using Status=DaytonaMenuSettingsStatus;using Action=DaytonaMenuAction;
    CHECK(DaytonaShouldSaveHud(Action::RetrySave,false,true,Status::SaveFailed));
    CHECK(!DaytonaShouldSaveHud(Action::RetrySave,false,false,Status::SaveFailed));
    CHECK(!DaytonaShouldSaveHud(Action::RetrySave,false,true,Status::Ready));
    CHECK(!DaytonaShouldSaveHud(Action::RetrySave,false,true,Status::Saved));
    CHECK(!DaytonaShouldSaveHud(Action::RetrySave,false,true,Status::Invalid));
    CHECK(!DaytonaShouldSaveHud(Action::None,false,true,Status::SaveFailed));
    CHECK(DaytonaShouldSaveHud(Action::Changed,true,true,Status::Ready));
    CHECK(!DaytonaShouldSaveHud(Action::Changed,true,false,Status::Invalid));
    DaytonaVrMenuState split(true);
    split.Poll(true,false,false,false,false,true,true);
    CHECK(split.Poll(true,true,false,false,true,true,true)==Action::None&&split.FlatLayers()==DaytonaFlatLayers::Both);
    split.Poll(true,false,false,false,false,true,true);
    CHECK(split.Poll(true,true,false,false,false,true,true)==Action::Changed&&split.Visible());
    split.Poll(true,false,false,false,false,true,true);
    CHECK(split.Poll(true,true,false,false,true,true,true)==Action::Changed&&split.FlatLayers()==DaytonaFlatLayers::Foreground&&split.FlatTiles());
    CHECK(split.Poll(true,true,false,false,true,true,true)==Action::None);
    split.Poll(true,false,false,false,false,true,true);
    CHECK(split.Poll(true,true,false,true,true,true,true)==Action::Changed&&split.FlatLayers()==DaytonaFlatLayers::Foreground);
    using Opacity=DaytonaForegroundOpacity;
    CHECK(split.ForegroundOpacity()==Opacity::Half);
    CHECK(split.Poll(true,true,false,true,true,true,true)==Action::None);
    split.Poll(true,false,false,false,false,true,true);
    CHECK(split.Poll(true,true,false,false,true,true,true)==Action::Changed&&split.FlatLayers()==DaytonaFlatLayers::Background);
    split.Poll(true,false,false,false,false,true,true);
    CHECK(split.Poll(true,true,false,false,true,true,true)==Action::Changed&&split.FlatLayers()==DaytonaFlatLayers::Both);
    split.Poll(false,true,false,false,true,true,true);
    CHECK(!split.Visible()&&split.Poll(true,true,false,false,true,true,true)==Action::None);
    // The independent compositor size obeys the same
    // release/focus fence, without changing the original HUD preference.
    using Size=DaytonaMenuSize;
    DaytonaVrMenuState sizing(true,true,DaytonaFlatLayers::Foreground);
    CHECK(sizing.MenuSize()==Size::Standard);
    DaytonaVrMenuState restored_size(true,false,DaytonaFlatLayers::Background,Size::Compact);
    CHECK(restored_size.MenuSize()==Size::Compact&&restored_size.FlatTiles()&&restored_size.FlatLayers()==DaytonaFlatLayers::Background);
    CHECK(sizing.Poll(true,false,false,false,false,true,true)==Action::Changed&&sizing.Visible());
    for(auto size:{Size::Large,Size::Compact,Size::Standard}){
        sizing.Poll(true,false,false,false,false,true,true);
        CHECK(sizing.Poll(true,true,true,false,true,true,true)==Action::Changed&&sizing.MenuSize()==size);
        CHECK(sizing.Poll(true,true,false,false,true,true,true)==Action::None);
        CHECK(sizing.FlatTiles()&&sizing.FlatLayers()==DaytonaFlatLayers::Foreground);
    }
    sizing.Poll(true,false,false,false,false,true,true);
    CHECK(sizing.Poll(true,true,true,true,true,true,true)==Action::Changed&&sizing.MenuSize()==Size::Standard);
    CHECK(!sizing.FlatTiles()&&sizing.FlatLayers()==DaytonaFlatLayers::Both&&sizing.Visible());
    CHECK(sizing.Poll(true,true,true,true,true,true,true)==Action::None);
    DaytonaVrMenuState reset(true,false,DaytonaFlatLayers::Background,Size::Large);
    reset.Poll(true,false,false,false,false,true,true);
    CHECK(reset.Poll(true,true,true,true,true,true,true)==Action::None&&reset.MenuSize()==Size::Large);
    reset.Poll(true,false,false,false,false,true,true);
    CHECK(reset.Poll(true,true,false,false,false,true,true)==Action::Changed&&reset.Visible());
    reset.Poll(true,false,false,false,false,true,true);
    CHECK(reset.Poll(true,true,true,true,true,true,true)==Action::Changed&&reset.Visible());
    CHECK(!reset.FlatTiles()&&reset.FlatLayers()==DaytonaFlatLayers::Both&&reset.MenuSize()==Size::Standard);
    CHECK(DaytonaShouldSaveHud(Action::Changed,true,true,Status::Ready));
    reset.Poll(false,true,true,true,true,true,true);
    CHECK(!reset.Visible()&&reset.Poll(true,true,true,true,true,true,true)==Action::None);
    sizing.Poll(false,true,true,false,true,true,true);
    CHECK(!sizing.Visible()&&sizing.Poll(true,true,true,false,true,true,true)==Action::None);
    CHECK(DaytonaMenuWidthMetres(Size::Compact)<DaytonaMenuWidthMetres(Size::Standard));
    CHECK(DaytonaMenuWidthMetres(Size::Large)>DaytonaMenuWidthMetres(Size::Standard));
    CHECK(DaytonaDrawFlatLayer(DaytonaFlatLayers::Both,0)&&DaytonaDrawFlatLayer(DaytonaFlatLayers::Both,1));
    CHECK(!DaytonaDrawFlatLayer(DaytonaFlatLayers::Foreground,0)&&DaytonaDrawFlatLayer(DaytonaFlatLayers::Foreground,1));
    CHECK(DaytonaDrawFlatLayer(DaytonaFlatLayers::Background,0)&&!DaytonaDrawFlatLayer(DaytonaFlatLayers::Background,1));
    const auto fg_only=BuildDaytonaMenuPixels(true,DaytonaSceneStatus::Ready,Status::SessionOnly,DaytonaMenuRecenterStatus::Unavailable,{},DaytonaFlatLayers::Foreground);
    const auto bg_only=BuildDaytonaMenuPixels(true,DaytonaSceneStatus::Ready,Status::SessionOnly,DaytonaMenuRecenterStatus::Unavailable,{},DaytonaFlatLayers::Background);
    const auto both_layers=BuildDaytonaMenuPixels(true,DaytonaSceneStatus::Ready);
    CHECK(fg_only!=bg_only&&fg_only!=both_layers&&bg_only!=both_layers);
    CHECK(DaytonaValidMenuSize(Size::Compact)&&!DaytonaValidMenuSize(static_cast<Size>(99)));
    CHECK(DaytonaMenuSizeLabel(Size::Large)=="CTRL+ALT+F11: LARGE");
    const auto large_pixels=BuildDaytonaMenuPixels(true,DaytonaSceneStatus::Ready,Status::SessionOnly,
        DaytonaMenuRecenterStatus::Unavailable,{},DaytonaFlatLayers::Both,DaytonaForegroundOpacity::Full,Size::Large);
    const auto small_pixels=BuildDaytonaMenuPixels(true,DaytonaSceneStatus::Ready,Status::SessionOnly,
        DaytonaMenuRecenterStatus::Unavailable,{},DaytonaFlatLayers::Both,DaytonaForegroundOpacity::Full,Size::Compact);
    CHECK(large_pixels!=small_pixels&&large_pixels!=both_layers&&small_pixels!=both_layers);
    for(std::size_t i=0;i<large_pixels.size();++i){
        const auto y=i/(DaytonaMenuWidth*4),x=(i/4)%DaytonaMenuWidth;
        if(y<82||y>=96||x<394)CHECK(large_pixels[i]==small_pixels[i]&&large_pixels[i]==both_layers[i]);
    }
    for(std::size_t i=0;i<fg_only.size();++i){
        const auto y=i/(DaytonaMenuWidth*4);
        if(y<148||y>=162)CHECK(fg_only[i]==bg_only[i]&&fg_only[i]==both_layers[i]);
    }
    const auto half=BuildDaytonaMenuPixels(true,DaytonaSceneStatus::Ready,Status::SessionOnly,
        DaytonaMenuRecenterStatus::Unavailable,{},DaytonaFlatLayers::Both,Opacity::Half);
    CHECK(half!=both_layers&&DaytonaOpacityFactor(Opacity::Half)==.5f&&DaytonaOpacityFactor(Opacity::Quarter)==.25f);
    for(std::size_t i=0;i<half.size();++i){
        const auto y=i/(DaytonaMenuWidth*4);
        if(y<48||y>=62)CHECK(half[i]==both_layers[i]);
    }
    DaytonaVrMenuState opacity(true,false,DaytonaFlatLayers::Both,Size::Standard,Opacity::Half);
    opacity.Poll(true,false,false,false,false,true,true);
    CHECK(opacity.Poll(true,true,false,true,true,true,true)==Action::None&&opacity.ForegroundOpacity()==Opacity::Half);
    opacity.Poll(true,false,false,false,false,true,true);
    CHECK(opacity.Poll(true,true,false,false,false,true,true)==Action::Changed);
    opacity.Poll(true,false,false,false,false,true,true);
    CHECK(opacity.Poll(true,true,false,true,true,true,true)==Action::Changed&&opacity.ForegroundOpacity()==Opacity::Quarter);
    opacity.Poll(true,false,false,false,false,true,true);
    CHECK(opacity.Poll(true,true,false,true,true,true,true)==Action::Changed&&opacity.ForegroundOpacity()==Opacity::Full);
    opacity.Poll(true,false,false,false,false,true,true);
    CHECK(opacity.Poll(true,true,false,true,true,true,true)==Action::Changed&&opacity.ForegroundOpacity()==Opacity::Half);
    opacity.Poll(true,false,false,false,false,true,true);
    CHECK(opacity.Poll(true,true,true,true,true,true,true)==Action::Changed&&opacity.ForegroundOpacity()==Opacity::Full);
    opacity.Poll(true,false,false,false,false,false,true);
    CHECK(!opacity.Visible()&&opacity.Poll(true,true,false,false,false,false,true)==Action::None);
    opacity.Poll(true,false,false,false,false,false,true);
    CHECK(opacity.Poll(true,true,false,true,true,false,true)==Action::None&&opacity.ForegroundOpacity()==Opacity::Full);
    opacity.Poll(true,false,false,false,false,false,true);
    CHECK(opacity.Poll(true,true,true,false,false,false,true)==Action::Recenter&&!opacity.Visible());
    auto off=BuildDaytonaMenuPixels(false),on=BuildDaytonaMenuPixels(true);
    CHECK(off.size()==DaytonaMenuWidth*DaytonaMenuHeight*4&&off.size()==on.size()&&off!=on);
    CHECK(off[0]==25&&off[1]==69&&off[2]==88&&off[3]==255);
    unsigned light=0;
    for(std::size_t i=0;i<off.size();i+=4){CHECK(off[i+3]==255&&on[i+3]==255);if(off[i]>200)++light;}
    CHECK(light>1000);
    const auto waiting=BuildDaytonaMenuPixels(false,DaytonaSceneStatus::NoSnapshot);
    const auto rejected=BuildDaytonaMenuPixels(false,DaytonaSceneStatus::Rejected);
    const auto failed=BuildDaytonaMenuPixels(false,DaytonaSceneStatus::RenderError);
    const auto ready=BuildDaytonaMenuPixels(false,DaytonaSceneStatus::Ready);
    CHECK(waiting!=rejected&&rejected!=failed&&failed!=ready&&waiting!=ready);
    CHECK(DaytonaSceneStatusLabel(DaytonaSceneStatus::Ready)=="SCENE: BOTH EYES READY");
    CHECK(DaytonaSceneStatusLabel(DaytonaSceneStatus::ViewAbsent)=="SCENE: CAMERA VIEW ABSENT");
    CHECK(DaytonaSceneStatusLabel(DaytonaSceneStatus::ViewMixed)=="SCENE: VIEW OR FOCUS MIXED");
    CHECK(DaytonaSceneStatusLabel(DaytonaSceneStatus::ProjectionRejected)=="SCENE: PROJECTION REJECTED");
    CHECK(DaytonaSceneStatusLabel(DaytonaSceneStatus::DepthClipped)=="SCENE: DEPTH CLIPPED");
    CHECK(BuildDaytonaMenuPixels(false,DaytonaSceneStatus::DepthClipped)!=ready);
    CHECK(DaytonaSceneStatusLabel(DaytonaSceneStatus::OutsideFov)=="SCENE: OUTSIDE FOV");
    CHECK(BuildDaytonaMenuPixels(false,DaytonaSceneStatus::OutsideFov)!=ready);
    CHECK(BuildDaytonaMenuPixels(false,DaytonaSceneStatus::ViewAbsent)!=rejected);
    CHECK(BuildDaytonaMenuPixels(false,DaytonaSceneStatus::ViewMixed)!=rejected);
    CHECK(BuildDaytonaMenuPixels(false,DaytonaSceneStatus::ProjectionRejected)!=rejected);
    CHECK(DaytonaSceneStatusLabel(DaytonaSceneStatus::Expired)=="SCENE: FRAME EXPIRED");
    CHECK(DaytonaSceneStatusLabel(DaytonaSceneStatus::StereoBaselineUnsupported)=="SCENE: EYE GAP UNSUPPORTED");
    // A rejected stereo baseline is distinct from missing tracking, while
    // the raw eye-origin observation remains unchanged and read-only.
    const auto raw_gap=DaytonaMenuTracking{DaytonaMenuTrackingStatus::Tracked,200};
    const auto gap_pixels=BuildDaytonaMenuPixels(false,DaytonaSceneStatus::StereoBaselineUnsupported,
        DaytonaMenuSettingsStatus::SessionOnly,DaytonaMenuRecenterStatus::Pending,raw_gap);
    const auto tracking_pixels=BuildDaytonaMenuPixels(false,DaytonaSceneStatus::TrackingUnavailable,
        DaytonaMenuSettingsStatus::SessionOnly,DaytonaMenuRecenterStatus::Pending,raw_gap);
    CHECK(gap_pixels!=tracking_pixels);
    for(std::size_t i=0;i<gap_pixels.size();++i){
        const auto y=i/(DaytonaMenuWidth*4),x=(i/4)%DaytonaMenuWidth;
        if(y<226||y>=240||x>=424)CHECK(gap_pixels[i]==tracking_pixels[i]);
    }
    CHECK(BuildDaytonaMenuPixels(false,DaytonaSceneStatus::Expired)!=ready);
    CHECK(DaytonaSceneStatusLabel(DaytonaSceneStatus::CalibrationRequired)=="SCENE: CAMERA PROFILE REQUIRED");
    CHECK(BuildDaytonaMenuPixels(false,DaytonaSceneStatus::CalibrationRequired)!=ready);
    CHECK(DaytonaMenuSettingsLabel(DaytonaMenuSettingsStatus::SaveFailed)=="SETTINGS: NOT SAVED - CTRL+SHIFT+F11 RETRY");
    CHECK(DaytonaMenuSettingsLabel(DaytonaMenuSettingsStatus::Invalid)=="SETTINGS: INVALID FILE");
    const auto session=BuildDaytonaMenuPixels(false,DaytonaSceneStatus::CalibrationRequired);
    const auto file_ready=BuildDaytonaMenuPixels(false,DaytonaSceneStatus::CalibrationRequired,DaytonaMenuSettingsStatus::Ready);
    const auto saved=BuildDaytonaMenuPixels(false,DaytonaSceneStatus::CalibrationRequired,DaytonaMenuSettingsStatus::Saved);
    const auto save_failed=BuildDaytonaMenuPixels(false,DaytonaSceneStatus::CalibrationRequired,DaytonaMenuSettingsStatus::SaveFailed);
    const auto invalid=BuildDaytonaMenuPixels(false,DaytonaSceneStatus::CalibrationRequired,DaytonaMenuSettingsStatus::Invalid);
    CHECK(session!=file_ready&&file_ready!=saved&&saved!=save_failed&&save_failed!=invalid&&session!=invalid);
    // The additional row does not overlap the original FFB or scene status.
    for(std::size_t i=0;i<session.size();++i){
        const auto y=i/(DaytonaMenuWidth*4);
        if(y<173||y>=187)CHECK(session[i]==save_failed[i]);
    }
    DaytonaRecenterSchedule schedule;
    CHECK(schedule.Pending()&&schedule.Due(10));
    CHECK(schedule.Schedule(20));schedule.Commit(10);
    CHECK(schedule.Pending()&&!schedule.Due(10)&&schedule.Due(20));
    schedule.Request();schedule.Commit(15);CHECK(schedule.Pending()&&!schedule.Due(15));
    schedule.Commit(20);CHECK(!schedule.Pending());schedule.Request();CHECK(schedule.Pending());
    const auto pending=BuildDaytonaMenuPixels(false,DaytonaSceneStatus::Ready,
        DaytonaMenuSettingsStatus::SessionOnly,DaytonaMenuRecenterStatus::Pending);
    const auto anchored=BuildDaytonaMenuPixels(false,DaytonaSceneStatus::Ready,
        DaytonaMenuSettingsStatus::SessionOnly,DaytonaMenuRecenterStatus::Anchored);
    CHECK(pending!=anchored&&ready!=anchored&&ready!=pending);
    CHECK(DaytonaMenuRecenterLabel(DaytonaMenuRecenterStatus::Pending)=="CTRL+F11  RECENTER: PENDING");
    // Neither the saved preference nor other status rows change on recenter.
    for(std::size_t i=0;i<pending.size();++i){
        const auto y=i/(DaytonaMenuWidth*4);
        if(y<111||y>=132)CHECK(pending[i]==anchored[i]&&pending[i]==ready[i]);
    }
    CHECK(BuildDaytonaMenuPixels(false,DaytonaSceneStatus::CalibrationRequired,
        DaytonaMenuSettingsStatus::SessionOnly,DaytonaMenuRecenterStatus::Pending)==session);
    using Tracking=DaytonaMenuTrackingStatus;
    CHECK(DaytonaMenuTrackingLabel({Tracking::Tracked,64})=="XR TRACKED: EYE GAP 64 MM");
    CHECK(DaytonaMenuTrackingLabel({Tracking::Unavailable,0})=="XR: WAITING FOR TRACKING");
    const auto tracking_lost=BuildDaytonaMenuPixels(false,DaytonaSceneStatus::CalibrationRequired,
        Status::SessionOnly,DaytonaMenuRecenterStatus::Unavailable,{Tracking::Unavailable,0});
    const auto tracking_64=BuildDaytonaMenuPixels(false,DaytonaSceneStatus::CalibrationRequired,
        Status::SessionOnly,DaytonaMenuRecenterStatus::Unavailable,{Tracking::Tracked,64});
    const auto tracking_70=BuildDaytonaMenuPixels(false,DaytonaSceneStatus::CalibrationRequired,
        Status::SessionOnly,DaytonaMenuRecenterStatus::Unavailable,{Tracking::Tracked,70});
    CHECK(tracking_lost!=tracking_64&&tracking_64!=tracking_70&&tracking_64!=session);
    for(std::size_t i=0;i<tracking_64.size();++i){
        const auto y=i/(DaytonaMenuWidth*4);
        if(y<111||y>=132)CHECK(tracking_lost[i]==tracking_64[i]&&tracking_64[i]==tracking_70[i]&&tracking_64[i]==session[i]);
    }
    CHECK(DaytonaGameTrackingLabel({Tracking::Tracked,64})=="XR GAP: 64 MM");
    CHECK(DaytonaGameTrackingLabel({Tracking::Tracked,10000})=="XR: UNTRACKED");
    CHECK(DaytonaGameTrackingLabel({Tracking::Unobserved,0}).empty());
    const auto game_64=BuildDaytonaMenuPixels(false,DaytonaSceneStatus::Ready,Status::SessionOnly,
        DaytonaMenuRecenterStatus::Unavailable,{Tracking::Tracked,64});
    const auto game_70=BuildDaytonaMenuPixels(false,DaytonaSceneStatus::Ready,Status::SessionOnly,
        DaytonaMenuRecenterStatus::Unavailable,{Tracking::Tracked,70});
    const auto game_lost=BuildDaytonaMenuPixels(false,DaytonaSceneStatus::Ready,Status::SessionOnly,
        DaytonaMenuRecenterStatus::Unavailable,{Tracking::Unavailable,0});
    CHECK(game_64!=ready&&game_70!=game_64&&game_lost!=game_70);
    for(std::size_t i=0;i<ready.size();++i){
        const auto y=i/(DaytonaMenuWidth*4),x=(i/4)%DaytonaMenuWidth;
        if(y<226||y>=240||x<424)CHECK(game_64[i]==ready[i]&&game_70[i]==ready[i]&&game_lost[i]==ready[i]);
    }
    // The F11 period label describes the runtime prediction only. Check
    // exact integer rounding and nonpositive/out-of-display-range periods.
    CHECK(DaytonaPredictedDisplayHz(11111111)==90);
    CHECK(DaytonaPredictedDisplayHz(8333333)==120);
    CHECK(DaytonaPredictedDisplayHz(13888889)==72);
    CHECK(DaytonaPredictedDisplayHz(1000000)==1000&&DaytonaPredictedDisplayHz(1000000000)==1);
    for(std::int64_t invalid:{std::int64_t(-1),std::int64_t(0),std::int64_t(999999),std::int64_t(1000000001)})
        CHECK(!DaytonaPredictedDisplayHz(invalid));
    CHECK(DaytonaMenuPredictedRateLabel(120)=="XR PRED: 120 HZ");
    CHECK(DaytonaMenuPredictedRateLabel(0)=="XR PRED: N/A"&&DaytonaMenuPredictedRateLabel(1001)=="XR PRED: N/A");
    const auto rate90=BuildDaytonaMenuPixels(false,DaytonaSceneStatus::Ready,Status::SessionOnly,
        DaytonaMenuRecenterStatus::Unavailable,{},DaytonaFlatLayers::Both,Opacity::Full,Size::Standard,90);
    const auto rate120=BuildDaytonaMenuPixels(false,DaytonaSceneStatus::Ready,Status::SessionOnly,
        DaytonaMenuRecenterStatus::Unavailable,{},DaytonaFlatLayers::Both,Opacity::Full,Size::Standard,120);
    CHECK(rate90!=rate120&&rate90!=ready&&rate120!=ready);
    for(std::size_t i=0;i<ready.size();++i){
        const auto y=i/(DaytonaMenuWidth*4),x=(i/4)%DaytonaMenuWidth;
        if(y<48||y>=62||x<410)CHECK(rate90[i]==ready[i]&&rate120[i]==ready[i]);
    }
    for(unsigned mask=0;mask<16;++mask)
        CHECK(DaytonaMenuWheelEligible(bool(mask&1),bool(mask&2),bool(mask&4),bool(mask&8))==(mask==3));
    auto wheel=DaytonaMenuWheelEmpty();
    CHECK(DaytonaMenuWheelValid(wheel)&&DaytonaMenuWheelLabel(wheel)=="WHEEL: NOT OBSERVED");
    wheel.state=DAYTONA_WHEEL_LIVE;wheel.steering=128;wheel.gas=32;wheel.brake=224;wheel.fresh_for_ns=100000000u;
    CHECK(DaytonaMenuWheelValid(wheel)&&DaytonaMenuWheelLabel(wheel)=="WHEEL: POLL ADC S128 G32 B224");
    const auto live_wheel=BuildDaytonaMenuPixels(false,DaytonaSceneStatus::Ready,Status::SessionOnly,
        DaytonaMenuRecenterStatus::Unavailable,{},DaytonaFlatLayers::Both,Opacity::Full,Size::Standard,0,wheel);
    const auto preflight_live=BuildDaytonaMenuPixels(false,DaytonaSceneStatus::CalibrationRequired,Status::SessionOnly,
        DaytonaMenuRecenterStatus::Unavailable,{},DaytonaFlatLayers::Both,Opacity::Full,Size::Standard,0,wheel);
    const auto preflight_empty=BuildDaytonaMenuPixels(false,DaytonaSceneStatus::CalibrationRequired);
    CHECK(preflight_live!=preflight_empty);
    for(std::size_t i=0;i<preflight_empty.size();++i)
        if(i/(DaytonaMenuWidth*4)<241)CHECK(preflight_live[i]==preflight_empty[i]);
    DaytonaMenuWheelObservation observed;
    using WheelClock=DaytonaMenuWheelObservation::Clock;
    const auto at=WheelClock::time_point{}+std::chrono::seconds(1);
    observed.Observe(wheel,at);
    CHECK(observed.Current(at-std::chrono::milliseconds(1)).state==DAYTONA_WHEEL_UNOBSERVED);
    CHECK(observed.Current(at+std::chrono::milliseconds(99)).state==DAYTONA_WHEEL_LIVE);
    CHECK(observed.Current(at+std::chrono::milliseconds(100)).state==DAYTONA_WHEEL_UNOBSERVED);
    auto with_gear=wheel;with_gear.gear_latch=5;with_gear.gear_fresh_for_ns=50000000u;
    CHECK(DaytonaMenuWheelValid(with_gear)&&DaytonaMenuWheelLabel(with_gear)=="WHEEL: POLL ADC S128 G32 B224 LAST GEAR 4");
    CHECK(!DaytonaMenuWheelEqual(wheel,with_gear));
    observed.Observe(with_gear,at);
    CHECK(observed.Current(at+std::chrono::milliseconds(49)).gear_latch==5);
    CHECK(DaytonaMenuWheelEqual(observed.Current(at+std::chrono::milliseconds(50)),wheel));
    with_gear.gear_latch=6;CHECK(!DaytonaMenuWheelValid(with_gear));
    with_gear.gear_latch=0;CHECK(!DaytonaMenuWheelValid(with_gear));
    auto native_gear=DaytonaMenuWheelEmpty();native_gear.state=DAYTONA_WHEEL_NATIVE;
    native_gear.gear_latch=3;native_gear.gear_fresh_for_ns=50000000u;
    CHECK(DaytonaMenuWheelValid(native_gear)&&DaytonaMenuWheelLabel(native_gear)=="WHEEL: NATIVE ADC UNKNOWN LAST GEAR 2");
    observed.Observe(native_gear,at);
    CHECK(observed.Current(at+std::chrono::milliseconds(49)).gear_latch==3);
    CHECK(observed.Current(at+std::chrono::milliseconds(50)).state==DAYTONA_WHEEL_NATIVE&&
        !observed.Current(at+std::chrono::milliseconds(50)).gear_latch);
    native_gear.gas=32;CHECK(!DaytonaMenuWheelValid(native_gear));native_gear.gas=0;
    native_gear.state=DAYTONA_WHEEL_LOST;CHECK(!DaytonaMenuWheelValid(native_gear));
    auto native_adc=DaytonaMenuWheelEmpty();native_adc.state=DAYTONA_WHEEL_NATIVE_ADC;
    native_adc.steering=0;native_adc.gas=255;native_adc.brake=32;native_adc.fresh_for_ns=50000000u;
    native_adc.gear_latch=5;native_adc.gear_fresh_for_ns=100000000u;
    CHECK(DaytonaMenuWheelValid(native_adc)&&DaytonaMenuWheelLabel(native_adc)=="WHEEL: NATIVE ADC S0 G255 B32 LAST GEAR 4");
    observed.Observe(native_adc,at);
    CHECK(observed.Current(at+std::chrono::milliseconds(49)).state==DAYTONA_WHEEL_NATIVE_ADC);
    const auto native_expired=observed.Current(at+std::chrono::milliseconds(50));
    CHECK(native_expired.state==DAYTONA_WHEEL_NATIVE&&native_expired.gear_latch==5&&!native_expired.fresh_for_ns&&!native_expired.gas);
    CHECK(!observed.Current(at+std::chrono::milliseconds(100)).gear_latch);
    CHECK(observed.Current(at+std::chrono::milliseconds(250)).state==DAYTONA_WHEEL_UNOBSERVED);
    native_adc.state=DAYTONA_WHEEL_CALIBRATED_ADC;CHECK(!DaytonaMenuWheelValid(native_adc));
    native_adc.steering=128;native_adc.gas=224;CHECK(DaytonaMenuWheelValid(native_adc));
    CHECK(DaytonaMenuWheelLabel(native_adc)=="WHEEL: CAL ADC S128 G224 B32 LAST GEAR 4");
    native_adc.fresh_for_ns=0;CHECK(!DaytonaMenuWheelValid(native_adc));
    auto native_rejected=DaytonaMenuWheelEmpty();native_rejected.state=DAYTONA_WHEEL_NATIVE_CAL_INVALID;
    native_rejected.fresh_for_ns=50000000u;native_rejected.gear_latch=2;native_rejected.gear_fresh_for_ns=100000000u;
    CHECK(DaytonaMenuWheelValid(native_rejected)&&DaytonaMenuWheelLabel(native_rejected)=="WHEEL: NATIVE CAL INVALID LAST GEAR 1");
    observed.Observe(native_rejected,at);
    CHECK(observed.Current(at+std::chrono::milliseconds(49)).state==DAYTONA_WHEEL_NATIVE_CAL_INVALID);
    CHECK(observed.Current(at+std::chrono::milliseconds(50)).state==DAYTONA_WHEEL_NATIVE&&
        observed.Current(at+std::chrono::milliseconds(50)).gear_latch==2);
    native_rejected.steering=128;CHECK(!DaytonaMenuWheelValid(native_rejected));
    auto selected_adc=wheel;selected_adc.state=DAYTONA_WHEEL_SELECTED_ADC;
    CHECK(DaytonaMenuWheelValid(selected_adc)&&DaytonaMenuWheelLabel(selected_adc)=="WHEEL: GAME ADC S128 G32 B224");
    CHECK(!DaytonaMenuWheelEqual(wheel,selected_adc));
    observed.Observe(selected_adc,at);
    CHECK(observed.Current(at+std::chrono::milliseconds(99)).state==DAYTONA_WHEEL_SELECTED_ADC);
    CHECK(observed.Current(at+std::chrono::milliseconds(100)).state==DAYTONA_WHEEL_UNOBSERVED);
    selected_adc.gear_latch=4;selected_adc.gear_fresh_for_ns=150000000u;
    observed.Observe(selected_adc,at);
    const auto selected_gear=observed.Current(at+std::chrono::milliseconds(100));
    CHECK(selected_gear.state==DAYTONA_WHEEL_SELECTED_GEAR&&selected_gear.gear_latch==4&&!selected_gear.steering&&!selected_gear.gas&&!selected_gear.brake&&!selected_gear.fresh_for_ns);
    CHECK(DaytonaMenuWheelValid(selected_gear)&&DaytonaMenuWheelLabel(selected_gear)=="WHEEL: GAME ADC UNKNOWN LAST GEAR 3");
    CHECK(observed.Current(at+std::chrono::milliseconds(149)).state==DAYTONA_WHEEL_SELECTED_GEAR);
    CHECK(observed.Current(at+std::chrono::milliseconds(150)).state==DAYTONA_WHEEL_UNOBSERVED);
    selected_adc.gear_fresh_for_ns=50000000u;observed.Observe(selected_adc,at);
    CHECK(observed.Current(at+std::chrono::milliseconds(50)).state==DAYTONA_WHEEL_SELECTED_ADC&&!observed.Current(at+std::chrono::milliseconds(50)).gear_latch);
    CHECK(observed.Current(at+std::chrono::milliseconds(100)).state==DAYTONA_WHEEL_UNOBSERVED);
    selected_adc.steering=31;CHECK(!DaytonaMenuWheelValid(selected_adc));
    auto renewed=wheel;renewed.fresh_for_ns=200000000u;
    CHECK(DaytonaMenuWheelEqual(wheel,renewed));
    CHECK(!DaytonaMenuWheelValid(DaytonaBridgeWheelTelemetry{sizeof(wheel),DAYTONA_BRIDGE_WHEEL_VERSION,DAYTONA_WHEEL_LIVE,0,128,32,224,0,0,0}));
    observed.Observe(renewed,at);observed.Clear();CHECK(observed.Current(at).state==DAYTONA_WHEEL_UNOBSERVED);
    wheel.gas=225;CHECK(!DaytonaMenuWheelValid(wheel)&&DaytonaMenuWheelLabel(wheel)=="WHEEL: NOT OBSERVED");
    wheel=DaytonaMenuWheelEmpty();wheel.state=DAYTONA_WHEEL_REARM;wheel.rearm_mask=31;
    CHECK(DaytonaMenuWheelValid(wheel)&&DaytonaMenuWheelLabel(wheel)=="WHEEL: REARM PADDLE STEER GAS BRAKE SHIFT");
    const auto rearm_wheel=BuildDaytonaMenuPixels(false,DaytonaSceneStatus::Ready,Status::SessionOnly,
        DaytonaMenuRecenterStatus::Unavailable,{},DaytonaFlatLayers::Both,Opacity::Full,Size::Standard,0,wheel);
    CHECK(live_wheel!=ready&&rearm_wheel!=ready&&rearm_wheel!=live_wheel);
    for(std::size_t i=0;i<ready.size();++i){
        if(i/(DaytonaMenuWidth*4)<241)CHECK(ready[i]==live_wheel[i]&&ready[i]==rearm_wheel[i]);
    }
    wheel.rearm_mask=32;CHECK(!DaytonaMenuWheelValid(wheel));
    wheel.rearm_mask=0;CHECK(!DaytonaMenuWheelValid(wheel));
    wheel.state=DAYTONA_WHEEL_LOST;CHECK(DaytonaMenuWheelValid(wheel));
    wheel.gas=32;CHECK(!DaytonaMenuWheelValid(wheel));
    wheel=DaytonaMenuWheelEmpty();wheel.size=0;CHECK(!DaytonaMenuWheelValid(wheel));
    wheel=DaytonaMenuWheelEmpty();wheel.version=DAYTONA_BRIDGE_WHEEL_VERSION+1;CHECK(!DaytonaMenuWheelValid(wheel));
    CHECK(!DaytonaMenuWheelEqual(wheel,DaytonaMenuWheelEmpty()));
    return 0;
}
