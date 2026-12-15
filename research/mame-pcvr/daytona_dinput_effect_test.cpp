// SPDX-License-Identifier: GPL-2.0-or-later
// No COM initialization, device enumeration or physical output.
#include "daytona_dinput_effect.hpp"
#include <cstdio>
#include <sstream>
using namespace model2vr_mame;
#define VERIFY(x) do {if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(false)
using Clock=DaytonaDrivePreview::Clock;
static auto at(int ms){return Clock::time_point{}+std::chrono::milliseconds(ms);}
struct FakePort {
    bool available=true,send_ok=true,stop_ok=true,close_ok=true;
    unsigned opens=0,sends=0,stops=0,closes=0;
    int level=0;
    Clock::time_point expires{},now{};
    std::string_view id="selected";
    std::string_view Identity()const{return id;}
    Clock::time_point Now()const{return now;}
    bool Healthy()const{return available;}
    bool Open(int axis){++opens;return axis==0;}
    bool Start(int value,unsigned us){
        ++sends;if(!send_ok||!us||us>20000||std::abs(value)>1000)return false;
        level=value;expires=now+std::chrono::microseconds(us);return true;
    }
    bool Stop(){++stops;if(!stop_ok)return false;level=0;return true;}
    bool Close(){++closes;return close_ok;}
    int Output()const{return now<expires?level:0;}
};
struct SyntheticDecoder {
    bool Eligible(std::string_view id,int slot)const{return id=="selected"&&slot==0;}
    bool Decode(const DaytonaDrivePreview& raw,int& value)const{
        // These fixture symbols are NOT a board protocol.
        if(raw.raw==0xf3)value=7000;
        else if(raw.raw==0xf1)value=-300;
        else if(raw.raw==0xf2)value=0;
        else return false;
        return true;
    }
};
static bool post(SelectedWheelState& state,int n,unsigned data){
    std::array<std::int32_t,8> axes{};
    if(!state.PublishFromPoll("selected",axes,7,0,2,at(n),at(n+1)))return false;
    DaytonaDriveCycle c;c.Latch(state.ReadCabinet(false,at(n+2)),at(n+2));
    for(int i=7;i>=0;--i)c.Serial((128>>i)&1);
    c.Write(data,1,n);c.Output(data,1,n);
    return state.OfferDriveCycle(c,at(n+3))&&
           state.PublishFromPoll("selected",axes,7,0,2,at(n+4),at(n+5));
}
#ifdef _WIN32
static int WinContract();
#endif
int main(){
    for(int fault=0;fault<17;++fault){
        std::istringstream profile("selected\n0 1 2 -60000 0 60000 0 60000 -60000 -60000 60000 -1 -1 -1 -1 -1 0 1");
        SelectedWheelState state(SelectedWheelProfile::Parse(profile));
        FakePort io;io.now=at(6);
        VERIFY(post(state,0,0xf2));
        {
            DaytonaEffectOwner<FakePort> locked(state,io);
            VERIFY(!locked.Enable(true,true)&&!io.opens&&!io.sends);
        }
        DaytonaEffectOwner<FakePort,SyntheticDecoder> owner(state,io);
        VERIFY(!owner.Pump(true)&&!owner.Enabled()&&!io.opens&&!io.sends);
        VERIFY(!owner.Enable(false,true)&&!owner.Enable(true,false)&&!io.opens);
        io.id="other";VERIFY(!owner.Enable(true,true)&&!io.opens);io.id="selected";
        VERIFY(owner.Enable(true,true)&&owner.Enabled()&&!io.Output());
        VERIFY(owner.Pump(true)&&io.sends==0);
        VERIFY(post(state,8,0xf3));io.now=at(14);
        VERIFY(owner.Pump(true)&&io.Output()==1000&&io.sends==1);
        VERIFY(owner.Pump(true)&&io.sends==1);
        VERIFY(post(state,16,0xf1));io.now=at(22);
        VERIFY(owner.Pump(true)&&io.Output()==-300);
        if(fault==0)VERIFY(owner.Disable());
        if(fault==1)state.Lost("selected",at(23));
        if(fault==2)state.SetSuspended(true,at(23));
        if(fault==3)state.SetProviderAvailable(false,at(23));
        if(fault==4)state.Finish();
        if(fault==5)io.available=false;
        if(fault==6)io.id="other";
        if(fault==7){io.now=at(42);VERIFY(!io.Output());}
        if(fault==8){VERIFY(post(state,24,0x46));io.now=at(30);}
        if(fault==9){VERIFY(post(state,24,0xf3));io.now=at(30);io.send_ok=false;}
        // fault 10: focus loss
        if(fault==11){VERIFY(post(state,24,0xf2));io.now=at(30);VERIFY(owner.Pump(true)&&!io.Output());VERIFY(owner.Disable());}
        if(fault==12){io.stop_ok=false;VERIFY(!owner.Disable()&&owner.Faulted());}
        if(fault==13){io.close_ok=false;VERIFY(!owner.Disable()&&owner.Faulted());}
        if(fault==14){state.Lost("selected",at(23));VERIFY(post(state,24,0xf3));io.now=at(30);}
        if(fault==15)io.now=at(20);
        if(fault==16){io.now=at(63);VERIFY(!io.Output());}
        if(io.now==at(22))io.now=at(23);
        VERIFY(!owner.Pump(fault!=10)&&!owner.Enabled());
        VERIFY(io.closes==1&&io.stops&&(!io.Output()||fault==12));
        io.now=at(64);io.available=true;io.id="selected";
        VERIFY(!io.Output()&&!owner.Pump(true));
        if(fault==12||fault==13)VERIFY(!owner.Enable(true,true));
    }
#ifdef _WIN32
    VERIFY(WinContract()==0);
#endif
    std::puts("PASS: default-off, raw refusal, explicit toggle, signed caps, 17 fault paths, stop/cleanup. No hardware.");
}
#ifdef _WIN32
// DirectInput ABI values from the real SDK; calls are local substitutes.
// No DirectInput8Create/EnumDevices or system actuator command in this test.
struct MockEffect {
    HRESULT response=DI_OK;
    DWORD status=0;
    int current=0;
    unsigned duration=0,stops=0,unloads=0,releases=0;
    HRESULT SetParameters(const DIEFFECT* p,DWORD mask){
        if(!p||mask!=(DIEP_TYPESPECIFICPARAMS|DIEP_DURATION|DIEP_START)||
           p->dwFlags!=(DIEFF_CARTESIAN|DIEFF_OBJECTOFFSETS)||p->cAxes!=1||
           p->dwGain!=10000||p->dwTriggerButton!=DIEB_NOTRIGGER||
           !p->rglDirection||p->rglDirection[0]!=1||!p->lpvTypeSpecificParams||
           p->cbTypeSpecificParams!=sizeof(DICONSTANTFORCE)||p->dwDuration>20000||
           !p->dwDuration)return E_FAIL;
        duration=p->dwDuration;
        current=static_cast<DICONSTANTFORCE*>(p->lpvTypeSpecificParams)->lMagnitude;
        status=DIEGES_PLAYING;return response;
    }
    HRESULT Stop(){++stops;status=0;current=0;return DI_OK;}
    HRESULT GetEffectStatus(DWORD* flags){*flags=status;return DI_OK;}
    HRESULT Unload(){++unloads;return DI_OK;}
    ULONG Release(){++releases;return 0;}
};
struct MockDInput {
    MockEffect effect{};
    GUID guid=[](){GUID g{};g.Data1=42;return g;}();
    GUID product=[](){GUID g{};g.Data1=43;return g;}();
    bool bad_info=false,bad_query=false,bad_offset=false,bad_type=false;
    unsigned creates=0;
    DWORD flags=DIGFFS_ACTUATORSON;
    DWORD coop=0,offset=0;
    bool actuator=true,constant=true,center=false,caps=true,exclusive=true;
    std::string log;
    Clock::time_point now=at(0);
    bool acquired=false,present=true,set_fail=false,restore_fail=false,acquire_fail=false,unacquire_fail=false,stop_fail=false;
    HRESULT SetCooperativeLevel(HWND,DWORD mode){
        coop=mode;
        if(mode==(DISCL_BACKGROUND|DISCL_NONEXCLUSIVE)){log+='R';return restore_fail?E_FAIL:DI_OK;}
        log+='E';return !set_fail&&mode==(DISCL_FOREGROUND|DISCL_EXCLUSIVE)?DI_OK:E_FAIL;
    }
    HRESULT Acquire(){log+='A';acquired=!acquire_fail;return acquired?DI_OK:E_FAIL;}
    HRESULT Unacquire(){log+='U';if(unacquire_fail)return E_FAIL;acquired=false;return DI_OK;}
    HRESULT GetForceFeedbackState(DWORD* state){*state=flags;return exclusive?DI_OK:E_FAIL;}
    HRESULT GetDeviceInfo(DIDEVICEINSTANCE* p){p->guidInstance=guid;p->guidProduct=product;return bad_info?E_FAIL:DI_OK;}
    HRESULT GetCapabilities(DIDEVCAPS* p){p->dwFlags=caps?DIDC_FORCEFEEDBACK:0;return DI_OK;}
    HRESULT GetObjectInfo(DIDEVICEOBJECTINSTANCE* p,DWORD o,DWORD how){
        if(how!=DIPH_BYOFFSET)return E_FAIL;
        if(bad_query)return E_FAIL;
        offset=p->dwOfs=o+(bad_offset?4:0);p->dwFlags=actuator?DIDOI_FFACTUATOR:0;p->dwType=bad_type?DIDFT_RELAXIS:DIDFT_ABSAXIS;return DI_OK;
    }
    HRESULT GetEffectInfo(DIEFFECTINFO* p,const GUID& g){
        if(!IsEqualGUID(g,GUID_ConstantForce))return E_FAIL;
        p->dwEffType=constant?DIEFT_CONSTANTFORCE:0;
        p->dwDynamicParams=DIEP_TYPESPECIFICPARAMS|DIEP_DURATION;return DI_OK;
    }
    HRESULT GetProperty(const GUID&,DIPROPHEADER* h){
        if(h->dwHow!=DIPH_DEVICE)return E_FAIL;
        reinterpret_cast<DIPROPDWORD*>(h)->dwData=center?1u:0u;return DI_OK;
    }
    HRESULT CreateEffect(const GUID& g,const DIEFFECT* p,MockEffect** out,void*){
        if(!IsEqualGUID(g,GUID_ConstantForce)||p->dwDuration!=1000||
           !p->rgdwAxes||*p->rgdwAxes!=offset||
           static_cast<DICONSTANTFORCE*>(p->lpvTypeSpecificParams)->lMagnitude)return E_FAIL;
        *out=&effect;++creates;return DI_OK;
    }
};
struct MockForeground { bool* active;bool operator()(HWND)const{return *active;} };

