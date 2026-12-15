// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "daytona_native_path.hpp"
#include <filesystem>
#include "daytona_wheel_input.hpp"
#include "daytona_cabinet_controls.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iostream>
#include <locale>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
namespace model2vr_mame {
// All actual Windows identities originate as Unicode scalar UTF-8. Keep
// exact bytes (including whitespace and canonical distinctions), but
// never admit malformed UTF-8 from a profile or native diagnostic ID.
inline bool DaytonaValidWheelId(std::string_view id) noexcept {
    if(id.empty()||id.size()>1024)return false;
    for(std::size_t i=0;i<id.size();){
        const auto first=static_cast<unsigned char>(id[i++]);
        if(first<0x80){if(first<32||first==127)return false;continue;}
        unsigned tails=0;std::uint32_t cp=0,minimum=0;
        if(first>=0xc2&&first<=0xdf){tails=1;cp=first&0x1f;minimum=0x80;}
        else if(first>=0xe0&&first<=0xef){tails=2;cp=first&0x0f;minimum=0x800;}
        else if(first>=0xf0&&first<=0xf4){tails=3;cp=first&0x07;minimum=0x10000;}
        else return false;
        if(id.size()-i<tails)return false;
        while(tails--){
            const auto next=static_cast<unsigned char>(id[i++]);
            if((next&0xc0)!=0x80)return false;
            cp=(cp<<6)|(next&0x3f);
        }
        if(cp<minimum||cp>0x10ffff||(cp>=0xd800&&cp<=0xdfff))return false;
    }
    return true;
}
enum class SelectedWheelMode { Native, Explicit, Invalid };
struct SelectedWheelProfile {
    SelectedWheelMode mode=SelectedWheelMode::Native;
    std::string id;
    std::array<int,3> axes{};
    DaytonaAxisCalibration steering{};
    DaytonaPedalCalibration gas{},brake{};
    // Native GEARS bit order: neutral,1,2,3,4,paddle-down,paddle-up.
    std::array<int,7> buttons{{-1,-1,-1,-1,-1,-1,-1}};
    // Optional physical four-position shifter without a separate neutral switch.
    bool hpattern_release_neutral=false;
    // Optional post-loss input interlock, not an actuator/force command.
    bool pedals_release_rearm=false;
    bool shifter_neutral_rearm=false;
    bool steering_center_rearm=false;
    bool paddle_release_rearm=false;
    bool GearOverride()const noexcept {for(int b:buttons)if(b>=0)return true;return false;}
    static SelectedWheelProfile Parse(std::istream& in){
        SelectedWheelProfile p;p.mode=SelectedWheelMode::Invalid;
        if(!std::getline(in,p.id))return p;
        if(!p.id.empty()&&p.id.back()=='\r')p.id.pop_back();
        if(!DaytonaValidWheelId(p.id))return p;
        for(int& a:p.axes)if(!(in>>a)||a<0||a>7)return p;
        if(p.axes[0]==p.axes[1]||p.axes[0]==p.axes[2]||p.axes[1]==p.axes[2])return p;
        int invert=-1;
        if(!(in>>p.steering.minimum>>p.steering.center>>p.steering.maximum>>invert
            >>p.gas.released>>p.gas.pressed>>p.brake.released>>p.brake.pressed)||
            (invert!=0&&invert!=1))return p;
        for(double v:{p.steering.minimum,p.steering.center,p.steering.maximum,
                      p.gas.released,p.gas.pressed,p.brake.released,p.brake.pressed})
            if(!std::isfinite(v)||v< -65536||v>65536)return p;
        p.steering.invert=invert!=0;
        std::uint32_t used=0;
        for(int& b:p.buttons){
            if(!(in>>b)||b< -1||b>31)return p;
            if(b>=0){const auto bit=std::uint32_t(1)<<b;if(used&bit)return p;used|=bit;}
        }
        bool deadzone_seen=false,saturation_seen=false,steering_saturation_seen=false,response_seen=false;
        in>>std::ws;
        while(!in.eof()){
            std::string option;
            if(!(in>>option))return p;
            if(option=="deadzone"&&!deadzone_seen){
                if(!(in>>p.steering.deadzone>>p.gas.deadzone>>p.brake.deadzone))return p;
                deadzone_seen=true;
            }else if(option=="pedal_saturation"&&!saturation_seen){
                if(!(in>>p.gas.saturation>>p.brake.saturation))return p;
                saturation_seen=true;
            }else if(option=="steering_saturation"&&!steering_saturation_seen){
                if(!(in>>p.steering.left_saturation>>p.steering.right_saturation))return p;
                steering_saturation_seen=true;
            }else if(option=="response_curve"&&!response_seen){
                if(!(in>>p.steering.response>>p.gas.response>>p.brake.response))return p;
                response_seen=true;
            }else if(option=="pedals_release_rearm"&&!p.pedals_release_rearm){
                p.pedals_release_rearm=true;
            }else if(option=="steering_center_rearm"&&!p.steering_center_rearm){
                p.steering_center_rearm=true;
            }else if(option=="paddle_release_rearm"&&!p.paddle_release_rearm){
                p.paddle_release_rearm=true;
            }else if(option=="shifter_neutral_rearm"&&!p.shifter_neutral_rearm){
                p.shifter_neutral_rearm=true;
            }else if(option=="hpattern_release_neutral"&&!p.hpattern_release_neutral){
                // Four distinct gear switches only. Mixing a release-neutral
                // selector with paddles or another neutral source is ambiguous.
                if(p.buttons[0]>=0||p.buttons[5]>=0||p.buttons[6]>=0)return p;
                for(unsigned g=1;g<=4;++g)if(p.buttons[g]<0)return p;
                p.hpattern_release_neutral=true;
            }else return p;
            in>>std::ws;
        }
        // The interlock requires a complete physical H-pattern, either
        // four switches with release-neutral or five exclusive switches.
        // Partial selectors and mixed paddles cannot establish neutral.
        if(p.shifter_neutral_rearm&&!p.hpattern_release_neutral){
            if(p.buttons[5]>=0||p.buttons[6]>=0)return p;
            for(unsigned g=0;g<=4;++g)if(p.buttons[g]<0)return p;
        }
        if(p.paddle_release_rearm&&p.buttons[5]<0&&p.buttons[6]<0)return p;
        DaytonaCabinetInput check;
        if(!MapDaytonaWheel({0,0,0,0,true},p.steering,p.gas,p.brake,check))return p;
        p.mode=SelectedWheelMode::Explicit;return p;
    }
    static SelectedWheelProfile Read(const std::filesystem::path& path){
        SelectedWheelProfile invalid;invalid.mode=SelectedWheelMode::Invalid;
        return DaytonaReadInputProfile(path,std::move(invalid));
    }
};
// Software input admission only. Never implies a physical actuator state.
enum class DaytonaWheelAdmission { Waiting, Live, InvalidProfile, DeviceLost, Paused,
    ProviderClosed, Reset, Finished, SampleExpired, GearExpired, PollRejected,
    CapabilityChanged, MappingRejected, RearmRequired, JournalOverflow };
enum DaytonaWheelRearmBit : unsigned {
    DaytonaRearmPaddles=1,DaytonaRearmSteering=2,DaytonaRearmGas=4,
    DaytonaRearmBrake=8,DaytonaRearmShifter=16
};
inline const char* DaytonaWheelAdmissionLabel(DaytonaWheelAdmission state) noexcept {
    switch(state){
    case DaytonaWheelAdmission::Live:return "LIVE";
    case DaytonaWheelAdmission::InvalidProfile:return "INVALID_PROFILE";
    case DaytonaWheelAdmission::DeviceLost:return "DEVICE_LOST";
    case DaytonaWheelAdmission::Paused:return "PAUSED";
    case DaytonaWheelAdmission::ProviderClosed:return "PROVIDER_CLOSED";
    case DaytonaWheelAdmission::Reset:return "RESET";
    case DaytonaWheelAdmission::Finished:return "FINISHED";
    case DaytonaWheelAdmission::SampleExpired:return "SAMPLE_EXPIRED";
    case DaytonaWheelAdmission::GearExpired:return "GEAR_EXPIRED";
    case DaytonaWheelAdmission::PollRejected:return "POLL_REJECTED";
    case DaytonaWheelAdmission::CapabilityChanged:return "CAPABILITY_CHANGED";
    case DaytonaWheelAdmission::MappingRejected:return "MAPPING_REJECTED";
    case DaytonaWheelAdmission::RearmRequired:return "REARM_REQUIRED";
    case DaytonaWheelAdmission::JournalOverflow:return "JOURNAL_OVERFLOW";
    default:return "WAITING";
    }
}
struct SelectedWheelSample {
    SelectedWheelMode mode=SelectedWheelMode::Native;
    bool fresh=false,gear_override=false;
    DaytonaCabinetInput cabinet{};
    std::uint8_t gear_bits=0;
    std::uint64_t generation=0; // increments at live-to-lost and explicit reset boundaries
    DaytonaWheelAdmission admission=DaytonaWheelAdmission::Waiting;
    unsigned rearm_mask=0; // configured conditions not satisfied by the latest admitted poll
    std::uint64_t board_poll=0; // only an exact, admitted, bound DirectInput observation
    std::int32_t board_normalized=0;
};
// Drive CPU MSM6253 channel 0 uses the same calibrated cabinet scale as
// the main game. This is a sensor input, not a motor-direction mapping.
// A stale/invalid selected device must never fall back to a second wheel.
template<class NativeSteer>
std::uint8_t DaytonaDriveSteering(const SelectedWheelSample& sample,NativeSteer native){
    if(sample.mode==SelectedWheelMode::Native)return native();
    if(sample.mode!=SelectedWheelMode::Explicit||!sample.fresh||
       sample.admission!=DaytonaWheelAdmission::Live)return 0x80;
    return sample.cabinet.steering;
}
// Preserve transitions between MAME gearbox reads. This is a bounded
// chronological journal, not a second DirectInput owner or force producer.
struct SelectedWheelGearBatch {
    static constexpr std::size_t Capacity=32;
    SelectedWheelSample sample{};
    std::array<std::uint8_t,Capacity> transitions{};
    std::size_t count=0;
};
inline std::uint8_t StepSelectedDaytonaGear(const SelectedWheelGearBatch& batch,std::uint8_t native_buttons,
    std::uint8_t current,std::uint8_t& previous,std::uint64_t& generation) noexcept {
    const auto& selected=batch.sample;
    if(selected.mode!=SelectedWheelMode::Native){
        if(generation!=selected.generation){
            generation=selected.generation;current=0;previous=0x60;
        }
        if(!selected.fresh){previous=0x60;return 0;}
        if(selected.gear_override){
            for(std::size_t i=0;i<batch.count&&i<batch.transitions.size();++i)
                current=DaytonaGearStep(batch.transitions[i],current,previous);
            // A held button does not repeat, but a direct selector remains
            // authoritative on subsequent reads.
            return DaytonaGearStep(selected.gear_bits,current,previous);
        }
    }
    return DaytonaGearStep(native_buttons,current,previous);
}
// The native provider exposes eight normalized axes (zero for unavailable
// slots) and the first 32 digital buttons. Gameplay and probe admission
// must agree on malformed actual poll payloads.
inline bool DaytonaValidWheelPollPayload(const std::array<std::int32_t,8>& axes,
    std::uint8_t available,std::uint32_t buttons,unsigned count) noexcept {
    if(count>32)return false;
    const auto mask=count==32?~std::uint32_t(0):(std::uint32_t(1)<<count)-1;
    if(buttons&~mask)return false;
    for(unsigned a=0;a<axes.size();++a){
        if(available&(1u<<a)){if(axes[a]< -65536||axes[a]>65536)return false;}
        else if(axes[a]!=0)return false;
    }
    return true;
}
// One emulation owner, no cross-thread reads. A pin event alone is not a
// motor command: reset and DDR changes can emit unrelated port callbacks.
// Bind only one eight-bit latch, its actual MSB-first readback, and the
// nested same-tick $46 write / pin echo. Transport is passive, never torque.
class DaytonaDriveCycle {
    friend class SelectedWheelState;
    using Clock=std::chrono::steady_clock;
    Clock::time_point at_{};
    std::uint64_t generation_=0;
    std::int64_t seconds_=0,atto_=0;
    unsigned sensor_=0,bits_=0,serial_=0,raw_=0;
    std::uint64_t poll_=0;
    enum class Phase { Empty, Latched, Written, Echoed };
    Phase phase_=Phase::Empty;
public:
    void Abort()noexcept {*this={};}
    void Latch(const SelectedWheelSample& s,Clock::time_point now=Clock::now())noexcept {
        *this={};
        if(s.mode!=SelectedWheelMode::Explicit||!s.fresh||s.admission!=DaytonaWheelAdmission::Live||
           s.cabinet.steering<32||s.cabinet.steering>224)return;
        poll_=s.board_poll;at_=now;generation_=s.generation;sensor_=s.cabinet.steering;phase_=Phase::Latched;
    }
    void Serial(unsigned value)noexcept {
        if(phase_!=Phase::Latched||bits_>=8||value>255){phase_=Phase::Empty;return;}
        serial_=2*serial_+(value&1);++bits_;
    }
    void Write(unsigned value,std::int64_t seconds,std::int64_t atto)noexcept {
        if(phase_!=Phase::Latched||bits_!=8||serial_!=sensor_||value>255||
           seconds<0||atto<0||atto>=1000000000000000000LL){phase_=Phase::Empty;return;}
        raw_=value;seconds_=seconds;atto_=atto;phase_=Phase::Written;
    }
    void Output(unsigned value,std::int64_t seconds,std::int64_t atto)noexcept {
        phase_=phase_==Phase::Written&&value==raw_&&seconds_==seconds&&atto_==atto
            ? Phase::Echoed : Phase::Empty;
    }
};
inline DaytonaDriveCycle& CurrentDaytonaDriveCycle(){
    static thread_local DaytonaDriveCycle cycle;return cycle;
}
// Not an actuator lease. A caller observes a recent raw pin only if the
// original selected device subsequently completed another valid poll.
struct DaytonaDrivePreview {
    using Clock=std::chrono::steady_clock;
    std::uint64_t sequence=0,generation=0;
    int axis=-1;
    unsigned raw=0,sensor=0;
    Clock::time_point observed{},deadline{};
};
// Bench-only interface for a separately verified per-device decoder.
// Raw board bytes, steering inversion, and game command bytes do NOT
// establish the sign or magnitude of a physical constant-force effect.
// No decoder, device creation, or hardware arming is provided here.
struct DaytonaDecodedEffect {
    std::uint64_t sequence=0,generation=0;
    int axis=-1;
    unsigned raw=0;
    int nominal=0; // signed, DirectInput nominal units (not N m)
    bool validated=false;
};
struct DaytonaEffectPlan {
    int nominal=0,axis=-1;
    unsigned duration_us=0; // zero means no start; never send an infinite effect
    bool stop=false;
};
class DaytonaForceEnvelope {
    using Clock=DaytonaDrivePreview::Clock;
    bool armed_=false,active_=false,decoded_=false;
    unsigned raw_=0,sensor_=0;
    int nominal_=0;
    std::uint64_t sequence_=0,generation_=0;
    int axis_=-1;
    Clock::time_point last_{},until_{},seen_{},lease_{};
    static bool Fresh(const DaytonaDrivePreview& p,Clock::time_point now)noexcept {
        return p.sequence&&p.axis>=0&&p.axis<8&&p.raw<=255&&p.sensor>=32&&p.sensor<=224&&
               p.observed<=now&&now<p.deadline&&
               p.observed<=Clock::time_point::max()-std::chrono::milliseconds(40)&&
               p.deadline<=p.observed+std::chrono::milliseconds(40);
    }
public:
    bool Armed()const noexcept{return armed_;}
    DaytonaEffectPlan Stop()noexcept {
        armed_=false;active_=false;return {0,-1,0,true};
    }
    // Arm on an idle baseline, never start from a pre-existing level.
    bool Arm(const DaytonaDrivePreview& p,int actuator,Clock::time_point now)noexcept {
        if(armed_||!Fresh(p,now)||actuator!=p.axis)return false;
        armed_=true;axis_=actuator;generation_=p.generation;sequence_=p.sequence;
        last_=now;seen_=p.observed;lease_=p.deadline;raw_=p.raw;sensor_=p.sensor;decoded_=false;return true;
    }
    // The consumer must stop on rejection/loss and send a *finite*
    // device-side duration even when a watchdog runs. No silent restarts.
    DaytonaEffectPlan Tick(const DaytonaDrivePreview& p,const DaytonaDecodedEffect& d,
                           bool focused,Clock::time_point now)noexcept {
        if(!armed_||!focused||!Fresh(p,now)||p.axis!=axis_||p.generation!=generation_||
           now<last_||now>=lease_||p.observed<seen_||p.sequence<sequence_||(active_&&now>=until_)||
           !d.validated||d.sequence!=p.sequence||d.generation!=generation_||
           d.axis!=axis_||d.raw!=p.raw||d.nominal< -10000||d.nominal>10000)return Stop();
        last_=now;
        if(p.sequence==sequence_){
            if(p.observed!=seen_||p.deadline!=lease_||p.raw!=raw_||p.sensor!=sensor_||
               (decoded_&&d.nominal!=nominal_))return Stop();
            return {}; // no restart/extension
        }
        lease_=p.deadline;raw_=p.raw;sensor_=p.sensor;nominal_=d.nominal;decoded_=true;
        sequence_=p.sequence;seen_=p.observed;
        const auto remaining=std::chrono::duration_cast<std::chrono::microseconds>(p.deadline-now);
        if(remaining.count()<1)return Stop();
        if(!d.nominal){active_=false;return {0,axis_,0,true};}
        const auto duration=std::min(remaining,std::chrono::microseconds(20000));
        active_=true;until_=now+duration;
        return {std::clamp(d.nominal,-1000,1000),axis_,static_cast<unsigned>(duration.count()),false};
    }
};
// Summary of one continuous generation. Only a later accepted poll may
// confirm a complete ADC0 latch -> eight D0 reads -> W46/O46 transaction.
// A path observation is not wheel direction, game response or torque.
struct DaytonaBoardEvidence {
    const char* status="UNBOUND";
    int axis=-1;
    std::uint64_t generation=0,count=0,center=0;
    unsigned minimum=0,maximum=0;
    std::int32_t low_raw=0,high_raw=0;
};
class SelectedWheelState {
public:
    using Clock=std::chrono::steady_clock;
    using AdmissionClock=std::function<Clock::time_point()>;
private:
    DaytonaDrivePreview pending_drive_{},observed_drive_{};
    std::uint64_t drive_sequence_=0;
    const SelectedWheelProfile profile_;
    std::mutex mutex_;
    SelectedWheelSample sample_;
    Clock::time_point last_{};
    std::uint64_t generation_=0;
    std::uint8_t last_available_=0;
    unsigned last_button_count_=0;
    bool suspended_=false,finished_=false,provider_available_=true;
    bool paddle_conflict_=false;
    // Only a selected, query-confirmed absolute axis can contribute proof.
    // This pointer is compared for equality only, never dereferenced or logged.
    const void* board_owner_=nullptr;
    bool board_bound_=false,board_rejected_=false;
    std::uint64_t poll_serial_=0;
    struct BoardObservation {
        std::uint64_t poll=0;
        std::int32_t normalized=0;
        unsigned serial=0;
        Clock::time_point started{};
    } waiting_{};
    DaytonaBoardEvidence coverage_{};
    Clock::time_point proof_start_{},proof_completed_{};
    // A continuing stream of live polls while parked is not evidence
    // of continuing steering movement. Age each band independently.
    std::array<Clock::time_point,3> band_{};
    void DropProof()noexcept {
        waiting_={};coverage_={};proof_start_={};proof_completed_={};band_={};
    }
    void ConfirmProof(Clock::time_point now)noexcept{
        const auto w=waiting_;waiting_={};
        if(!w.poll)return;
        // Never bridge a stale period, even when the regular game input
        // remains admitted under its separate, longer compatibility lease.
        if(coverage_.count&&(now<proof_completed_||now>=proof_start_+std::chrono::milliseconds(40)))DropProof();
        auto& c=coverage_;
        if(!c.count||w.serial<c.minimum){c.minimum=w.serial;c.low_raw=w.normalized;}
        if(!c.count||w.serial>c.maximum){c.maximum=w.serial;c.high_raw=w.normalized;}
        if(w.serial<=120)band_[0]=w.started;
        if(w.serial>=126&&w.serial<=130){++c.center;band_[1]=w.started;}
        if(w.serial>=136)band_[2]=w.started;
        ++c.count;c.generation=generation_;proof_start_=w.started;proof_completed_=now;
    }

