// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "daytona_bridge_abi.h"
#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
namespace model2vr_mame {
// Render status describes software evidence only, not physical headset output.
enum class DaytonaSceneStatus {NotEvaluated,NoSnapshot,Rejected,RenderError,Ready,TrackingUnavailable,Expired,CalibrationRequired,MenuExclusive,StereoBaselineUnsupported,ViewAbsent,ViewMixed,ProjectionRejected,DepthClipped,OutsideFov};
inline constexpr std::string_view DaytonaSceneStatusLabel(DaytonaSceneStatus s) noexcept {
    switch(s){
    case DaytonaSceneStatus::NoSnapshot:return "SCENE: WAITING FOR GAME";
    case DaytonaSceneStatus::Rejected:return "SCENE: PROFILE OR DATA REJECTED";
    case DaytonaSceneStatus::ViewAbsent:return "SCENE: CAMERA VIEW ABSENT";
    case DaytonaSceneStatus::ViewMixed:return "SCENE: VIEW OR FOCUS MIXED";
    case DaytonaSceneStatus::ProjectionRejected:return "SCENE: PROJECTION REJECTED";
    case DaytonaSceneStatus::OutsideFov:return "SCENE: OUTSIDE FOV";
    case DaytonaSceneStatus::DepthClipped:return "SCENE: DEPTH CLIPPED";
    case DaytonaSceneStatus::RenderError:return "SCENE: D3D11 RENDER FAILED";
    case DaytonaSceneStatus::Ready:return "SCENE: BOTH EYES READY";
    case DaytonaSceneStatus::TrackingUnavailable:return "SCENE: WAITING FOR TRACKING";
    case DaytonaSceneStatus::StereoBaselineUnsupported:return "SCENE: EYE GAP UNSUPPORTED";
    case DaytonaSceneStatus::Expired:return "SCENE: FRAME EXPIRED";
    case DaytonaSceneStatus::CalibrationRequired:return "SCENE: CAMERA PROFILE REQUIRED";
    case DaytonaSceneStatus::MenuExclusive:return "PROJECTION: MENU ONLY";
    default:return "SCENE: NOT EVALUATED";
    }
}
// Persistence describes local display preferences only, never
// calibration or hardware acceptance. A failed save is visibly distinct.
enum class DaytonaMenuSettingsStatus {SessionOnly,Ready,Saved,SaveFailed,Invalid};
inline constexpr std::string_view DaytonaMenuSettingsLabel(DaytonaMenuSettingsStatus s) noexcept {
    switch(s){
    case DaytonaMenuSettingsStatus::Ready:return "SETTINGS: FILE READY";
    case DaytonaMenuSettingsStatus::Saved:return "SETTINGS: SAVED";
    case DaytonaMenuSettingsStatus::SaveFailed:return "SETTINGS: NOT SAVED - CTRL+SHIFT+F11 RETRY";
    case DaytonaMenuSettingsStatus::Invalid:return "SETTINGS: INVALID FILE";
    default:return "SETTINGS: SESSION ONLY";
    }
}
// Anchor admission is software-only, independent of game rendering or presentation.
enum class DaytonaMenuRecenterStatus { Unavailable, Pending, Anchored };
inline constexpr std::string_view DaytonaMenuRecenterLabel(DaytonaMenuRecenterStatus s) noexcept {
    switch(s){
    case DaytonaMenuRecenterStatus::Pending:return "CTRL+F11  RECENTER: PENDING";
    case DaytonaMenuRecenterStatus::Anchored:return "CTRL+F11  RECENTER: ANCHORED";
    default:return "CTRL+F11  RECENTER";
    }
}
// Read-only runtime evidence for the camera-free VRMenu. The separation
// is between OpenXR view origins, not a measured physical pupil distance.
enum class DaytonaMenuTrackingStatus { Unobserved, Unavailable, Tracked };
struct DaytonaMenuTracking {
    DaytonaMenuTrackingStatus status=DaytonaMenuTrackingStatus::Unobserved;
    unsigned gap_mm=0;
    bool operator==(const DaytonaMenuTracking& other) const noexcept {
        return status==other.status&&gap_mm==other.gap_mm;
    }
};
inline std::string DaytonaMenuTrackingLabel(DaytonaMenuTracking tracking){
    if(tracking.status==DaytonaMenuTrackingStatus::Tracked)
        return "XR TRACKED: EYE GAP "+std::to_string(tracking.gap_mm)+" MM";
    if(tracking.status==DaytonaMenuTrackingStatus::Unavailable)return "XR: WAITING FOR TRACKING";
    return "CTRL+F11  NEEDS CAMERA";
}
// Compact read-only game-menu evidence, separate from recenter status.
inline std::string DaytonaGameTrackingLabel(DaytonaMenuTracking tracking){
    if(tracking.status==DaytonaMenuTrackingStatus::Tracked&&tracking.gap_mm<=9999)
        return "XR GAP: "+std::to_string(tracking.gap_mm)+" MM";
    if(tracking.status==DaytonaMenuTrackingStatus::Unavailable||tracking.status==DaytonaMenuTrackingStatus::Tracked)
        return "XR: UNTRACKED";
    return {};
}
// Display only: validate the entire additive EXE/DLL value before using it.
inline constexpr DaytonaBridgeWheelTelemetry DaytonaMenuWheelEmpty() noexcept {
    return {sizeof(DaytonaBridgeWheelTelemetry),DAYTONA_BRIDGE_WHEEL_VERSION,DAYTONA_WHEEL_UNOBSERVED,0,0,0,0,0,0,0};
}
inline constexpr bool DaytonaMenuNativeAdc(uint32_t state) noexcept {
    return state==DAYTONA_WHEEL_NATIVE_ADC||state==DAYTONA_WHEEL_CALIBRATED_ADC||state==DAYTONA_WHEEL_NATIVE_CAL_INVALID;
}
inline constexpr bool DaytonaMenuWheelValid(const DaytonaBridgeWheelTelemetry& w) noexcept {
    if(w.size!=sizeof(w)||w.version!=DAYTONA_BRIDGE_WHEEL_VERSION||w.state>DAYTONA_WHEEL_SELECTED_GEAR)return false;
    if(w.gear_latch>5||(w.gear_latch?(!w.gear_fresh_for_ns||w.gear_fresh_for_ns>DAYTONA_WHEEL_MAX_FRESH_NS):w.gear_fresh_for_ns!=0))return false;
    // Receiver-only degraded view; no current ADC or provider-poll claim.
    if(w.state==DAYTONA_WHEEL_SELECTED_GEAR)
        return w.gear_latch&&!w.fresh_for_ns&&!w.rearm_mask&&!w.steering&&!w.gas&&!w.brake;
    if(w.state==DAYTONA_WHEEL_NATIVE_CAL_INVALID)
        return w.fresh_for_ns&&w.fresh_for_ns<=DAYTONA_WHEEL_MAX_FRESH_NS&&!w.rearm_mask&&
            !w.steering&&!w.gas&&!w.brake;
    if(w.state==DAYTONA_WHEEL_NATIVE_ADC)
        return w.fresh_for_ns&&w.fresh_for_ns<=DAYTONA_WHEEL_MAX_FRESH_NS&&!w.rearm_mask&&
            w.steering<=255&&w.gas<=255&&w.brake<=255;
    if(w.state==DAYTONA_WHEEL_LIVE||w.state==DAYTONA_WHEEL_CALIBRATED_ADC||w.state==DAYTONA_WHEEL_SELECTED_ADC)
        return w.fresh_for_ns&&w.fresh_for_ns<=DAYTONA_WHEEL_MAX_FRESH_NS&&!w.rearm_mask&&
            w.steering>=32&&w.steering<=224&&w.gas>=32&&w.gas<=224&&w.brake>=32&&w.brake<=224;
    return (!w.gear_latch||w.state==DAYTONA_WHEEL_NATIVE)&&!w.fresh_for_ns&&!w.steering&&!w.gas&&!w.brake&&(w.state==DAYTONA_WHEEL_REARM?
        w.rearm_mask&&!(w.rearm_mask&~31u):!w.rearm_mask);
}
// Equality of visible fields only; a freshly read lease does not dirty the texture.
inline constexpr bool DaytonaMenuWheelEqual(const DaytonaBridgeWheelTelemetry& a,const DaytonaBridgeWheelTelemetry& b) noexcept {
    return a.size==b.size&&a.version==b.version&&a.state==b.state&&a.rearm_mask==b.rearm_mask&&
        a.steering==b.steering&&a.gas==b.gas&&a.brake==b.brake&&a.gear_latch==b.gear_latch;
}
// Receiver-local time begins BEFORE the synchronous host callback. A
// remaining duration, not a foreign steady_clock epoch, crosses the ABI.
// Any callback latency therefore shortens rather than renews source life.
class DaytonaMenuWheelObservation {
public:
    using Clock=std::chrono::steady_clock;
private:
    DaytonaBridgeWheelTelemetry value_=DaytonaMenuWheelEmpty();
    Clock::time_point began_{};
public:
    void Clear() noexcept {value_=DaytonaMenuWheelEmpty();began_={};}
    void Observe(DaytonaBridgeWheelTelemetry value,Clock::time_point began) noexcept {
        value_=DaytonaMenuWheelValid(value)?value:DaytonaMenuWheelEmpty();began_=began;
    }
    DaytonaBridgeWheelTelemetry Current(Clock::time_point now=Clock::now())const noexcept {
        if(value_.state==DAYTONA_WHEEL_UNOBSERVED||now<began_)return DaytonaMenuWheelEmpty();
        const auto limit=std::chrono::nanoseconds(DAYTONA_WHEEL_MAX_FRESH_NS);
        if(now-began_>=limit)return DaytonaMenuWheelEmpty();
        auto visible=value_;
        if(visible.fresh_for_ns&&now-began_>=std::chrono::nanoseconds(visible.fresh_for_ns)){
            if(visible.state==DAYTONA_WHEEL_SELECTED_ADC&&visible.gear_latch){
                // Producer caps selected gear life by the current provider
                // lease. Do not convert expired committed axes to poll axes.
                visible.state=DAYTONA_WHEEL_SELECTED_GEAR;
            }else if(DaytonaMenuNativeAdc(visible.state))visible.state=DAYTONA_WHEEL_NATIVE;
            else return DaytonaMenuWheelEmpty();
            // Independent gear lease: expired ADC cannot renew it.
            visible.steering=visible.gas=visible.brake=visible.fresh_for_ns=0;
        }
        if(visible.gear_latch&&now-began_>=std::chrono::nanoseconds(visible.gear_fresh_for_ns)){
            visible.gear_latch=0;visible.gear_fresh_for_ns=0;
        }
        if(visible.state==DAYTONA_WHEEL_SELECTED_GEAR&&!visible.gear_latch)return DaytonaMenuWheelEmpty();
        return visible;
    }
};
// Diagnostic-only admission shared by the two XR modes. A camera
// profile is deliberately not part of the input owner's contract.
inline constexpr bool DaytonaMenuWheelEligible(bool visible,bool focused,bool exiting,bool stopped) noexcept {
    return visible&&focused&&!exiting&&!stopped;
}
inline std::string DaytonaMenuWheelLabel(const DaytonaBridgeWheelTelemetry& w){
    if(!DaytonaMenuWheelValid(w))return "WHEEL: NOT OBSERVED";
    switch(w.state){
    case DAYTONA_WHEEL_NATIVE:return w.gear_latch?
        "WHEEL: NATIVE ADC UNKNOWN LAST GEAR "+(w.gear_latch==1?std::string("N"):std::to_string(w.gear_latch-1)):
        "WHEEL: NATIVE INPUT - NOT OBSERVED";
    case DAYTONA_WHEEL_SELECTED_GEAR:return "WHEEL: GAME ADC UNKNOWN LAST GEAR "+
        (w.gear_latch==1?std::string("N"):std::to_string(w.gear_latch-1));
    case DAYTONA_WHEEL_NATIVE_CAL_INVALID:return "WHEEL: NATIVE CAL INVALID"+
        (w.gear_latch?" LAST GEAR "+(w.gear_latch==1?std::string("N"):std::to_string(w.gear_latch-1)):std::string{});
    case DAYTONA_WHEEL_NATIVE_ADC:
    case DAYTONA_WHEEL_CALIBRATED_ADC:
    case DAYTONA_WHEEL_SELECTED_ADC:
    case DAYTONA_WHEEL_LIVE:return std::string(w.state==DAYTONA_WHEEL_NATIVE_ADC?"WHEEL: NATIVE ADC S":
        w.state==DAYTONA_WHEEL_CALIBRATED_ADC?"WHEEL: CAL ADC S":w.state==DAYTONA_WHEEL_SELECTED_ADC?"WHEEL: GAME ADC S":"WHEEL: POLL ADC S")+std::to_string(w.steering)+" G"+std::to_string(w.gas)+" B"+std::to_string(w.brake)+
        (w.gear_latch?" LAST GEAR "+(w.gear_latch==1?std::string("N"):std::to_string(w.gear_latch-1)):std::string{});
    case DAYTONA_WHEEL_WAITING:return "WHEEL: WAITING";
    case DAYTONA_WHEEL_INVALID:return "WHEEL: INVALID PROFILE";
    case DAYTONA_WHEEL_LOST:return "WHEEL: DEVICE LOST";
    case DAYTONA_WHEEL_PAUSED:return "WHEEL: PAUSED";
    case DAYTONA_WHEEL_PROVIDER_CLOSED:return "WHEEL: PROVIDER CLOSED";
    case DAYTONA_WHEEL_RESET:return "WHEEL: RESET";
    case DAYTONA_WHEEL_FINISHED:return "WHEEL: FINISHED";
    case DAYTONA_WHEEL_SAMPLE_EXPIRED:return "WHEEL: SAMPLE EXPIRED";
    case DAYTONA_WHEEL_GEAR_EXPIRED:return "WHEEL: GEAR JOURNAL EXPIRED";
    case DAYTONA_WHEEL_POLL_REJECTED:return "WHEEL: POLL REJECTED";
    case DAYTONA_WHEEL_CAPABILITY_CHANGED:return "WHEEL: CAPABILITY CHANGED";
    case DAYTONA_WHEEL_MAPPING_REJECTED:return "WHEEL: MAPPING REJECTED";
    case DAYTONA_WHEEL_JOURNAL_OVERFLOW:return "WHEEL: JOURNAL OVERFLOW";
    case DAYTONA_WHEEL_REARM:{
        std::string result="WHEEL: REARM";
        if(w.rearm_mask&1)result+=" PADDLE";
        if(w.rearm_mask&2)result+=" STEER";
        if(w.rearm_mask&4)result+=" GAS";
        if(w.rearm_mask&8)result+=" BRAKE";
        if(w.rearm_mask&16)result+=" SHIFT";
        return result;
    }
    default:return "WHEEL: NOT OBSERVED";
    }
}
// OpenXR predictedDisplayPeriod is a runtime prediction, not measured
// game FPS, delivered frames, or an independently measured panel refresh.
// Bound this display-only conversion; zero/invalid periods clear the label.
inline constexpr unsigned DaytonaPredictedDisplayHz(std::int64_t period_ns) noexcept {
    if(period_ns<1000000||period_ns>1000000000)return 0;
    return static_cast<unsigned>((1000000000LL+period_ns/2)/period_ns);
}
inline std::string DaytonaMenuPredictedRateLabel(unsigned hz){
    return hz&&hz<=1000?"XR PRED: "+std::to_string(hz)+" HZ":"XR PRED: N/A";
}
// The original tile planes remain separate. These explicit flat preview
// selections are not a spatial HUD/cockpit classification.
enum class DaytonaFlatLayers { Both, Foreground, Background };
inline constexpr bool DaytonaDrawFlatLayer(DaytonaFlatLayers layers,unsigned plane) noexcept {
    return plane<2&&(layers==DaytonaFlatLayers::Both||
        (plane==0&&layers==DaytonaFlatLayers::Background)||
        (plane==1&&layers==DaytonaFlatLayers::Foreground));
}
inline constexpr DaytonaFlatLayers DaytonaNextFlatLayers(DaytonaFlatLayers layers) noexcept {
    return layers==DaytonaFlatLayers::Both?DaytonaFlatLayers::Foreground:
        layers==DaytonaFlatLayers::Foreground?DaytonaFlatLayers::Background:DaytonaFlatLayers::Both;
}
inline constexpr std::string_view DaytonaFlatLayersLabel(DaytonaFlatLayers layers) noexcept {
    return layers==DaytonaFlatLayers::Foreground?"ALT+F11: FG":
        layers==DaytonaFlatLayers::Background?"ALT+F11: BG":"ALT+F11: BG+FG";
}
// Compositor size, not game camera scale or physical IPD.
enum class DaytonaMenuSize { Standard, Large, Compact };
inline constexpr bool DaytonaValidMenuSize(DaytonaMenuSize size) noexcept {
    return size==DaytonaMenuSize::Standard||size==DaytonaMenuSize::Large||size==DaytonaMenuSize::Compact;
}
inline constexpr std::string_view DaytonaMenuSizeLabel(DaytonaMenuSize size) noexcept {
    return size==DaytonaMenuSize::Large?"CTRL+ALT+F11: LARGE":
        size==DaytonaMenuSize::Compact?"CTRL+ALT+F11: SMALL":"CTRL+ALT+F11: STD";
}
inline constexpr DaytonaMenuSize DaytonaNextMenuSize(DaytonaMenuSize size) noexcept {
    return size==DaytonaMenuSize::Standard?DaytonaMenuSize::Large:
        size==DaytonaMenuSize::Large?DaytonaMenuSize::Compact:DaytonaMenuSize::Standard;
}
inline constexpr float DaytonaMenuWidthMetres(DaytonaMenuSize size) noexcept {
    return size==DaytonaMenuSize::Large?1.45f:size==DaytonaMenuSize::Compact?0.85f:1.15f;
}
// Foreground-only flat tile opacity. Original 3D painter order and the
// background plane do not participate in this optional blend.
enum class DaytonaForegroundOpacity { Full, Half, Quarter };
inline constexpr bool DaytonaValidOpacity(DaytonaForegroundOpacity value) noexcept {
    return value==DaytonaForegroundOpacity::Full||value==DaytonaForegroundOpacity::Half||value==DaytonaForegroundOpacity::Quarter;
}
inline constexpr float DaytonaOpacityFactor(DaytonaForegroundOpacity value) noexcept {
    return value==DaytonaForegroundOpacity::Half?.5f:value==DaytonaForegroundOpacity::Quarter?.25f:1.f;
}
inline constexpr DaytonaForegroundOpacity DaytonaNextOpacity(DaytonaForegroundOpacity value) noexcept {
    return value==DaytonaForegroundOpacity::Full?DaytonaForegroundOpacity::Half:
        value==DaytonaForegroundOpacity::Half?DaytonaForegroundOpacity::Quarter:DaytonaForegroundOpacity::Full;
}
inline constexpr std::string_view DaytonaOpacityLabel(DaytonaForegroundOpacity value) noexcept {
    return value==DaytonaForegroundOpacity::Half?"ALT+SHIFT+F11 FG OPACITY: 50":
        value==DaytonaForegroundOpacity::Quarter?"ALT+SHIFT+F11 FG OPACITY: 25":"ALT+SHIFT+F11 FG OPACITY: 100";
}
enum class DaytonaTouchChoice {Off,Size,Tiles,Layers,Opacity,Recenter};
inline constexpr std::string_view DaytonaTouchLabel(DaytonaTouchChoice c) noexcept {
    switch(c){
    case DaytonaTouchChoice::Size:return "MENU SIZE";
    case DaytonaTouchChoice::Tiles:return "FLAT TILES";
    case DaytonaTouchChoice::Layers:return "TILE PLANES";
    case DaytonaTouchChoice::Opacity:return "FG OPACITY";
    case DaytonaTouchChoice::Recenter:return "RECENTER";
    default:return {};
    }
}
enum class DaytonaMenuAction { None, Changed, Recenter, RetrySave };
inline constexpr bool DaytonaShouldSaveHud(DaytonaMenuAction action,bool changed,bool enabled,
    DaytonaMenuSettingsStatus status) noexcept {
    return enabled&&(changed||(action==DaytonaMenuAction::RetrySave&&status==DaytonaMenuSettingsStatus::SaveFailed));
}
// One physical F11 press yields at most one action, even if modifiers change
// mid-press. Require release after focus loss. The menu itself closes on loss.
class DaytonaVrMenuState {
    bool armed_=false,visible_=false,flat_=false;
    DaytonaFlatLayers layers_=DaytonaFlatLayers::Both;
    DaytonaMenuSize size_=DaytonaMenuSize::Standard;
    DaytonaForegroundOpacity opacity_=DaytonaForegroundOpacity::Full;
    bool touch_active_=false,touch_armed_=false;
    DaytonaTouchChoice choice_=DaytonaTouchChoice::Size;
    const bool preflight_;
    bool initial_display_pending_;
public:
    explicit DaytonaVrMenuState(bool initial_flat=false,bool preflight=false,
        DaytonaFlatLayers initial_layers=DaytonaFlatLayers::Both,
        DaytonaMenuSize initial_size=DaytonaMenuSize::Standard,
        DaytonaForegroundOpacity initial_opacity=DaytonaForegroundOpacity::Full) noexcept:
        flat_(initial_flat),layers_(initial_layers),size_(initial_size),opacity_(initial_opacity),preflight_(preflight),initial_display_pending_(preflight){}
    bool Visible() const noexcept {return visible_;}
    bool FlatTiles() const noexcept {return flat_;}
    DaytonaFlatLayers FlatLayers() const noexcept {return layers_;}
    DaytonaMenuSize MenuSize() const noexcept {return size_;}
    DaytonaForegroundOpacity ForegroundOpacity() const noexcept {return opacity_;}
    DaytonaTouchChoice TouchChoice()const noexcept{return touch_active_?choice_:DaytonaTouchChoice::Off;}
    // Null means inactive/unfocused, never "all buttons released". A single
    // neutral snapshot arms a press; overlapping buttons consume that edge.
    // Selection and apply require the last submitted quad to show this choice.
    DaytonaMenuAction PollTouch(std::optional<unsigned> buttons,bool choice_submitted,bool keyboard_busy=false) noexcept {
        touch_active_=buttons.has_value();
        if(!buttons||keyboard_busy){touch_armed_=false;return DaytonaMenuAction::None;}
        if(!*buttons){touch_armed_=true;return DaytonaMenuAction::None;}
        if(!touch_armed_)return DaytonaMenuAction::None;
        touch_armed_=false;
        if(*buttons==1){visible_=!visible_;return DaytonaMenuAction::Changed;}
        if(!visible_||!choice_submitted)return DaytonaMenuAction::None;
        if(*buttons==2){
            switch(choice_){
            case DaytonaTouchChoice::Size:choice_=DaytonaTouchChoice::Tiles;break;
            case DaytonaTouchChoice::Tiles:choice_=DaytonaTouchChoice::Layers;break;
            case DaytonaTouchChoice::Layers:choice_=DaytonaTouchChoice::Opacity;break;
            case DaytonaTouchChoice::Opacity:choice_=preflight_?DaytonaTouchChoice::Size:DaytonaTouchChoice::Recenter;break;
            default:choice_=DaytonaTouchChoice::Size;break;
            }
            return DaytonaMenuAction::Changed;
        }
        if(*buttons!=4)return DaytonaMenuAction::None;
        switch(choice_){
        case DaytonaTouchChoice::Size:size_=DaytonaNextMenuSize(size_);break;
        case DaytonaTouchChoice::Tiles:flat_=!flat_;break;
        case DaytonaTouchChoice::Layers:layers_=DaytonaNextFlatLayers(layers_);break;
        case DaytonaTouchChoice::Opacity:opacity_=DaytonaNextOpacity(opacity_);break;
        case DaytonaTouchChoice::Recenter:return preflight_?DaytonaMenuAction::None:DaytonaMenuAction::Recenter;
        default:return DaytonaMenuAction::None;
        }
        return DaytonaMenuAction::Changed;
    }
    // Menu edits require successful previous-frame software submission;
    // opening/closing and independent recenter do not require a visible quad.
    DaytonaMenuAction Poll(bool eligible,bool f11,bool ctrl,bool shift,bool alt=false,bool menu_available=true,bool menu_submitted=false) noexcept {
        if(!eligible){armed_=false;visible_=false;return DaytonaMenuAction::None;}
        // When the optional quad could not be created, preserve the
        // independent recenter shortcut but never edit an invisible menu.
        if(!menu_available){
            visible_=false;
            if(!f11){armed_=true;return DaytonaMenuAction::None;}
            if(!armed_)return DaytonaMenuAction::None;
            armed_=false;
            return ctrl&&!shift&&!alt&&!preflight_?DaytonaMenuAction::Recenter:DaytonaMenuAction::None;
        }
        // Explicit VRMenu shows the first eligible quad. A held startup key
        // is not a new control action; focus loss still closes the menu.
        if(initial_display_pending_){
            initial_display_pending_=false;visible_=true;armed_=!f11;
            return DaytonaMenuAction::Changed;
        }
        if(!f11){armed_=true;return DaytonaMenuAction::None;}
        if(!armed_)return DaytonaMenuAction::None;
        armed_=false;
        if(alt){
            if(!visible_||!menu_submitted)return DaytonaMenuAction::None;
            // Explicit, focus/release-gated reset of display preferences
            // only. Never alter the calibrated camera or wheel profile.
            if(shift){
                if(!ctrl){opacity_=DaytonaNextOpacity(opacity_);return DaytonaMenuAction::Changed;}
                flat_=false;layers_=DaytonaFlatLayers::Both;size_=DaytonaMenuSize::Standard;
                opacity_=DaytonaForegroundOpacity::Full;
                return DaytonaMenuAction::Changed;
            }
            if(ctrl)size_=DaytonaNextMenuSize(size_);
            else layers_=DaytonaNextFlatLayers(layers_);
            return DaytonaMenuAction::Changed;
        }
        if(ctrl&&shift)return visible_&&menu_submitted?DaytonaMenuAction::RetrySave:DaytonaMenuAction::None;
        if(ctrl)return preflight_?DaytonaMenuAction::None:DaytonaMenuAction::Recenter;
        if(shift){if(!visible_||!menu_submitted)return DaytonaMenuAction::None;flat_=!flat_;}
        else visible_=!visible_;
        return DaytonaMenuAction::Changed;
    }
};
inline constexpr unsigned DaytonaMenuWidth=640,DaytonaMenuHeight=256;
// Small independently authored 5x7 bitmap alphabet. No game/vendor assets.
inline std::array<std::uint8_t,7> DaytonaMenuGlyph(char ch){
    constexpr std::array<std::array<std::uint8_t,7>,26> letters{{
        {14,17,17,31,17,17,17},{30,17,17,30,17,17,30},{14,17,16,16,16,17,14},
        {30,17,17,17,17,17,30},{31,16,16,30,16,16,31},{31,16,16,30,16,16,16},
        {14,17,16,23,17,17,15},{17,17,17,31,17,17,17},{14,4,4,4,4,4,14},
        {7,2,2,2,18,18,12},{17,18,20,24,20,18,17},{16,16,16,16,16,16,31},
        {17,27,21,21,17,17,17},{17,25,21,19,17,17,17},{14,17,17,17,17,17,14},
        {30,17,17,30,16,16,16},{14,17,17,17,21,18,13},{30,17,17,30,20,18,17},
        {15,16,16,14,1,1,30},{31,4,4,4,4,4,4},{17,17,17,17,17,17,14},
        {17,17,17,17,17,10,4},{17,17,17,21,21,21,10},{17,17,10,4,10,17,17},
        {17,17,10,4,4,4,4},{31,1,2,4,8,16,31}
    }};
    if(ch>='A'&&ch<='Z')return letters[static_cast<unsigned>(ch-'A')];
    constexpr std::array<std::array<std::uint8_t,7>,10> digits{{
        {14,17,19,21,25,17,14},{4,12,4,4,4,4,14},{14,17,1,2,4,8,31},
        {30,1,1,14,1,1,30},{2,6,10,18,31,2,2},{31,16,16,30,1,1,30},
        {14,16,16,30,17,17,14},{31,1,2,4,8,8,8},{14,17,17,14,17,17,14},
        {14,17,17,15,1,1,14}
    }};
    if(ch>='0'&&ch<='9')return digits[static_cast<unsigned>(ch-'0')];
    if(ch=='+')return {0,4,4,31,4,4,0};
    if(ch==':')return {0,4,4,0,4,4,0};
    if(ch=='-')return {0,0,0,31,0,0,0};
    return {};
}
inline std::vector<std::uint8_t> BuildDaytonaMenuPixels(bool flat,DaytonaSceneStatus status=DaytonaSceneStatus::NotEvaluated,
    DaytonaMenuSettingsStatus settings=DaytonaMenuSettingsStatus::SessionOnly,
    DaytonaMenuRecenterStatus recenter=DaytonaMenuRecenterStatus::Unavailable,
    DaytonaMenuTracking tracking={},DaytonaFlatLayers layers=DaytonaFlatLayers::Both,
    DaytonaForegroundOpacity opacity=DaytonaForegroundOpacity::Full,
    DaytonaMenuSize size=DaytonaMenuSize::Standard,unsigned predicted_hz=0,
    DaytonaBridgeWheelTelemetry wheel=DaytonaMenuWheelEmpty(),DaytonaTouchChoice choice=DaytonaTouchChoice::Off){
    using RGB=std::array<std::uint8_t,3>;
    std::vector<std::uint8_t> pixels(std::size_t(DaytonaMenuWidth)*DaytonaMenuHeight*4);
    const auto put=[&](unsigned x,unsigned y,RGB color){
        if(x>=DaytonaMenuWidth||y>=DaytonaMenuHeight)return;
        const auto i=(std::size_t(y)*DaytonaMenuWidth+x)*4;
        pixels[i]=color[0];pixels[i+1]=color[1];pixels[i+2]=color[2];pixels[i+3]=255;
    };
    for(unsigned y=0;y<DaytonaMenuHeight;++y)
        for(unsigned x=0;x<DaytonaMenuWidth;++x)put(x,y,y<62?RGB{25,69,88}:RGB{18,25,35});
    const auto text=[&](std::string_view str,unsigned x,unsigned y,unsigned scale,RGB color){
        for(char ch:str){
            const auto glyph=DaytonaMenuGlyph(ch);
            for(unsigned j=0;j<7;++j)for(unsigned i=0;i<5;++i)
                if(glyph[j]&(1u<<(4-i)))
                    for(unsigned dy=0;dy<scale;++dy)for(unsigned dx=0;dx<scale;++dx)
                        put(x+i*scale+dx,y+j*scale+dy,color);
            x+=6*scale;
        }
    };
    if(choice==DaytonaTouchChoice::Off)text("DAYTONA VR SETTINGS",24,17,4,{245,249,255});
    else text("R TOUCH: B MENU  STICK CLICK NEXT  A: "+std::string(DaytonaTouchLabel(choice)),24,19,2,{245,249,255});
    text(DaytonaOpacityLabel(opacity),24,48,2,{144,224,237});
    text(DaytonaMenuPredictedRateLabel(predicted_hz),410,48,2,
        predicted_hz&&predicted_hz<=1000?RGB{144,224,237}:RGB{185,195,208});
    text("F11  CLOSE MENU",24,78,3,{240,244,249});
    text(DaytonaMenuSizeLabel(size),394,82,2,{144,224,237});
    const bool preflight=status==DaytonaSceneStatus::CalibrationRequired;
    const auto tracking_label=DaytonaMenuTrackingLabel(tracking);
    text(preflight?std::string_view(tracking_label):DaytonaMenuRecenterLabel(recenter),24,111,3,
        ((!preflight&&recenter==DaytonaMenuRecenterStatus::Pending)||
         (preflight&&tracking.status==DaytonaMenuTrackingStatus::Unavailable))?RGB{245,185,110}:RGB{240,244,249});
    // The preflight never composes a game HUD; this is only a saved preference.
    text(preflight?(flat?"SHIFT+F11 PREF: ON":"SHIFT+F11 PREF: OFF"):
        (flat?"SHIFT+F11 TILES: ON":"SHIFT+F11 TILES: OFF"),24,144,3,{144,224,237});
    text(DaytonaFlatLayersLabel(layers),400,148,2,{144,224,237});
    const bool settings_warning=settings==DaytonaMenuSettingsStatus::SaveFailed||settings==DaytonaMenuSettingsStatus::Invalid;
    text(DaytonaMenuSettingsLabel(settings),24,173,2,settings_warning?RGB{245,185,110}:RGB{185,195,208});
    text("FFB: NOT ENABLED",24,191,3,{245,185,110});
    text("CTRL+ALT+SHIFT+F11 RESET",350,195,2,{144,224,237});
    text(DaytonaSceneStatusLabel(status),24,226,2,{185,195,208});
    if(!preflight)
        text(DaytonaGameTrackingLabel(tracking),424,226,2,
            tracking.status==DaytonaMenuTrackingStatus::Tracked&&tracking.gap_mm<=9999?RGB{144,224,237}:RGB{245,185,110});
    text(DaytonaMenuWheelLabel(wheel),24,241,2,
        DaytonaMenuWheelValid(wheel)&&(wheel.state==DAYTONA_WHEEL_LIVE||wheel.state==DAYTONA_WHEEL_SELECTED_ADC)?RGB{144,224,237}:RGB{185,195,208});
    return pixels;
}
}