// Poison and exhaust every lease edge without acquiring a real device.
struct LeasePort {
    MockDInput& d;
    std::string id;
    LeasePort(MockDInput& device,std::string_view identity,const GUID&,HWND,MockForeground):
        d(device),id(identity){}
    std::string_view Identity()const{return id;}
    auto Now()const{return d.now;}
    bool Healthy()const{return d.present&&d.acquired;}
    bool Open(int axis){d.log+='O';return !axis&&Healthy();}
    bool Start(int value,unsigned us){
        d.log+='S';return value>=-1000&&value<=1000&&us<=20000&&us&&Healthy();
    }
    bool Stop(){d.log+='T';return !d.stop_fail;}
    bool Close(){d.log+='C';return true;}
};
using LeaseEdge=DaytonaLeaseReason;
using TestLease=DaytonaDInputLease<MockDInput,LeasePort,SyntheticDecoder,MockForeground>;
static int LeaseContract(){
    for(int scenario=0;scenario<23;++scenario){
        std::istringstream profile("selected\n0 1 2 -60000 0 60000 0 60000 -60000 -60000 60000 -1 -1 -1 -1 -1 0 1");
        SelectedWheelState state(SelectedWheelProfile::Parse(profile));
        MockDInput d;bool active=true;
        int storage[2]{};HWND w=reinterpret_cast<HWND>(&storage[0]);
        HWND other=reinterpret_cast<HWND>(&storage[1]);
        GUID guid=d.guid;
        if(scenario==2)guid.Data1++;
        if(scenario==3)active=false;
        if(scenario==4)d.set_fail=true;
        if(scenario==5)d.acquire_fail=true;
        if(scenario==6)d.now=at(0);
        {
            DaytonaDInputLease<MockDInput,LeasePort,DaytonaUnqualifiedForce,MockForeground>
                locked(state,d,"selected",guid,w,{&active});
            VERIFY(!locked.Prepare(true)&&locked.Reason()==LeaseEdge::Unqualified&&d.log.empty());
        }
        {
            TestLease session(state,d,scenario==1?"not selected":"selected",guid,w,{&active});
            if(scenario<6){
                VERIFY(!session.Prepare(scenario!=0));
                VERIFY(!session.Exclusive()&&!d.creates&&!d.acquired);
                VERIFY(d.log==(scenario==5?"EAUR":scenario==4?"E":""));
                VERIFY(session.BeforeRetry());
                continue;
            }
            VERIFY(session.Prepare(true)&&session.Exclusive()&&d.log=="EA");
            VERIFY(!session.Prepare(true)&&session.Exclusive()&&d.log=="EA");
            VERIFY(session.BeforePoll(w));session.AfterPoll();
            VERIFY(session.Exclusive()&&d.log=="EA");
            if(scenario==6){
                d.now=at(40);
                VERIFY(session.BeforePoll(w)&&!session.Exclusive()&&d.log=="EAUR");
                VERIFY(session.Reason()==LeaseEdge::Timeout);
                continue;
            }
            VERIFY(post(state,0,scenario==7?0xf3:0xf2));d.now=at(6);
            session.AfterPoll();
            if(scenario==7){
                VERIFY(!session.Exclusive()&&d.log=="EAUR"&&session.Reason()==LeaseEdge::Rejected);
                continue;
            }
            VERIFY(session.Exclusive()&&d.log=="EAO");
            VERIFY(post(state,8,0xf1));d.now=at(14);session.AfterPoll();
            VERIFY(d.log=="EAOS"&&session.Exclusive());
            // Reset, pause, loss, stale and explicit shutdown must not
            // silently re-acquire the old lease on any following poll.
            if(scenario==8)session.Release(LeaseEdge::Reset);
            if(scenario==9){active=false;VERIFY(session.BeforePoll(w));}
            if(scenario==10)VERIFY(session.BeforePoll(other));
            if(scenario==11){state.SetSuspended(true,at(15));d.now=at(16);VERIFY(session.BeforePoll(w));}
            if(scenario==12){d.now=at(54);VERIFY(session.BeforePoll(w));}
            if(scenario==13){d.present=false;session.AfterPoll();}
            if(scenario==14)VERIFY(session.BeforeRetry());
            if(scenario==15){state.SetProviderAvailable(false,at(15));d.now=at(16);session.AfterPoll();}
            if(scenario==16){VERIFY(post(state,16,0x46));d.now=at(22);session.AfterPoll();}
            if(scenario==17){d.restore_fail=true;VERIFY(!session.BeforeRetry()&&!session.BeforePoll(w));}
            if(scenario==18){d.unacquire_fail=true;VERIFY(!session.BeforeRetry()&&!session.BeforePoll(w));}
            if(scenario==19){d.stop_fail=true;VERIFY(!session.BeforeRetry()&&!session.BeforePoll(w));}
            if(scenario==20){d.now=at(12);VERIFY(session.BeforePoll(w));}
            if(scenario==21){state.Lost("selected",at(15));VERIFY(post(state,16,0xf2));d.now=at(22);session.AfterPoll();}
            if(scenario!=22){
                VERIFY(!session.Exclusive());
                active=true;session.AfterPoll();
                VERIFY(!session.Prepare(true)&&!session.Exclusive());
                if(scenario>=17&&scenario<=19)VERIFY(session.Reason()==LeaseEdge::ReleaseFailed);
            }
            // Scenario 22: selected device torn down with a live effect.
        }
        VERIFY(d.log==(scenario==18?"EAOSTCU":"EAOSTCUR"));
    }
    std::puts("PASS: 23 selected-device lease scenarios; no physical I/O.");
    return 0;
}



