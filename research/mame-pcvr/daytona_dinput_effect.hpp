// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "daytona_selected_wheel.hpp"
#include <memory>
namespace model2vr_mame {
// Until both the board protocol and the selected actuator polarity have
// independent provenance, the shipping decoder admits NO rows.
struct DaytonaUnqualifiedForce {
    bool Eligible(std::string_view,int)const noexcept{return false;}
    bool Decode(const DaytonaDrivePreview&,int&)const noexcept{return false;}
};
// Single selected-device owner only. No auto-arm at startup or on recovery.
// Port must outlive this controller. Device calls never run under the
// selected-state lock. Periodic Pump is supplemented by finite device time.
template<typename Port,typename Decoder=DaytonaUnqualifiedForce>
class DaytonaEffectOwner {
    SelectedWheelState& input_;
    Port& io_;
    const Decoder decode_;
    DaytonaForceEnvelope guard_;
    bool opened_=false,fault_=false;
    bool Fail(){Disable();return false;}
    bool Valid(const DaytonaDrivePreview& p,int& value)const{
        return p.sequence&&input_.SelectedSteeringAxis(io_.Identity())==p.axis&&
               decode_.Eligible(io_.Identity(),p.axis)&&decode_.Decode(p,value)&&
               value>=-10000&&value<=10000;
    }
public:
    DaytonaEffectOwner(SelectedWheelState& input,Port& io,Decoder decode={}):
        input_(input),io_(io),decode_(std::move(decode)){}
    DaytonaEffectOwner(const DaytonaEffectOwner&)=delete;
    DaytonaEffectOwner& operator=(const DaytonaEffectOwner&)=delete;
    ~DaytonaEffectOwner(){Disable();}
    bool Enabled()const noexcept{return opened_&&guard_.Armed()&&!fault_;}
    bool Faulted()const noexcept{return fault_;}
    bool Disable(){
        guard_.Stop();
        if(opened_){
            opened_=false;
            const bool stopped=io_.Stop();
            const bool closed=io_.Close(); // cleanup even on device loss
            if(!stopped||!closed)fault_=true;
        }
        return !fault_;
    }
    bool Enable(bool deliberate,bool focused){
        if(!deliberate||!focused||opened_||fault_)return Fail();
        auto p=input_.DrivePreview(io_.Identity(),io_.Now());
        int baseline=0;
        if(!Valid(p,baseline)||baseline!=0)return false;
        if(!io_.Open(p.axis))return false;
        opened_=true;
        if(!io_.Healthy())return Fail();
        const auto now=io_.Now();
        const auto current=input_.DrivePreview(io_.Identity(),now);
        if(current.sequence!=p.sequence||current.generation!=p.generation||
           !guard_.Arm(current,p.axis,now))return Fail();
        return true;
    }
    bool Pump(bool focused){
        if(!Enabled())return false;
        if(!focused||!io_.Healthy())return Fail();
        const auto p=input_.DrivePreview(io_.Identity(),io_.Now());
        int level=0;
        if(!Valid(p,level))return Fail();
        const auto command=guard_.Tick(p,{p.sequence,p.generation,p.axis,p.raw,level,true},true,io_.Now());
        if(!guard_.Armed())return Fail();
        if(command.stop){
            if(!io_.Stop()){fault_=true;return Fail();}
            return true;
        }
        if(!command.duration_us)return true; // duplicate, no renewal
        const auto now=io_.Now();
        const auto current=input_.DrivePreview(io_.Identity(),now);
        if(current.sequence!=p.sequence||current.generation!=p.generation||
           now<p.observed||now>=p.deadline)return Fail();
        const auto remaining=std::chrono::duration_cast<std::chrono::microseconds>(p.deadline-now).count();
        if(remaining<1||!io_.Start(command.nominal,std::min(command.duration_us,static_cast<unsigned>(remaining))))return Fail();
        // A blocking driver might complete after loss, pause or a deadline.
        const auto after=io_.Now();
        const auto check=input_.DrivePreview(io_.Identity(),after);
        if(after<now||after-now>=std::chrono::microseconds(command.duration_us)||
           check.generation!=p.generation||check.sequence!=p.sequence||!io_.Healthy())return Fail();
        return true;
    }
};
}


