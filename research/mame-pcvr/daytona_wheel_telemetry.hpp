// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "daytona_bridge_abi.h"
#include "daytona_selected_wheel.hpp"
namespace model2vr_mame {
// Host-only conversion: the renderer receives no selected-state instance,
// profile path, device identity or callbacks into DirectInput.
// Only the emulation owner publishes a committed gear read. The XR reader
// cannot consume transitions or mutate game state. A separate lease keeps
// a stalled gearbox callback from appearing current during fresh ADC polls.
class DaytonaCommittedGearEvidence {
public:
    using Clock=SelectedWheelState::Clock;
private:
    std::mutex mutex_;
    Clock::time_point observed_{};
    uint64_t generation_=0;
    SelectedWheelMode mode_=SelectedWheelMode::Invalid;
    uint32_t latch_=0;
    // Separate actual native cabinet reads, not an inferred simultaneous poll.
    std::array<Clock::time_point,3> adc_at_{};
    std::array<uint32_t,3> adc_{};
    unsigned adc_mask_=0,adc_source_=0;
    bool suspended_=false,finished_=false,adc_rejected_=false;
    Clock::time_point rejected_at_{};
    // Separate selected game-consumed ADC evidence from provider poll values.
    std::array<Clock::time_point,3> selected_at_{};
    std::array<uint32_t,3> selected_adc_{};
    Clock::time_point selected_last_{};
    uint64_t selected_generation_=0;
    unsigned selected_mask_=0;
    bool selected_seen_=false;
    void ClearAdc() noexcept {adc_mask_=0;adc_rejected_=false;selected_mask_=0;selected_seen_=false;}
    void PreviewSelectedAdc(const SelectedWheelSample& sample,Clock::time_point now,
                            DaytonaBridgeWheelTelemetry& out) const noexcept {
        if(sample.mode!=SelectedWheelMode::Explicit||!sample.fresh||!selected_seen_||
           sample.generation!=selected_generation_||selected_mask_!=7)return;
        auto remaining=std::chrono::nanoseconds(DAYTONA_WHEEL_MAX_FRESH_NS);
        for(auto stamp:selected_at_){
            if(now<stamp||now-stamp>=std::chrono::nanoseconds(DAYTONA_WHEEL_MAX_FRESH_NS))return;
            remaining=std::min(remaining,std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::nanoseconds(DAYTONA_WHEEL_MAX_FRESH_NS)-(now-stamp)));
        }
        if(remaining.count()<=0)return;
        out.state=DAYTONA_WHEEL_SELECTED_ADC;
        out.steering=selected_adc_[0];out.gas=selected_adc_[1];out.brake=selected_adc_[2];
        out.fresh_for_ns=static_cast<uint32_t>(remaining.count());
    }
    void PreviewAdc(Clock::time_point now,DaytonaBridgeWheelTelemetry& out) const noexcept {
        const auto limit=std::chrono::nanoseconds(DAYTONA_WHEEL_MAX_FRESH_NS);
        if(adc_rejected_){
            if(now<rejected_at_||now-rejected_at_>=limit)return;
            const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(limit-(now-rejected_at_)).count();
            if(ns<=0)return;
            out.state=DAYTONA_WHEEL_NATIVE_CAL_INVALID;out.fresh_for_ns=static_cast<uint32_t>(ns);
            return;
        }
        if(adc_mask_!=7)return;
        auto remaining=limit;
        for(auto stamp:adc_at_){
            if(now<stamp||now-stamp>=limit)return;
            remaining=std::min(remaining,std::chrono::duration_cast<std::chrono::nanoseconds>(limit-(now-stamp)));
        }
        if(remaining.count()<=0)return;
        out.state=adc_source_==0?DAYTONA_WHEEL_NATIVE_ADC:DAYTONA_WHEEL_CALIBRATED_ADC;
        out.steering=adc_[0];out.gas=adc_[1];out.brake=adc_[2];
        out.fresh_for_ns=static_cast<uint32_t>(remaining.count());
    }
public:
    void Clear() noexcept {
        try {std::lock_guard<std::mutex> lock(mutex_);latch_=0;ClearAdc();}catch(...){}
    }
    // Only the committed MAME ADC callback publishes its actual returned channel.
    // A calibration rejection, source switch or clock reversal invalidates the set.
    void SetSuspended(bool suspended) noexcept {
        try {
            std::lock_guard<std::mutex> lock(mutex_);
            if(finished_||suspended_==suspended)return;
            suspended_=suspended;latch_=0;ClearAdc();
        }catch(...){}
    }
    void Finish() noexcept {
        try {
            std::lock_guard<std::mutex> lock(mutex_);
            finished_=true;suspended_=true;latch_=0;ClearAdc();
        }catch(...){}
    }
    void PublishNativeAdc(unsigned channel,unsigned value,unsigned source,Clock::time_point observed) noexcept {
        try {
            std::lock_guard<std::mutex> lock(mutex_);
            if(suspended_||finished_)return;
            if(channel>=3||value>255){ClearAdc();return;}
            if(source==3){
                // This method is called only from the native ADC branch:
                // source 3 here is the actual invalid native calibration.
                if(adc_rejected_&&observed<rejected_at_){ClearAdc();return;}
                for(unsigned i=0;i<3;++i)if((adc_mask_&(1u<<i))&&observed<adc_at_[i]){ClearAdc();return;}
                ClearAdc();adc_rejected_=true;rejected_at_=observed;return;
            }
            if(source>1||(source==1&&(value<32||value>224))){ClearAdc();return;}
            if(adc_rejected_){const bool rewind=observed<rejected_at_;ClearAdc();if(rewind)return;}
            for(unsigned i=0;i<3;++i)if((adc_mask_&(1u<<i))&&observed<adc_at_[i]){ClearAdc();return;}
            if(adc_mask_&&source!=adc_source_)ClearAdc();
            adc_source_=source;adc_[channel]=value;adc_at_[channel]=observed;adc_mask_|=1u<<channel;
        }catch(...){}
    }
    // Only an actual committed selected ADC callback can populate this set.
    // Its clock is sampled before the game read, never renewed by a poll.
    void PublishSelectedAdc(const SelectedWheelSample& sample,unsigned channel,unsigned value,
                            Clock::time_point observed) noexcept {
        try {
            std::lock_guard<std::mutex> lock(mutex_);
            if(suspended_||finished_)return;
            if(sample.mode!=SelectedWheelMode::Explicit){selected_mask_=0;return;}
            if(selected_seen_&&(observed<selected_last_||sample.generation<selected_generation_)){
                selected_mask_=0;return;
            }
            if(!selected_seen_||sample.generation!=selected_generation_)selected_mask_=0;
            selected_seen_=true;selected_generation_=sample.generation;selected_last_=observed;
            if(!sample.fresh||channel>=3||value<32||value>224){selected_mask_=0;return;}
            selected_at_[channel]=observed;selected_adc_[channel]=value;selected_mask_|=1u<<channel;
        }catch(...){}
    }
    void Publish(const SelectedWheelSample& sample,unsigned gear,Clock::time_point observed) noexcept {
        try {
            std::lock_guard<std::mutex> lock(mutex_);
            if(suspended_||finished_)return;
            const bool admitted=sample.mode==SelectedWheelMode::Native||
                (sample.mode==SelectedWheelMode::Explicit&&sample.fresh);
            if(sample.mode==SelectedWheelMode::Explicit&&(!sample.fresh||
               (selected_seen_&&sample.generation!=selected_generation_)))selected_mask_=0;
            latch_=admitted&&gear<=4?gear+1:0;
            mode_=sample.mode;generation_=sample.generation;observed_=observed;
        }catch(...){}
    }
    bool Preview(const SelectedWheelSample& sample,Clock::time_point now,DaytonaBridgeWheelTelemetry& out) {
        std::unique_lock<std::mutex> lock(mutex_,std::try_to_lock);
        if(!lock.owns_lock())return false;
        if(suspended_||finished_){
            // A selected sample can still be fresh between the emulation
            // boundary and the provider's revocation. Never expose it then.
            out.state=finished_?DAYTONA_WHEEL_FINISHED:DAYTONA_WHEEL_PAUSED;
            return true;
        }
        if(sample.mode==SelectedWheelMode::Native)PreviewAdc(now,out);
        else PreviewSelectedAdc(sample,now,out);
        if(!latch_||sample.mode!=mode_||
           (sample.mode!=SelectedWheelMode::Native&&
            (sample.mode!=SelectedWheelMode::Explicit||!sample.fresh))||
           sample.generation!=generation_||now<observed_)return true;
        const auto age=now-observed_;
        const auto limit=std::chrono::nanoseconds(DAYTONA_WHEEL_MAX_FRESH_NS);
        if(age>=limit)return true;
        const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(limit-age).count();
        if(ns<=0)return true;
        out.gear_latch=latch_;out.gear_fresh_for_ns=static_cast<uint32_t>(ns);
        return true;
    }
};
inline DaytonaCommittedGearEvidence& DaytonaCommittedGear(){static DaytonaCommittedGearEvidence gear;return gear;}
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
    SelectedWheelState::Clock::time_point now=SelectedWheelState::Clock::time_point::min(),
    DaytonaCommittedGearEvidence* gear=nullptr){
    if(!out||out->size!=sizeof(*out)||out->version!=DAYTONA_BRIDGE_WHEEL_VERSION)return false;
    *out={sizeof(*out),DAYTONA_BRIDGE_WHEEL_VERSION,DAYTONA_WHEEL_UNOBSERVED,0,0,0,0,0,0,0};
    // The production clock is sampled by TryPreviewCabinet under its lock.
    // Do not sample before a concurrent provider poll has been admitted.
    struct GearPreview {DaytonaCommittedGearEvidence* gear;DaytonaBridgeWheelTelemetry value{};bool admitted=true;};
    GearPreview preview{gear,{}};
    SelectedWheelSample sample;SelectedWheelState::Clock::duration remaining{};
    if(!selected.TryPreviewCabinet(sample,now,&remaining,
        [](void* context,const SelectedWheelSample& s,SelectedWheelState::Clock::time_point stamp){
            auto& p=*static_cast<GearPreview*>(context);
            if(p.gear)p.admitted=p.gear->Preview(s,stamp,p.value);
        },&preview)||!preview.admitted)return false;
    // Lifecycle overrides every profile mode, including a malformed
    // profile. An invalid configuration must not mask a terminal owner.
    if(preview.value.state==DAYTONA_WHEEL_PAUSED||preview.value.state==DAYTONA_WHEEL_FINISHED){
        out->state=preview.value.state;return true;
    }
    if(sample.mode==SelectedWheelMode::Native){
        out->state=preview.value.state?preview.value.state:static_cast<uint32_t>(DAYTONA_WHEEL_NATIVE);
        out->steering=preview.value.steering;out->gas=preview.value.gas;out->brake=preview.value.brake;
        out->fresh_for_ns=preview.value.fresh_for_ns;
        out->gear_latch=preview.value.gear_latch;
        out->gear_fresh_for_ns=preview.value.gear_fresh_for_ns;
        return true;
    }
    if(sample.mode==SelectedWheelMode::Invalid){out->state=DAYTONA_WHEEL_INVALID;return true;}
    const auto wire=DaytonaWheelWireState(sample.admission);
    if(sample.fresh!=(wire==DAYTONA_WHEEL_LIVE))return false;
    if(sample.fresh){
        const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(remaining).count();
        // At the exact gameplay freshness boundary there is no diagnostic
        // time left to compose an image. Do not change the actual game state.
        if(ns<=0||ns>DAYTONA_WHEEL_MAX_FRESH_NS)return false;
        out->fresh_for_ns=static_cast<uint32_t>(ns);
        if(preview.value.state==DAYTONA_WHEEL_SELECTED_ADC){
            out->fresh_for_ns=std::min(out->fresh_for_ns,preview.value.fresh_for_ns);
            out->steering=preview.value.steering;out->gas=preview.value.gas;out->brake=preview.value.brake;
        }else{
            out->steering=sample.cabinet.steering;out->gas=sample.cabinet.gas;out->brake=sample.cabinet.brake;
        }
        out->gear_latch=preview.value.gear_latch;
        // A retained selected gear may outlive the committed ADC set, but
        // never the current provider admission that authorized the sample.
        out->gear_fresh_for_ns=std::min(preview.value.gear_fresh_for_ns,static_cast<uint32_t>(ns));
    }else if(wire==DAYTONA_WHEEL_REARM)out->rearm_mask=sample.rearm_mask;
    out->state=sample.fresh&&preview.value.state==DAYTONA_WHEEL_SELECTED_ADC?
        static_cast<uint32_t>(DAYTONA_WHEEL_SELECTED_ADC):wire;
    return true;
}
}