// Scripted MAME input wrapper exercising the same virtual dispatch as the
// generated provider. No system API, device or physical wheel used.
struct ScriptWindow {
    static inline HWND value=nullptr;
    HWND operator()()const{return value;}
};
struct ScriptJoystick {
    MockDInput api;
    struct Ref { MockDInput* p;MockDInput* Get(){return p;} } m_device{&api};
    const char* key="selected";
    std::string_view id()const{return key;}
    virtual void poll(bool){api.log+='P';}
    virtual void reset(){api.log+='X';}
    virtual ~ScriptJoystick()=default;
};
struct ScriptLease {
    MockDInput& d;
    bool active=false;
    ScriptLease(SelectedWheelState&,MockDInput& api,std::string_view,const GUID&,HWND):d(api){}
    bool Exclusive()const{return active;}
    DaytonaLeaseReason Reason()const{return active?LeaseEdge::Waiting:LeaseEdge::Unqualified;}
    void Prepare(bool opt){if(opt){active=true;d.log+='E';}}
    bool BeforeRetry(){d.log+='L';active=false;return !d.restore_fail;}
    bool BeforePoll(HWND w){
        if(!active)return !d.restore_fail;
        d.log+='B';if(!w)Release(LeaseEdge::Window);return true;
    }
    void AfterPoll(){d.log+='A';}
    void Release(LeaseEdge){if(active)d.log+='R';active=false;}
};
static int ProviderContract(){
    std::istringstream profile("selected\n0 1 2 -60000 0 60000 0 60000 -60000 -60000 60000 -1 -1 -1 -1 -1 0 1");
    SelectedWheelState state(SelectedWheelProfile::Parse(profile));
    using End=DaytonaSelectedJoystick<ScriptJoystick,ScriptWindow,ScriptLease>;
    int storage=0;ScriptWindow::value=reinterpret_cast<HWND>(&storage);
    for(int mode=0;mode<5;++mode){
        End selected;ScriptJoystick& base=selected;
        if(mode==0)base.key="unselected";
        const auto reason=selected.BindDaytona(state,base.api.guid,mode!=1);
        base.poll(false);
        if(mode==0||mode==1){
            VERIFY(reason==(mode==0?LeaseEdge::Unselected:LeaseEdge::Unqualified));
            VERIFY(base.api.log=="P");continue;
        }
        VERIFY(reason==LeaseEdge::Waiting&&base.api.log=="EBPBA");
        if(mode==2){base.reset();base.poll(false);VERIFY(base.api.log=="EBPBARXP");}
        if(mode==3){base.api.restore_fail=true;VERIFY(!selected.BeforeDaytonaRetry());base.poll(false);VERIFY(base.api.log=="EBPBALX");}
        if(mode==4){ScriptWindow::value=nullptr;base.poll(false);VERIFY(base.api.log=="EBPBABRP");}
    }
    std::puts("PASS: provider dispatch (5 paths), including failed restoration suppressing stock retry.");
    return 0;
}


