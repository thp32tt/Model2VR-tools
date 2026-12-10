// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "daytona_bridge_abi.h"
#include "daytona_selected_wheel.hpp"
namespace model2vr_mame {
// Host-only conversion: the renderer receives no selected-state instance,
// profile path, device identity, callbacks into DirectInput or gear latch.
inline uint32_t DaytonaWheelWireState(DaytonaWheelAdmission a) noexcept {
    switch(a){
    case DaytonaWheelAdmission::Waiting:return DAYTONA_WHEEL_WAITING;
    case DaytonaWheelAdmission::Live:return DAYTONA_WHEEL_LIVE;
    case DaytonaWheelAdmission::InvalidProfile:return DAYTONA_WHEEL_INVALID;
    case DaytonaWheelAdmission::DeviceLost:return DAYTONA_WHEEL_LOST;
    case DaytonaWheelAdmission::Paused:return DAYTONA_WHEEL_PAUSED;
    case DaytonaWheelAdmission::ProviderClosed:return DAYTONA_WHEEL_PROVIDER_CLOSED;
    case DaytonaWheelAdmission::Reset:return DAYTONA_WHEEL_RESET;
    case DaytonaWheelAdmission::Finished:return DAYTONA_WHEEL_FINISHED;
    case DaytonaWheelAdmission::SampleExpired:return DAYTONA_WHEEL_SAMPLE_EXPIRED;
    case DaytonaWheelAdmission::GearExpired:return DAYTONA_WHEEL_GEAR_EXPIRED;
    case DaytonaWheelAdmission::PollRejected:return DAYTONA_WHEEL_POLL_REJECTED;
    case DaytonaWheelAdmission::CapabilityChanged:return DAYTONA_WHEEL_CAPABILITY_CHANGED;
    case DaytonaWheelAdmission::MappingRejected:return DAYTONA_WHEEL_MAPPING_REJECTED;
    case DaytonaWheelAdmission::RearmRequired:return DAYTONA_WHEEL_REARM;
    case DaytonaWheelAdmission::JournalOverflow:return DAYTONA_WHEEL_JOURNAL_OVERFLOW;
    }
    return DAYTONA_WHEEL_UNOBSERVED;
}
inline bool ReadDaytonaWheelTelemetry(SelectedWheelState& selected,DaytonaBridgeWheelTelemetry* out,
    SelectedWheelState::Clock::time_point now=SelectedWheelState::Clock::time_point::min()){
    if(!out||out->size!=sizeof(*out)||out->version!=DAYTONA_BRIDGE_WHEEL_VERSION)return false;
    *out={sizeof(*out),DAYTONA_BRIDGE_WHEEL_VERSION,DAYTONA_WHEEL_UNOBSERVED,0,0,0,0,0};
    SelectedWheelSample sample;SelectedWheelState::Clock::duration remaining{};
    if(!selected.TryPreviewCabinet(sample,now,&remaining))return false;
    if(sample.mode==SelectedWheelMode::Native){out->state=DAYTONA_WHEEL_NATIVE;return true;}
    if(sample.mode==SelectedWheelMode::Invalid){out->state=DAYTONA_WHEEL_INVALID;return true;}
    const auto wire=DaytonaWheelWireState(sample.admission);
    if(sample.fresh!=(wire==DAYTONA_WHEEL_LIVE))return false;
    if(sample.fresh){
        const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(remaining).count();
        // At the exact gameplay freshness boundary there is no diagnostic
        // time left to compose an image. Do not change the actual game state.
        if(ns<=0||ns>DAYTONA_WHEEL_MAX_FRESH_NS)return false;
        out->fresh_for_ns=static_cast<uint32_t>(ns);
        out->steering=sample.cabinet.steering;out->gas=sample.cabinet.gas;out->brake=sample.cabinet.brake;
    }else if(wire==DAYTONA_WHEEL_REARM)out->rearm_mask=sample.rearm_mask;
    out->state=wire;
    return true;
}
}