    Clock::time_point admission_floor_=Clock::time_point::min();
    Clock::time_point revocation_floor_=Clock::time_point::min();
    bool revoked_=false;
    std::array<std::uint8_t,SelectedWheelGearBatch::Capacity> gear_transitions_{};
    std::size_t gear_count_=0;
    Clock::time_point gear_first_{};
    DaytonaWheelAdmission LifecycleAdmission()const noexcept {
        if(finished_)return DaytonaWheelAdmission::Finished;
        if(!provider_available_)return DaytonaWheelAdmission::ProviderClosed;
        if(suspended_)return DaytonaWheelAdmission::Paused;
        return DaytonaWheelAdmission::Waiting;
    }
    void Clear(DaytonaWheelAdmission reason=DaytonaWheelAdmission::Waiting,unsigned mask=0)noexcept {
        pending_drive_={};observed_drive_={};DropProof();
        // A resume/reset/reacquire does not imply provider availability.
        const auto lifecycle=LifecycleAdmission();
        if(lifecycle!=DaytonaWheelAdmission::Waiting){reason=lifecycle;mask=0;}
        if(sample_.fresh)++generation_;
        paddle_conflict_=false;
        sample_={profile_.mode,false,profile_.GearOverride(),{},0,generation_,reason,mask};last_={};gear_count_=0;gear_first_={};
    }
    // Revocation timestamps survive Clear(): a poll started before a loss,
    // expired read or reset must not restore input after that boundary.
    void RevokeAt(Clock::time_point now,DaytonaWheelAdmission reason,unsigned mask=0)noexcept {
        admission_floor_=std::max(admission_floor_,now);
        revocation_floor_=std::max(revocation_floor_,now);revoked_=true;Clear(reason,mask);
    }
    bool SampleExpired(Clock::time_point now)const noexcept {
        return sample_.fresh&&(now<last_||now-last_>std::chrono::milliseconds(250));
    }
    bool GearExpired(Clock::time_point now)const noexcept {
        return gear_count_&&(now<gear_first_||now-gear_first_>std::chrono::milliseconds(250));
    }
    void Expire(Clock::time_point now)noexcept{
        if(SampleExpired(now))RevokeAt(now,DaytonaWheelAdmission::SampleExpired);
    }
    // Fresh analog polls must not keep an unconsumed old gear journal alive.
    void ExpireGear(Clock::time_point now)noexcept {
        if(GearExpired(now))RevokeAt(now,DaytonaWheelAdmission::GearExpired);
    }
    // Debugger reads must see fail-closed values without revoking the
    // actual provider sample or consuming its journal.
    SelectedWheelSample PreviewExpired(Clock::time_point now)const noexcept {
        return {profile_.mode,false,profile_.GearOverride(),{},0,generation_+(sample_.fresh?1u:0u),
            SampleExpired(now)?DaytonaWheelAdmission::SampleExpired:DaytonaWheelAdmission::GearExpired,0};
    }
public:
    explicit SelectedWheelState(SelectedWheelProfile profile={}):profile_(std::move(profile)){Clear();}
    std::string_view SelectedId()const noexcept {
        return profile_.mode==SelectedWheelMode::Explicit?std::string_view(profile_.id):std::string_view{};
    }
    bool Matches(std::string_view id)const noexcept {
        return profile_.mode==SelectedWheelMode::Explicit&&id==profile_.id;
    }
    bool BindBoardAudit(std::string_view id,const void* owner,int axis,unsigned offset,bool verified){
        if(!Matches(id))return false;
        std::lock_guard<std::mutex> lock(mutex_);
        DropProof();
        if(board_bound_||board_rejected_||!owner||!verified||axis<0||axis>7||
           axis!=profile_.axes[0]||offset!=4u*unsigned(axis)){
            board_rejected_=true;board_owner_=nullptr;return false;
        }
        board_bound_=true;board_owner_=owner;return true;
    }
    DaytonaBoardEvidence BoardAudit(Clock::time_point now=Clock::time_point::min()){
        std::lock_guard<std::mutex> lock(mutex_);
        if(now==Clock::time_point::min())now=Clock::now();
        auto c=coverage_;c.axis=profile_.mode==SelectedWheelMode::Explicit?profile_.axes[0]:-1;
        if(board_rejected_)c.status="BINDING_REJECTED";
        else if(!board_bound_)c.status="UNBOUND";
        else if(!c.count)c.status="NO_MATCH";
        else if(!sample_.fresh||c.generation!=generation_||now<proof_completed_||now<admission_floor_||
                now>=proof_start_+std::chrono::milliseconds(40)||GearExpired(now))c.status="STALE";
        else if(c.minimum==c.maximum)c.status="FIXED";
        else if(c.count>=3&&c.minimum<=120&&c.maximum>=136&&c.center&&c.low_raw!=c.high_raw){
            const auto recent=[now](Clock::time_point start){
                return start<=Clock::time_point::max()-std::chrono::seconds(3)&&
                       now>=start&&now<start+std::chrono::seconds(3);
            };
            c.status=std::all_of(band_.begin(),band_.end(),recent)?"BOTH_SIDES":"STALE_SWEEP";
        }
        else c.status="PARTIAL";
        return c;
    }
    void ReportBoardAudit(){
        if(profile_.mode!=SelectedWheelMode::Explicit||!DaytonaPathEnv("DAYTONAVR_WHEEL_PROBE"))return;
        const auto c=BoardAudit();
        std::fprintf(stderr,"DaytonaVR board ADC: status=%s axis=%d generation=%llu confirmed=%llu min=%u max=%u center=%llu min_norm=%d max_norm=%d; serial input only; output=OFF\n",
            c.status,c.axis,static_cast<unsigned long long>(c.generation),static_cast<unsigned long long>(c.count),
            c.minimum,c.maximum,static_cast<unsigned long long>(c.center),int(c.low_raw),int(c.high_raw));
    }
    // The sensor lease starts at the provider's ORIGINAL poll, not at the
    // later board echo or the next poll. No older record survives an error.
    bool OfferDriveCycle(DaytonaDriveCycle& cycle,Clock::time_point now=Clock::time_point::min()){
        const auto c=cycle;cycle={};
        if(profile_.mode!=SelectedWheelMode::Explicit)return false;
        std::lock_guard<std::mutex> lock(mutex_);
        if(now==Clock::time_point::min())now=Clock::now();
        pending_drive_={};
        if(c.phase_!=DaytonaDriveCycle::Phase::Echoed||!sample_.fresh||
           sample_.admission!=DaytonaWheelAdmission::Live||generation_!=c.generation_||
           last_>c.at_||c.at_>now||
           sample_.cabinet.steering!=c.sensor_||drive_sequence_==~std::uint64_t(0)||
           last_>Clock::time_point::max()-std::chrono::milliseconds(40)||
           now>=last_+std::chrono::milliseconds(40)||GearExpired(now)){
            observed_drive_={};DropProof();return false;
        }
        // A poll may have landed between ReadCabinet and the latch. Equal
        // steering bytes/timestamps do not by themselves identify that poll.
        if(c.poll_&&c.poll_==sample_.board_poll&&board_owner_&&!board_rejected_)
            waiting_={c.poll_,sample_.board_normalized,c.serial_,last_};
        else DropProof();
        pending_drive_={++drive_sequence_,generation_,profile_.axes[0],c.raw_,c.sensor_,
                        now,last_+std::chrono::milliseconds(40)};
        return true;
    }
    DaytonaDrivePreview DrivePreview(std::string_view id,Clock::time_point now=Clock::time_point::min()){
        if(!Matches(id))return {};
        std::lock_guard<std::mutex> lock(mutex_);
        if(now==Clock::time_point::min())now=Clock::now();
        if(!sample_.fresh||!observed_drive_.sequence||generation_!=observed_drive_.generation||
           now<admission_floor_||now<observed_drive_.observed||now>=observed_drive_.deadline||
           SampleExpired(now)||GearExpired(now))return {};
        return observed_drive_;
    }
    // The existing provider may query the immutable selected steering slot
    // for the exact device only. This is input mapping, not motor discovery.
    int SelectedSteeringAxis(std::string_view id)const noexcept {
        return Matches(id)&&profile_.axes[0]>=0&&profile_.axes[0]<8?profile_.axes[0]:-1;
    }
    void Lost(std::string_view id,Clock::time_point now=Clock::time_point::min()){
        if(!Matches(id))return;
        std::lock_guard<std::mutex> lock(mutex_);
        if(finished_)return;
        if(now==Clock::time_point::min())now=Clock::now();
        if(now<admission_floor_)return;
        RevokeAt(now,DaytonaWheelAdmission::DeviceLost);
    }
    // Failed provider polls carry their original start as well as completion.
    // A delayed failure must not revoke a newer completed sample or reset.
    void LostFromPoll(std::string_view id,Clock::time_point started,Clock::time_point finished,
        const AdmissionClock& clock={}){
        if(!Matches(id))return;
        std::lock_guard<std::mutex> lock(mutex_);
        if(finished_||suspended_||!provider_available_||started<admission_floor_||(revoked_&&started<=revocation_floor_))return;
        const auto admitted=clock?clock():finished;
        RevokeAt(std::max({started,finished,admitted}),DaytonaWheelAdmission::DeviceLost);
    }
    // MAME pause/resume runs on the emulation owner. Polls during pause
    // must not publish or accumulate shifts for subsequent gameplay.
    void SetSuspended(bool suspended,Clock::time_point now=Clock::time_point::min()){
        if(profile_.mode!=SelectedWheelMode::Explicit)return;
        std::lock_guard<std::mutex> lock(mutex_);
        if(finished_||suspended_==suspended)return;
        // Sample the actual notifier boundary while holding the same lock
        // as publication. A poll that began during lock contention must
        // not enter gameplay after a pause/resume transition.
        if(now==Clock::time_point::min())now=Clock::now();
        suspended_=suspended;RevokeAt(now,suspended?DaytonaWheelAdmission::Paused:DaytonaWheelAdmission::Waiting);
    }
    // DirectInput module ownership is separate from machine pause.
    // Neither an in-flight poll nor resume may revive a closed provider.
    void SetProviderAvailable(bool available,Clock::time_point now=Clock::time_point::min()){
        if(profile_.mode!=SelectedWheelMode::Explicit)return;
        std::lock_guard<std::mutex> lock(mutex_);
        if(finished_||provider_available_==available)return;
        if(now==Clock::time_point::min())now=Clock::now();
        provider_available_=available;RevokeAt(now,available?DaytonaWheelAdmission::Waiting:DaytonaWheelAdmission::ProviderClosed);
    }
    // The standalone process owns one Daytona machine. Exit is terminal,
    // unlike pause; a late resume/poll must never re-arm selected controls.
    void Finish(){
        if(profile_.mode!=SelectedWheelMode::Explicit)return;
        std::lock_guard<std::mutex> lock(mutex_);
        if(finished_)return;
        finished_=true;suspended_=true;RevokeAt(Clock::now(),DaytonaWheelAdmission::Finished);
    }
private:
    bool PublishLocked(const std::array<std::int32_t,8>& axes,std::uint8_t available,
                       std::uint32_t buttons,unsigned button_count,Clock::time_point now){
        // Reject samples timestamped before the latest pause/resume boundary,
        // even if their producer was delayed while waiting for this mutex.
        if(finished_||suspended_||!provider_available_||now<admission_floor_)return false;
        // Keep a monotonic floor even after invalid samples or loss. Older
        // callbacks must not revoke a newer valid sample either.
        admission_floor_=now;
        for(int a:profile_.axes)if(!(available&(1u<<a))||axes[a]< -65536||axes[a]>65536){Clear(DaytonaWheelAdmission::MappingRejected);return false;}
        const auto count=std::min(button_count,32u);
        if(sample_.fresh&&(now-last_>std::chrono::milliseconds(250)||
            available!=last_available_||count!=last_button_count_))Clear();
        ExpireGear(now);
        SelectedWheelSample next{profile_.mode,true,profile_.GearOverride(),{},0,generation_,DaytonaWheelAdmission::Live,0};
        for(unsigned i=0;i<profile_.buttons.size();++i){
            const auto b=profile_.buttons[i];if(b<0)continue;
            if(static_cast<unsigned>(b)>=button_count){Clear(DaytonaWheelAdmission::MappingRejected);return false;}
            if(buttons&(std::uint32_t(1)<<b))next.gear_bits|=std::uint8_t(1u<<i);
        }
        // Explicit selected switches are physical observations, not an
        // ordered preference list. Conflicting direct positions select neutral.
        // Preserve paddle levels so a paddle held across the conflict cannot
        // create a false rising edge when the switches become unambiguous.
        const auto direct=std::uint8_t(next.gear_bits&0x1f);
        if((direct&&(direct&(direct-1)))||
           ((profile_.hpattern_release_neutral||profile_.shifter_neutral_rearm)&&!direct))
            next.gear_bits=std::uint8_t((next.gear_bits&0x60)|1);
        const DaytonaWheelSample raw{double(axes[profile_.axes[0]]),double(axes[profile_.axes[1]]),
             double(axes[profile_.axes[2]]),0,true};
        if(!MapDaytonaWheel(raw,profile_.steering,profile_.gas,profile_.brake,next.cabinet)){
            Clear(DaytonaWheelAdmission::MappingRejected);return false;
        }
        // In explicit rearm modes, startup and every revocation require
        // one new joint observation of the configured cabinet-safe values.
        // Steering center is the original mapped ADC 0x80 (including
        // the chosen deadzone/rounding), not a guessed wheel angle.
        // No gear transition or throttle can enter while blocked.
        // Use the original direct switch bits, not the conflict-to-neutral
        // mapping: multiple asserted switches or a gap on a five-switch
        // selector are never proof of neutral. Once admitted, a physical
        // selector gap commands safe neutral rather than retaining a gear.
        if(!sample_.fresh){
            // A response curve must not turn a non-neutral legacy input
            // into a false release/center observation (or vice versa).
            auto linear=next.cabinet;
            if((profile_.steering_center_rearm||profile_.pedals_release_rearm)&&
               (profile_.steering.response!=1||profile_.gas.response!=1||profile_.brake.response!=1)&&
               !MapDaytonaWheel(raw,profile_.steering,profile_.gas,profile_.brake,linear,false)){
                Clear(DaytonaWheelAdmission::MappingRejected);return false;
            }
            unsigned mask=0;
            if(profile_.paddle_release_rearm&&(next.gear_bits&0x60))mask|=DaytonaRearmPaddles;
            if(profile_.steering_center_rearm&&(next.cabinet.steering!=0x80||linear.steering!=0x80))mask|=DaytonaRearmSteering;
            if(profile_.pedals_release_rearm&&(next.cabinet.gas!=0x20||linear.gas!=0x20))mask|=DaytonaRearmGas;
            if(profile_.pedals_release_rearm&&(next.cabinet.brake!=0x20||linear.brake!=0x20))mask|=DaytonaRearmBrake;
            if(profile_.shifter_neutral_rearm&&direct!=(profile_.hpattern_release_neutral?0u:1u))mask|=DaytonaRearmShifter;
            if(mask){Clear(DaytonaWheelAdmission::RearmRequired,mask);return false;}
        }
        // A simultaneous physical paddle assertion is ambiguous. With the
        // opt-in release interlock, suppress paddle levels until a subsequent
        // poll observes both released. In a mixed direct/paddle mapping,
        // an assertion while a direct selector is active is likewise
        // suppressed until all mapped paddles release. A selector gap
        // cannot turn that previously suppressed assertion into a shift.
        // Analog and direct gear controls remain live.
        if(profile_.paddle_release_rearm){
            const auto paddles=next.gear_bits&0x60;
            if(paddles==0x60||(paddles&&direct))paddle_conflict_=true;
            else if(!paddles)paddle_conflict_=false;
            if(paddle_conflict_)next.gear_bits&=0x1f;
        }
        if(next.gear_override&&(!sample_.fresh||next.gear_bits!=sample_.gear_bits)){
            // Overflow means the ordering is no longer trustworthy. Fail
            // closed for the entire sample and re-arm on the next generation.
            if(gear_count_==gear_transitions_.size()){Clear(DaytonaWheelAdmission::JournalOverflow);return false;}
            if(!gear_count_)gear_first_=now;
            gear_transitions_[gear_count_++]=next.gear_bits;
        }
        sample_=next;last_=now;last_available_=available;last_button_count_=count;return true;
    }
public:
    bool Publish(std::string_view id,const std::array<std::int32_t,8>& axes,std::uint8_t available,
                 std::uint32_t buttons,unsigned button_count,Clock::time_point now=Clock::now()){
        if(!Matches(id))return false;
        std::lock_guard<std::mutex> lock(mutex_);
        return PublishLocked(axes,available,buttons,button_count,now);
    }
    // Production reads take their clock sample under the same mutex as the
    // provider publication. A timestamp captured before lock contention can
    // otherwise precede a newer valid poll and falsely revoke that input.
    // Explicit timestamps remain available for deterministic fixtures.
    SelectedWheelSample ReadCabinet(bool commit,Clock::time_point now=Clock::time_point::min()){
        if(profile_.mode!=SelectedWheelMode::Explicit)return {profile_.mode,false,profile_.GearOverride(),{},0,0,profile_.mode==SelectedWheelMode::Invalid?DaytonaWheelAdmission::InvalidProfile:DaytonaWheelAdmission::Waiting,0};
        std::lock_guard<std::mutex> lock(mutex_);
        if(now==Clock::time_point::min())now=Clock::now();
        if(!commit)return SampleExpired(now)||GearExpired(now)?PreviewExpired(now):sample_;
        // Analog and gear reads share the same admission boundary. An
        // expired gear journal must not leave accelerator/steering live.
        Expire(now);ExpireGear(now);
        return sample_;
    }
    // Diagnostic reader on the XR owner: never wait for the provider,
    // revoke a generation, renew freshness, or consume a gearbox journal.
    // Contention is explicitly unobserved rather than cached as live.
    using CabinetPreviewVisitor=void (*)(void*,const SelectedWheelSample&,Clock::time_point);
    bool TryPreviewCabinet(SelectedWheelSample& out,Clock::time_point now=Clock::time_point::min(),
                           Clock::duration* remaining=nullptr,
                           CabinetPreviewVisitor visit=nullptr,void* context=nullptr){
        out={};if(remaining)*remaining=Clock::duration::zero();
        if(profile_.mode!=SelectedWheelMode::Explicit){
            out=ReadCabinet(false,now);
            // Native and invalid bindings do not provide selected ADC
            // state, but both must observe the independent owner lifecycle.
            if(visit){
                if(now==Clock::time_point::min())now=Clock::now();
                visit(context,out,now);
            }
            return true;
        }
        std::unique_lock<std::mutex> lock(mutex_,std::try_to_lock);
        if(!lock.owns_lock())return false;
        if(now==Clock::time_point::min())now=Clock::now();
        out=SampleExpired(now)||GearExpired(now)?PreviewExpired(now):sample_;
        if(remaining&&out.fresh){
            const auto age=gear_count_?std::max(now-last_,now-gear_first_):now-last_;
            *remaining=std::chrono::duration_cast<Clock::duration>(std::chrono::milliseconds(250))-age;
        }
        // Optional read-only companion evidence is sampled while the same
        // selected generation remains locked. Visitor must never block or
        // reenter selected state; gear evidence only uses try_lock.
        if(visit)visit(context,out,now);
        return true;
    }
    SelectedWheelSample Read(Clock::time_point now=Clock::time_point::min()){
        return ReadCabinet(true,now);
    }
    // ADC reads never consume the journal. Debugger reads may inspect it,
    // but only a normal emulated gearbox read commits consumption.
    SelectedWheelGearBatch ReadGear(bool consume=true,Clock::time_point now=Clock::time_point::min()){
        SelectedWheelGearBatch batch;
        if(profile_.mode!=SelectedWheelMode::Explicit){batch.sample=Read(now);return batch;}
        std::lock_guard<std::mutex> lock(mutex_);
        if(now==Clock::time_point::min())now=Clock::now();
        if(!consume&&(SampleExpired(now)||GearExpired(now))){
            batch.sample=PreviewExpired(now);return batch;
        }
        Expire(now);
        ExpireGear(now);
        batch.sample=sample_;batch.transitions=gear_transitions_;batch.count=gear_count_;
        if(consume){gear_count_=0;gear_first_={};}
        return batch;
    }
    // Reset/postload revokes the complete selected input, not merely its
    // journal: old steering/pedal levels and held selectors must not enter
    // the restored machine before a new provider poll.
    void ResetGear(Clock::time_point now=Clock::time_point::min()){
        if(profile_.mode!=SelectedWheelMode::Explicit)return;
        std::lock_guard<std::mutex> lock(mutex_);
        if(finished_)return;
        if(now==Clock::time_point::min())now=Clock::now();
        // A machine reset/postload is a new cabinet boundary even when
        // the provider was already neutral. A restored gearbox can contain
        // a nonzero saved gear with the last consumed loss generation.
        if(!sample_.fresh)++generation_;
        RevokeAt(now,DaytonaWheelAdmission::Reset);
    }
    static bool PollTimely(Clock::time_point started,Clock::time_point finished) noexcept {
        return finished>=started&&finished-started<=std::chrono::milliseconds(250);
    }
    // Actual DirectInput caller passes both ends of the synchronous poll.
    // A blocked provider must never enqueue an expired paddle transition.
    bool PublishFromPoll(std::string_view id,const std::array<std::int32_t,8>& axes,
                         std::uint8_t available,std::uint32_t buttons,unsigned button_count,
                         Clock::time_point started,Clock::time_point finished,
                         const AdmissionClock& clock={},const void* provider=nullptr){
        if(!Matches(id))return false;
        std::lock_guard<std::mutex> lock(mutex_);
        // Equal clock ticks cannot establish that a poll began after loss,
        // reset, pause or expiry. Reject that ambiguous in-flight poll; a
        // strictly later poll may re-arm. Do not let obsolete failures clear
        // a newer generation either. Admission and publication are atomic.
        if(finished_||suspended_||!provider_available_||started<admission_floor_||(revoked_&&started<=revocation_floor_))return false;
        // Include the time spent waiting for the state lock in admission.
        // The native caller supplies the real clock; explicit fixtures may
        // use the provider completion or an injected deterministic clock.
        const auto admitted=clock?clock():finished;
        const auto boundary=std::max({started,finished,admitted});
        if(!PollTimely(started,finished)||admitted<finished||!PollTimely(started,admitted)||
           !DaytonaValidWheelPollPayload(axes,available,buttons,button_count)){
            RevokeAt(boundary,DaytonaWheelAdmission::PollRejected);
            return false;
        }
        // A pending shift or analog sample can expire while DirectInput
        // is blocked even when this poll itself is timely. Fence the
        // completion instead of hiding the intervening expiry.
        // An unconsumed journal already expired at poll start is also a
        // loss boundary. Do not silently discard its ordered edges and
        // admit a replacement gear level in the same provider callback.
        // A clean analog-only gap may still re-arm on a fresh poll.
        // A capability change is a new device boundary even with the same ID.
        // Do not publish its first sample or discard pending shifts and rearm
        // in one callback. Require a strictly later poll, including any
        // configured physical release/center/neutral checks.
        const bool capability_changed=sample_.fresh&&
            (available!=last_available_||button_count!=last_button_count_);
        if(capability_changed||GearExpired(admitted)||
           (SampleExpired(admitted)&&!SampleExpired(started))){
            RevokeAt(boundary,capability_changed?DaytonaWheelAdmission::CapabilityChanged:
                GearExpired(admitted)?DaytonaWheelAdmission::GearExpired:DaytonaWheelAdmission::SampleExpired);
            return false;
        }
        // A malformed capability/sample or overflowing gear journal also
        // revokes the production poll at its completion boundary. Do not
        // allow another overlapping or equal-tick poll to restore it.
        if(!PublishLocked(axes,available,buttons,button_count,started)){
            RevokeAt(boundary,sample_.admission,sample_.rearm_mask);return false;
        }
        // Keep sample/journal age anchored at poll start, but fence any
        // subsequent callback against the completed locked admission interval.
        // A delayed overlapping poll cannot replace a newer sample or
        // revoke it with a stale failure.
        admission_floor_=admitted;
        if(board_owner_&&provider!=board_owner_){
            board_rejected_=true;board_owner_=nullptr;DropProof();
        }
        if(board_owner_&&poll_serial_!=~std::uint64_t(0)){
            sample_.board_poll=++poll_serial_;
            sample_.board_normalized=axes[profile_.axes[0]];
        }else DropProof();
        if(pending_drive_.sequence){
            if(pending_drive_.generation==generation_&&started>=pending_drive_.observed&&
               admitted<pending_drive_.deadline){
                observed_drive_=pending_drive_;
                ConfirmProof(admitted);
            }else{observed_drive_={};DropProof();}
            pending_drive_={};
        }
        return true;
    }
};
// One non-owning view for this single MAME poll. Carry the actual provider
// instance through the original selected poll API, not a global "current"
// owner; a second device with the same text identity is not interchangeable.
struct DaytonaSelectedPollSource {
    SelectedWheelState& state;
    const void* provider;
    bool Matches(std::string_view id)const {return state.Matches(id);}
    bool PublishFromPoll(std::string_view id,const std::array<std::int32_t,8>& axes,
                         std::uint8_t available,std::uint32_t buttons,unsigned button_count,
                         SelectedWheelState::Clock::time_point start,SelectedWheelState::Clock::time_point finish,
                         const SelectedWheelState::AdmissionClock& clock)const {
        return state.PublishFromPoll(id,axes,available,buttons,button_count,start,finish,clock,provider);
    }
};
// Emulation-owner observation only: never log debugger peeks or every ADC
// callback. Bound the count per thread/process even with intermittent input.
// Captured values are software state, not measured physical force.
class DaytonaWheelAdmissionJournal {
    bool seen_=false;
    unsigned count_=0;
    DaytonaWheelAdmission state_=DaytonaWheelAdmission::Waiting;
    unsigned mask_=0;
    std::uint64_t generation_=0;
public:
    bool Observe(const SelectedWheelSample& s) noexcept {
        if(s.mode==SelectedWheelMode::Native||count_>=256)return false;
        if(seen_&&state_==s.admission&&mask_==s.rearm_mask&&generation_==s.generation)return false;
        seen_=true;state_=s.admission;mask_=s.rearm_mask;generation_=s.generation;++count_;
        return true;
    }
    unsigned Count()const noexcept{return count_;}
};
inline void RecordDaytonaWheelAdmission(const SelectedWheelSample& sample){
    static thread_local DaytonaWheelAdmissionJournal journal;
    if(!journal.Observe(sample))return;
    std::fprintf(stderr,"DaytonaVR wheel admission: seq=%u generation=%llu status=%s rearm_mask=%u\n",
        journal.Count(),static_cast<unsigned long long>(sample.generation),
        DaytonaWheelAdmissionLabel(sample.admission),sample.rearm_mask);
    if(journal.Count()==256)std::fprintf(stderr,"DaytonaVR wheel admission limit: 256\n");
}
// Read-only calibration of an explicitly selected existing DirectInput device.
// Records native normalized axes, capability bits and first 32 buttons. No
// device acquisition, force effects or automatic assignment of axis semantics.
enum class DaytonaWheelProbeTerminal { InvalidIdentity, OpenFailed, NoLiveSamples, Sealed, RowLimit, ClockRewind, WriteFailed };
struct DaytonaWheelProbeReport {
    DaytonaWheelProbeTerminal status=DaytonaWheelProbeTerminal::NoLiveSamples;
    unsigned rows=0,live_rows=0;
};
inline const char* DaytonaWheelProbeTerminalLabel(DaytonaWheelProbeTerminal s) noexcept {
    switch(s){
    case DaytonaWheelProbeTerminal::InvalidIdentity:return "INVALID_IDENTITY";
    case DaytonaWheelProbeTerminal::OpenFailed:return "OPEN_FAILED";
    case DaytonaWheelProbeTerminal::NoLiveSamples:return "NO_LIVE_SAMPLES";
    case DaytonaWheelProbeTerminal::Sealed:return "SEALED";
    case DaytonaWheelProbeTerminal::RowLimit:return "ROW_LIMIT";
    case DaytonaWheelProbeTerminal::ClockRewind:return "CLOCK_REWIND";
    case DaytonaWheelProbeTerminal::WriteFailed:return "WRITE_FAILED";
    }
    return "UNKNOWN";
}
class DaytonaWheelProbe {
public:
    using Clock=std::chrono::steady_clock;
    static bool ValidId(std::string_view id) noexcept {
        return DaytonaValidWheelId(id);
    }
private:
    std::FILE* file_;
    const std::string id_;
    std::mutex mutex_;
    std::array<std::int32_t,8> axes_{};
    std::uint8_t available_=0;
    std::uint32_t buttons_=0;
    unsigned button_count_=0,count_=0,live_count_=0;
    Clock::time_point origin_{},observed_{},written_{},sample_started_{};
    Clock::time_point lifecycle_floor_=Clock::time_point::min();
    Clock::time_point poll_admission_floor_=Clock::time_point::min();
    bool seen_=false,live_=false,stopped_=false,finished_=false,suspended_=false,provider_available_=true;
    // Preserve the final genuine analog observation that was coalesced by
    // the 50 ms cadence. It belongs only to the current live segment.
    bool pending_=false;
    std::array<std::int32_t,8> pending_axes_{};
    Clock::time_point pending_at_{};
    DaytonaWheelProbeTerminal failure_=DaytonaWheelProbeTerminal::NoLiveSamples;
    bool Fail(DaytonaWheelProbeTerminal reason) noexcept {stopped_=true;failure_=reason;return false;}
    // Caller holds mutex_. Keep one reserved slot for an actual loss row
    // when flushing at a boundary; do not erase that boundary to keep a sample.
    bool FlushPending(bool reserve_loss) noexcept {
        if(!pending_)return true;
        pending_=false;
        if(!live_||count_>=8192u-(reserve_loss?1u:0u))return true;
        const auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(pending_at_-origin_).count();
        if(std::fprintf(file_,"%u\t%lld\tS\t%u\t%u\t%u",
            count_+1,static_cast<long long>(ms),unsigned(available_),button_count_,
            static_cast<unsigned>(buttons_))<0)return Fail(DaytonaWheelProbeTerminal::WriteFailed);
        for(const auto axis:pending_axes_)if(std::fprintf(file_,"\t%d",static_cast<int>(axis))<0)
            return Fail(DaytonaWheelProbeTerminal::WriteFailed);
        if(std::fputc('\n',file_)==EOF||std::fflush(file_)!=0)
            return Fail(DaytonaWheelProbeTerminal::WriteFailed);
        ++count_;++live_count_;written_=pending_at_;axes_=pending_axes_;
        return true;
    }
    // Caller holds mutex_; lifecycle boundaries and poll admission share it.
    bool RecordLocked(bool live,const std::array<std::int32_t,8>& axes,std::uint8_t available,
                std::uint32_t buttons,unsigned button_count,Clock::time_point now,
                bool from_poll=false,Clock::time_point started={}){
        if(finished_||stopped_||count_>=8192)return false;
        // The provider may reacquire inside the same poll. Do not restore
        // calibration evidence from a poll that began before a loss or
        // newer observation. Do not poison the trace on a stale callback.
        if(from_poll&&seen_&&(started<observed_||(!live_&&started==observed_)))return false;
        if(seen_&&now<observed_)return Fail(DaytonaWheelProbeTerminal::ClockRewind);
        if(!seen_)origin_=now;
        const auto sample_start=from_poll?started:now;
        // Match the selected gameplay sample's age origin, not the prior
        // completion time. If a timely poll crosses the old sample deadline,
        // record only loss; a strictly later poll must re-establish evidence.
        if(from_poll&&seen_&&live_&&live&&
           sample_start-sample_started_<=std::chrono::milliseconds(250)&&
           now-sample_started_>std::chrono::milliseconds(250))
            return RecordLocked(false,{},0,0,0,now);
        // A capability change during the actual DirectInput poll is a loss
        // boundary in SelectedWheelState too. Do not let that same callback
        // become the first calibration observation of the new device shape.
        // A subsequent strictly later poll must prove it. The explicit
        // fixture/preview publication keeps its original segmentation.
        const bool changed=seen_&&live_&&live&&
            (available!=available_||button_count!=button_count_);
        if(from_poll&&changed)
            return RecordLocked(false,{},0,0,0,now);
        const bool gap=seen_&&live_&&live&&(sample_start-sample_started_>std::chrono::milliseconds(250)||
            now-observed_>std::chrono::milliseconds(250)||changed);
        // Flush only a previously admitted observation, at its original
        // provider completion timestamp, before an actual/detected loss.
        if((gap||!live)&&!FlushPending(true))return false;
        seen_=true;observed_=now;
        if(live)sample_started_=sample_start;
        if(gap){
            // A stopped provider or changed capability set may not emit Lost.
            // Never combine calibration samples across that boundary.
            const auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(now-origin_).count();
            if(std::fprintf(file_,"%u\t%lld\tL\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\n",count_+1,static_cast<long long>(ms))<0||
               std::fflush(file_)!=0){return Fail(DaytonaWheelProbeTerminal::WriteFailed);}
            ++count_;live_=false;written_=now;
            if(count_>=8192)return false;
        }
        if(count_&&live==live_){
            if(!live)return true;
            const bool digital_change=available!=available_||buttons!=buttons_||button_count!=button_count_;
            // Preserve the last admitted analog observation under the OLD
            // button levels before recording an actual digital transition.
            // Reserve a row for that edge when the capture is nearly full.
            // Without this, a fast paddle/gear edge can erase the final
            // pedal/steering observation of the preceding button state.
            if(digital_change&&!FlushPending(true))return false;
            // A stationary wheel or held pedal is still a real poll. Keep
            // a bounded 200 ms heartbeat so the trace distinguishes a held
            // position from an unobserved interval. No timer-generated rows.
            // Preserve the original completion timestamp and digital state.
            if(!digital_change&&axes==axes_){
                pending_=false;
                if(now-written_<std::chrono::milliseconds(200)){
                    // Keep a genuine native held-position endpoint once
                    // the normal 50 ms cadence elapsed. A digital edge,
                    // loss or Finish can seal it at its poll timestamp;
                    // a subsequent heartbeat supersedes it. Never invent
                    // a row for time elapsed without a completed poll.
                    if(from_poll&&now-written_>=std::chrono::milliseconds(50)){
                        pending_=true;pending_axes_=axes;pending_at_=now;
                    }
                    return true;
                }
            }
            // A later analog change after a long held interval must not
            // erase a genuine native observation of the preceding position.
            // Only seal a held endpoint if BOTH intervals allow normal
            // cadence; never add a timer-generated row or burst of jitter.
            if(from_poll&&!digital_change&&pending_&&pending_axes_==axes_&&axes!=axes_&&
               now-written_>=std::chrono::milliseconds(200)&&
               now-pending_at_>=std::chrono::milliseconds(50)){
                if(!FlushPending(true))return false;
            }
            // Fast paddle/gear edges must not be lost to analog sampling cadence.
            if(!digital_change&&now-written_<std::chrono::milliseconds(50)){
                pending_=true;pending_axes_=axes;pending_at_=now;return true;
            }
        }
        // A newer emitted sample supersedes the coalesced observation.
        pending_=false;
        if(!count_&&std::fprintf(file_,"M2WHEELPROBE1\t%s\n",id_.c_str())<0){return Fail(DaytonaWheelProbeTerminal::WriteFailed);}
        const auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(now-origin_).count();
        if(std::fprintf(file_,"%u\t%lld\t%c\t%u\t%u\t%u",
             count_+1,static_cast<long long>(ms),live?'S':'L',unsigned(available),
             button_count,static_cast<unsigned>(buttons))<0){return Fail(DaytonaWheelProbeTerminal::WriteFailed);}
        for(const auto axis:axes)if(std::fprintf(file_,"\t%d",static_cast<int>(axis))<0){
            return Fail(DaytonaWheelProbeTerminal::WriteFailed);
        }
        if(std::fputc('\n',file_)==EOF||std::fflush(file_)!=0){return Fail(DaytonaWheelProbeTerminal::WriteFailed);}
        ++count_;if(live)++live_count_;written_=now;live_=live;axes_=axes;available_=available;
        buttons_=buttons;button_count_=button_count;return true;
    }
    bool Record(bool live,const std::array<std::int32_t,8>& axes,std::uint8_t available,
                std::uint32_t buttons,unsigned button_count,Clock::time_point now,
                bool from_poll=false,Clock::time_point started={},
                const SelectedWheelState::AdmissionClock& clock={}){
        std::lock_guard<std::mutex> lock(mutex_);
        // Native reset/reacquire uses Lost without an explicit timestamp.
        // Sample the boundary under the probe lock, just like gameplay.
        // A callback waiting behind a newer observation must not poison the
        // entire calibration trace as an artificial clock rewind.
        if(now==Clock::time_point::min()&&!from_poll)now=Clock::now();
        if(suspended_||!provider_available_||(from_poll?started:now)<=lifecycle_floor_)return false;
        if(from_poll&&clock){
            if(finished_||stopped_||started<poll_admission_floor_||
               (seen_&&(started<observed_||(!live_&&started==observed_))))return false;
            const auto admitted=clock();
            const bool crossed=seen_&&live_&&started>=sample_started_&&
                started-sample_started_<=std::chrono::milliseconds(250)&&
                admitted-sample_started_>std::chrono::milliseconds(250);
            // Preserve the actual provider timestamp on successful evidence.
            // A delayed admission records only loss at the real boundary.
            const bool capability_changed=seen_&&live_&&live&&
                (available!=available_||button_count!=button_count_);
            if(!live||admitted<now||!SelectedWheelState::PollTimely(started,admitted)||crossed||capability_changed){
                const auto boundary=std::max({started,now,admitted});
                lifecycle_floor_=std::max(lifecycle_floor_,boundary);
                return RecordLocked(false,{},0,0,0,boundary,true,started);
            }
            // The trace timestamp remains provider completion, but even an
            // unchanged/sampled-out observation fences overlapping callbacks
            // against the actual locked admission, like gameplay input.
            poll_admission_floor_=admitted;
        }
        return RecordLocked(live,axes,available,buttons,button_count,now,from_poll,started);
    }
    void BoundaryLocked(Clock::time_point now){
        lifecycle_floor_=std::max(lifecycle_floor_,now);
        // Do not fabricate a pre-device observation on initial machine reset.
        // Existing live data must be separated before the next fresh sample.
        if(seen_&&live_)RecordLocked(false,{},0,0,0,std::max(now,observed_));
    }
public:
    DaytonaWheelProbe(std::FILE* file,std::string id):file_(file),id_(std::move(id)){}
    void SetSuspended(bool suspended,Clock::time_point now=Clock::time_point::min()){
        std::lock_guard<std::mutex> lock(mutex_);
        if(!file_||finished_||stopped_||suspended_==suspended)return;
        if(now==Clock::time_point::min())now=Clock::now();
        suspended_=suspended;BoundaryLocked(now);
    }
    void ResetBoundary(Clock::time_point now=Clock::time_point::min()){
        std::lock_guard<std::mutex> lock(mutex_);
        if(!file_||finished_||stopped_)return;
        if(now==Clock::time_point::min())now=Clock::now();
        BoundaryLocked(now);
    }
    // Provider teardown is a real segment boundary, not a fabricated
    // initial loss row or a substitute for the emulation pause state.
    void SetProviderAvailable(bool available,Clock::time_point now=Clock::time_point::min()){
        std::lock_guard<std::mutex> lock(mutex_);
        if(!file_||finished_||stopped_||provider_available_==available)return;
        if(now==Clock::time_point::min())now=Clock::now();
        provider_available_=available;BoundaryLocked(now);
    }
    // Actual emulation exit seals the producer under the same lock as polls.
    // Counts describe successfully flushed TSV rows, not hardware acceptance.
    // File ownership stays with the caller; no late poll can append after this.
    bool Finish(DaytonaWheelProbeReport& report){
        std::lock_guard<std::mutex> lock(mutex_);
        if(finished_)return false;
        // Production exit normally calls SetSuspended first; standalone
        // Finish also retains the last admitted live observation, if any.
        if(file_&&!stopped_&&live_)FlushPending(false);
        finished_=true;
        report.rows=count_;report.live_rows=live_count_;
        report.status=!ValidId(id_)?DaytonaWheelProbeTerminal::InvalidIdentity:
            !file_?DaytonaWheelProbeTerminal::OpenFailed:
            stopped_?failure_:
            count_>=8192?DaytonaWheelProbeTerminal::RowLimit:
            live_count_?DaytonaWheelProbeTerminal::Sealed:DaytonaWheelProbeTerminal::NoLiveSamples;
        return true;
    }
    bool Matches(std::string_view id)const noexcept{return file_&&ValidId(id_)&&id==id_;}
    bool Publish(std::string_view id,const std::array<std::int32_t,8>& axes,std::uint8_t available,
                 std::uint32_t buttons,unsigned button_count,Clock::time_point now=Clock::now()){
        if(!Matches(id))return false;
        for(auto axis:axes)if(axis< -65536||axis>65536)return Lost(id,now);
        const unsigned count=button_count<32?button_count:32;
        const auto mask=count==32?~std::uint32_t(0):(std::uint32_t(1)<<count)-1;
        return Record(true,axes,available,buttons&mask,count,now);
    }
    bool PublishFromPoll(std::string_view id,const std::array<std::int32_t,8>& axes,
                 std::uint8_t available,std::uint32_t buttons,unsigned button_count,
                 Clock::time_point started,Clock::time_point finished,
                 const SelectedWheelState::AdmissionClock& clock={}){
        if(!Matches(id))return false;
        const bool valid=SelectedWheelState::PollTimely(started,finished)&&
            DaytonaValidWheelPollPayload(axes,available,buttons,button_count);
        if(!valid)return Record(false,{},0,0,0,std::max(started,finished),true,started,clock);
        return Record(true,axes,available,buttons,button_count,finished,true,started,clock);
    }
    bool LostFromPoll(std::string_view id,Clock::time_point started,Clock::time_point finished,
        const SelectedWheelState::AdmissionClock& clock={}){
        return Matches(id)&&Record(false,{},0,0,0,std::max(started,finished),true,started,clock);
    }
    bool Lost(std::string_view id,Clock::time_point now=Clock::time_point::min()){
        return Matches(id)&&Record(false,{},0,0,0,now);
    }
};
// ASCII evidence transports the original UTF-8 identity bytes across
// Windows console code pages and PowerShell native-output decoding.
// It is not a hash, normalization, or a second device identity.
inline std::string DaytonaWheelIdHex(std::string_view id){
    if(!DaytonaWheelProbe::ValidId(id))return {};
    constexpr char digits[]="0123456789abcdef";
    std::string hex;hex.reserve(id.size()*2);
    for(unsigned char b:id){hex.push_back(digits[b>>4]);hex.push_back(digits[b&15]);}
    return hex;
}
// The Windows CRT narrow environment can replace non-ACP characters.
// Convert the original UTF-16 identity without locale or replacement bytes.
template<class Char> inline std::string DaytonaUtf16ProbeId(const Char* raw){
    static_assert(sizeof(Char)==2,"UTF-16 code units required");
    if(!raw)return {};
    std::string result;
    for(std::size_t i=0;raw[i];++i){
        std::uint32_t cp=static_cast<std::uint16_t>(raw[i]);
        if(cp>=0xd800&&cp<=0xdbff){
            const auto low=static_cast<std::uint16_t>(raw[i+1]);
            if(low<0xdc00||low>0xdfff)return {};
            ++i;cp=0x10000+((cp-0xd800)<<10)+(low-0xdc00);
        }else if(cp>=0xdc00&&cp<=0xdfff)return {};
        if(cp<32||cp==127)return {};
        auto byte=[&](std::uint32_t b){result.push_back(static_cast<char>(b));};
        if(cp<0x80)byte(cp);
        else if(cp<0x800){byte(0xc0|(cp>>6));byte(0x80|(cp&63));}
        else if(cp<0x10000){byte(0xe0|(cp>>12));byte(0x80|((cp>>6)&63));byte(0x80|(cp&63));}
        else{byte(0xf0|(cp>>18));byte(0x80|((cp>>12)&63));byte(0x80|((cp>>6)&63));byte(0x80|(cp&63));}
        if(result.size()>1024)return {};
    }
    return result;
}
// An explicit probe ID always wins, including an invalid one (fail closed).
// Otherwise an explicitly requested trace may use the exact selected profile
// bytes, avoiding a second device owner or narrow environment-ID roundtrip.
inline std::string ResolveDaytonaWheelProbeId(const char* explicit_id,std::string_view selected_id){
    const std::string_view id=explicit_id?std::string_view(explicit_id):selected_id;
    return DaytonaWheelProbe::ValidId(id)?std::string(id):std::string{};
}
inline SelectedWheelState& SelectedDaytonaWheel();
inline DaytonaWheelProbe& DaytonaWheelProbeState(){
    struct Sink {
        std::string id;
        std::FILE* file;
        DaytonaWheelProbe probe;
        static std::string ReadId(){
            const auto* trace=DaytonaPathEnv("DAYTONAVR_WHEEL_PROBE");
            if(!trace||!*trace)return {};
            // Reuse the immutable gameplay profile identity. Reopening the
            // profile here could select a different device after an edit.
            const auto selected_id=SelectedDaytonaWheel().SelectedId();
#ifdef _WIN32
            if(const auto* raw=DaytonaPathEnv("DAYTONAVR_WHEEL_PROBE_ID")){
                const auto id=DaytonaUtf16ProbeId(raw);
                return ResolveDaytonaWheelProbeId(id.c_str(),selected_id);
            }
            return ResolveDaytonaWheelProbeId(nullptr,selected_id);
#else
            return ResolveDaytonaWheelProbeId(std::getenv("DAYTONAVR_WHEEL_PROBE_ID"),selected_id);
#endif
        }
        static std::FILE* Open(std::string_view id){
            return DaytonaWheelProbe::ValidId(id)?DaytonaOpenTrace("DAYTONAVR_WHEEL_PROBE"):nullptr;
        }
        Sink():id(ReadId()),file(Open(id)),probe(file,id){}
        ~Sink(){if(file)std::fclose(file);}
    };
    static Sink sink;return sink.probe;
}
inline void FinishDaytonaWheelProbe(){
    const auto* trace=DaytonaPathEnv("DAYTONAVR_WHEEL_PROBE");
    if(!trace||!*trace)return;
    DaytonaWheelProbeReport report;
    if(DaytonaWheelProbeState().Finish(report))
        std::cerr<<"DaytonaVR wheel probe terminal: status="<<DaytonaWheelProbeTerminalLabel(report.status)
                 <<" rows="<<report.rows<<" live_rows="<<report.live_rows
                 <<"; raw input only; physical FFB UNTESTED\n";
}
inline SelectedWheelState& SelectedDaytonaWheel(){
    static SelectedWheelState state([]{
        const auto* path=DaytonaPathEnv("DAYTONAVR_WHEEL_PROFILE");
        if(!path)return SelectedWheelProfile{};
        auto p=SelectedWheelProfile::Read(std::filesystem::path(path));
        if(p.mode==SelectedWheelMode::Invalid)
            std::cerr<<"DAYTONAVR_WHEEL_PROFILE invalid; selected wheel input disabled\n";
        else
            DaytonaLogResponseProfile(true,p.steering,p.gas,p.brake);
        return p;
    }());
    return state;
}
}