#ifdef _WIN32
#ifndef DIRECTINPUT_VERSION
#define DIRECTINPUT_VERSION 0x0800
#endif
#include <windows.h>
#include <dinput.h>
namespace model2vr_mame {
struct DaytonaForeground {
    bool operator()(HWND window)const noexcept {
        DWORD process=0;
        return window&&window!=GetDesktopWindow()&&IsWindow(window)&&GetAncestor(window,GA_ROOT)==window&&
            GetWindowThreadProcessId(window,&process)!=0&&process==GetCurrentProcessId()&&
            IsWindowVisible(window)&&!IsIconic(window)&&GetForegroundWindow()==window;
    }
};
// Only for the existing provider before its first Acquire, never a second
// device or a mode takeover. The stock MAME desktop/nonexclusive path is
// deliberately ineligible. Callers must replace the window on recreation.
template<class Device,class Decoder=DaytonaUnqualifiedForce,class Focus=DaytonaForeground>
bool DaytonaConfigureSelectedExclusive(Device& device,const GUID& instance,HWND window,const SelectedWheelState& state,
    std::string_view id,bool deliberate,const Decoder& decoder={},Focus focused={}){
    const int axis=state.SelectedSteeringAxis(id);
    DIDEVICEINSTANCE info{};info.dwSize=sizeof(info);
    const GUID invalid{};
    return deliberate&&axis>=0&&decoder.Eligible(id,axis)&&!IsEqualGUID(instance,invalid)&&
        device.GetDeviceInfo(&info)==DI_OK&&IsEqualGUID(info.guidInstance,instance)&&focused(window)&&
        device.SetCooperativeLevel(window,DISCL_FOREGROUND|DISCL_EXCLUSIVE)==DI_OK;
}
// Device and its MAME identity are borrowed from the selected owner. The
// owner must disable/close BEFORE reset, Unacquire, device or HWND release.
// Never change global gain, autocenter, stop unrelated effects, or Acquire.
template<class Device=IDirectInputDevice8,class Effect=IDirectInputEffect,class Focus=DaytonaForeground>
class DaytonaDInputConstantPort {
    Device& device_;
    const std::string id_;
    const GUID instance_;
    const HWND window_;
    Focus focused_;
    Effect* effect_=nullptr;
    DWORD offset_=0;
    bool DeviceReady()const{
        if(!focused_(window_))return false;
        DWORD flags=0;
        constexpr DWORD reject=DIGFFS_DEVICELOST|DIGFFS_ACTUATORSOFF|DIGFFS_PAUSED|
            DIGFFS_POWEROFF|DIGFFS_SAFETYSWITCHOFF|DIGFFS_USERFFSWITCHOFF;
        // GetForceFeedbackState requires acquisition in exclusive mode.
        return device_.GetForceFeedbackState(&flags)==DI_OK&&!(flags&reject)&&
               (flags&DIGFFS_ACTUATORSON)!=0;
    }
    static DIEFFECT Params(DWORD& axis,LONG& direction,DICONSTANTFORCE& magnitude,DWORD duration){
        DIEFFECT p{};
        p.dwSize=sizeof(p);p.dwFlags=DIEFF_CARTESIAN|DIEFF_OBJECTOFFSETS;
        p.dwDuration=duration;p.dwGain=DI_FFNOMINALMAX;p.dwTriggerButton=DIEB_NOTRIGGER;
        p.cAxes=1;p.rgdwAxes=&axis;p.rglDirection=&direction;
        p.cbTypeSpecificParams=sizeof(magnitude);p.lpvTypeSpecificParams=&magnitude;
        return p;
    }
public:
    DaytonaDInputConstantPort(Device& device,std::string_view id,const GUID& guid,HWND hwnd,Focus focus={}):
        device_(device),id_(id),instance_(guid),window_(hwnd),focused_(focus){}
    DaytonaDInputConstantPort(const DaytonaDInputConstantPort&)=delete;
    DaytonaDInputConstantPort& operator=(const DaytonaDInputConstantPort&)=delete;
    ~DaytonaDInputConstantPort(){if(effect_){Stop();Close();}}
    std::string_view Identity()const noexcept{return id_;}
    auto Now()const noexcept{return DaytonaDrivePreview::Clock::now();}
    bool Healthy()const{return effect_&&DeviceReady();}
    bool Open(int axis){
        if(effect_||axis<0||axis>7||!DaytonaValidWheelId(id_)||!DeviceReady())return false;
        DIDEVICEINSTANCE info{};info.dwSize=sizeof(info);
        const GUID invalid{};
        if(IsEqualGUID(instance_,invalid)||device_.GetDeviceInfo(&info)!=DI_OK||
           !IsEqualGUID(info.guidInstance,instance_))return false;
        DIDEVCAPS caps{};caps.dwSize=sizeof(caps);
        if(device_.GetCapabilities(&caps)!=DI_OK||!(caps.dwFlags&DIDC_FORCEFEEDBACK))return false;
        const DWORD slots[]={DIJOFS_X,DIJOFS_Y,DIJOFS_Z,DIJOFS_RX,DIJOFS_RY,DIJOFS_RZ,
                             DIJOFS_SLIDER(0),DIJOFS_SLIDER(1)};
        offset_=slots[axis];
        DIDEVICEOBJECTINSTANCE object{};object.dwSize=sizeof(object);
        if(device_.GetObjectInfo(&object,offset_,DIPH_BYOFFSET)!=DI_OK||object.dwOfs!=offset_||
           !(object.dwFlags&DIDOI_FFACTUATOR)||!(object.dwType&DIDFT_AXIS))return false;
        DIEFFECTINFO effect{};effect.dwSize=sizeof(effect);
        const DWORD needed=DIEP_TYPESPECIFICPARAMS|DIEP_DURATION;
        if(device_.GetEffectInfo(&effect,GUID_ConstantForce)!=DI_OK||
           DIEFT_GETTYPE(effect.dwEffType)!=DIEFT_CONSTANTFORCE||
           ((effect.dwStaticParams|effect.dwDynamicParams)&needed)!=needed)return false;
        DIPROPDWORD center{};center.diph.dwSize=sizeof(center);
        center.diph.dwHeaderSize=sizeof(center.diph);center.diph.dwHow=DIPH_DEVICE;
        if(device_.GetProperty(DIPROP_AUTOCENTER,&center.diph)!=DI_OK||
           center.dwData!=DIPROPAUTOCENTER_OFF||!DeviceReady())return false;
        LONG direction=1;DICONSTANTFORCE zero{};
        auto p=Params(offset_,direction,zero,1000);
        // Construct an idle zero level. No start flag during creation.
        const auto created=device_.CreateEffect(GUID_ConstantForce,&p,&effect_,nullptr);
        if(created==DI_OK&&effect_)return true;
        if(effect_){effect_->Unload();effect_->Release();effect_=nullptr;}
        return false;
    }
    bool Start(int value,unsigned duration){
        if(!value||value< -1000||value>1000||!duration||duration>20000||!Healthy())return false;
        LONG direction=1;
        DICONSTANTFORCE magnitude{static_cast<LONG>(value)};
        auto p=Params(offset_,direction,magnitude,static_cast<DWORD>(duration));
        // Refuse truncation, lost acquisition and unverified download.
        return effect_->SetParameters(&p,DIEP_TYPESPECIFICPARAMS|DIEP_DURATION|DIEP_START)==DI_OK;
    }
    bool Stop(){
        if(!effect_)return true;
        const auto stopped=effect_->Stop();
        DWORD state=0;
        return (stopped==DI_OK||stopped==DI_NOEFFECT)&&
            effect_->GetEffectStatus(&state)==DI_OK&&!(state&DIEGES_PLAYING);
    }
    bool Close(){
        if(!effect_)return true;
        const auto unloaded=effect_->Unload();
        effect_->Release();effect_=nullptr;
        return unloaded==DI_OK||unloaded==DI_NOEFFECT;
    }
};

// Owned by exactly one MAME joystick. One explicit attempt per lifetime.
// No global device, background actuator command or cooperative-level change
// for an unqualified decoder. Input-only mode remains the stock default.
enum class DaytonaLeaseReason {
    Off,Unselected,Unqualified,Window,PrepareFailed,AcquireFailed,Waiting,Active,
    Timeout,InputLost,Rejected,Reset,Teardown,ReleaseFailed
};
template<class Device=IDirectInputDevice8,class Port=DaytonaDInputConstantPort<>,
         class Decoder=DaytonaUnqualifiedForce,class Focus=DaytonaForeground>
class DaytonaDInputLease {
    using Time=DaytonaDrivePreview::Clock::time_point;
    using ReasonCode=DaytonaLeaseReason;
    SelectedWheelState& state_;
    Device& device_;
    GUID guid_;
    HWND window_;
    Focus focused_;
    Decoder decoder_;
    Port port_;
    DaytonaEffectOwner<Port,Decoder> owner_;
    bool attempted_=false,exclusive_=false,failed_=false;
    ReasonCode reason_=ReasonCode::Off;
    Time last_{},deadline_{};
    std::uint64_t generation_=0;
    bool Refuse(ReasonCode why){reason_=why;return false;}
    bool Check(HWND window){
        if(!exclusive_)return !failed_;
        const auto now=port_.Now();
        if(!window||window!=window_||!focused_(window_))Release(ReasonCode::Window);
        else if(now<last_||now>=deadline_)Release(ReasonCode::Timeout);
        else{
            last_=now;
            const auto s=state_.ReadCabinet(false,now);
            if(s.admission==DaytonaWheelAdmission::Paused||s.admission==DaytonaWheelAdmission::Finished||
               s.admission==DaytonaWheelAdmission::ProviderClosed||s.admission==DaytonaWheelAdmission::DeviceLost||
               s.admission==DaytonaWheelAdmission::PollRejected||s.admission==DaytonaWheelAdmission::MappingRejected||
               (owner_.Enabled()&&(!s.fresh||s.generation!=generation_)))Release(ReasonCode::InputLost);
        }
        return !failed_;
    }
public:
    DaytonaDInputLease(SelectedWheelState& state,Device& device,std::string_view id,const GUID& guid,
                       HWND window,Focus focus={},Decoder decoder={}):
        state_(state),device_(device),guid_(guid),window_(window),focused_(focus),decoder_(decoder),
        port_(device,id,guid,window,focus),owner_(state,port_,decoder){}
    DaytonaDInputLease(const DaytonaDInputLease&)=delete;
    DaytonaDInputLease& operator=(const DaytonaDInputLease&)=delete;
    ~DaytonaDInputLease(){Release(ReasonCode::Teardown);}
    bool Exclusive()const noexcept{return exclusive_;}
    ReasonCode Reason()const noexcept{return reason_;}
    bool Prepare(bool deliberate){
        if(attempted_||failed_)return false;
        attempted_=true;
        const int axis=state_.SelectedSteeringAxis(port_.Identity());
        if(axis<0)return Refuse(ReasonCode::Unselected);
        if(!decoder_.Eligible(port_.Identity(),axis))return Refuse(ReasonCode::Unqualified);
        if(!deliberate)return Refuse(ReasonCode::Off);
        if(!window_||!focused_(window_))return Refuse(ReasonCode::Window);
        last_=port_.Now();
        if(last_>Time::max()-std::chrono::milliseconds(40))return Refuse(ReasonCode::Timeout);
        deadline_=last_+std::chrono::milliseconds(40);
        if(!DaytonaConfigureSelectedExclusive(device_,guid_,window_,state_,port_.Identity(),deliberate,
                                               decoder_,focused_))return Refuse(ReasonCode::PrepareFailed);
        exclusive_=true;
        // S_FALSE means already acquired; this owner must have performed
        // its own exclusive acquisition after the mode transition.
        if(device_.Acquire()!=DI_OK){Release(ReasonCode::AcquireFailed);return false;}
        reason_=ReasonCode::Waiting;
        const auto acquired=port_.Now();
        if(acquired<last_||acquired>=deadline_){Release(ReasonCode::Timeout);return false;}
        if(!focused_(window_)){Release(ReasonCode::Window);return false;}
        last_=acquired;
        return true;
    }
    void Release(ReasonCode why){
        if(!exclusive_)return;
        exclusive_=false;
        // Order is significant: stop and unload while the device is valid,
        // then relinquish exclusive access. Never retry an exclusive Acquire
        // automatically, even if the native poll reports input loss.
        const bool stopped=owner_.Disable();
        const auto released=device_.Unacquire();
        const bool restored=(released==DI_OK||released==S_FALSE)&&
           device_.SetCooperativeLevel(GetDesktopWindow(),DISCL_BACKGROUND|DISCL_NONEXCLUSIVE)==DI_OK;
        failed_=!stopped||!restored;
        reason_=failed_?ReasonCode::ReleaseFailed:why;
    }
    bool BeforeRetry(){Release(ReasonCode::InputLost);return !failed_;}
    bool BeforePoll(HWND window){return Check(window);}
    void AfterPoll(){
        if(!Check(window_)||!exclusive_)return;
        const auto p=state_.DrivePreview(port_.Identity(),last_);
        if(!owner_.Enabled()){
            if(!p.sequence)return; // bounded startup wait, no effect
            if(!owner_.Enable(true,true)){Release(ReasonCode::Rejected);return;}
            generation_=p.generation;
        }
        if(!p.sequence||p.generation!=generation_||!owner_.Pump(true)){
            Release(ReasonCode::Rejected);return;
        }
        deadline_=p.deadline;
        reason_=ReasonCode::Active;
    }
};


// Use the existing joystick and its existing COM object. The derived
// member is destroyed before the base releases m_device on provider exit.
// Only one selected device may own a lease, never a keyboard or a probe.
template<class Base,class Window,class Lease=DaytonaDInputLease<>>
class DaytonaSelectedJoystick final : public Base {
    std::unique_ptr<Lease> force_;
    Window window_{};
public:
    using Base::Base;
    // Existing device only, after stock format and range configuration.
    // Never open a second device, acquire, or consult force capability.
    bool AuditDaytonaInput(SelectedWheelState& state,const GUID& instance,const GUID& product){
        const int axis=state.SelectedSteeringAxis(this->id());
        if(axis<0||axis>7)return false;
        const DWORD slots[]={DIJOFS_X,DIJOFS_Y,DIJOFS_Z,DIJOFS_RX,DIJOFS_RY,DIJOFS_RZ,
                             DIJOFS_SLIDER(0),DIJOFS_SLIDER(1)};
        const GUID empty{};
        auto* device=this->m_device.Get();
        DIDEVICEINSTANCE info{};info.dwSize=sizeof(info);
        DIDEVICEOBJECTINSTANCE object{};object.dwSize=sizeof(object);
        const bool verified=device&&!IsEqualGUID(instance,empty)&&!IsEqualGUID(product,empty)&&
            device->GetDeviceInfo(&info)==DI_OK&&IsEqualGUID(info.guidInstance,instance)&&
            IsEqualGUID(info.guidProduct,product)&&
            device->GetObjectInfo(&object,slots[axis],DIPH_BYOFFSET)==DI_OK&&
            object.dwOfs==slots[axis]&&DIDFT_GETTYPE(object.dwType)==DIDFT_ABSAXIS;
        return state.BindBoardAudit(this->id(),static_cast<Base*>(this),axis,object.dwOfs,verified);
    }
    DaytonaLeaseReason BindDaytona(SelectedWheelState& state,const GUID& guid,bool deliberate){
        if(force_)return force_->Reason();
        if(!state.Matches(this->id()))return DaytonaLeaseReason::Unselected;
        force_=std::make_unique<Lease>(state,*this->m_device.Get(),this->id(),guid,window_());
        force_->Prepare(deliberate);
        return force_->Reason();
    }
    bool BeforeDaytonaRetry()const{return !force_||force_->BeforeRetry();}
    void reset()override{
        if(force_)force_->Release(DaytonaLeaseReason::Reset);
        Base::reset();
    }
    void poll(bool relative_reset)override{
        if(!force_){Base::poll(relative_reset);return;}
        if(!force_->BeforePoll(force_->Exclusive()?window_():nullptr)){
            Base::reset();return;
        }
        Base::poll(relative_reset);
        if(force_->Exclusive()&&force_->BeforePoll(window_()))force_->AfterPoll();
    }
};

}
#endif