static int WinContract(){
    VERIFY(ProviderContract()==0);
    for(int fault=0;fault<10;++fault){
        using End=DaytonaSelectedJoystick<ScriptJoystick,ScriptWindow,ScriptLease>;
        End device;auto& d=device.api;
        std::istringstream read("selected\n2 1 0 -60000 0 60000 0 0 60000 -60000 60000 -1 -1 -1 -1 -1 0 1");
        SelectedWheelState input(SelectedWheelProfile::Parse(read));
        GUID instance=d.guid,product=d.product;
        if(fault==1)++instance.Data1;
        if(fault==2)++product.Data1;
        if(fault==3)d.bad_info=true;
        if(fault==4)d.bad_query=true;
        if(fault==5)d.bad_offset=true;
        if(fault==6)d.bad_type=true;
        if(fault==7)instance=d.guid=GUID{};
        if(fault==8)product=d.product=GUID{};
        if(fault==9)device.key="other";
        VERIFY(device.AuditDaytonaInput(input,instance,product)==(fault==0));
        VERIFY(d.log.empty()&&!d.acquired&&!d.creates&&!d.coop);
        if(!fault)VERIFY(d.offset==8);
    }
    std::puts("PASS: provider identity and absolute axis 10 modes, no Acquire or effect.");
    VERIFY(LeaseContract()==0);
    std::istringstream profile("selected\n0 1 2 -60000 0 60000 0 60000 -60000 -60000 60000 -1 -1 -1 -1 -1 0 1");
    SelectedWheelState state(SelectedWheelProfile::Parse(profile));
    MockDInput api;bool active=true;
    VERIFY(!DaytonaConfigureSelectedExclusive(api,api.guid,nullptr,state,"selected",true,DaytonaUnqualifiedForce{},MockForeground{&active}));
    GUID wrong=api.guid;wrong.Data1++;
    VERIFY(!DaytonaConfigureSelectedExclusive(api,wrong,nullptr,state,"selected",true,SyntheticDecoder{},MockForeground{&active}));
    VERIFY(!DaytonaConfigureSelectedExclusive(api,api.guid,nullptr,state,"other",true,SyntheticDecoder{},MockForeground{&active}));
    VERIFY(!api.coop);
    VERIFY(DaytonaConfigureSelectedExclusive(api,api.guid,nullptr,state,"selected",true,SyntheticDecoder{},MockForeground{&active}));
    VERIFY(api.coop==(DISCL_EXCLUSIVE|DISCL_FOREGROUND));
    for(int reject=0;reject<9;++reject){
        MockDInput d;active=reject!=0;
        DaytonaDInputConstantPort<MockDInput,MockEffect,MockForeground> port(d,"selected",d.guid,nullptr,{&active});
        if(reject==1)d.exclusive=false;
        if(reject==2)d.guid.Data1=1;
        if(reject==3)d.flags|=DIGFFS_DEVICELOST;
        if(reject==4)d.caps=false;
        if(reject==5)d.actuator=false;
        if(reject==6)d.constant=false;
        if(reject==7)d.center=true;
        if(reject==8)d.flags|=DIGFFS_ACTUATORSOFF;
        VERIFY(!port.Open(0)&&!d.creates);
    }
    active=true;
    for(int axis=0;axis<8;++axis){
        MockDInput d;
        DaytonaDInputConstantPort<MockDInput,MockEffect,MockForeground> port(d,"selected",d.guid,nullptr,{&active});
        VERIFY(port.Open(axis)&&d.creates==1&&d.offset==static_cast<unsigned>(axis)*4);
        VERIFY(!port.Start(0,1000)&&!port.Start(1001,1000)&&!port.Start(50,0)&&!port.Start(50,20001));
        VERIFY(port.Start(-300,20000)&&d.effect.current==-300&&d.effect.duration==20000);
        VERIFY(port.Start(1000,1000)&&d.effect.current==1000);
        d.effect.response=S_FALSE;VERIFY(!port.Start(500,1000));
        active=false;VERIFY(!port.Healthy()&&!port.Start(1,100));
        VERIFY(port.Stop()&&port.Close()&&!d.effect.current);
        VERIFY(d.effect.stops==1&&d.effect.unloads==1&&d.effect.releases==1);
        active=true;
    }
    std::puts("PASS: DirectInput controller contract, 9 device rejections, 8 offsets, signed pulse and release.");
    return 0;
}
#endif
