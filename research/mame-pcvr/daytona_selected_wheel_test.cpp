// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_selected_wheel.hpp"
#include "daytona_native_calibration.hpp"
#include "daytona_wheel_telemetry.hpp"
#include "daytona_cabinet_trace.hpp"
#include <sstream>
#include <cstring>
using namespace model2vr_mame;
#define CHECK(x) do{if(!(x))return __LINE__;}while(false)
static SelectedWheelProfile Parse(const char* text){std::istringstream in(text);return SelectedWheelProfile::Parse(in);}
int main(){
    {
        // Producer and board clocks are deterministic. Deliberately choose
        // LZ: changing an unrelated X axis is not steering motion.
        const auto ms=[](int n){return SelectedWheelState::Clock::time_point{}+std::chrono::milliseconds(n);};
        const auto profile=Parse("ID\n2 1 0 -60000 0 60000 1 0 60000 -60000 60000 -1 -1 -1 -1 -1 -1 -1 deadzone 0.1 0 0 response_curve 1.75 1 1");
        CHECK(profile.mode==SelectedWheelMode::Explicit);
        int owner=0,other=1;
        for(int mode=0;mode<13;++mode){
            SelectedWheelState state(profile);
            const int axis=mode==1?0:2;
            const unsigned offset=mode==2?0:8;
            CHECK(!state.BindBoardAudit("wrong",&owner,2,8,true));
            if(mode!=3){
                const auto valid=state.BindBoardAudit("ID",&owner,axis,offset,mode!=4);
                CHECK(valid==(mode!=1&&mode!=2&&mode!=4));
            }
            if(mode==5)CHECK(!state.BindBoardAudit("ID",&other,2,8,true));
            auto poll=[&](int t,int steer){
                std::array<std::int32_t,8> raw{(t&1)?60000:-60000,0,mode==6?0:steer};
                return state.PublishFromPoll("ID",raw,7,0,0,ms(t),ms(t+1),{},mode==7?&other:&owner);
            };
            auto cycle=[&](int t,int steer,bool broken=false){
                CHECK(poll(t,steer));
                const auto sample=state.ReadCabinet(false,ms(t+2));
                DaytonaDriveCycle c;
                c.Latch(sample,ms(t+2));
                unsigned wire=sample.cabinet.steering;
                if(broken)wire^=1;
                for(int i=7;i>=0;--i)c.Serial(((wire>>i)&1)|0xfe);
                if(mode==8)c.Abort();
                c.Write(0x47,100,t);c.Output(0x47,100,t);
                CHECK(state.OfferDriveCycle(c,ms(t+3))==(!broken&&mode!=8));
                CHECK(poll(t+5,steer));
                return 0;
            };
            CHECK(cycle(1,-60000)==0);
            CHECK(cycle(12,0)==0);
            if(mode==9)state.Lost("ID",ms(20));
            CHECK(cycle(23,60000)==0);
            if(mode==10)CHECK(cycle(34,60000,true)==0);
            if(mode==11)state.SetSuspended(true,ms(30));
            if(mode==12){
                // Fresh polls while parked do not refresh an old sweep.
                for(int t=34;t<3100;t+=11)CHECK(cycle(t,60000)==0);
                CHECK(std::string_view(state.BoardAudit(ms(3107)).status)=="STALE_SWEEP");
                continue;
            }
            auto out=state.BoardAudit(ms(mode==10?42:31));
            if(mode==0){
                CHECK(std::string_view(out.status)=="BOTH_SIDES");
                CHECK(out.axis==2&&out.count==3&&out.minimum==32&&out.maximum==224);
                CHECK(out.low_raw==60000&&out.high_raw==-60000&&out.center==1);
                CHECK(std::string_view(state.BoardAudit(ms(63)).status)=="STALE");
                CHECK(std::string_view(state.BoardAudit(ms(28)).status)=="STALE");
                CHECK(cycle(70,0)==0);
                CHECK(std::string_view(state.BoardAudit(ms(77)).status)=="FIXED");
                state.ResetGear(ms(78));
                CHECK(!state.BoardAudit(ms(80)).count);
            }else{
                CHECK(std::string_view(out.status)!="BOTH_SIDES");
                if(mode==6)CHECK(std::string_view(out.status)=="FIXED");
                if(mode==9)CHECK(out.count==1);
            }
        }
    }
    {
        using Clock=SelectedWheelState::Clock;
        const auto ms=[](int n){return Clock::time_point{}+std::chrono::milliseconds(n);};
        DaytonaDrivePreview packet{1,3,0,0x47,128,ms(10),ms(45)};
        DaytonaDecodedEffect signed_sample{1,3,0,0x47,127,true};
        DaytonaForceEnvelope guard;
        CHECK(!guard.Tick(packet,signed_sample,true,ms(10)).duration_us); // no auto-arm
        CHECK(!guard.Arm(packet,1,ms(10))); // wrong actuator
        CHECK(guard.Arm(packet,0,ms(10)));
        CHECK(!guard.Tick(packet,signed_sample,true,ms(11)).duration_us); // wait for newer cycle
        ++packet.sequence;++signed_sample.sequence;
        auto first=guard.Tick(packet,signed_sample,true,ms(12));
        CHECK(first.nominal==127&&first.duration_us==20000&&first.axis==0);
        CHECK(!guard.Tick(packet,signed_sample,true,ms(13)).duration_us); // no renewal
        ++packet.sequence;++signed_sample.sequence;signed_sample.nominal=-7000;
        auto neg=guard.Tick(packet,signed_sample,true,ms(15));
        CHECK(neg.nominal==-1000&&neg.duration_us==20000);
        ++packet.sequence;++signed_sample.sequence;signed_sample.nominal=10000;
        auto pos=guard.Tick(packet,signed_sample,true,ms(26));
        CHECK(pos.nominal==1000&&pos.duration_us==19000);
        CHECK(guard.Tick(packet,signed_sample,true,ms(45)).stop&&!guard.Armed()); // deadman
        for(unsigned mode=0;mode<13;++mode){
            packet={10u+2*mode,3,0,0x47,128,ms(50),ms(85)};
            CHECK(guard.Arm(packet,0,ms(50)));
            ++packet.sequence;signed_sample={packet.sequence,3,0,0x47,-5,true};
            CHECK(guard.Tick(packet,signed_sample,true,ms(51)).nominal==-5);
            ++packet.sequence;++signed_sample.sequence;
            auto now=ms(52);
            if(mode==0)packet={};                    // loss
            if(mode==1)++packet.generation;          // reset
            if(mode==2)++signed_sample.generation;
            if(mode==3)++signed_sample.sequence;     // mismatched decode
            if(mode==4)signed_sample.validated=false;
            if(mode==5)++signed_sample.raw;
            if(mode==6)++signed_sample.axis;         // mismatched axis
            if(mode==7)now=ms(49);                   // rollback
            if(mode==8)now=ms(71);                   // prior finite pulse expired
            if(mode==9)signed_sample.nominal=-10001; // implausible decode
            if(mode==10)signed_sample.nominal=10001;
            if(mode==11)packet.deadline=ms(5000);
            const auto off=guard.Tick(packet,signed_sample,mode!=12,now); // focus loss
            CHECK(off.stop&&!off.duration_us&&!off.nominal&&!guard.Armed());
            CHECK(!guard.Tick(packet,signed_sample,true,ms(54)).duration_us);
        }
        packet={100,3,0,0x47,128,ms(80),ms(120)};
        CHECK(guard.Arm(packet,0,ms(80)));++packet.sequence;
        signed_sample={packet.sequence,3,0,0x47,0,true};
        CHECK(guard.Tick(packet,signed_sample,true,ms(81)).stop&&guard.Armed());
        CHECK(guard.Stop().stop&&!guard.Armed());
        CHECK(guard.Arm(packet,0,ms(82)));
        ++packet.sequence;++signed_sample.sequence;signed_sample.nominal=100;
        CHECK(guard.Tick(packet,signed_sample,true,ms(83)).duration_us==20000);
        // Same sequence cannot silently change sign or preserve an older pulse.
        signed_sample.nominal=-100;
        CHECK(guard.Tick(packet,signed_sample,true,ms(84)).stop&&!guard.Armed());
        CHECK(guard.Arm(packet,0,ms(85)));
        // Requiring a fresh session after a long silence also applies if
        // no force was active at the time the provider went quiet.
        ++packet.sequence;++signed_sample.sequence;
        packet.observed=ms(130);packet.deadline=ms(150);
        CHECK(guard.Tick(packet,signed_sample,true,ms(131)).stop&&!guard.Armed());
    }
    {
        // The synthetic signed values below test only the output envelope.
        // No force/direction is inferred from the original board byte.
        SelectedWheelState state(Parse("ID\n0 1 2 -60000 0 60000 0 60000 -60000 -60000 60000 -1 -1 -1 -1 -1 0 1"));
        auto ms=[](int n){return SelectedWheelState::Clock::time_point{}+std::chrono::milliseconds(n);};
        std::array<std::int32_t,8> raw{30000,0,0};
        auto poll=[&](int n){return state.PublishFromPoll("ID",raw,7,0,2,ms(n),ms(n+1));};
        CHECK(poll(1));
        auto first=state.ReadCabinet(false,ms(3));
        CHECK(first.fresh&&first.cabinet.steering==176);
        DaytonaDriveCycle c;
        auto cycle=[&](int n,unsigned bits=8,unsigned value=176,unsigned echo=0x47){
            c.Latch(state.ReadCabinet(false,ms(n)),ms(n));
            for(unsigned i=0;i<bits;++i)c.Serial(0xfe|((value>>(7-(i%8)))&1u));
            c.Write(0x47,12,1);
            c.Output(echo,12,1);
            return state.OfferDriveCycle(c,ms(n+1));
        };
        CHECK(!cycle(3,7));CHECK(!cycle(3,9));CHECK(!cycle(3,8,175));CHECK(!cycle(3,8,176,0x48));
        CHECK(cycle(3));
        CHECK(!state.DrivePreview("ID",ms(4)).sequence); // waits for matching admitted poll
        CHECK(!state.PublishFromPoll("other",raw,7,0,2,ms(4),ms(5)));
        CHECK(poll(6));auto row=state.DrivePreview("ID",ms(8));
        CHECK(row.sequence&&row.axis==0&&row.raw==0x47&&row.sensor==176);
        CHECK(!state.DrivePreview("other",ms(8)).sequence);
        CHECK(!state.DrivePreview("ID",ms(41)).sequence); // age from original poll, not receipt
        CHECK(!state.OfferDriveCycle(c,ms(9))); // no replay
        CHECK(!state.DrivePreview("ID",ms(9)).sequence);
        CHECK(cycle(9));CHECK(poll(11));CHECK(state.DrivePreview("ID",ms(12)).sequence>row.sequence);
        state.Lost("ID",ms(13));CHECK(!state.DrivePreview("ID",ms(13)).sequence);
        CHECK(poll(14));CHECK(!state.DrivePreview("ID",ms(15)).sequence);
        CHECK(cycle(16));state.SetSuspended(true,ms(18));state.SetSuspended(false,ms(19));
        CHECK(poll(20));CHECK(!state.DrivePreview("ID",ms(21)).sequence);
        CHECK(cycle(22));CHECK(poll(24));state.SetProviderAvailable(false,ms(26));
        CHECK(!state.DrivePreview("ID",ms(26)).sequence);
        state.SetProviderAvailable(true,ms(27));CHECK(poll(28));
        CHECK(cycle(30));CHECK(poll(32));state.Finish();CHECK(!state.DrivePreview("ID",ms(33)).sequence);
        CHECK(!cycle(34));
    }
    {
        const auto p=Parse("ID\n0 1 2 -60000 0 60000 0 60000 -60000 -60000 60000 -1 -1 -1 -1 -1 0 1");
        SelectedWheelState state(p);
        const auto ms=[](int n){return SelectedWheelState::Clock::time_point{}+std::chrono::milliseconds(n);};
        std::istringstream cal("32 128 224 1 32 224 32 224");
        const auto native=DaytonaNativeCalibration::Parse(cal);
        unsigned reads=0;
        const auto adc=[&](const SelectedWheelSample& sample){
            return DaytonaDriveSteering(sample,[&](){++reads;return native.Apply(32,32,32).steering;});
        };
        CHECK(adc({})==224&&reads==1);
        CHECK(adc(state.ReadCabinet(false,ms(1)))==128);
        std::array<std::int32_t,8> raw{30000,0,0};
        CHECK(state.PublishFromPoll("ID",raw,7,0,2,ms(2),ms(3)));
        CHECK(adc(state.ReadCabinet(false,ms(4)))==176&&reads==1);
        CHECK(adc(state.ReadCabinet(false,ms(300)))==128);
        CHECK(adc(state.ReadCabinet(false,ms(6)))==176); // no side-effect expiration
        state.Lost("ID",ms(7));
        CHECK(adc(state.ReadCabinet(false,ms(8)))==128&&reads==1);
        raw[0]=-60000;CHECK(state.PublishFromPoll("ID",raw,7,0,2,ms(9),ms(10)));
        CHECK(adc(state.ReadCabinet(false,ms(11)))==32);
        state.SetSuspended(true,ms(12));
        CHECK(adc(state.ReadCabinet(false,ms(13)))==128&&reads==1);
        SelectedWheelSample invalid;invalid.mode=SelectedWheelMode::Invalid;
        CHECK(adc(invalid)==128&&reads==1);
    }

    {
        // Diagnostic reads share the actual selected state but cannot commit
        // expiry, consume gear transitions, or revive stale ADC evidence.
        const auto p=Parse("ID\n0 1 2 -60000 0 60000 0 60000 -60000 -60000 60000 -1 -1 -1 -1 -1 0 1");
        SelectedWheelState state(p);
        const auto ms=[](int n){return SelectedWheelState::Clock::time_point{}+std::chrono::milliseconds(n);};
        auto w=DaytonaBridgeWheelTelemetry{sizeof(DaytonaBridgeWheelTelemetry),DAYTONA_BRIDGE_WHEEL_VERSION,0,0,0,0,0,0,0,0};
        CHECK(ReadDaytonaWheelTelemetry(state,&w,ms(1))&&w.state==DAYTONA_WHEEL_WAITING&&!w.gas);
        std::array<std::int32_t,8> raw{30000,0,0};
        CHECK(state.PublishFromPoll("ID",raw,7,0,2,ms(2),ms(3)));
        CHECK(ReadDaytonaWheelTelemetry(state,&w,ms(4))&&w.state==DAYTONA_WHEEL_LIVE&&w.steering==176&&w.gas==128&&w.brake==128&&w.fresh_for_ns==248000000u);
        CHECK(state.PublishFromPoll("ID",raw,7,2,2,ms(4),ms(5)));
        // The native poll stamps its START, not completion. Fresh ADC
        // cannot extend the older unconsumed gear journal lease.
        CHECK(ReadDaytonaWheelTelemetry(state,&w,ms(6))&&w.state==DAYTONA_WHEEL_LIVE&&w.fresh_for_ns==246000000u);
        CHECK(!ReadDaytonaWheelTelemetry(state,&w,ms(252))&&w.state==DAYTONA_WHEEL_UNOBSERVED&&!w.fresh_for_ns);
        CHECK(state.ReadGear(false,ms(252)).sample.fresh);
        CHECK(ReadDaytonaWheelTelemetry(state,&w,ms(300))&&w.state==DAYTONA_WHEEL_SAMPLE_EXPIRED&&!w.steering&&!w.gas&&!w.brake);
        CHECK(state.ReadGear(false,ms(6)).sample.fresh);
        const auto journal=state.ReadGear(true,ms(6));CHECK(journal.sample.fresh&&journal.count>0);
        DaytonaCommittedGearEvidence gear;
        gear.Publish(journal.sample,3,ms(6));
        CHECK(ReadDaytonaWheelTelemetry(state,&w,ms(7),&gear)&&w.gear_latch==4&&w.gear_fresh_for_ns==247000000u);
        CHECK(state.PublishFromPoll("ID",raw,7,2,2,ms(250),ms(251)));
        CHECK(ReadDaytonaWheelTelemetry(state,&w,ms(256),&gear)&&w.state==DAYTONA_WHEEL_LIVE&&!w.gear_latch);
        gear.Publish(journal.sample,0,ms(252));
        CHECK(ReadDaytonaWheelTelemetry(state,&w,ms(253),&gear)&&w.gear_latch==1);
        // A selected loss/reconnect between committed gearbox reads must
        // not resurrect a fresh-looking gear from the preceding generation.
        state.Lost("ID",ms(254));
        CHECK(state.PublishFromPoll("ID",raw,7,2,2,ms(255),ms(256)));
        CHECK(ReadDaytonaWheelTelemetry(state,&w,ms(256),&gear)&&w.state==DAYTONA_WHEEL_LIVE&&!w.gear_latch);
        const auto renewed=state.ReadGear(true,ms(256));
        CHECK(renewed.sample.generation!=journal.sample.generation);
        gear.Publish(renewed.sample,4,ms(256));
        CHECK(ReadDaytonaWheelTelemetry(state,&w,ms(256),&gear)&&w.gear_latch==5);
        gear.Clear();CHECK(ReadDaytonaWheelTelemetry(state,&w,ms(256),&gear)&&!w.gear_latch);
        // Emulation owner marks pause before selected provider revokes.
        gear.SetSuspended(true);
        CHECK(ReadDaytonaWheelTelemetry(state,&w,ms(256),&gear)&&w.state==DAYTONA_WHEEL_PAUSED&&!w.steering&&!w.gear_latch);
        CHECK(state.ReadCabinet(false,ms(256)).fresh); // diagnostics do not mutate game
        state.SetSuspended(true,ms(257));
        CHECK(ReadDaytonaWheelTelemetry(state,&w,ms(258),&gear)&&w.state==DAYTONA_WHEEL_PAUSED&&!w.steering);
        CHECK(ReadDaytonaWheelTelemetry(state,&w,ms(1000),&gear)&&w.state==DAYTONA_WHEEL_PAUSED&&!w.steering&&!w.gear_latch);
        state.SetSuspended(false,ms(259));
        gear.SetSuspended(false);
        CHECK(ReadDaytonaWheelTelemetry(state,&w,ms(259),&gear)&&w.state==DAYTONA_WHEEL_WAITING);
        state.Finish();
        CHECK(ReadDaytonaWheelTelemetry(state,&w)&&w.state==DAYTONA_WHEEL_FINISHED);
        SelectedWheelState native,invalid(Parse("invalid"));
        CHECK(ReadDaytonaWheelTelemetry(native,&w)&&w.state==DAYTONA_WHEEL_NATIVE);
        const auto native_read=native.ReadGear(true,ms(300)).sample;
        gear.Publish(native_read,2,ms(300));
        CHECK(ReadDaytonaWheelTelemetry(native,&w,ms(301),&gear)&&w.state==DAYTONA_WHEEL_NATIVE&&
            w.gear_latch==3&&w.gear_fresh_for_ns==249000000u&&!w.fresh_for_ns&&!w.steering&&!w.gas&&!w.brake);
        CHECK(ReadDaytonaWheelTelemetry(native,&w,ms(550),&gear)&&w.state==DAYTONA_WHEEL_NATIVE&&!w.gear_latch);
        CHECK(ReadDaytonaWheelTelemetry(invalid,&w,ms(301),&gear)&&w.state==DAYTONA_WHEEL_INVALID&&!w.gear_latch);
        gear.Clear();CHECK(ReadDaytonaWheelTelemetry(native,&w,ms(302),&gear)&&!w.gear_latch);
        gear.Publish(journal.sample,3,ms(303));
        CHECK(ReadDaytonaWheelTelemetry(native,&w,ms(304),&gear)&&!w.gear_latch);
        gear.Publish(invalid.ReadGear(true,ms(304)).sample,0,ms(304));
        CHECK(ReadDaytonaWheelTelemetry(native,&w,ms(305),&gear)&&!w.gear_latch);
        gear.Clear();
        gear.PublishNativeAdc(0,0,0,ms(400));
        gear.PublishNativeAdc(1,255,0,ms(410));
        CHECK(ReadDaytonaWheelTelemetry(native,&w,ms(411),&gear)&&w.state==DAYTONA_WHEEL_NATIVE);
        gear.PublishNativeAdc(2,32,0,ms(420));
        gear.Publish(native_read,4,ms(430));
        CHECK(ReadDaytonaWheelTelemetry(native,&w,ms(431),&gear)&&w.state==DAYTONA_WHEEL_NATIVE_ADC&&
            w.steering==0&&w.gas==255&&w.brake==32&&w.fresh_for_ns==219000000u&&w.gear_latch==5);
        CHECK(ReadDaytonaWheelTelemetry(native,&w,ms(650),&gear)&&w.state==DAYTONA_WHEEL_NATIVE&&w.gear_latch==5&&!w.fresh_for_ns);
        gear.PublishNativeAdc(0,128,1,ms(651));
        gear.PublishNativeAdc(1,32,1,ms(652));
        CHECK(ReadDaytonaWheelTelemetry(native,&w,ms(653),&gear)&&w.state==DAYTONA_WHEEL_NATIVE);
        gear.PublishNativeAdc(2,224,1,ms(653));
        CHECK(ReadDaytonaWheelTelemetry(native,&w,ms(654),&gear)&&w.state==DAYTONA_WHEEL_CALIBRATED_ADC&&w.fresh_for_ns==247000000u);
        CHECK(ReadDaytonaWheelTelemetry(invalid,&w,ms(654),&gear)&&w.state==DAYTONA_WHEEL_INVALID&&!w.fresh_for_ns);
        gear.PublishNativeAdc(2,255,1,ms(655));
        CHECK(ReadDaytonaWheelTelemetry(native,&w,ms(656),&gear)&&w.state==DAYTONA_WHEEL_NATIVE);
        gear.PublishNativeAdc(0,128,0,ms(660));
        gear.PublishNativeAdc(1,32,0,ms(661));
        gear.PublishNativeAdc(2,32,0,ms(659)); // reversed chronology invalidates set
        CHECK(ReadDaytonaWheelTelemetry(native,&w,ms(662),&gear)&&w.state==DAYTONA_WHEEL_NATIVE);
        gear.PublishNativeAdc(0,128,0,ms(663));
        gear.PublishNativeAdc(1,32,0,ms(664));
        gear.PublishNativeAdc(2,32,0,ms(665));
        gear.Clear(); // actual reset/pause/postload/exit path
        CHECK(ReadDaytonaWheelTelemetry(native,&w,ms(666),&gear)&&w.state==DAYTONA_WHEEL_NATIVE&&!w.gear_latch&&!w.fresh_for_ns);
        // Pause and finish are persistent owner boundaries, not just a clear.
        // A committed read arriving while suspended must not restore evidence.
        gear.SetSuspended(true);
        gear.PublishNativeAdc(0,128,0,ms(667));
        gear.PublishNativeAdc(1,32,0,ms(668));
        gear.PublishNativeAdc(2,32,0,ms(669));
        gear.Publish(native_read,1,ms(669));
        CHECK(ReadDaytonaWheelTelemetry(native,&w,ms(670),&gear)&&w.state==DAYTONA_WHEEL_PAUSED&&!w.gear_latch&&!w.fresh_for_ns);
        CHECK(ReadDaytonaWheelTelemetry(invalid,&w,ms(670),&gear)&&w.state==DAYTONA_WHEEL_PAUSED&&!w.gear_latch&&!w.fresh_for_ns);
        gear.SetSuspended(false);
        CHECK(ReadDaytonaWheelTelemetry(native,&w,ms(671),&gear)&&w.state==DAYTONA_WHEEL_NATIVE&&!w.gear_latch&&!w.fresh_for_ns);
        gear.PublishNativeAdc(0,128,0,ms(672));
        gear.PublishNativeAdc(1,32,0,ms(673));
        gear.PublishNativeAdc(2,32,0,ms(674));
        gear.Publish(native_read,2,ms(674));
        CHECK(ReadDaytonaWheelTelemetry(native,&w,ms(675),&gear)&&w.state==DAYTONA_WHEEL_NATIVE_ADC&&w.gear_latch==3);
        gear.PublishNativeAdc(0,128,3,ms(676)); // actual invalid native calibration
        CHECK(ReadDaytonaWheelTelemetry(native,&w,ms(677),&gear)&&w.state==DAYTONA_WHEEL_NATIVE_CAL_INVALID&&
            w.fresh_for_ns==249000000u&&w.gear_latch==3&&!w.steering&&!w.gas&&!w.brake);
        CHECK(ReadDaytonaWheelTelemetry(native,&w,ms(926),&gear)&&w.state==DAYTONA_WHEEL_NATIVE&&!w.fresh_for_ns);
        gear.PublishNativeAdc(0,128,3,ms(927));
        gear.PublishNativeAdc(1,32,0,ms(928));
        CHECK(ReadDaytonaWheelTelemetry(native,&w,ms(929),&gear)&&w.state==DAYTONA_WHEEL_NATIVE);
        gear.PublishNativeAdc(0,128,0,ms(930));
        gear.PublishNativeAdc(2,32,0,ms(931));
        CHECK(ReadDaytonaWheelTelemetry(native,&w,ms(932),&gear)&&w.state==DAYTONA_WHEEL_NATIVE_ADC);
        // A source switch cannot erase timestamps before the chronological
        // gate. Reversed calibrated callback is discarded, not a new set.
        gear.PublishNativeAdc(0,128,1,ms(930));
        gear.PublishNativeAdc(1,32,1,ms(933));
        gear.PublishNativeAdc(2,224,1,ms(934));
        CHECK(ReadDaytonaWheelTelemetry(native,&w,ms(935),&gear)&&w.state==DAYTONA_WHEEL_NATIVE);
        gear.PublishNativeAdc(0,128,1,ms(936));
        CHECK(ReadDaytonaWheelTelemetry(native,&w,ms(937),&gear)&&w.state==DAYTONA_WHEEL_CALIBRATED_ADC);
        gear.Finish();gear.Clear();gear.SetSuspended(false);
        gear.Publish(native_read,4,ms(933));
        CHECK(ReadDaytonaWheelTelemetry(native,&w,ms(934),&gear)&&w.state==DAYTONA_WHEEL_FINISHED&&!w.gear_latch&&!w.fresh_for_ns);
        CHECK(ReadDaytonaWheelTelemetry(invalid,&w,ms(934),&gear)&&w.state==DAYTONA_WHEEL_FINISHED&&!w.gear_latch&&!w.fresh_for_ns);
        w.version=99;CHECK(!ReadDaytonaWheelTelemetry(native,&w)&&w.version==99);
        CHECK(!ReadDaytonaWheelTelemetry(native,nullptr));
    }
    {
        // Provider polls remain visible but cannot impersonate committed game ADC.
        const auto p=Parse("ID\n0 1 2 -60000 0 60000 0 60000 -60000 -60000 60000 -1 -1 -1 -1 -1 -1 -1");
        SelectedWheelState state(p);DaytonaCommittedGearEvidence evidence;
        const auto ms=[](int n){return SelectedWheelState::Clock::time_point{}+std::chrono::milliseconds(n);};
        auto w=DaytonaBridgeWheelTelemetry{sizeof(DaytonaBridgeWheelTelemetry),DAYTONA_BRIDGE_WHEEL_VERSION,0,0,0,0,0,0,0,0};
        std::array<std::int32_t,8> raw{0,0,0};
        CHECK(state.PublishFromPoll("ID",raw,7,0,0,ms(1),ms(2)));
        auto s=state.ReadCabinet(true,ms(3));CHECK(s.fresh);
        evidence.PublishSelectedAdc(s,0,s.cabinet.steering,ms(3));
        evidence.PublishSelectedAdc(s,1,s.cabinet.gas,ms(4));
        CHECK(ReadDaytonaWheelTelemetry(state,&w,ms(5),&evidence)&&w.state==DAYTONA_WHEEL_LIVE);
        evidence.PublishSelectedAdc(s,2,s.cabinet.brake,ms(5));
        CHECK(ReadDaytonaWheelTelemetry(state,&w,ms(6),&evidence)&&w.state==DAYTONA_WHEEL_SELECTED_ADC&&w.fresh_for_ns==245000000u);
        const auto old_steer=w.steering;
        raw[0]=30000;CHECK(state.PublishFromPoll("ID",raw,7,0,0,ms(100),ms(101)));
        const auto current=state.ReadGear(true,ms(101)).sample;
        evidence.Publish(current,2,ms(101));
        CHECK(ReadDaytonaWheelTelemetry(state,&w,ms(102),&evidence)&&w.state==DAYTONA_WHEEL_SELECTED_ADC&&w.steering==old_steer&&w.fresh_for_ns==151000000u&&w.gear_latch==3&&w.gear_fresh_for_ns==248000000u);
        CHECK(ReadDaytonaWheelTelemetry(state,&w,ms(253),&evidence)&&w.state==DAYTONA_WHEEL_LIVE&&w.steering!=old_steer&&w.gear_latch==3&&w.gear_fresh_for_ns==97000000u);
        auto live=state.ReadCabinet(true,ms(254));CHECK(live.fresh);
        evidence.PublishSelectedAdc(live,0,live.cabinet.steering,ms(254));
        evidence.PublishSelectedAdc(live,1,live.cabinet.gas,ms(255));
        state.Lost("ID",ms(256));CHECK(state.PublishFromPoll("ID",raw,7,0,0,ms(257),ms(258)));
        auto recovered=state.ReadCabinet(true,ms(259));CHECK(recovered.fresh&&recovered.generation!=live.generation);
        evidence.PublishSelectedAdc(recovered,2,recovered.cabinet.brake,ms(259));
        CHECK(ReadDaytonaWheelTelemetry(state,&w,ms(260),&evidence)&&w.state==DAYTONA_WHEEL_LIVE);
        evidence.PublishSelectedAdc(recovered,0,recovered.cabinet.steering,ms(260));
        evidence.PublishSelectedAdc(recovered,1,recovered.cabinet.gas,ms(261));
        CHECK(ReadDaytonaWheelTelemetry(state,&w,ms(262),&evidence)&&w.state==DAYTONA_WHEEL_SELECTED_ADC);
        evidence.PublishSelectedAdc(live,2,live.cabinet.brake,ms(263)); // old generation cannot seed a new set
        CHECK(ReadDaytonaWheelTelemetry(state,&w,ms(264),&evidence)&&w.state==DAYTONA_WHEEL_LIVE);
        evidence.SetSuspended(true);evidence.PublishSelectedAdc(recovered,0,recovered.cabinet.steering,ms(265));
        CHECK(ReadDaytonaWheelTelemetry(state,&w,ms(266),&evidence)&&w.state==DAYTONA_WHEEL_PAUSED);
        evidence.SetSuspended(false);CHECK(ReadDaytonaWheelTelemetry(state,&w,ms(267),&evidence)&&w.state==DAYTONA_WHEEL_LIVE);
    }
    {
        // The actual selected provider must not use shaped ADC alone to
        // establish a safe rearm. Small nonzero linear inputs round to
        // neutral with exponent 2; the existing linear gate still blocks.
        using A=DaytonaWheelAdmission;
        const auto p=Parse("ID\n0 1 2 -60000 0 60000 0 60000 -60000 -60000 60000 -1 -1 -1 -1 -1 -1 -1\nresponse_curve 2 2 2 steering_center_rearm pedals_release_rearm");
        CHECK(p.mode==SelectedWheelMode::Explicit);
        SelectedWheelState state(p);
        const auto ms=[](int v){return SelectedWheelState::Clock::time_point{}+std::chrono::milliseconds(v);};
        std::array<std::int32_t,8> raw{3000,57000,-57000};
        auto poll=[&](int v){return state.PublishFromPoll("ID",raw,7,0,0,ms(v),ms(v+1));};
        CHECK(!poll(1));
        auto blocked=state.Read(ms(2));
        CHECK(blocked.admission==A::RearmRequired&&blocked.rearm_mask==14);
        raw={0,60000,-60000};CHECK(poll(3));
        raw={30000,0,0};CHECK(poll(5));
        auto live=state.Read(ms(6));
        CHECK(live.fresh&&live.cabinet.steering==152&&live.cabinet.gas==80&&live.cabinet.brake==80);
        state.Lost("ID",ms(7));raw={3000,57000,-57000};CHECK(!poll(8));
        CHECK(state.Read(ms(9)).rearm_mask==14);
        raw={0,60000,-60000};CHECK(poll(10));
        CHECK(Parse("ID\n0 1 2 -60000 0 60000 0 60000 -60000 -60000 60000 -1 -1 -1 -1 -1 -1 -1\nresponse_curve 0.49 1 1").mode==SelectedWheelMode::Invalid);
        CHECK(Parse("ID\n0 1 2 -60000 0 60000 0 60000 -60000 -60000 60000 -1 -1 -1 -1 -1 -1 -1\nresponse_curve 1 1 1 response_curve 1 1 1").mode==SelectedWheelMode::Invalid);
        // Amplifying curves must also satisfy the final mapped neutral.
        auto amplify=p;amplify.steering.response=amplify.gas.response=amplify.brake.response=0.5;
        SelectedWheelState second(amplify);raw={100,59900,-59900};
        CHECK(!second.PublishFromPoll("ID",raw,7,0,0,ms(1),ms(2)));
        CHECK(second.Read(ms(2)).rearm_mask==14);
    }
    {
        using A=DaytonaWheelAdmission;
        const auto p=Parse("ID\n0 1 2 -60000 0 60000 0 60000 -60000 -60000 60000 -1 -1 -1 -1 -1 0 1\npaddle_release_rearm steering_center_rearm pedals_release_rearm");
        const auto ms=[](int n){return SelectedWheelState::Clock::time_point{}+std::chrono::milliseconds(n);};
        SelectedWheelState state(p);DaytonaWheelAdmissionJournal journal;
        std::array<std::int32_t,8> raw{30000,-60000,60000};
        auto poll=[&](int n,unsigned buttons){return state.PublishFromPoll("ID",raw,7,buttons,2,ms(n),ms(n+1));};
        CHECK(!poll(1,1));
        auto blocked=state.Read(ms(2));
        CHECK(!blocked.fresh&&blocked.admission==A::RearmRequired&&blocked.rearm_mask==15);
        CHECK(blocked.cabinet.steering==128&&blocked.cabinet.gas==32&&blocked.cabinet.brake==32);
        CHECK(journal.Observe(blocked)&&!journal.Observe(blocked));
        raw[0]=0;raw[1]=60000;CHECK(!poll(3,0));
        blocked=state.Read(ms(4));CHECK(blocked.rearm_mask==DaytonaRearmBrake&&journal.Observe(blocked));
        raw[2]=-60000;CHECK(poll(5,0));
        auto live=state.Read(ms(6));CHECK(live.fresh&&live.admission==A::Live&&live.rearm_mask==0&&journal.Observe(live));
        const auto preview=state.ReadCabinet(false,ms(300));CHECK(preview.admission==A::SampleExpired&&!preview.fresh);
        CHECK(state.Read(ms(6)).fresh);
        state.SetSuspended(true,ms(7));CHECK(state.Read(ms(7)).admission==A::Paused);
        state.SetSuspended(false,ms(8));CHECK(state.Read(ms(8)).admission==A::Waiting);
        CHECK(!poll(8,0));CHECK(poll(9,0));
        state.SetProviderAvailable(false,ms(11));CHECK(state.Read(ms(11)).admission==A::ProviderClosed);
        state.SetSuspended(true,ms(11));CHECK(state.Read(ms(11)).admission==A::ProviderClosed);
        state.SetSuspended(false,ms(11));CHECK(state.Read(ms(11)).admission==A::ProviderClosed);
        state.ResetGear(ms(11));CHECK(state.Read(ms(11)).admission==A::ProviderClosed);
        state.SetProviderAvailable(true,ms(12));CHECK(poll(13,0));
        state.Lost("ID",ms(15));CHECK(state.Read(ms(15)).admission==A::DeviceLost);
        CHECK(poll(16,0));state.ResetGear(ms(18));CHECK(state.Read(ms(18)).admission==A::Reset);
        CHECK(poll(19,0));state.Finish();CHECK(state.Read(ms(21)).admission==A::Finished);
        SelectedWheelState invalid(Parse("invalid"));CHECK(invalid.Read().admission==A::InvalidProfile);
        for(unsigned i=0;i<300;++i){live.generation=i+1;journal.Observe(live);}
        CHECK(journal.Count()==256&&!journal.Observe(blocked));
        CHECK(!journal.Observe(SelectedWheelSample{}));
    }
    {
        const auto p=Parse("ID\n0 1 2 -60000 0 60000 0 60000 -60000 -60000 60000 -1 -1 -1 -1 -1 0 1\npaddle_release_rearm pedals_release_rearm");
        using Clock=SelectedWheelState::Clock;
        const auto ms=[](int n){return Clock::time_point{}+std::chrono::milliseconds(n);};
        SelectedWheelState state(p);
        std::array<std::int32_t,8> raw{0,60000,-60000};
        auto poll=[&](int start,int end,unsigned bits){return state.PublishFromPoll("ID",raw,7,bits,2,ms(start),ms(end));};
        CHECK(poll(1,2,0));CHECK(poll(3,4,2));
        state.SetProviderAvailable(false,ms(5));
        CHECK(!state.Read(ms(5)).fresh&&state.ReadGear(true,ms(5)).count==0);
        CHECK(!poll(6,7,0));
        state.SetSuspended(true,ms(8));state.SetSuspended(false,ms(9));
        CHECK(!poll(10,11,0));
        state.SetProviderAvailable(true,ms(12));
        CHECK(!poll(11,13,0)&&!poll(12,13,0)&&!poll(14,15,2));
        CHECK(poll(16,17,0)&&state.Read(ms(17)).fresh);
        state.ResetGear(ms(18));CHECK(!poll(17,19,0));
        CHECK(poll(20,21,0));state.Finish();
        state.SetProviderAvailable(false,ms(22));state.SetProviderAvailable(true,ms(23));
        CHECK(!poll(24,25,0));
        auto* f=std::tmpfile();CHECK(f);
        DaytonaWheelProbe probe(f,"ID");
        auto observe=[&](int start,int end){return probe.PublishFromPoll("ID",raw,7,0,2,ms(start),ms(end),[&]{return ms(end);});};
        probe.SetProviderAvailable(false,ms(1));CHECK(!observe(2,3));
        probe.SetProviderAvailable(true,ms(4));CHECK(observe(5,6));
        probe.SetProviderAvailable(false,ms(7));CHECK(!observe(8,9));
        probe.SetSuspended(true,ms(10));probe.SetSuspended(false,ms(11));
        CHECK(!observe(12,13));
        probe.SetProviderAvailable(true,ms(14));CHECK(!observe(13,15)&&!observe(14,15));
        CHECK(observe(16,17));probe.ResetBoundary(ms(18));CHECK(!observe(17,19));
        CHECK(observe(20,21));
        DaytonaWheelProbeReport report;
        CHECK(probe.Finish(report)&&report.status==DaytonaWheelProbeTerminal::Sealed&&report.rows==5&&report.live_rows==3);
        probe.SetProviderAvailable(false,ms(22));probe.SetProviderAvailable(true,ms(23));CHECK(!observe(24,25));
        std::rewind(f);char line[512];CHECK(std::fgets(line,sizeof(line),f));
        for(const char* prefix:{"1\t0\tS\t","2\t1\tL\t","3\t11\tS\t","4\t12\tL\t","5\t15\tS\t"})
            CHECK(std::fgets(line,sizeof(line),f)&&std::string_view(line).find(prefix)==0);
        CHECK(!std::fgets(line,sizeof(line),f));std::fclose(f);
    }
    {
        // Real provider publication and chronological gear consumption:
        // a paddle pressed while a direct gear wins must not be resurrected
        // by a subsequent selector gap or alternating paddle assertions.
        const auto p=Parse("ID\n0 1 2 -60000 0 60000 0 60000 -60000 -60000 60000 -1 0 -1 -1 -1 1 2\npaddle_release_rearm");
        CHECK(p.mode==SelectedWheelMode::Explicit);
        SelectedWheelState selected(p);
        using Clock=SelectedWheelState::Clock;
        const auto ms=[](int n){return Clock::time_point{}+std::chrono::milliseconds(n);};
        std::array<std::int32_t,8> raw{0,60000,-60000};
        auto poll=[&](int n,std::uint32_t bits){return selected.PublishFromPoll("ID",raw,7,bits,3,ms(n),ms(n+1));};
        std::uint8_t previous=0x60,gear=0;std::uint64_t generation=0;
        auto consume=[&](int n){gear=StepSelectedDaytonaGear(selected.ReadGear(true,ms(n)),0,gear,previous,generation);};
        CHECK(poll(1,0));consume(2);CHECK(gear==0);
        CHECK(poll(3,5));consume(4);CHECK(gear==1);
        CHECK(poll(5,2));CHECK(poll(7,4));consume(8);CHECK(gear==1);
        raw[1]=-60000;
        CHECK(poll(9,4)&&selected.Read(ms(10)).cabinet.gas==224);
        consume(10);CHECK(gear==1);
        CHECK(poll(11,0));CHECK(poll(13,4));consume(14);CHECK(gear==2);
        CHECK(poll(15,1));CHECK(poll(17,5));CHECK(poll(19,4));consume(20);CHECK(gear==1);
        CHECK(poll(21,0));CHECK(poll(23,4));consume(24);CHECK(gear==2);
        selected.Lost("ID",ms(25));CHECK(!poll(26,4));CHECK(poll(28,0));
        consume(29);CHECK(gear==0);CHECK(poll(30,4));consume(31);CHECK(gear==1);
    }
    {
        const auto p=Parse("ID\n0 1 2 -60000 0 60000 0 60000 -60000 -60000 60000 -1 -1 -1 -1 -1 0 1\npaddle_release_rearm steering_center_rearm pedals_release_rearm");
        CHECK(p.mode==SelectedWheelMode::Explicit&&p.paddle_release_rearm);
        CHECK(Parse("ID\n0 1 2 -60000 0 60000 0 60000 -60000 -60000 60000 -1 -1 -1 -1 -1 -1 -1\npaddle_release_rearm").mode==SelectedWheelMode::Invalid);
        CHECK(Parse("ID\n0 1 2 -60000 0 60000 0 60000 -60000 -60000 60000 -1 -1 -1 -1 -1 0 1\npaddle_release_rearm paddle_release_rearm").mode==SelectedWheelMode::Invalid);
        SelectedWheelState selected(p);
        using Clock=SelectedWheelState::Clock;
        const auto ms=[](int n){return Clock::time_point{}+std::chrono::milliseconds(n);};
        std::array<std::int32_t,8> raw{0,60000,-60000};
        auto poll=[&](int n,std::uint32_t bits){return selected.PublishFromPoll("ID",raw,7,bits,2,ms(n),ms(n+1));};
        CHECK(!poll(1,1)&&!selected.Read(ms(2)).fresh);
        CHECK(!poll(3,2)&&!poll(5,3)&&!poll(6,0));
        raw[0]=30000;CHECK(!poll(7,0));raw[0]=0;raw[1]=-60000;CHECK(!poll(9,0));
        raw[1]=60000;CHECK(poll(11,0));
        std::uint8_t previous=0x60,gear=0;std::uint64_t generation=0;
        auto consume=[&](int n){gear=StepSelectedDaytonaGear(selected.ReadGear(true,ms(n)),0,gear,previous,generation);};
        consume(12);CHECK(gear==0);
        CHECK(poll(13,2));consume(14);CHECK(gear==1);
        CHECK(poll(15,2));consume(16);CHECK(gear==1);
        // Consume a simultaneous paddle chord, alternating held switches
        // without an all-release observation. No phantom shift; ADC stays live.
        raw[0]=30000;
        CHECK(poll(17,3)&&selected.Read(ms(18)).cabinet.steering>128);
        CHECK(poll(19,1));CHECK(poll(21,2));consume(22);CHECK(gear==1);
        CHECK(poll(23,0));CHECK(poll(25,2));consume(26);CHECK(gear==2);
        raw[0]=0;
        selected.Lost("ID",ms(27));CHECK(!poll(28,2));CHECK(poll(30,0));consume(31);CHECK(gear==0);
        CHECK(poll(32,2));consume(33);CHECK(gear==1);
        selected.SetSuspended(true,ms(34));CHECK(!poll(35,0));
        selected.SetSuspended(false,ms(37));CHECK(!poll(38,1));CHECK(poll(40,0));
        selected.ResetGear(ms(42));CHECK(!poll(43,3));CHECK(poll(45,0));
        CHECK(!selected.Read(ms(300)).fresh);CHECK(!poll(301,1));CHECK(poll(303,0));
        selected.Finish();CHECK(!poll(305,0));
    }
    {
        const auto p=Parse("ID\n0 1 2 -60000 0 60000 1 60000 -60000 -60000 60000 4 0 1 2 3 -1 -1\nsteering_center_rearm pedals_release_rearm shifter_neutral_rearm deadzone 0.1 0 0");
        CHECK(p.mode==SelectedWheelMode::Explicit&&p.steering_center_rearm);
        CHECK(Parse("ID\n0 1 2 -60000 0 60000 0 60000 -60000 -60000 60000 -1 -1 -1 -1 -1 -1 -1\nsteering_center_rearm steering_center_rearm").mode==SelectedWheelMode::Invalid);
        SelectedWheelState selected(p);
        using Clock=SelectedWheelState::Clock;
        const auto ms=[](int n){return Clock::time_point{}+std::chrono::milliseconds(n);};
        std::array<std::int32_t,8> raw{30000,60000,-60000};
        auto poll=[&](int n,std::uint32_t bits){return selected.PublishFromPoll("ID",raw,7,bits,5,ms(n),ms(n+1));};
        CHECK(!poll(1,16)&&!selected.Read(ms(2)).fresh);
        raw[0]=5000;raw[1]=-60000;CHECK(!poll(3,16));
        raw[1]=60000;CHECK(!poll(5,1));
        CHECK(!poll(6,16)); // same-tick completion fence
        CHECK(poll(7,16)&&selected.Read(ms(8)).cabinet.steering==128);
        raw[0]=-30000;CHECK(poll(9,1)&&selected.Read(ms(10)).cabinet.steering>128);
        selected.Lost("ID",ms(11));CHECK(!poll(12,16));
        raw[0]=-5000;CHECK(poll(14,16));
        selected.SetSuspended(true,ms(16));CHECK(!poll(17,16));
        selected.SetSuspended(false,ms(19));raw[0]=30000;CHECK(!poll(20,16));
        raw[0]=0;CHECK(poll(22,16));selected.ResetGear(ms(24));
        raw[0]=-30000;CHECK(!poll(25,16));raw[0]=0;CHECK(poll(27,16));
        CHECK(!selected.Read(ms(300)).fresh);raw[0]=30000;CHECK(!poll(301,16));
        raw[0]=0;CHECK(poll(303,16));selected.Finish();CHECK(!poll(305,16));
    }
    {
        const auto p=Parse("ID\n0 1 2 -60000 0 60000 0 60000 -60000 -60000 60000 4 0 1 2 3 -1 -1\nshifter_neutral_rearm pedals_release_rearm");
        CHECK(p.mode==SelectedWheelMode::Explicit&&p.shifter_neutral_rearm&&!p.hpattern_release_neutral);
        CHECK(Parse("ID\n0 1 2 -60000 0 60000 0 60000 -60000 -60000 60000 4 0 1 2 -1 -1 -1\nshifter_neutral_rearm").mode==SelectedWheelMode::Invalid);
        CHECK(Parse("ID\n0 1 2 -60000 0 60000 0 60000 -60000 -60000 60000 4 0 1 2 3 -1 5\nshifter_neutral_rearm").mode==SelectedWheelMode::Invalid);
        SelectedWheelState selected(p);
        using Clock=SelectedWheelState::Clock;
        const auto ms=[](int n){return Clock::time_point{}+std::chrono::milliseconds(n);};
        std::array<std::int32_t,8> raw{0,60000,-60000};
        auto poll=[&](int n,std::uint32_t bits){return selected.PublishFromPoll("ID",raw,7,bits,5,ms(n),ms(n+1));};
        CHECK(!poll(1,0)); // no switch is not an observed neutral
        CHECK(!poll(3,17)); // neutral and gear conflict
        raw[2]=60000;CHECK(!poll(5,16));
        raw[2]=-60000;CHECK(!poll(6,16)); // equal-tick loss fence
        CHECK(poll(7,16)&&selected.Read(ms(8)).gear_bits==1);
        CHECK(poll(9,1)&&selected.Read(ms(10)).gear_bits==2);
        std::uint8_t previous=0x60,gear=0;std::uint64_t generation=0;
        auto consume=[&](int n){gear=StepSelectedDaytonaGear(selected.ReadGear(true,ms(n)),0,gear,previous,generation);};
        consume(10);CHECK(gear==1);
        // A live five-switch gap or conflicting position must not retain
        // the prior engaged gear. This does not assert physical neutral.
        raw[1]=-60000;
        CHECK(poll(11,0)&&selected.Read(ms(12)).cabinet.gas==224);
        consume(12);CHECK(gear==0);
        CHECK(poll(13,2));consume(14);CHECK(gear==2);
        CHECK(poll(15,6));consume(16);CHECK(gear==0);
        CHECK(poll(17,8));consume(18);CHECK(gear==4);
        // Loss/reset still demands an actual exclusive neutral switch.
        raw[1]=60000;
        selected.ResetGear(ms(19));CHECK(!poll(20,0));CHECK(poll(22,16));
        selected.SetSuspended(true,ms(24));CHECK(!poll(25,16));
        selected.SetSuspended(false,ms(27));CHECK(!poll(28,17));CHECK(poll(30,16));
        selected.Lost("ID",ms(32));CHECK(!poll(33,2));CHECK(poll(35,16));
        selected.Finish();CHECK(!poll(37,16));
    }
    {
        const auto profile=Parse("ID\n0 1 2 -60000 0 60000 0 60000 -60000 -60000 60000 -1 0 1 2 3 -1 -1\nshifter_neutral_rearm hpattern_release_neutral pedals_release_rearm");
        CHECK(profile.mode==SelectedWheelMode::Explicit&&profile.shifter_neutral_rearm);
        CHECK(Parse("ID\n0 1 2 -60000 0 60000 0 60000 -60000 -60000 60000 -1 0 1 2 3 -1 -1\nshifter_neutral_rearm").mode==SelectedWheelMode::Invalid);
        CHECK(Parse("ID\n0 1 2 -60000 0 60000 0 60000 -60000 -60000 60000 -1 0 1 2 3 -1 -1\nhpattern_release_neutral shifter_neutral_rearm shifter_neutral_rearm").mode==SelectedWheelMode::Invalid);
        SelectedWheelState selected(profile);
        using Clock=SelectedWheelState::Clock;
        const auto ms=[](int n){return Clock::time_point{}+std::chrono::milliseconds(n);};
        std::array<std::int32_t,8> raw{0,60000,-60000};
        auto poll=[&](int n,std::uint32_t buttons){return selected.PublishFromPoll("ID",raw,7,buttons,4,ms(n),ms(n+1));};
        CHECK(!poll(1,1)&&!selected.Read(ms(2)).fresh);
        CHECK(!poll(3,3)&&!selected.Read(ms(4)).fresh); // conflicting gears are not physical neutral
        raw[1]=-60000;CHECK(!poll(5,0));
        raw[1]=60000;CHECK(!poll(6,0)); // same tick as revoked completion
        CHECK(poll(7,0)&&selected.Read(ms(8)).gear_bits==1);
        CHECK(poll(9,2));
        std::uint8_t previous=0x60;std::uint64_t generation=0;
        CHECK(StepSelectedDaytonaGear(selected.ReadGear(true,ms(10)),0,0,previous,generation)==2);
        selected.Lost("ID",ms(11));CHECK(!poll(12,2));
        CHECK(poll(14,0));CHECK(poll(16,4));
        selected.SetSuspended(true,ms(18));CHECK(!poll(19,4));
        selected.SetSuspended(false,ms(21));CHECK(!poll(22,4));
        CHECK(poll(24,0));CHECK(poll(26,8));
        selected.ResetGear(ms(28));CHECK(!poll(29,8));CHECK(poll(31,0));
        CHECK(poll(33,1));CHECK(!poll(285,1));CHECK(poll(287,0));
        selected.Finish();CHECK(!poll(289,0));
    }
    {
        const auto profile=Parse("ID\n0 1 2 -60000 0 60000 0 60000 -60000 -60000 60000 -1 -1 -1 -1 -1 0 1\npedals_release_rearm");
        CHECK(profile.mode==SelectedWheelMode::Explicit&&profile.pedals_release_rearm);
        CHECK(Parse("ID\n0 1 2 -60000 0 60000 0 60000 -60000 -60000 60000 -1 -1 -1 -1 -1 0 1\npedals_release_rearm pedals_release_rearm").mode==SelectedWheelMode::Invalid);
        SelectedWheelState selected(profile);
        using Clock=SelectedWheelState::Clock;
        const auto ms=[](int n){return Clock::time_point{}+std::chrono::milliseconds(n);};
        std::array<std::int32_t,8> raw{0,-60000,-60000}; // gas held
        auto poll=[&](int start,int finish,std::uint32_t buttons=0){
            return selected.PublishFromPoll("ID",raw,7,buttons,2,ms(start),ms(finish));
        };
        CHECK(!poll(1,2,2)&&!selected.Read(ms(2)).fresh);
        CHECK(selected.ReadGear(true,ms(2)).count==0);
        raw={0,60000,60000}; // brake held, gas released is insufficient
        CHECK(!poll(3,4,2)&&!selected.Read(ms(4)).fresh);
        raw={0,60000,-60000};
        CHECK(!poll(4,5,2)); // same completion tick was revoked
        CHECK(poll(5,6,2)&&selected.Read(ms(6)).fresh);
        std::uint8_t previous=0x60;std::uint64_t generation=0;
        CHECK(StepSelectedDaytonaGear(selected.ReadGear(true,ms(6)),0,0,previous,generation)==0);
        raw={0,-60000,-60000};
        CHECK(poll(7,8,0)&&selected.Read(ms(8)).cabinet.gas==224);
        CHECK(StepSelectedDaytonaGear(selected.ReadGear(true,ms(8)),0,0,previous,generation)==0);
        CHECK(poll(9,10,2));
        CHECK(StepSelectedDaytonaGear(selected.ReadGear(true,ms(10)),0,0,previous,generation)==1);
        selected.SetSuspended(true,ms(11));
        CHECK(!poll(12,13)&&!selected.Read(ms(13)).fresh);
        selected.SetSuspended(false,ms(14));
        CHECK(!poll(15,16)&&selected.Read(ms(16)).cabinet.gas==32);
        raw={0,60000,-60000};
        CHECK(poll(17,18));
        raw={0,-60000,-60000};
        CHECK(poll(19,20));
        selected.ResetGear(ms(21));
        CHECK(!poll(22,23)&&!selected.Read(ms(23)).fresh);
        raw={0,60000,-60000};CHECK(poll(24,25));
        raw={0,-60000,-60000};
        CHECK(!poll(276,277)&&!selected.Read(ms(277)).fresh); // expired previous sample
        raw={0,60000,-60000};CHECK(poll(278,279));
        selected.Lost("ID",ms(280));raw={0,-60000,-60000};
        CHECK(!poll(281,282)&&selected.ReadGear(true,ms(282)).count==0);
        raw={0,60000,-60000};CHECK(poll(283,284));
        selected.Finish();CHECK(!poll(285,286)&&!selected.Read(ms(286)).fresh);
    }
    {
        const auto profile=Parse("ID\n0 1 2 -60000 0 60000 1 0 60000 60000 0 -1 -1 -1 -1 -1 -1 -1\ndeadzone .125 0 0 steering_saturation .25 .125");
        CHECK(profile.mode==SelectedWheelMode::Explicit);
        SelectedWheelState selected(profile);
        const auto t=SelectedWheelState::Clock::time_point{};
        std::array<std::int32_t,8> raw{45000,0,60000};
        CHECK(selected.PublishFromPoll("ID",raw,7,0,0,t,t));
        CHECK(selected.Read(t).cabinet.steering==32);
        raw[0]=-52500;
        CHECK(selected.PublishFromPoll("ID",raw,7,0,0,t,t));
        CHECK(selected.Read(t).cabinet.steering==224);
        raw[0]=26250;
        CHECK(selected.PublishFromPoll("ID",raw,7,0,0,t,t));
        CHECK(selected.Read(t).cabinet.steering==80);
        selected.Lost("ID",t);
        CHECK(selected.Read(t).cabinet.steering==128);
        CHECK(Parse("ID\n0 1 2 -60000 0 60000 1 0 60000 60000 0 -1 -1 -1 -1 -1 -1 -1\nsteering_saturation .26 0").mode==SelectedWheelMode::Invalid);
        CHECK(Parse("ID\n0 1 2 -60000 0 60000 1 0 60000 60000 0 -1 -1 -1 -1 -1 -1 -1\nsteering_saturation 0 0 steering_saturation 0 0").mode==SelectedWheelMode::Invalid);
    }
    CHECK(DaytonaWheelIdHex(" Exact ID ")=="20457861637420494420");
    CHECK(DaytonaWheelIdHex("\xEA\xB0\x80")=="eab080");
    CHECK(DaytonaWheelIdHex("\xC3\xA9")=="c3a9");
    CHECK(DaytonaWheelIdHex("e\xCC\x81")=="65cc81");
    CHECK(DaytonaWheelIdHex("\xF0\x9F\x98\x80")=="f09f9880");
    CHECK(DaytonaWheelIdHex("").empty()&&DaytonaWheelIdHex("bad\tid").empty());
    CHECK(DaytonaWheelIdHex(std::string(1024,'a')).size()==2048);
    CHECK(DaytonaWheelIdHex(std::string(1025,'a')).empty());
    // Shared gameplay/profile and read-only probe admission rejects malformed
    // UTF-8, without rewriting valid IDs or conflating canonical variants.
    for(const std::string& bad: {std::string("\x80"),std::string("\xc0\xaf"),
        std::string("\xe0\x80\xaf"),std::string("\xed\xa0\x80"),
        std::string("\xf4\x90\x80\x80"),std::string("\xf0\x9f\x98"),
        std::string("\xe2\x28\xa1"),std::string("bad\0id",6)}){
        CHECK(!DaytonaValidWheelId(bad)&&!DaytonaWheelProbe::ValidId(bad)&&DaytonaWheelIdHex(bad).empty());
        std::istringstream invalid(bad+"\n0 1 2 -65536 0 65536 0 -65536 65536 -65536 65536 -1 -1 -1 -1 -1 -1 -1");
        CHECK(SelectedWheelProfile::Parse(invalid).mode==SelectedWheelMode::Invalid);
    }
    for(const std::string_view good: {"  \xea\xb0\x80  ","\xc3\xa9","e\xcc\x81","\xf0\x9f\x98\x80","\xf4\x8f\xbf\xbf"}){
        CHECK(DaytonaValidWheelId(good)&&DaytonaWheelProbe::ValidId(good));
        std::istringstream valid(std::string(good)+"\n0 1 2 -65536 0 65536 0 -65536 65536 -65536 65536 -1 -1 -1 -1 -1 -1 -1");
        const auto profile=SelectedWheelProfile::Parse(valid);
        CHECK(profile.mode==SelectedWheelMode::Explicit&&profile.id==good);
    }
    auto p=Parse("MOZA R3 exact ID\r\n0 2 3 -60000 0 60000 0 60000 -60000 -60000 60000 0 1 2 3 4 5 6");
    CHECK(p.mode==SelectedWheelMode::Explicit&&p.GearOverride());
    SelectedWheelState s(p);auto now=SelectedWheelState::Clock::now();
    CHECK(s.SelectedSteeringAxis(p.id)==0&&s.SelectedSteeringAxis("Other device")==-1);
    CHECK(s.SelectedSteeringAxis("moza R3 exact ID")==-1);
    SelectedWheelState steering_axis_native;
    CHECK(steering_axis_native.SelectedSteeringAxis(p.id)==-1);
    auto alternate_steering_profile=p;alternate_steering_profile.axes={3,0,2};
    SelectedWheelState other_steering_slot(alternate_steering_profile);
    CHECK(other_steering_slot.SelectedSteeringAxis(p.id)==3);
    CHECK(s.Read(now).mode==SelectedWheelMode::Explicit&&!s.Read(now).fresh);
    std::array<std::int32_t,8> axes{};axes[0]=-60000;axes[2]=-60000;axes[3]=60000;
    CHECK(!s.Publish("Other device",axes,13,2,7,now)&&!s.Read(now).fresh);
    CHECK(s.Publish(p.id,axes,13,2,7,now));auto a=s.Read(now);
    CHECK(a.fresh&&a.cabinet.steering==32&&a.cabinet.gas==224&&a.cabinet.brake==224&&a.gear_bits==2);
    CHECK(!s.Read(now+std::chrono::milliseconds(251)).fresh);
    CHECK(s.Publish(p.id,axes,13,64,7,now+std::chrono::seconds(1)));
    s.Lost("Other device");CHECK(s.Read(now+std::chrono::seconds(1)).fresh);
    s.Lost(p.id,now+std::chrono::seconds(1));a=s.Read(now+std::chrono::seconds(1));
    CHECK(!a.fresh&&a.cabinet.steering==128&&a.cabinet.gas==32&&a.cabinet.brake==32);
    CHECK(!s.Publish(p.id,axes,5,64,7,now+std::chrono::seconds(2)));
    CHECK(!s.Publish(p.id,axes,13,64,6,now+std::chrono::seconds(2)));
    // Loss and reacquisition can occur between original gear reads.
    SelectedWheelState reconnect(p);
    CHECK(reconnect.Publish(p.id,axes,13,64,7,now));
    auto first=reconnect.Read(now);
    reconnect.Lost(p.id,now);reconnect.Lost(p.id,now);
    CHECK(reconnect.Publish(p.id,axes,13,64,7,now+std::chrono::milliseconds(1)));
    auto second=reconnect.Read(now+std::chrono::milliseconds(1));
    CHECK(second.fresh&&second.generation==first.generation+1);
    CHECK(reconnect.Publish(p.id,axes,13,64,7,now+std::chrono::seconds(1)));
    CHECK(reconnect.Read(now+std::chrono::seconds(1)).generation==second.generation+1);
    // A complete fast paddle press/release must survive unrelated ADC and
    // read-only debugger accesses before the next actual gearbox read.
    SelectedWheelState journal(p);
    std::uint8_t previous=0x60,gear=0;std::uint64_t generation=0;
    CHECK(journal.Publish(p.id,axes,13,0,7,now));
    CHECK(journal.Publish(p.id,axes,13,64,7,now+std::chrono::milliseconds(1)));
    CHECK(journal.Publish(p.id,axes,13,0,7,now+std::chrono::milliseconds(2)));
    CHECK(journal.Publish(p.id,axes,13,64,7,now+std::chrono::milliseconds(3)));
    CHECK(journal.Publish(p.id,axes,13,0,7,now+std::chrono::milliseconds(4)));
    const auto t=now+std::chrono::milliseconds(4);
    CHECK(journal.Read(t).fresh&&journal.Read(t).gear_bits==0);
    auto peek=journal.ReadGear(false,t);
    CHECK(peek.count==5&&peek.transitions[1]==0x40&&peek.transitions[4]==0);
    auto preview_previous=previous;auto preview_generation=generation;
    CHECK(StepSelectedDaytonaGear(peek,0,gear,preview_previous,preview_generation)==2);
    const auto consumed=journal.ReadGear(true,t);
    CHECK(consumed.count==5);
    gear=StepSelectedDaytonaGear(consumed,0,gear,previous,generation);CHECK(gear==2);
    const auto held=journal.ReadGear(true,t);
    CHECK(held.count==0&&StepSelectedDaytonaGear(held,0,gear,previous,generation)==2);
    // Direct fourth wins over simultaneous up; a held input never repeats.
    CHECK(journal.Publish(p.id,axes,13,0x50,7,t));
    gear=StepSelectedDaytonaGear(journal.ReadGear(true,t),0,gear,previous,generation);CHECK(gear==4);
    journal.Lost(p.id,t);
    CHECK(journal.Publish(p.id,axes,13,64,7,t));
    gear=StepSelectedDaytonaGear(journal.ReadGear(true,t),0,gear,previous,generation);
    CHECK(gear==0&&previous==0x40);
    CHECK(journal.Publish(p.id,axes,13,0,7,t));
    CHECK(journal.Publish(p.id,axes,13,64,7,t));
    journal.ResetGear(t);previous=0x60;gear=0;
    CHECK(StepSelectedDaytonaGear(journal.ReadGear(true,t),0,gear,previous,generation)==0);
    // The actual provider's first-32 payload is identical for selected
    // gameplay and probe. Invalid unused/available slots and out-of-count
    // button bits must revoke instead of admitting a partial sample.
    {
        SelectedWheelState strict(p);
        auto* raw=std::tmpfile();CHECK(raw);
        DaytonaWheelProbe raw_probe(raw,p.id);
        const auto at=[&](int offset){return t+std::chrono::milliseconds(offset);};
        CHECK(strict.PublishFromPoll(p.id,axes,13,0,7,at(0),at(1)));
        CHECK(raw_probe.PublishFromPoll(p.id,axes,13,0,7,at(0),at(1)));
        auto invalid=axes;invalid[1]=65537;
        CHECK(!strict.PublishFromPoll(p.id,invalid,15,0,7,at(2),at(3)));
        CHECK(raw_probe.PublishFromPoll(p.id,invalid,15,0,7,at(2),at(3)));
        CHECK(!strict.Read(at(3)).fresh&&strict.ReadGear(false,at(3)).count==0);
        CHECK(!strict.PublishFromPoll(p.id,axes,13,0,7,at(3),at(4)));
        CHECK(!raw_probe.PublishFromPoll(p.id,axes,13,0,7,at(3),at(4)));
        CHECK(strict.PublishFromPoll(p.id,axes,13,0,7,at(4),at(5)));
        CHECK(raw_probe.PublishFromPoll(p.id,axes,13,0,7,at(4),at(5)));
        CHECK(!strict.PublishFromPoll(p.id,axes,13,128,7,at(6),at(7)));
        CHECK(raw_probe.PublishFromPoll(p.id,axes,13,128,7,at(6),at(7)));
        const auto neutral=strict.Read(at(7));
        CHECK(!neutral.fresh&&neutral.cabinet.steering==128&&neutral.cabinet.gas==32&&neutral.cabinet.brake==32);
        invalid=axes;invalid[1]=1;
        CHECK(!DaytonaValidWheelPollPayload(invalid,13,0,7));
        CHECK(!DaytonaValidWheelPollPayload(axes,13,0,33));
        CHECK(DaytonaValidWheelPollPayload(axes,13,0x80000000u,32));
        CHECK(strict.PublishFromPoll(p.id,axes,13,0,7,at(8),at(9)));
        CHECK(raw_probe.PublishFromPoll(p.id,axes,13,0,7,at(8),at(9)));
        DaytonaWheelProbeReport seal;
        CHECK(raw_probe.Finish(seal)&&seal.rows==5&&seal.live_rows==3);
        std::fclose(raw);
    }
    // Exercise the actual provider admission and original gearbox consumer:
    // multiple physical direct switches are neutral, even with a held paddle.
    // Native unselected GEARS priority remains untouched.
    {
        SelectedWheelState conflict(p);
        std::uint8_t prev=0x60,current=0;std::uint64_t gen=0;
        const auto at=[&](int offset){return t+std::chrono::milliseconds(offset);};
        const auto poll=[&](std::uint32_t bits,int offset){
            return conflict.PublishFromPoll(p.id,axes,13,bits,7,at(offset),at(offset+1));
        };
        const auto read=[&](int offset){
            current=StepSelectedDaytonaGear(conflict.ReadGear(true,at(offset)),0,current,prev,gen);
            return current;
        };
        CHECK(poll(8,0)&&read(1)==3);
        CHECK(poll(0x4c,2)&&conflict.Read(at(3)).gear_bits==0x41&&read(3)==0);
        CHECK(poll(0x40,4)&&read(5)==0);
        CHECK(poll(0,6)&&read(7)==0);
        CHECK(poll(0x40,8)&&read(9)==1);
        CHECK(poll(0x11,10)&&read(11)==0);
        CHECK(poll(0x10,12)&&read(13)==4);
        CHECK(conflict.Read(at(13)).fresh&&conflict.Read(at(13)).cabinet.gas==224);
        std::uint8_t native_prev=0;
        CHECK(DaytonaGearStep(0x0c,0,native_prev)==2);
    }
    // A real pause boundary discards pending shifts and analog state; a
    // provider that still polls while paused cannot re-arm the sample.
    SelectedWheelState paused(p);
    previous=0x60;gear=0;generation=0;
    CHECK(paused.Publish(p.id,axes,13,0,7,t));
    CHECK(paused.Publish(p.id,axes,13,64,7,t));
    paused.SetSuspended(true,t);
    CHECK(!paused.Read(t).fresh&&paused.ReadGear(false,t).count==0);
    CHECK(!paused.Publish(p.id,axes,13,0,7,t));
    paused.SetSuspended(true,t);
    paused.SetSuspended(false,t);
    CHECK(!paused.Read(t).fresh);
    CHECK(!paused.Publish(p.id,axes,13,64,7,t-std::chrono::milliseconds(1)));
    CHECK(!paused.Read(t).fresh);
    CHECK(paused.Publish(p.id,axes,13,64,7,t));
    gear=StepSelectedDaytonaGear(paused.ReadGear(true,t),0,gear,previous,generation);
    CHECK(gear==0&&previous==0x40&&generation==1);
    CHECK(paused.Publish(p.id,axes,13,0,7,t));
    CHECK(paused.Publish(p.id,axes,13,64,7,t));
    gear=StepSelectedDaytonaGear(paused.ReadGear(true,t),0,gear,previous,generation);
    CHECK(gear==1);
    paused.ResetGear(t);previous=0x60;
    CHECK(!paused.Read(t).fresh&&paused.Read(t).cabinet.steering==128&&
          paused.Read(t).cabinet.gas==32&&paused.Read(t).cabinet.brake==32);
    CHECK(StepSelectedDaytonaGear(paused.ReadGear(true,t),0,gear,previous,generation)==0);
    CHECK(paused.Publish(p.id,axes,13,64,7,t));
    CHECK(StepSelectedDaytonaGear(paused.ReadGear(true,t),0,0,previous,generation)==0);
    // The actual provider supplies poll-start time, not publication time.
    // A delayed poll must not replay a paddle across reset/postload.
    SelectedWheelState reset_boundary(p);
    const auto boundary=t+std::chrono::milliseconds(10);
    CHECK(reset_boundary.Publish(p.id,axes,13,0,7,t));
    reset_boundary.ResetGear(boundary);
    CHECK(!reset_boundary.Publish(p.id,axes,13,64,7,t+std::chrono::milliseconds(9)));
    CHECK(reset_boundary.ReadGear(false,boundary).count==0&&!reset_boundary.Read(boundary).fresh);
    previous=0x60;generation=0;gear=0;
    CHECK(reset_boundary.Publish(p.id,axes,13,0,7,boundary));
    CHECK(reset_boundary.Publish(p.id,axes,13,64,7,boundary));
    CHECK(StepSelectedDaytonaGear(reset_boundary.ReadGear(true,boundary),0,gear,previous,generation)==1);
    // Completion after the 250 ms budget cannot enqueue stale levels or
    // edges. An obsolete failed poll cannot revoke a newer admitted sample.
    SelectedWheelState delayed_poll(p);
    CHECK(delayed_poll.PublishFromPoll(p.id,axes,13,0,7,t,t+std::chrono::milliseconds(250)));
    const auto completed=t+std::chrono::milliseconds(250);
    // Overlapping successes and failures cannot overwrite or revoke a
    // completed poll, even when their own start is later than its start.
    CHECK(!delayed_poll.PublishFromPoll(p.id,axes,13,64,7,boundary,completed));
    CHECK(!delayed_poll.PublishFromPoll(p.id,axes,13,64,7,t,t+std::chrono::milliseconds(251)));
    CHECK(delayed_poll.Read(completed).fresh&&delayed_poll.Read(completed).gear_bits==0);
    delayed_poll.Lost(p.id,boundary);
    CHECK(delayed_poll.Read(completed).fresh);
    CHECK(!delayed_poll.PublishFromPoll(p.id,axes,13,64,7,completed,completed+std::chrono::milliseconds(251)));
    CHECK(!delayed_poll.Read(completed+std::chrono::milliseconds(251)).fresh);
    const auto after_timeout=completed+std::chrono::milliseconds(252);
    CHECK(!delayed_poll.PublishFromPoll(p.id,axes,13,0,7,boundary,boundary));
    CHECK(delayed_poll.PublishFromPoll(p.id,axes,13,0,7,after_timeout,after_timeout));
    CHECK(!delayed_poll.PublishFromPoll(p.id,axes,13,64,7,t,t+std::chrono::milliseconds(251)));
    CHECK(delayed_poll.Read(after_timeout).fresh);
    CHECK(!delayed_poll.PublishFromPoll(p.id,axes,13,64,7,after_timeout,after_timeout-std::chrono::milliseconds(1)));
    CHECK(!delayed_poll.Read(after_timeout).fresh);
    // Actual failed-poll callback must fence on its original start,
    // not its late completion; a new failure still neutralizes the cabinet.
    SelectedWheelState failed_completion(p);
    CHECK(failed_completion.PublishFromPoll(p.id,axes,13,64,7,boundary,completed));
    failed_completion.LostFromPoll(p.id,t,completed+std::chrono::milliseconds(1));
    CHECK(failed_completion.Read(completed).fresh);
    const auto failure_end=completed+std::chrono::milliseconds(2);
    failed_completion.LostFromPoll(p.id,completed,failure_end);
    CHECK(!failed_completion.Read(failure_end).fresh&&failed_completion.ReadGear(true,failure_end).count==0);
    CHECK(!failed_completion.PublishFromPoll(p.id,axes,13,64,7,failure_end,failure_end));
    const auto failure_rearm=failure_end+std::chrono::milliseconds(1);
    CHECK(failed_completion.PublishFromPoll(p.id,axes,13,0,7,failure_rearm,failure_rearm));
    failed_completion.LostFromPoll(p.id,completed,failure_rearm);
    CHECK(failed_completion.Read(failure_rearm).fresh);
    // Loss inside Acquire invalidates a poll already in flight. Resume
    // only on the next poll; old loss/failure callbacks cannot clear it.
    SelectedWheelState lost_boundary(p);
    CHECK(lost_boundary.Publish(p.id,axes,13,0,7,t));
    lost_boundary.Lost(p.id,boundary);
    CHECK(!lost_boundary.PublishFromPoll(p.id,axes,13,64,7,t,boundary));
    CHECK(!lost_boundary.Read(boundary).fresh);
    // A provider poll at exactly the loss tick is ambiguous, even when
    // it completes later. Only a strictly later start can re-arm.
    CHECK(!lost_boundary.PublishFromPoll(p.id,axes,13,64,7,boundary,boundary));
    CHECK(!lost_boundary.PublishFromPoll(p.id,axes,13,64,7,boundary,boundary+std::chrono::milliseconds(1)));
    const auto rearmed=boundary+std::chrono::milliseconds(1);
    CHECK(lost_boundary.PublishFromPoll(p.id,axes,13,64,7,rearmed,rearmed));
    lost_boundary.Lost(p.id,t);
    CHECK(!lost_boundary.Publish(p.id,axes,0,0,0,t));
    CHECK(lost_boundary.Read(rearmed).fresh);
    const auto expired=rearmed+std::chrono::milliseconds(251);
    CHECK(!lost_boundary.Read(expired).fresh);
    CHECK(!lost_boundary.PublishFromPoll(p.id,axes,13,64,7,boundary,expired-std::chrono::milliseconds(1)));
    CHECK(!lost_boundary.Read(expired).fresh);
    CHECK(lost_boundary.Publish(p.id,axes,13,0,7,expired));
    // Postload after the loss generation was already consumed must still
    // neutralize a nonzero restored gearbox before a fresh selected sample.
    SelectedWheelState postload(p);
    CHECK(postload.PublishFromPoll(p.id,axes,13,0,7,t,t));
    postload.Lost(p.id,boundary);
    previous=0;generation=0;gear=4;
    CHECK(StepSelectedDaytonaGear(postload.ReadGear(true,boundary),0,gear,previous,generation)==0);
    const auto consumed_loss=generation;
    postload.ResetGear(boundary);
    CHECK(postload.Read(boundary).generation==consumed_loss+1);
    CHECK(!postload.PublishFromPoll(p.id,axes,13,0,7,boundary,boundary));
    CHECK(postload.PublishFromPoll(p.id,axes,13,0,7,rearmed,rearmed));
    // Emulate restoration of the saved gear; generation is process-local.
    gear=4;previous=0x60;
    CHECK(StepSelectedDaytonaGear(postload.ReadGear(true,rearmed),0,gear,previous,generation)==0);
    CHECK(generation==consumed_loss+1);
    // Actual provider start/end admission is fenced at every reset and
    // resume boundary, including equal ticks and obsolete failed polls.
    SelectedWheelState exact_boundary(p);
    CHECK(exact_boundary.PublishFromPoll(p.id,axes,13,0,7,t,t));
    exact_boundary.ResetGear(boundary);
    CHECK(!exact_boundary.PublishFromPoll(p.id,axes,13,64,7,boundary,boundary));
    CHECK(exact_boundary.PublishFromPoll(p.id,axes,13,0,7,rearmed,rearmed));
    exact_boundary.SetSuspended(true,rearmed);
    CHECK(!exact_boundary.PublishFromPoll(p.id,axes,13,64,7,rearmed,rearmed));
    exact_boundary.SetSuspended(false,rearmed);
    CHECK(!exact_boundary.PublishFromPoll(p.id,axes,13,64,7,rearmed,rearmed));
    CHECK(exact_boundary.PublishFromPoll(p.id,axes,13,0,7,rearmed+std::chrono::milliseconds(1),rearmed+std::chrono::milliseconds(1)));
    // Invalid production samples revoke through completion, not just
    // start. A concurrently delayed valid poll must not undo neutral.
    SelectedWheelState invalid_poll(p);
    CHECK(invalid_poll.PublishFromPoll(p.id,axes,13,0,7,t,t));
    CHECK(!invalid_poll.PublishFromPoll(p.id,axes,5,64,7,boundary,rearmed));
    CHECK(!invalid_poll.Read(rearmed).fresh);
    CHECK(!invalid_poll.PublishFromPoll(p.id,axes,13,64,7,boundary,rearmed));
    CHECK(!invalid_poll.PublishFromPoll(p.id,axes,13,64,7,rearmed,rearmed));
    const auto clean_poll=rearmed+std::chrono::milliseconds(1);
    CHECK(invalid_poll.PublishFromPoll(p.id,axes,13,0,7,clean_poll,clean_poll));
    CHECK(invalid_poll.Read(clean_poll).fresh);
    // The actual DirectInput call may finish after the pending gear
    // journal deadline even though its own duration is inside the budget.
    SelectedWheelState during_poll(p);
    CHECK(during_poll.PublishFromPoll(p.id,axes,13,0,7,t,t));
    const auto near_deadline=t+std::chrono::milliseconds(249);
    CHECK(during_poll.PublishFromPoll(p.id,axes,13,64,7,near_deadline,near_deadline));
    const auto crossed=t+std::chrono::milliseconds(251);
    CHECK(!during_poll.PublishFromPoll(p.id,axes,13,0,7,near_deadline,crossed));
    CHECK(!during_poll.Read(crossed).fresh&&during_poll.ReadGear(false,crossed).count==0);
    CHECK(!during_poll.PublishFromPoll(p.id,axes,13,0,7,crossed,crossed));
    const auto later=crossed+std::chrono::milliseconds(1);
    CHECK(during_poll.PublishFromPoll(p.id,axes,13,0,7,later,later));
    CHECK(during_poll.Read(later).fresh);
    // A fresh analog stream can mask an already expired unconsumed
    // gear journal. The first detecting poll must revoke, not replace it.
    SelectedWheelState overdue_journal(p);
    CHECK(overdue_journal.PublishFromPoll(p.id,axes,13,0,7,t,t));
    CHECK(overdue_journal.PublishFromPoll(p.id,axes,13,64,7,near_deadline,near_deadline));
    const auto overdue_done=crossed+std::chrono::milliseconds(1);
    CHECK(!overdue_journal.PublishFromPoll(p.id,axes,13,0,7,crossed,overdue_done));
    const auto overdue=overdue_journal.ReadGear(false,overdue_done);
    CHECK(!overdue.sample.fresh&&overdue.count==0&&overdue.sample.cabinet.gas==32);
    CHECK(!overdue_journal.PublishFromPoll(p.id,axes,13,64,7,overdue_done,overdue_done));
    const auto recovered_at=overdue_done+std::chrono::milliseconds(1);
    CHECK(overdue_journal.PublishFromPoll(p.id,axes,13,0,7,recovered_at,recovered_at));
    CHECK(overdue_journal.ReadGear(true,recovered_at).count==1);
    // An empty gear journal must not hide an analog deadline crossed
    // during a timely provider call. Revoke through completion, then re-arm.
    SelectedWheelState analog_crossing(p);
    CHECK(analog_crossing.PublishFromPoll(p.id,axes,13,0,7,t,t));
    CHECK(analog_crossing.ReadGear(true,t).count==1);
    CHECK(!analog_crossing.PublishFromPoll(p.id,axes,13,64,7,near_deadline,crossed));
    const auto analog_neutral=analog_crossing.Read(crossed);
    CHECK(!analog_neutral.fresh&&analog_neutral.cabinet.steering==128&&
          analog_neutral.cabinet.gas==32&&analog_neutral.cabinet.brake==32);
    CHECK(!analog_crossing.PublishFromPoll(p.id,axes,13,64,7,crossed,crossed));
    CHECK(analog_crossing.PublishFromPoll(p.id,axes,13,64,7,later,later));
    CHECK(analog_crossing.Read(later).fresh);
    // A clean poll begun after a silent gap may establish a new generation.
    CHECK(analog_crossing.ReadGear(true,later).count==1);
    const auto after_gap=later+std::chrono::milliseconds(251);
    CHECK(analog_crossing.PublishFromPoll(p.id,axes,13,0,7,after_gap,after_gap));
    CHECK(analog_crossing.Read(after_gap).generation==2);
    // Production default reads use the real monotonic clock and consume
    // the journal through the same locked admission path as MAME callers.
    SelectedWheelState actual_clock(p);
    CHECK(actual_clock.Publish(p.id,axes,13,0,7));
    CHECK(actual_clock.ReadCabinet(false).fresh&&actual_clock.Read().fresh);
    CHECK(actual_clock.ReadGear(false).count==1&&actual_clock.ReadGear().count==1&&actual_clock.ReadGear().count==0);
    // Production machine exit is terminal, unlike pause/resume. Neither
    // queued nor new polls (even a late resume) may restore active inputs.
    SelectedWheelState exited(p);
    CHECK(exited.Publish(p.id,axes,13,64,7));
    exited.Finish();exited.Finish();exited.SetSuspended(false);exited.ResetGear();
    const auto after_exit=SelectedWheelState::Clock::now()+std::chrono::milliseconds(1);
    CHECK(!exited.PublishFromPoll(p.id,axes,13,64,7,after_exit,after_exit));
    CHECK(!exited.Publish(p.id,axes,13,64,7,after_exit));
    const auto sealed=exited.ReadGear(true,after_exit);
    CHECK(!sealed.sample.fresh&&sealed.count==0&&sealed.sample.cabinet.steering==128&&sealed.sample.cabinet.gas==32&&sealed.sample.cabinet.brake==32);
    // Exercise the real default-clock MAME pause/reset paths as well.
    SelectedWheelState notifier(p);
    CHECK(notifier.Publish(p.id,axes,13,0,7));
    const auto before_pause=SelectedWheelState::Clock::now();
    notifier.SetSuspended(true);notifier.SetSuspended(false);notifier.ResetGear();
    CHECK(!notifier.PublishFromPoll(p.id,axes,13,64,7,before_pause,SelectedWheelState::Clock::now()));
    CHECK(!notifier.Read().fresh);
    // Successful reacquisition in the same provider poll still revokes
    // queued edges and suppresses a held paddle on the new generation.
    SelectedWheelState recovered(p);
    CHECK(recovered.Publish(p.id,axes,13,0,7,t));
    CHECK(recovered.Publish(p.id,axes,13,64,7,t));
    recovered.Lost(p.id,t);
    CHECK(recovered.Publish(p.id,axes,13,64,7,boundary));
    const auto recovered_batch=recovered.ReadGear(true,boundary);
    CHECK(recovered_batch.sample.generation==1&&recovered_batch.count==1);
    previous=0;generation=0;gear=3;
    CHECK(StepSelectedDaytonaGear(recovered_batch,0,gear,previous,generation)==0);
    // Capability changes with the same device ID revoke queued gear edges.
    SelectedWheelState changed(p);
    CHECK(changed.Publish(p.id,axes,13,0,7,t));
    CHECK(changed.Publish(p.id,axes,13,64,7,t));
    CHECK(changed.Publish(p.id,axes,15,64,8,t));
    const auto new_caps=changed.ReadGear(true,t);
    CHECK(new_caps.sample.fresh&&new_caps.sample.generation==1&&new_caps.count==1);
    previous=0;generation=0;gear=3;
    CHECK(StepSelectedDaytonaGear(new_caps,0,gear,previous,generation)==0);
    // Production capability changes must fence the whole first poll, even
    // when all mapped axes/buttons are still present. Pending edges cannot
    // be replaced by a held selector within the same callback.
    SelectedWheelState changed_native(p);
    CHECK(changed_native.PublishFromPoll(p.id,axes,13,0,7,t,t));
    CHECK(changed_native.PublishFromPoll(p.id,axes,13,64,7,boundary,boundary));
    const auto cap_start=boundary+std::chrono::milliseconds(1);
    const auto cap_end=cap_start+std::chrono::milliseconds(1);
    CHECK(!changed_native.PublishFromPoll(p.id,axes,15,64,8,cap_start,cap_end));
    const auto cap_revoked=changed_native.ReadGear(false,cap_end);
    CHECK(!cap_revoked.sample.fresh&&cap_revoked.count==0&&cap_revoked.sample.generation==1&&
          cap_revoked.sample.cabinet.steering==128&&cap_revoked.sample.cabinet.gas==32&&cap_revoked.sample.cabinet.brake==32);
    CHECK(!changed_native.PublishFromPoll(p.id,axes,15,64,8,cap_end,cap_end));
    const auto cap_next=cap_end+std::chrono::milliseconds(1);
    CHECK(changed_native.PublishFromPoll(p.id,axes,15,64,8,cap_next,cap_next));
    previous=0;generation=0;gear=3;
    CHECK(StepSelectedDaytonaGear(changed_native.ReadGear(true,cap_next),0,gear,previous,generation)==0);
    // Button-count-only change also revokes with an empty gear journal.
    const auto cap_again=cap_next+std::chrono::milliseconds(1);
    CHECK(!changed_native.PublishFromPoll(p.id,axes,15,64,7,cap_again,cap_again));
    CHECK(!changed_native.Read(cap_again).fresh);
    // Journal overflow and expired samples fail closed instead of replaying
    // stale or arbitrarily truncated shifts.
    SelectedWheelState overflow(p);
    for(unsigned i=0;i<SelectedWheelGearBatch::Capacity;++i)
        CHECK(overflow.Publish(p.id,axes,13,i%2?64:0,7,t));
    CHECK(!overflow.Publish(p.id,axes,13,0,7,t));
    auto dropped=overflow.ReadGear(true,t);
    CHECK(!dropped.sample.fresh&&dropped.count==0&&dropped.sample.generation==1);
    CHECK(overflow.Publish(p.id,axes,13,64,7,t));
    CHECK(!overflow.ReadGear(true,t+std::chrono::milliseconds(251)).sample.fresh);
    // Continuing analog polls cannot extend the age of queued paddle edges.
    SelectedWheelState aged(p);
    CHECK(aged.Publish(p.id,axes,13,0,7,t));
    CHECK(aged.Publish(p.id,axes,13,64,7,t+std::chrono::milliseconds(1)));
    CHECK(aged.Publish(p.id,axes,13,0,7,t+std::chrono::milliseconds(100)));
    CHECK(aged.Publish(p.id,axes,13,0,7,t+std::chrono::milliseconds(250)));
    CHECK(aged.ReadGear(false,t+std::chrono::milliseconds(250)).count==3);
    CHECK(!aged.ReadGear(true,t+std::chrono::milliseconds(251)).sample.fresh);
    CHECK(aged.Publish(p.id,axes,13,64,7,t+std::chrono::milliseconds(252)));
    previous=0;generation=0;gear=3;
    CHECK(StepSelectedDaytonaGear(aged.ReadGear(true,t+std::chrono::milliseconds(252)),0,gear,previous,generation)==0);
    SelectedWheelState aged_poll(p);
    CHECK(aged_poll.Publish(p.id,axes,13,0,7,t));
    CHECK(aged_poll.Publish(p.id,axes,13,64,7,t+std::chrono::milliseconds(200)));
    CHECK(aged_poll.Publish(p.id,axes,13,64,7,t+std::chrono::milliseconds(251)));
    const auto renewed=aged_poll.ReadGear(true,t+std::chrono::milliseconds(251));
    CHECK(renewed.sample.fresh&&renewed.sample.generation==1&&renewed.count==1);
    previous=0;generation=0;gear=3;
    CHECK(StepSelectedDaytonaGear(renewed,0,gear,previous,generation)==0);
    // Debugger time probes cannot revoke a live provider generation,
    // consume its journal or cause a subsequent real read to lose a shift.
    SelectedWheelState debug(p);
    CHECK(debug.Publish(p.id,axes,13,0,7,t));
    CHECK(debug.Publish(p.id,axes,13,64,7,t+std::chrono::milliseconds(1)));
    const auto future=t+std::chrono::milliseconds(251);
    CHECK(!debug.ReadCabinet(false,future).fresh);
    CHECK(!debug.ReadGear(false,future).sample.fresh&&debug.ReadGear(false,future).count==0);
    CHECK(debug.ReadCabinet(false,t+std::chrono::milliseconds(1)).fresh);
    const auto debug_real=debug.ReadGear(true,t+std::chrono::milliseconds(1));
    CHECK(debug_real.sample.generation==0&&debug_real.count==2);
    previous=0x60;generation=0;gear=0;
    CHECK(StepSelectedDaytonaGear(debug_real,0,gear,previous,generation)==1);
    // Real ADC reads enforce the same oldest journal deadline as gearbox.
    SelectedWheelState adc(p);
    CHECK(adc.Publish(p.id,axes,13,0,7,t));
    CHECK(adc.Publish(p.id,axes,13,64,7,t+std::chrono::milliseconds(200)));
    CHECK(adc.ReadCabinet(true,t+std::chrono::milliseconds(250)).fresh);
    auto neutral=adc.ReadCabinet(true,future);
    CHECK(!neutral.fresh&&neutral.generation==1&&neutral.cabinet.steering==128&&
          neutral.cabinet.gas==32&&neutral.cabinet.brake==32);
    CHECK(adc.ReadGear(true,future).count==0);
    CHECK(adc.Publish(p.id,axes,13,64,7,future));
    previous=0;generation=0;gear=3;
    CHECK(StepSelectedDaytonaGear(adc.ReadGear(true,future),0,gear,previous,generation)==0);
    // Explicit four-switch physical shifter: release and conflicting gear
    // switches are neutral, including transitions between gearbox reads.
    const auto physical=Parse("ID\n0 1 2 -60000 0 60000 0 0 60000 60000 0 -1 0 1 2 3 -1 -1\nhpattern_release_neutral\ndeadzone 0 0 0");
    CHECK(physical.mode==SelectedWheelMode::Explicit&&physical.hpattern_release_neutral);
    SelectedWheelState shifter(physical);
    const auto shift_time=SelectedWheelState::Clock::now();
    std::uint8_t shift_previous=0x60,shift_gear=0;
    std::uint64_t shift_generation=0;
    auto shifter_axes=axes;shifter_axes[3]=0; // native provider canonicalizes absent axis slots
    const auto shift=[&](std::uint32_t bits,int ms){
        const auto at=shift_time+std::chrono::milliseconds(ms);
        if(!shifter.PublishFromPoll("ID",shifter_axes,7,bits,4,at,at))return false;
        shift_gear=StepSelectedDaytonaGear(shifter.ReadGear(true,at),0,shift_gear,shift_previous,shift_generation);
        return true;
    };
    CHECK(shift(8,0)&&shift_gear==4);
    CHECK(shift(0,1)&&shift_gear==0);
    CHECK(shift(2,2)&&shift_gear==2);
    CHECK(shift(6,3)&&shift_gear==0);
    CHECK(shift(4,4)&&shift_gear==3);
    CHECK(!shifter.PublishFromPoll("ID",shifter_axes,7,8,3,shift_time+std::chrono::milliseconds(5),shift_time+std::chrono::milliseconds(5)));
    CHECK(!shifter.Read(shift_time+std::chrono::milliseconds(5)).fresh);
    CHECK(shift(1,6)&&shift_gear==1);
    CHECK(Parse("ID\n0 1 2 -60000 0 60000 0 0 60000 60000 0 -1 0 1 2 -1 -1 -1 hpattern_release_neutral").mode==SelectedWheelMode::Invalid);
    CHECK(Parse("ID\n0 1 2 -60000 0 60000 0 0 60000 60000 0 -1 0 1 2 3 -1 4 hpattern_release_neutral").mode==SelectedWheelMode::Invalid);
    CHECK(Parse("ID\n0 1 2 -60000 0 60000 0 0 60000 60000 0 4 0 1 2 3 -1 -1 hpattern_release_neutral").mode==SelectedWheelMode::Invalid);
    CHECK(Parse("ID\n0 1 2 -60000 0 60000 0 0 60000 60000 0 -1 0 1 2 3 -1 -1 hpattern_release_neutral hpattern_release_neutral").mode==SelectedWheelMode::Invalid);
    auto fallback=Parse("ID\n0 1 2 -65536 0 65536 0 -65536 65536 -65536 65536 -1 -1 -1 -1 -1 -1 -1");
    CHECK(fallback.mode==SelectedWheelMode::Explicit&&!fallback.GearOverride());
    CHECK(Parse("ID\n0 0 2 -65536 0 65536 0 -65536 65536 -65536 65536 -1 -1 -1 -1 -1 -1 -1").mode==SelectedWheelMode::Invalid);
    CHECK(Parse("ID\n0 1 2 -65536 0 65536 0 -65536 65536 -65536 65536 0 0 -1 -1 -1 -1 -1").mode==SelectedWheelMode::Invalid);
    const auto deadzone=Parse("ID\n0 1 2 -60000 0 60000 0 0 60000 60000 0 -1 -1 -1 -1 -1 -1 -1\ndeadzone 0.1 0.1 0.1");
    CHECK(deadzone.mode==SelectedWheelMode::Explicit&&deadzone.steering.deadzone==0.1);
    SelectedWheelState stable(deadzone);
    std::array<std::int32_t,8> dz_axes{6000,6000,54000};
    CHECK(stable.Publish("ID",dz_axes,7,0,0,t));
    auto dz_sample=stable.Read(t);
    CHECK(dz_sample.fresh&&dz_sample.cabinet.steering==128&&dz_sample.cabinet.gas==32&&dz_sample.cabinet.brake==32);
    dz_axes={33000,33000,27000};
    CHECK(stable.Publish("ID",dz_axes,7,0,0,t));
    dz_sample=stable.Read(t);
    CHECK(dz_sample.cabinet.steering==176&&dz_sample.cabinet.gas==128&&dz_sample.cabinet.brake==128);
    // The actual selected provider uses the same optional saturation
    // and fail-closed ADC mapping as native MAME port calibration.
    const auto sat=Parse("ID\n0 1 2 -60000 0 60000 0 0 60000 60000 0 -1 -1 -1 -1 -1 -1 -1\ndeadzone 0 0.125 0.125 pedal_saturation 0.125 0.125");
    CHECK(sat.mode==SelectedWheelMode::Explicit&&sat.gas.saturation==.125);
    SelectedWheelState saturated(sat);
    std::array<std::int32_t,8> sat_axes{0,52500,7500};
    CHECK(saturated.PublishFromPoll("ID",sat_axes,7,0,0,t,t));
    CHECK(saturated.Read(t).cabinet.gas==224&&saturated.Read(t).cabinet.brake==224);
    sat_axes={0,30000,30000};
    CHECK(saturated.PublishFromPoll("ID",sat_axes,7,0,0,t,t));
    CHECK(saturated.Read(t).cabinet.gas==128&&saturated.Read(t).cabinet.brake==128);
    saturated.Lost("ID",t);
    CHECK(saturated.Read(t).cabinet.gas==32&&saturated.Read(t).cabinet.brake==32);
    CHECK(Parse("ID\n0 1 2 -60000 0 60000 0 0 60000 60000 0 -1 -1 -1 -1 -1 -1 -1\npedal_saturation 0.26 0").mode==SelectedWheelMode::Invalid);
    CHECK(Parse("ID\n0 1 2 -60000 0 60000 0 0 60000 60000 0 -1 -1 -1 -1 -1 -1 -1\npedal_saturation 0 0 pedal_saturation 0 0").mode==SelectedWheelMode::Invalid);
    CHECK(Parse("ID\n0 1 2 -60000 0 60000 0 0 60000 60000 0 -1 -1 -1 -1 -1 -1 -1\ndeadzone -0.01 0 0").mode==SelectedWheelMode::Invalid);
    CHECK(Parse("ID\n0 1 2 -60000 0 60000 0 0 60000 60000 0 -1 -1 -1 -1 -1 -1 -1\ndeadzone 0 0 0.3").mode==SelectedWheelMode::Invalid);
    CHECK(Parse("ID\n0 1 2 -60000 0 60000 0 0 60000 60000 0 -1 -1 -1 -1 -1 -1 -1\ndeadzone 0 0 0 extra").mode==SelectedWheelMode::Invalid);
    // Native Windows explicit IDs preserve Unicode scalar values, not the
    // current code page, normalization, or replacement characters.
    CHECK(DaytonaUtf16ProbeId(u"  MOZA \uAC00 \U0001F600  ")=="  MOZA \xEA\xB0\x80 \xF0\x9F\x98\x80  ");
    CHECK(DaytonaUtf16ProbeId(u"\u00e9")!=DaytonaUtf16ProbeId(u"e\u0301"));
    CHECK(DaytonaUtf16ProbeId(u"\tbad").empty());
    const char16_t bad_high[]={0xd800,0},bad_low[]={0xdc00,0};
    CHECK(DaytonaUtf16ProbeId(bad_high).empty()&&DaytonaUtf16ProbeId(bad_low).empty());
    CHECK(DaytonaUtf16ProbeId(std::u16string(512,u'\u00e9').c_str()).size()==1024);
    CHECK(DaytonaUtf16ProbeId(std::u16string(513,u'\u00e9').c_str()).empty());
    // The native sink uses the exact validated profile bytes only when
    // a trace was requested without an explicit calibration-device ID.
    {
        const auto root=std::filesystem::temp_directory_path()/
            ("daytona-probe-profile-"+std::to_string(SelectedWheelState::Clock::now().time_since_epoch().count()));
        CHECK(std::filesystem::create_directory(root));
        struct Cleanup {std::filesystem::path root;~Cleanup(){std::error_code ec;std::filesystem::remove_all(root,ec);}} cleanup{root};
        const auto path=root/"wheel.txt";
        {std::ofstream out(path,std::ios::binary);
         out<<"Exact Selected ID\r\n0 1 2 -65536 0 65536 0 -65536 65536 -65536 65536 -1 -1 -1 -1 -1 -1 -1\n";
         CHECK(out.good());}
        // A real read-only stream cannot persist a probe header/row.
#ifdef _WIN32
        auto* read_only=_wfopen(path.c_str(),L"rb");
#else
        auto* read_only=std::fopen(path.c_str(),"rb");
#endif
        CHECK(read_only);
        DaytonaWheelProbe failing(read_only,"ID");
        DaytonaWheelProbeReport failure_report;
        CHECK(!failing.Publish("ID",axes,13,0,7,now));
        CHECK(failing.Finish(failure_report)&&failure_report.status==DaytonaWheelProbeTerminal::WriteFailed&&failure_report.rows==0);
        std::fclose(read_only);
        const SelectedWheelState loaded(SelectedWheelProfile::Read(path));
        CHECK(loaded.SelectedId()=="Exact Selected ID");
        CHECK(ResolveDaytonaWheelProbeId(nullptr,loaded.SelectedId())=="Exact Selected ID");
        CHECK(ResolveDaytonaWheelProbeId("Other exact ID",loaded.SelectedId())=="Other exact ID");
        CHECK(ResolveDaytonaWheelProbeId("",loaded.SelectedId()).empty());
        CHECK(ResolveDaytonaWheelProbeId("bad\tid",loaded.SelectedId()).empty());
        CHECK(ResolveDaytonaWheelProbeId(nullptr,SelectedWheelState{}.SelectedId()).empty());
        {std::ofstream out(path,std::ios::binary|std::ios::trunc);out<<"Changed ID\ninvalid\n";CHECK(out.good());}
        // Editing or deleting the source after gameplay admission cannot
        // change automatic probe identity within this process.
        CHECK(ResolveDaytonaWheelProbeId(nullptr,loaded.SelectedId())=="Exact Selected ID");
        const SelectedWheelState invalid(SelectedWheelProfile::Read(path));
        CHECK(ResolveDaytonaWheelProbeId(nullptr,invalid.SelectedId()).empty());
        CHECK(ResolveDaytonaWheelProbeId("Other exact ID",invalid.SelectedId())=="Other exact ID");
        CHECK(std::filesystem::remove(path));
        CHECK(ResolveDaytonaWheelProbeId(nullptr,loaded.SelectedId())=="Exact Selected ID");
        const SelectedWheelState missing(SelectedWheelProfile::Read(path));
        CHECK(ResolveDaytonaWheelProbeId(nullptr,missing.SelectedId()).empty());
    }
    CHECK(SelectedWheelState{}.Read().mode==SelectedWheelMode::Native);
    auto* f=std::tmpfile();CHECK(f);
    DaytonaCabinetTrace trace(f);
    CHECK(trace.Record(0,128,0,0,0)&&trace.Record(0,128,0,0,1)&&trace.Record(0,128,3,0,2));
    CHECK(trace.Record(3,2,2,1,0)&&!trace.Record(3,2,2,0,0)&&!trace.Record(0,32,0,2,0));
    std::rewind(f);char line[128]{};
    for(const char* row:{"M2CABINET1\tdaytona\n","1\t0\t0\t0\t128\t0\n","2\t0\t2\t0\t128\t3\n","3\t1\t0\t3\t2\t2\n"})
        CHECK(std::fgets(line,sizeof(line),f)&&!std::strcmp(line,row));
    CHECK(!std::fgets(line,sizeof(line),f));std::fclose(f);
    f=std::tmpfile();CHECK(f);
    DaytonaWheelProbe probe(f,"MOZA exact id");
    CHECK(!DaytonaWheelProbe::ValidId("bad\tid")&&!DaytonaWheelProbe::ValidId(""));
    CHECK(!probe.Publish("Other device",axes,13,2,7,now));
    CHECK(probe.Publish("MOZA exact id",axes,13,2,7,now));
    axes[0]=60000;
    CHECK(probe.Publish("MOZA exact id",axes,13,0xffffffffu,7,now+std::chrono::milliseconds(10)));
    CHECK(probe.Publish("MOZA exact id",axes,13,0,7,now+std::chrono::milliseconds(20)));
    CHECK(probe.Publish("MOZA exact id",axes,13,0xffffffffu,7,now+std::chrono::milliseconds(30)));
    CHECK(probe.Publish("MOZA exact id",axes,13,0xffffffffu,7,now+std::chrono::milliseconds(50)));
    CHECK(probe.Lost("MOZA exact id",now+std::chrono::milliseconds(51)));
    CHECK(probe.Lost("MOZA exact id",now+std::chrono::milliseconds(52)));
    CHECK(probe.Publish("MOZA exact id",axes,13,64,7,now+std::chrono::milliseconds(53)));
    CHECK(!probe.Lost("MOZA exact id",now+std::chrono::milliseconds(52)));
    CHECK(!probe.Publish("MOZA exact id",axes,13,64,7,now+std::chrono::milliseconds(54)));
    std::rewind(f);
    for(const char* row:{"M2WHEELPROBE1\tMOZA exact id\n",
        "1\t0\tS\t13\t7\t2\t-60000\t0\t-60000\t60000\t0\t0\t0\t0\n",
        "2\t10\tS\t13\t7\t127\t60000\t0\t-60000\t60000\t0\t0\t0\t0\n",
        "3\t20\tS\t13\t7\t0\t60000\t0\t-60000\t60000\t0\t0\t0\t0\n",
        "4\t30\tS\t13\t7\t127\t60000\t0\t-60000\t60000\t0\t0\t0\t0\n",
        "5\t51\tL\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\n",
        "6\t53\tS\t13\t7\t64\t60000\t0\t-60000\t60000\t0\t0\t0\t0\n"})
        CHECK(std::fgets(line,sizeof(line),f)&&!std::strcmp(line,row));
    CHECK(!std::fgets(line,sizeof(line),f));
    DaytonaWheelProbeReport rewind_report;
    CHECK(probe.Finish(rewind_report)&&rewind_report.status==DaytonaWheelProbeTerminal::ClockRewind&&
        rewind_report.rows==6&&rewind_report.live_rows==5);
    std::fclose(f);
    f=std::tmpfile();CHECK(f);
    DaytonaWheelProbe gap(f,"ID");
    CHECK(gap.Publish("ID",axes,13,0,7,now));
    CHECK(gap.Publish("ID",axes,13,0,7,now+std::chrono::milliseconds(250)));
    CHECK(gap.Publish("ID",axes,13,0,7,now+std::chrono::milliseconds(501)));
    axes[0]=65537;
    CHECK(gap.Publish("ID",axes,13,0,7,now+std::chrono::milliseconds(502)));
    std::rewind(f);
    for(const char* row:{"M2WHEELPROBE1\tID\n",
        "1\t0\tS\t13\t7\t0\t60000\t0\t-60000\t60000\t0\t0\t0\t0\n",
        "2\t250\tS\t13\t7\t0\t60000\t0\t-60000\t60000\t0\t0\t0\t0\n",
        "3\t501\tL\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\n",
        "4\t501\tS\t13\t7\t0\t60000\t0\t-60000\t60000\t0\t0\t0\t0\n",
        "5\t502\tL\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\n"})
        CHECK(std::fgets(line,sizeof(line),f)&&!std::strcmp(line,row));
    CHECK(!std::fgets(line,sizeof(line),f));std::fclose(f);
    f=std::tmpfile();CHECK(f);
    DaytonaWheelProbe capability(f,"ID");
    axes[0]=60000;
    CHECK(capability.Publish("ID",axes,13,0,7,now));
    CHECK(capability.Publish("ID",axes,15,0,8,now+std::chrono::milliseconds(1)));
    std::rewind(f);
    for(const char* row:{"M2WHEELPROBE1\tID\n",
        "1\t0\tS\t13\t7\t0\t60000\t0\t-60000\t60000\t0\t0\t0\t0\n",
        "2\t1\tL\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\n",
        "3\t1\tS\t15\t8\t0\t60000\t0\t-60000\t60000\t0\t0\t0\t0\n"})
        CHECK(std::fgets(line,sizeof(line),f)&&!std::strcmp(line,row));
    CHECK(!std::fgets(line,sizeof(line),f));std::fclose(f);
    // Production probe uses the same poll-start loss boundary as selected
    // gameplay input, without treating late callbacks as a clock rewind.
    f=std::tmpfile();CHECK(f);
    DaytonaWheelProbe fenced(f,"ID");
    const auto ms=[&](int n){return now+std::chrono::milliseconds(n);};
    CHECK(fenced.PublishFromPoll("ID",axes,13,0,7,ms(0),ms(1)));
    CHECK(fenced.Lost("ID",ms(3)));
    CHECK(!fenced.PublishFromPoll("ID",axes,13,64,7,ms(2),ms(4)));
    CHECK(!fenced.PublishFromPoll("ID",axes,13,64,7,ms(3),ms(4)));
    CHECK(fenced.PublishFromPoll("ID",axes,13,64,7,ms(5),ms(6)));
    CHECK(!fenced.PublishFromPoll("ID",axes,13,0,7,ms(2),ms(300)));
    CHECK(fenced.PublishFromPoll("ID",axes,13,0,7,ms(7),ms(8)));
    CHECK(fenced.PublishFromPoll("ID",axes,13,0,7,ms(9),ms(260)));
    CHECK(fenced.PublishFromPoll("ID",axes,13,0,7,ms(261),ms(262)));
    std::rewind(f);
    for(const char* row:{"M2WHEELPROBE1\tID\n",
        "1\t0\tS\t13\t7\t0\t60000\t0\t-60000\t60000\t0\t0\t0\t0\n",
        "2\t2\tL\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\n",
        "3\t5\tS\t13\t7\t64\t60000\t0\t-60000\t60000\t0\t0\t0\t0\n",
        "4\t7\tS\t13\t7\t0\t60000\t0\t-60000\t60000\t0\t0\t0\t0\n",
        "5\t259\tL\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\n",
        "6\t261\tS\t13\t7\t0\t60000\t0\t-60000\t60000\t0\t0\t0\t0\n"})
        CHECK(std::fgets(line,sizeof(line),f)&&!std::strcmp(line,row));
    CHECK(!std::fgets(line,sizeof(line),f));
    DaytonaWheelProbeReport report;
    using Terminal=DaytonaWheelProbeTerminal;
    CHECK(fenced.Finish(report)&&report.status==Terminal::Sealed&&report.rows==6&&report.live_rows==4);
    CHECK(!fenced.Finish(report)&&!fenced.Publish("ID",axes,13,0,7,ms(263))&&!fenced.Lost("ID",ms(264)));
    CHECK(!std::fgets(line,sizeof(line),f));std::fclose(f);
    f=std::tmpfile();CHECK(f);
    DaytonaWheelProbe failed_probe(f,"ID");
    CHECK(failed_probe.PublishFromPoll("ID",axes,13,0,7,ms(2),ms(4)));
    CHECK(!failed_probe.LostFromPoll("ID",ms(1),ms(5)));
    CHECK(failed_probe.LostFromPoll("ID",ms(4),ms(6)));
    CHECK(!failed_probe.PublishFromPoll("ID",axes,13,64,7,ms(6),ms(7)));
    CHECK(failed_probe.PublishFromPoll("ID",axes,13,64,7,ms(7),ms(8)));
    CHECK(!failed_probe.LostFromPoll("ID",ms(4),ms(9)));
    CHECK(failed_probe.Finish(report)&&report.status==Terminal::Sealed&&report.rows==3&&report.live_rows==2);
    std::fclose(f);
    // Actual emulation callbacks split raw wheel evidence, not just gameplay.
    // A same-tick or in-flight poll cannot restore pre-resume/reset samples.
    f=std::tmpfile();CHECK(f);
    DaytonaWheelProbe lifecycle_probe(f,"ID");
    lifecycle_probe.ResetBoundary(ms(0));
    CHECK(!lifecycle_probe.PublishFromPoll("ID",axes,13,0,7,ms(0),ms(1)));
    CHECK(lifecycle_probe.PublishFromPoll("ID",axes,13,0,7,ms(1),ms(2)));
    lifecycle_probe.SetSuspended(true,ms(3));
    CHECK(!lifecycle_probe.PublishFromPoll("ID",axes,13,64,7,ms(4),ms(5)));
    lifecycle_probe.ResetBoundary(ms(6));
    lifecycle_probe.SetSuspended(false,ms(7));
    CHECK(!lifecycle_probe.PublishFromPoll("ID",axes,13,64,7,ms(6),ms(8)));
    CHECK(!lifecycle_probe.PublishFromPoll("ID",axes,13,64,7,ms(7),ms(8)));
    CHECK(lifecycle_probe.PublishFromPoll("ID",axes,13,64,7,ms(8),ms(9)));
    lifecycle_probe.ResetBoundary(ms(10));
    CHECK(!lifecycle_probe.PublishFromPoll("ID",axes,13,0,7,ms(9),ms(11)));
    CHECK(lifecycle_probe.PublishFromPoll("ID",axes,13,0,7,ms(11),ms(12)));
    CHECK(lifecycle_probe.Finish(report)&&report.rows==5&&report.live_rows==3);
    std::fclose(f);
    // A long previous successful poll hides elapsed sample age if only
    // completions are compared. Crossed deadline must emit loss, not S.
    f=std::tmpfile();CHECK(f);
    DaytonaWheelProbe age_probe(f,"ID");
    CHECK(age_probe.PublishFromPoll("ID",axes,13,0,7,ms(0),ms(200)));
    CHECK(age_probe.PublishFromPoll("ID",axes,13,64,7,ms(249),ms(251)));
    CHECK(!age_probe.PublishFromPoll("ID",axes,13,64,7,ms(251),ms(252)));
    CHECK(age_probe.PublishFromPoll("ID",axes,13,64,7,ms(252),ms(253)));
    CHECK(age_probe.Finish(report)&&report.rows==3&&report.live_rows==2);
    std::rewind(f);
    for(const char* row:{"M2WHEELPROBE1\tID\n",
        "1\t0\tS\t13\t7\t0\t60000\t0\t-60000\t60000\t0\t0\t0\t0\n",
        "2\t51\tL\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\n",
        "3\t53\tS\t13\t7\t64\t60000\t0\t-60000\t60000\t0\t0\t0\t0\n"})
        CHECK(std::fgets(line,sizeof(line),f)&&!std::strcmp(line,row));
    CHECK(!std::fgets(line,sizeof(line),f));std::fclose(f);
    // Same no-argument loss entrypoint as actual DirectInput reset and
    // reacquisition. In-flight callbacks predating this loss remain fenced.
    f=std::tmpfile();CHECK(f);
    DaytonaWheelProbe native_loss(f,"ID");
    const auto before=DaytonaWheelProbe::Clock::now()-std::chrono::milliseconds(1);
    CHECK(native_loss.PublishFromPoll("ID",axes,13,0,7,before,before));
    CHECK(native_loss.Lost("ID"));
    CHECK(!native_loss.PublishFromPoll("ID",axes,13,64,7,before,DaytonaWheelProbe::Clock::now()));
    CHECK(native_loss.Finish(report)&&report.status==Terminal::Sealed&&report.rows==2&&report.live_rows==1);
    std::fclose(f);
    // A timely device call can expire before the gameplay/probe lock is
    // acquired. Use the actual caller's admission-clock overload, with a
    // deterministic clock representing lock contention (no sleeping).
    SelectedWheelState delayed(p);
    CHECK(delayed.PublishFromPoll(p.id,axes,13,0,7,ms(0),ms(1),[&]{return ms(2);}));
    CHECK(!delayed.PublishFromPoll(p.id,axes,13,64,7,ms(249),ms(250),[&]{return ms(251);}));
    CHECK(!delayed.Read(ms(251)).fresh);
    CHECK(!delayed.PublishFromPoll(p.id,axes,13,64,7,ms(251),ms(251),[&]{return ms(251);}));
    CHECK(delayed.PublishFromPoll(p.id,axes,13,0,7,ms(252),ms(253),[&]{return ms(254);}));
    CHECK(!delayed.PublishFromPoll(p.id,axes,13,64,7,ms(255),ms(256),[&]{return ms(506);}));
    CHECK(!delayed.Read(ms(506)).fresh);
    CHECK(delayed.PublishFromPoll(p.id,axes,13,0,7,ms(507),ms(508),[&]{return ms(509);}));
    delayed.LostFromPoll(p.id,ms(510),ms(511),[&]{return ms(520);});
    CHECK(!delayed.PublishFromPoll(p.id,axes,13,64,7,ms(520),ms(521),[&]{return ms(522);}));
    CHECK(delayed.PublishFromPoll(p.id,axes,13,0,7,ms(521),ms(522),[&]{return ms(523);}));
    f=std::tmpfile();CHECK(f);
    DaytonaWheelProbe delayed_probe(f,"ID");
    CHECK(delayed_probe.PublishFromPoll("ID",axes,13,0,7,ms(0),ms(1),[&]{return ms(2);}));
    CHECK(!delayed_probe.LostFromPoll("ID",ms(1),ms(3),[&]{return ms(4);}));
    CHECK(!delayed_probe.PublishFromPoll("ID",axes,13,64,7,ms(1),ms(3),[&]{return ms(4);}));
    CHECK(delayed_probe.PublishFromPoll("ID",axes,13,64,7,ms(249),ms(250),[&]{return ms(251);}));
    CHECK(!delayed_probe.PublishFromPoll("ID",axes,13,64,7,ms(251),ms(251),[&]{return ms(251);}));
    CHECK(delayed_probe.PublishFromPoll("ID",axes,13,0,7,ms(252),ms(253),[&]{return ms(254);}));
    CHECK(delayed_probe.PublishFromPoll("ID",axes,13,64,7,ms(255),ms(256),[&]{return ms(506);}));
    CHECK(delayed_probe.PublishFromPoll("ID",axes,13,0,7,ms(507),ms(508),[&]{return ms(509);}));
    CHECK(delayed_probe.LostFromPoll("ID",ms(510),ms(511),[&]{return ms(520);}));
    CHECK(!delayed_probe.PublishFromPoll("ID",axes,13,64,7,ms(520),ms(521),[&]{return ms(522);}));
    CHECK(delayed_probe.PublishFromPoll("ID",axes,13,0,7,ms(521),ms(522),[&]{return ms(523);}));
    CHECK(delayed_probe.Finish(report)&&report.rows==7&&report.live_rows==4);
    std::rewind(f);
    for(const char* row:{"M2WHEELPROBE1\tID\n",
        "1\t0\tS\t13\t7\t0\t60000\t0\t-60000\t60000\t0\t0\t0\t0\n",
        "2\t250\tL\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\n",
        "3\t252\tS\t13\t7\t0\t60000\t0\t-60000\t60000\t0\t0\t0\t0\n",
        "4\t505\tL\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\n",
        "5\t507\tS\t13\t7\t0\t60000\t0\t-60000\t60000\t0\t0\t0\t0\n",
        "6\t519\tL\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\t0\n",
        "7\t521\tS\t13\t7\t0\t60000\t0\t-60000\t60000\t0\t0\t0\t0\n"})
        CHECK(std::fgets(line,sizeof(line),f)&&!std::strcmp(line,row));
    CHECK(!std::fgets(line,sizeof(line),f));std::fclose(f);
    // A coalesced analog endpoint is an actual earlier provider sample,
    // not a value synthesized at pause/exit. Keep its original timestamp
    // and never re-use it in a later lifecycle.
    f=std::tmpfile();CHECK(f);
    DaytonaWheelProbe endpoint(f,"ID");
    auto endpoint_axes=axes;
    CHECK(endpoint.PublishFromPoll("ID",endpoint_axes,13,0,7,ms(0),ms(1)));
    endpoint_axes[0]=100;
    CHECK(endpoint.PublishFromPoll("ID",endpoint_axes,13,0,7,ms(5),ms(6)));
    endpoint_axes[0]=200;
    CHECK(endpoint.PublishFromPoll("ID",endpoint_axes,13,0,7,ms(10),ms(11)));
    endpoint.SetSuspended(true,ms(12));
    endpoint.SetSuspended(false,ms(13));
    CHECK(!endpoint.PublishFromPoll("ID",endpoint_axes,13,0,7,ms(12),ms(14)));
    CHECK(endpoint.PublishFromPoll("ID",endpoint_axes,13,0,7,ms(14),ms(15)));
    endpoint_axes[0]=300;
    CHECK(endpoint.PublishFromPoll("ID",endpoint_axes,13,0,7,ms(16),ms(17)));
    CHECK(endpoint.Finish(report)&&report.status==Terminal::Sealed&&report.rows==5&&report.live_rows==4);
    std::rewind(f);
    CHECK(std::fgets(line,sizeof(line),f));
    CHECK(std::fgets(line,sizeof(line),f)&&std::string_view(line).find("1\t0\tS\t")==0);
    CHECK(std::fgets(line,sizeof(line),f)&&std::string_view(line).find("2\t10\tS\t13\t7\t0\t200\t")==0);
    CHECK(std::fgets(line,sizeof(line),f)&&std::string_view(line).find("3\t11\tL\t")==0);
    CHECK(std::fgets(line,sizeof(line),f)&&std::string_view(line).find("4\t14\tS\t13\t7\t0\t200\t")==0);
    CHECK(std::fgets(line,sizeof(line),f)&&std::string_view(line).find("5\t16\tS\t13\t7\t0\t300\t")==0);
    CHECK(!std::fgets(line,sizeof(line),f));std::fclose(f);
    f=std::tmpfile();CHECK(f);
    DaytonaWheelProbe reverted(f,"ID");
    CHECK(reverted.Publish("ID",axes,13,0,7,ms(0)));
    CHECK(reverted.Publish("ID",endpoint_axes,13,0,7,ms(1)));
    CHECK(reverted.Publish("ID",axes,13,0,7,ms(2)));
    CHECK(reverted.Finish(report)&&report.rows==1&&report.live_rows==1);
    std::fclose(f);
    f=std::tmpfile();CHECK(f);
    DaytonaWheelProbe reserved(f,"ID");
    for(unsigned i=0;i<8191;++i)CHECK(reserved.Publish("ID",axes,13,i%2,7,ms(i)));
    CHECK(reserved.Publish("ID",endpoint_axes,13,0,7,ms(8191)));
    CHECK(reserved.Lost("ID",ms(8192)));
    CHECK(reserved.Finish(report)&&report.status==Terminal::RowLimit&&report.rows==8192&&report.live_rows==8191);
    std::fclose(f);
    // A real DirectInput capability change seals the previous segment,
    // including its pending analog endpoint, but cannot also supply the
    // first sample of the new segment. Check actual locked poll admission.
    f=std::tmpfile();CHECK(f);
    DaytonaWheelProbe shape(f,"ID");
    CHECK(shape.PublishFromPoll("ID",axes,13,0,7,ms(0),ms(1),[&]{return ms(2);}));
    auto changed_axes=axes;changed_axes[0]=123;
    CHECK(shape.PublishFromPoll("ID",changed_axes,13,0,7,ms(3),ms(4),[&]{return ms(5);}));
    changed_axes[0]=456;
    CHECK(shape.PublishFromPoll("ID",changed_axes,15,64,8,ms(6),ms(7),[&]{return ms(8);}));
    CHECK(!shape.PublishFromPoll("ID",changed_axes,15,64,8,ms(7),ms(8),[&]{return ms(9);}));
    CHECK(!shape.PublishFromPoll("ID",changed_axes,15,64,8,ms(8),ms(9),[&]{return ms(9);}));
    CHECK(shape.PublishFromPoll("ID",changed_axes,15,64,8,ms(9),ms(10),[&]{return ms(11);}));
    CHECK(shape.Finish(report)&&report.status==Terminal::Sealed&&report.rows==4&&report.live_rows==3);
    std::rewind(f);
    CHECK(std::fgets(line,sizeof(line),f)&&std::string_view(line)=="M2WHEELPROBE1\tID\n");
    CHECK(std::fgets(line,sizeof(line),f)&&std::string_view(line).find("1\t0\tS\t13\t7\t0\t")==0);
    CHECK(std::fgets(line,sizeof(line),f)&&std::string_view(line).find("2\t3\tS\t13\t7\t0\t123\t")==0);
    CHECK(std::fgets(line,sizeof(line),f)&&std::string_view(line).find("3\t7\tL\t")==0);
    CHECK(std::fgets(line,sizeof(line),f)&&std::string_view(line).find("4\t9\tS\t15\t8\t64\t456\t")==0);
    CHECK(!std::fgets(line,sizeof(line),f));std::fclose(f);
    // The no-injected-clock overload uses completion as its boundary.
    f=std::tmpfile();CHECK(f);
    DaytonaWheelProbe shape_no_clock(f,"ID");
    CHECK(shape_no_clock.PublishFromPoll("ID",axes,13,0,7,ms(0),ms(1)));
    CHECK(shape_no_clock.PublishFromPoll("ID",changed_axes,15,64,8,ms(2),ms(3)));
    CHECK(!shape_no_clock.PublishFromPoll("ID",changed_axes,15,64,8,ms(3),ms(4)));
    CHECK(shape_no_clock.PublishFromPoll("ID",changed_axes,15,64,8,ms(4),ms(5)));
    CHECK(shape_no_clock.Finish(report)&&report.rows==3&&report.live_rows==2);
    std::fclose(f);
    // Actual locked native polls: retain the coalesced analog endpoint
    // with its original button state, then the new digital edge.
    f=std::tmpfile();CHECK(f);
    DaytonaWheelProbe edge_endpoint(f,"ID");
    auto edge_axes=axes;
    CHECK(edge_endpoint.PublishFromPoll("ID",edge_axes,13,0,7,ms(0),ms(1),[&]{return ms(2);}));
    edge_axes[0]=111;
    CHECK(edge_endpoint.PublishFromPoll("ID",edge_axes,13,0,7,ms(3),ms(4),[&]{return ms(5);}));
    edge_axes[0]=222;
    CHECK(edge_endpoint.PublishFromPoll("ID",edge_axes,13,64,7,ms(6),ms(7),[&]{return ms(8);}));
    CHECK(edge_endpoint.Finish(report)&&report.status==Terminal::Sealed&&report.rows==3&&report.live_rows==3);
    std::rewind(f);
    CHECK(std::fgets(line,sizeof(line),f));
    CHECK(std::fgets(line,sizeof(line),f)&&std::string_view(line).find("1\t0\tS\t13\t7\t0\t")==0);
    CHECK(std::fgets(line,sizeof(line),f)&&std::string_view(line).find("2\t3\tS\t13\t7\t0\t111\t")==0);
    CHECK(std::fgets(line,sizeof(line),f)&&std::string_view(line).find("3\t6\tS\t13\t7\t64\t222\t")==0);
    CHECK(!std::fgets(line,sizeof(line),f));std::fclose(f);
    // At the row limit the actual digital transition outranks the
    // optional coalesced analog endpoint. Never exceed 8192 rows.
    f=std::tmpfile();CHECK(f);
    DaytonaWheelProbe edge_limit(f,"ID");
    for(unsigned i=0;i<8191;++i)CHECK(edge_limit.Publish("ID",axes,13,i%2,7,ms(i)));
    CHECK(edge_limit.Publish("ID",edge_axes,13,0,7,ms(8191)));
    CHECK(edge_limit.Publish("ID",edge_axes,13,64,7,ms(8192)));
    CHECK(edge_limit.Finish(report)&&report.status==Terminal::RowLimit&&report.rows==8192&&report.live_rows==8192);
    std::rewind(f);
    CHECK(std::fgets(line,sizeof(line),f));
    for(unsigned i=0;i<8192;++i)CHECK(std::fgets(line,sizeof(line),f));
    CHECK(std::string_view(line).find("8192\t8192\tS\t13\t7\t64\t222\t")==0);
    CHECK(!std::fgets(line,sizeof(line),f));std::fclose(f);
    // Actual locked poll path: stable samples are recorded only after
    // 200 ms, not synthesized during idle, pause or loss. Digital edges
    // still bypass the analog cadence; resumption starts a new segment.
    f=std::tmpfile();CHECK(f);
    DaytonaWheelProbe heartbeat(f,"ID");
    auto heartbeat_poll=[&](int n,std::uint32_t bits){
        return heartbeat.PublishFromPoll("ID",axes,13,bits,7,ms(n),ms(n+1),[&]{return ms(n+2);});
    };
    CHECK(heartbeat_poll(0,0)&&heartbeat_poll(100,0)&&heartbeat_poll(198,0));
    CHECK(heartbeat_poll(200,0)&&heartbeat_poll(202,64));
    CHECK(heartbeat_poll(350,64)&&heartbeat_poll(402,64));
    heartbeat.SetSuspended(true,ms(405));
    CHECK(!heartbeat_poll(500,64));
    heartbeat.SetSuspended(false,ms(600));
    CHECK(heartbeat_poll(601,0)&&heartbeat_poll(700,0));
    CHECK(heartbeat.Finish(report)&&report.status==Terminal::Sealed&&report.rows==7&&report.live_rows==6);
    std::rewind(f);
    CHECK(std::fgets(line,sizeof(line),f));
    for(const char* prefix:{"1\t0\tS\t13\t7\t0\t","2\t200\tS\t13\t7\t0\t",
        "3\t202\tS\t13\t7\t64\t","4\t402\tS\t13\t7\t64\t",
        "5\t404\tL\t","6\t601\tS\t13\t7\t0\t","7\t700\tS\t13\t7\t0\t"})
        CHECK(std::fgets(line,sizeof(line),f)&&std::string_view(line).find(prefix)==0);
    CHECK(!std::fgets(line,sizeof(line),f));std::fclose(f);
    // Native held observations before a fast button change and loss
    // retain their exact completion time, even below heartbeat cadence.
    f=std::tmpfile();CHECK(f);
    DaytonaWheelProbe held_probe(f,"ID");
    auto held_poll=[&](int n,std::uint32_t bits){
        return held_probe.PublishFromPoll("ID",axes,13,bits,7,ms(n),ms(n+1),[&]{return ms(n+2);});
    };
    CHECK(held_poll(0,0)&&held_poll(80,0)&&held_poll(90,64)&&held_poll(170,64));
    held_probe.SetSuspended(true,ms(180));
    CHECK(!held_poll(190,64));
    CHECK(held_probe.Finish(report)&&report.status==Terminal::Sealed&&report.rows==5&&report.live_rows==4);
    std::rewind(f);CHECK(std::fgets(line,sizeof(line),f));
    for(const char* prefix:{"1\t0\tS\t13\t7\t0\t","2\t80\tS\t13\t7\t0\t",
        "3\t90\tS\t13\t7\t64\t","4\t170\tS\t13\t7\t64\t","5\t179\tL\t"})
        CHECK(std::fgets(line,sizeof(line),f)&&std::string_view(line).find(prefix)==0);
    CHECK(!std::fgets(line,sizeof(line),f));std::fclose(f);
    // A real held endpoint before a later analog movement is retained
    // at its own native timestamp, without exceeding the row cadence.
    f=std::tmpfile();CHECK(f);
    DaytonaWheelProbe held_motion(f,"ID");
    auto motion_axes=axes;
    auto motion_poll=[&](int n){
        return held_motion.PublishFromPoll("ID",motion_axes,13,0,7,ms(n),ms(n+1),[&]{return ms(n+2);});
    };
    CHECK(motion_poll(0)&&motion_poll(150));
    motion_axes[0]=123;
    CHECK(motion_poll(210));
    CHECK(held_motion.Finish(report)&&report.status==Terminal::Sealed&&report.rows==3&&report.live_rows==3);
    std::rewind(f);CHECK(std::fgets(line,sizeof(line),f));
    CHECK(std::fgets(line,sizeof(line),f)&&std::string_view(line).find("1\t0\tS\t13\t7\t0\t")==0);
    CHECK(std::fgets(line,sizeof(line),f)&&std::string_view(line).find("2\t150\tS\t13\t7\t0\t")==0);
    CHECK(std::fgets(line,sizeof(line),f)&&std::string_view(line).find("3\t210\tS\t13\t7\t0\t123\t")==0);
    CHECK(!std::fgets(line,sizeof(line),f));std::fclose(f);
    DaytonaWheelProbe invalid(nullptr,"bad\tid");
    CHECK(invalid.Finish(report)&&report.status==Terminal::InvalidIdentity&&report.rows==0);
    DaytonaWheelProbe unavailable(nullptr,"ID");
    CHECK(unavailable.Finish(report)&&report.status==Terminal::OpenFailed&&report.rows==0);
    f=std::tmpfile();CHECK(f);
    DaytonaWheelProbe empty(f,"ID");
    CHECK(empty.Finish(report)&&report.status==Terminal::NoLiveSamples&&report.rows==0&&report.live_rows==0);
    CHECK(!empty.Lost("ID",now));std::fclose(f);
    f=std::tmpfile();CHECK(f);
    DaytonaWheelProbe loss_only(f,"ID");
    CHECK(loss_only.Lost("ID",now)&&loss_only.Finish(report)&&report.status==Terminal::NoLiveSamples);
    CHECK(report.rows==1&&report.live_rows==0);std::fclose(f);
    f=std::tmpfile();CHECK(f);
    DaytonaWheelProbe limit(f,"ID");
    for(unsigned i=0;i<8192;++i)
        CHECK(limit.Publish("ID",axes,13,i%2,7,now+std::chrono::milliseconds(i)));
    CHECK(!limit.Lost("ID",now+std::chrono::milliseconds(8192)));
    CHECK(limit.Finish(report)&&report.status==Terminal::RowLimit&&report.rows==8192&&report.live_rows==8192);
    CHECK(std::string_view(DaytonaWheelProbeTerminalLabel(report.status))=="ROW_LIMIT");
    std::fclose(f);
    return 0;
}
