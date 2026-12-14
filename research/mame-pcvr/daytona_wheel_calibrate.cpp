// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_selected_wheel.hpp"
#include "daytona_native_capture_calibration.hpp"
#include <charconv>
#include <iomanip>
#include <limits>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <vector>
using namespace model2vr_mame;
namespace {
void Require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
template<class T> T Number(std::string_view s){
    T value{};const auto parsed=std::from_chars(s.data(),s.data()+s.size(),value);
    Require(!s.empty()&&parsed.ec==std::errc{}&&parsed.ptr==s.data()+s.size(),"invalid integer");
    return value;
}
std::vector<std::string_view> Fields(const std::string& line){
    std::vector<std::string_view> fields;std::string_view rest(line);
    while(true){const auto n=rest.find('\t');fields.push_back(rest.substr(0,n));
        if(n==std::string_view::npos)break;
        rest.remove_prefix(n+1);}
    return fields;
}
struct Row {
    std::uint64_t ms=0;unsigned segment=0,available=0,count=0;
    bool live=false;std::uint32_t buttons=0;std::array<int,8> axes{};
};
struct Trace {std::string id;std::vector<Row> rows;};
Trace ReadTrace(const std::filesystem::path& path){
    std::error_code ec;
    Require(std::filesystem::is_regular_file(path,ec)&&!ec,"wheel trace must be a regular file");
    std::ifstream in(path,std::ios::binary|std::ios::ate);
    Require(bool(in)&&in.tellg()>0&&in.tellg()<=2*1024*1024,"missing or oversized wheel trace");
    in.seekg(0);std::string line;Trace t;
    std::size_t bytes=0;
    auto next=[&](){
        line.clear();
        for(char ch;in.get(ch);){
            Require(++bytes<=2*1024*1024,"oversized wheel trace");
            if(ch=='\n'){
                if(!line.empty()&&line.back()=='\r')line.pop_back();
                return true;
            }
            Require(ch!='\0'&&line.size()<4096,"invalid or oversized trace row");
            line.push_back(ch);
        }
        Require(line.empty()&&in.eof()&&!in.bad(),"partial or unreadable trace row");
        return false;
    };
    Require(next(),"missing wheel trace header");
    const auto header=Fields(line);
    Require(header.size()==2&&header[0]=="M2WHEELPROBE1"&&DaytonaWheelProbe::ValidId(header[1]),"invalid trace header or device ID");
    t.id=header[1];unsigned segment=0;
    while(next()){
        const auto f=Fields(line);Row row;
        Require(t.rows.size()<8192&&f.size()==14&&Number<unsigned>(f[0])==t.rows.size()+1,"invalid trace sequence or width");
        row.ms=Number<std::uint64_t>(f[1]);
        Require(t.rows.empty()||row.ms>=t.rows.back().ms,"trace clock reversed");
        Require(f[2]=="S"||f[2]=="L","unknown trace event");row.live=f[2]=="S";
        row.available=Number<unsigned>(f[3]);row.count=Number<unsigned>(f[4]);row.buttons=Number<std::uint32_t>(f[5]);
        Require(row.available<=255&&row.count<=32,"invalid capability mask/count");
        std::array<std::int32_t,8> payload{};
        for(unsigned a=0;a<8;++a){payload[a]=Number<std::int32_t>(f[6+a]);row.axes[a]=payload[a];}
        Require(DaytonaValidWheelPollPayload(payload,static_cast<std::uint8_t>(row.available),
            row.buttons,row.count),"invalid production wheel poll payload");
        if(!row.live){Require(!row.available&&!row.count&&!row.buttons&&row.axes==std::array<int,8>{},"invalid loss record");++segment;}
        // The actual probe emits a loss marker on a provider gap >250 ms
        // or a capability change. Older/incomplete v1 traces can omit it.
        // Conservatively split the measured observations without inventing
        // a raw loss row or modifying the captured evidence/counts.
        if(row.live&&!t.rows.empty()&&t.rows.back().live&&
            (row.available!=t.rows.back().available||row.count!=t.rows.back().count||
             row.ms-t.rows.back().ms>250))++segment;
        row.segment=segment;t.rows.push_back(row);
    }
    Require(in.eof()&&!in.bad()&&!t.rows.empty(),"missing or unreadable trace samples");return t;
}
void Inspect(const Trace& t){
    std::cout<<"Device: "<<t.id<<"\nseq\tms\tstate\taxis-mask\taxes[0..7]\tpressed button indices\tsegment\n";
    for(std::size_t i=0;i<t.rows.size();++i){const auto& r=t.rows[i];
        std::cout<<i+1<<'\t'<<r.ms<<'\t'<<(r.live?'S':'L')<<'\t'<<r.available<<'\t';
        for(auto a:r.axes)std::cout<<a<<' ';
        std::cout<<'\t';for(unsigned b=0;b<r.count;++b)if(r.buttons&(std::uint32_t(1)<<b))std::cout<<b<<' ';
        std::cout<<'\t'<<r.segment<<'\n';}
    // Machine-readable metadata from the same fully validated trace.
    const auto live=std::count_if(t.rows.begin(),t.rows.end(),[](const Row& r){return r.live;});
    std::cout<<"capture_rows\t"<<t.rows.size()<<"\ncapture_live_rows\t"<<live
             <<"\ncapture_id_hex\t"<<DaytonaWheelIdHex(t.id)<<'\n';
}
// Evaluate each recorded observation through the real production mapper.
 // Sparse probe rows are NOT a complete chronological provider journal.
 // No claim about live ADC reads, paddle edge timing or force is made.
void Preview(const Trace& t,const SelectedWheelProfile& p){
    Require(p.mode==SelectedWheelMode::Explicit&&p.id==t.id,"profile does not match the recorded device ID");
    std::cout<<"Mapped observations only; sparse samples, no live ADC/gear timing or torque proof.\n"
             <<"seq\tms\tsegment\tstate\tsteering\tgas\tbrake\tgear_bits\n";
    // Sparse rows cannot prove the real chronological release interlock.
    // Show the underlying per-observation mapper, explicitly without rearm.
    auto preview_profile=p;
    if(p.pedals_release_rearm){
        std::cout<<"Pedal release rearm enabled in game; not simulated by sparse preview.\n";
        preview_profile.pedals_release_rearm=false;
    }
    if(p.steering_center_rearm){
        std::cout<<"Steering center rearm enabled in game; not simulated by sparse preview.\n";
        preview_profile.steering_center_rearm=false;
    }
    if(p.paddle_release_rearm){
        std::cout<<"Paddle release rearm enabled in game; not simulated by sparse preview.\n";
        preview_profile.paddle_release_rearm=false;
    }
    if(p.shifter_neutral_rearm){
        std::cout<<"Shifter neutral rearm enabled in game; not simulated by sparse preview.\n";
        preview_profile.shifter_neutral_rearm=false;
    }
    for(std::size_t i=0;i<t.rows.size();++i){
        const auto& r=t.rows[i];
        SelectedWheelState selected(preview_profile);
        std::array<std::int32_t,8> axes{};
        std::copy(r.axes.begin(),r.axes.end(),axes.begin());
        const auto now=SelectedWheelState::Clock::time_point{};
        const bool mapped=r.live&&selected.PublishFromPoll(t.id,axes,static_cast<std::uint8_t>(r.available),
            r.buttons,r.count,now,now);
        auto s=selected.Read(now);
        // A five-switch gap maps to neutral in live interlock mode, but
        // cannot establish rearm. Preview only the per-row gear mapping.
        if(mapped&&p.shifter_neutral_rearm&&!s.gear_bits)s.gear_bits=1;
        std::cout<<i+1<<'\t'<<r.ms<<'\t'<<r.segment<<'\t'<<(mapped?"MAPPED":r.live?"REJECTED":"LOSS")
                 <<'\t'<<unsigned(s.cabinet.steering)<<'\t'<<unsigned(s.cabinet.gas)
                 <<'\t'<<unsigned(s.cabinet.brake)<<'\t'<<unsigned(s.gear_bits)<<'\n';
    }
}
// A response comparison must isolate the three response exponents, not
// silently compare changed calibration, bindings or physical rearm settings.
bool SameAxis(const DaytonaAxisCalibration& a,const DaytonaAxisCalibration& b){
    return a.minimum==b.minimum&&a.center==b.center&&a.maximum==b.maximum&&a.invert==b.invert&&
        a.deadzone==b.deadzone&&a.left_saturation==b.left_saturation&&a.right_saturation==b.right_saturation;
}
bool SamePedal(const DaytonaPedalCalibration& a,const DaytonaPedalCalibration& b){
    return a.released==b.released&&a.pressed==b.pressed&&a.deadzone==b.deadzone&&a.saturation==b.saturation;
}
template<class P> bool SameCalibration(const P& a,const P& b){
    return SameAxis(a.steering,b.steering)&&SamePedal(a.gas,b.gas)&&SamePedal(a.brake,b.brake);
}
bool SameSelectedBinding(const SelectedWheelProfile& a,const SelectedWheelProfile& b){
    return a.id==b.id&&a.axes==b.axes&&a.buttons==b.buttons&&SameCalibration(a,b)&&
        a.hpattern_release_neutral==b.hpattern_release_neutral&&a.pedals_release_rearm==b.pedals_release_rearm&&
        a.steering_center_rearm==b.steering_center_rearm&&a.shifter_neutral_rearm==b.shifter_neutral_rearm&&
        a.paddle_release_rearm==b.paddle_release_rearm;
}
SelectedWheelSample FirstPoll(const Trace& t,const Row& r,const SelectedWheelProfile& p){
    SelectedWheelState selected(p);
    const auto now=SelectedWheelState::Clock::time_point{};
    std::array<std::int32_t,8> raw{};
    std::copy(r.axes.begin(),r.axes.end(),raw.begin());
    if(r.live)selected.PublishFromPoll(t.id,raw,static_cast<std::uint8_t>(r.available),r.buttons,r.count,now,now);
    else selected.Lost(t.id,now);
    return selected.Read(now);
}
void CompareResponse(const Trace& t,const SelectedWheelProfile& a,const SelectedWheelProfile& b){
    Require(a.mode==SelectedWheelMode::Explicit&&b.mode==SelectedWheelMode::Explicit&&
        a.id==t.id&&SameSelectedBinding(a,b),"response comparison requires the same valid device, calibration, bindings and interlocks");
    auto bare_a=a,bare_b=b;
    for(auto* p:{&bare_a,&bare_b})
        p->steering_center_rearm=p->pedals_release_rearm=p->shifter_neutral_rearm=p->paddle_release_rearm=false;
    std::cout<<"Independent first-poll and mapped observations only; no live recovery or torque proof.\n"
        <<"seq\tms\tsegment\tstate\tsteering_before\tsteering_after\tgas_before\tgas_after\tbrake_before\tbrake_after"
        <<"\tadmission_before\tadmission_after\trearm_mask_before\trearm_mask_after\n";
    unsigned mapped=0,eligible_before=0,eligible_after=0,changed=0,blocked_new=0,unblocked_new=0;
    for(std::size_t i=0;i<t.rows.size();++i){
        const auto& r=t.rows[i];const auto ma=FirstPoll(t,r,bare_a),mb=FirstPoll(t,r,bare_b);
        const auto sa=FirstPoll(t,r,a),sb=FirstPoll(t,r,b);
        const bool valid=ma.fresh&&mb.fresh;
        if(valid){
            ++mapped;
            if(ma.cabinet.steering!=mb.cabinet.steering||ma.cabinet.gas!=mb.cabinet.gas||
               ma.cabinet.brake!=mb.cabinet.brake)++changed;
        }
        eligible_before+=sa.fresh;eligible_after+=sb.fresh;
        blocked_new+=sa.fresh&&!sb.fresh;unblocked_new+=!sa.fresh&&sb.fresh;
        std::cout<<i+1<<'\t'<<r.ms<<'\t'<<r.segment<<'\t'<<(valid?"MAPPED":r.live?"REJECTED":"LOSS");
        if(valid)std::cout<<'\t'<<unsigned(ma.cabinet.steering)<<'\t'<<unsigned(mb.cabinet.steering)
            <<'\t'<<unsigned(ma.cabinet.gas)<<'\t'<<unsigned(mb.cabinet.gas)
            <<'\t'<<unsigned(ma.cabinet.brake)<<'\t'<<unsigned(mb.cabinet.brake);
        else std::cout<<"\tNA\tNA\tNA\tNA\tNA\tNA";
        std::cout<<'\t'<<DaytonaWheelAdmissionLabel(sa.admission)<<'\t'<<DaytonaWheelAdmissionLabel(sb.admission)
            <<'\t'<<sa.rearm_mask<<'\t'<<sb.rearm_mask<<'\n';
    }
    std::cout<<"mapped_rows\t"<<mapped<<"\nchanged_adc_rows\t"<<changed
        <<"\neligible_before\t"<<eligible_before<<"\neligible_after\t"<<eligible_after
        <<"\nnewly_blocked\t"<<blocked_new<<"\nnewly_eligible\t"<<unblocked_new<<'\n';
    Require(bool(std::cout),"response comparison write failed");
}
void CompareNativeResponse(const DaytonaNativeCalibration& a,const DaytonaNativeCalibration& b){
    Require(a.mode==DaytonaNativeCalibration::Mode::Calibrated&&b.mode==DaytonaNativeCalibration::Mode::Calibrated&&
        SameCalibration(a,b),"native response comparison requires the same valid measured calibration");
    std::cout<<"Synthetic raw ADC sweep only; no physical travel or torque proof.\n"
        <<"raw_adc\tsteering_before\tsteering_after\tgas_before\tgas_after\tbrake_before\tbrake_after\n";
    for(unsigned i=32;i<=224;++i){
        const auto raw=static_cast<std::uint8_t>(i);
        const auto x=a.Apply(raw,raw,raw),y=b.Apply(raw,raw,raw);
        std::cout<<i<<'\t'<<unsigned(x.steering)<<'\t'<<unsigned(y.steering)
            <<'\t'<<unsigned(x.gas)<<'\t'<<unsigned(y.gas)
            <<'\t'<<unsigned(x.brake)<<'\t'<<unsigned(y.brake)<<'\n';
    }
    Require(bool(std::cout),"native response comparison write failed");
}
// Check each actual raw observation as the first poll after startup/loss.
// Do not replay the sparse trace as a continuous DirectInput journal.
bool RearmObservation(const Trace& t,const Row& r,const SelectedWheelProfile& profile,
                      DaytonaCabinetInput* cabinet=nullptr,std::uint8_t* gear_bits=nullptr){
    if(!r.live)return false;
    SelectedWheelState selected(profile);
    std::array<std::int32_t,8> raw{};
    std::copy(r.axes.begin(),r.axes.end(),raw.begin());
    const auto now=SelectedWheelState::Clock::time_point{};
    if(!selected.PublishFromPoll(t.id,raw,static_cast<std::uint8_t>(r.available),r.buttons,r.count,now,now))return false;
    const auto sample=selected.Read(now);
    if(cabinet)*cabinet=sample.cabinet;
    if(gear_bits)*gear_bits=sample.gear_bits;
    return true;
}
void CheckRearm(const Trace& t,const SelectedWheelProfile& profile){
    Require(profile.mode==SelectedWheelMode::Explicit&&profile.id==t.id,"profile does not match the recorded device ID");
    std::cout<<"Independent first-poll observations only; no live recovery, timing or torque proof.\n"
        <<"rearm_steering_center\t"<<unsigned(profile.steering_center_rearm)
        <<"\nrearm_pedals_released\t"<<unsigned(profile.pedals_release_rearm)
        <<"\nrearm_shifter_neutral\t"<<unsigned(profile.shifter_neutral_rearm)
        <<"\nrearm_paddles_released\t"<<unsigned(profile.paddle_release_rearm)
        <<"\nsegment\tlive_rows\teligible_rows\tfirst_eligible_seq\tstatus\n";
    // A profile can be structurally unusable on the new capability set,
    // even when all physical rearm controls are released. Evaluate the
    // actual same mapper with only the optional interlocks removed.
    auto mapping=profile;
    mapping.steering_center_rearm=mapping.pedals_release_rearm=
        mapping.shifter_neutral_rearm=mapping.paddle_release_rearm=false;
    unsigned live=0,eligible=0,segment=0,first=0,total=0,mapped=0;
    unsigned total_unmapped=0,total_interlocked=0;
    // Count each enabled predicate independently on rows with a valid mapping.
    // More than one control may block a single row; these counts overlap.
    constexpr std::array<bool SelectedWheelProfile::*,4> flags{{
        &SelectedWheelProfile::steering_center_rearm,&SelectedWheelProfile::pedals_release_rearm,
        &SelectedWheelProfile::shifter_neutral_rearm,&SelectedWheelProfile::paddle_release_rearm}};
    std::array<unsigned,4> blocked{},segment_blocked{};
    std::ostringstream segment_details,adc_details,time_details,gear_details;
    segment_details.imbue(std::locale::classic());
    adc_details.imbue(std::locale::classic());
    time_details.imbue(std::locale::classic());
    gear_details.imbue(std::locale::classic());
    // Independent structural mapping evidence. Raw conflicts are not
    // neutral-switch observations, even when gameplay maps them to neutral.
    std::uint32_t direct_mask=0,paddle_mask=0;
    for(unsigned g=0;g<7;++g)if(profile.buttons[g]>=0)
        (g<5?direct_mask:paddle_mask)|=std::uint32_t(1)<<profile.buttons[g];
    unsigned direct_seen=0,direct_conflicts=0,paddle_chords=0,mixed_rows=0;
    unsigned paddle_seen=0,neutral_gaps=0;
    unsigned paddle_released=0,segment_axis_mask=0,segment_button_count=0;
    std::ostringstream capability_details;
    capability_details.imbue(std::locale::classic());
    const auto observe_gear=[&](const Row& r,std::uint8_t bits){
        const auto direct=r.buttons&direct_mask,paddles=r.buttons&paddle_mask;
        if(direct&&(direct&(direct-1)))++direct_conflicts;
        else if(direct){
            for(unsigned g=0;g<5;++g)if(profile.buttons[g]>=0&&
                direct==(std::uint32_t(1)<<profile.buttons[g])&&(bits&0x1f)==(1u<<g))
                direct_seen|=1u<<g;
        }else if(profile.hpattern_release_neutral&&(bits&0x1f)==1u)++neutral_gaps;
        if(paddle_mask&&!paddles&&!(bits&0x60))++paddle_released;
        if(paddles&&(paddles&(paddles-1)))++paddle_chords;
        if(direct&&paddles)++mixed_rows;
        if(!direct)for(unsigned g=5;g<7;++g)if(profile.buttons[g]>=0&&
            paddles==(std::uint32_t(1)<<profile.buttons[g])&&(bits&0x60)==(1u<<g))
            paddle_seen|=1u<<(g-5);
    };
    // Raw probe completion times are observations, not a measured recovery latency.
    std::uint64_t first_live_ms=0,last_live_ms=0,first_eligible_ms=0,last_eligible_ms=0;
    // Measure actual mapped cabinet range per uninterrupted live segment.
    // Optional startup interlocks can hide valid pedal travel; include
    // structurally mapped observations but never substitute default ADC
    // values for an unmappable row or combine across a loss boundary.
    std::array<unsigned,3> adc_min{{255,255,255}},adc_max{};
    std::array<int,3> raw_min{{65536,65536,65536}},raw_max{{-65536,-65536,-65536}};
    std::ostringstream raw_details;
    raw_details.imbue(std::locale::classic());
    // Compare normalized physical travel with mapped ADC travel in the
    // same segment. Do not report absent axes or substitute zero for loss.
    const auto observe_adc=[&](const DaytonaCabinetInput& input,const Row& row){
        const std::array<unsigned,3> values{{input.steering,input.gas,input.brake}};
        for(std::size_t k=0;k<values.size();++k){
            adc_min[k]=std::min(adc_min[k],values[k]);
            adc_max[k]=std::max(adc_max[k],values[k]);
            const auto raw=row.axes[profile.axes[k]];
            raw_min[k]=std::min(raw_min[k],raw);
            raw_max[k]=std::max(raw_max[k],raw);
        }
    };
    const auto flush=[&](){
        if(!live)return;
        std::cout<<segment<<'\t'<<live<<'\t'<<eligible<<'\t'<<first<<'\t'
            <<(eligible?"ELIGIBLE_OBSERVED":"NO_ELIGIBLE_OBSERVATION")<<'\n';
        total_unmapped+=live-mapped;
        total_interlocked+=mapped-eligible;
        segment_details<<segment<<'\t'<<live-mapped<<'\t'<<mapped-eligible;
        for(const auto n:segment_blocked)segment_details<<'\t'<<n;
        segment_details<<'\n';
        segment_blocked={};
        adc_details<<segment<<'\t'<<mapped;
        for(std::size_t k=0;k<adc_min.size();++k){
            if(mapped)adc_details<<'\t'<<adc_min[k]<<'\t'<<adc_max[k];
            else adc_details<<"\tNA\tNA";
        }
        adc_details<<'\n';
        raw_details<<segment<<'\t'<<mapped;
        for(std::size_t k=0;k<raw_min.size();++k){
            if(mapped)raw_details<<'\t'<<raw_min[k]<<'\t'<<raw_max[k];
            else raw_details<<"\tNA\tNA";
        }
        raw_details<<'\n';
        raw_min={{65536,65536,65536}};raw_max={{-65536,-65536,-65536}};
        time_details<<segment<<'\t'<<first_live_ms<<'\t'<<last_live_ms;
        if(eligible)time_details<<'\t'<<first_eligible_ms<<'\t'<<last_eligible_ms;
        else time_details<<"\tNA\tNA";
        time_details<<'\n';
        gear_details<<segment<<'\t'<<direct_seen<<'\t'<<paddle_seen<<'\t'
            <<neutral_gaps<<'\t'<<direct_conflicts<<'\t'<<paddle_chords<<'\t'<<mixed_rows<<'\n';
        capability_details<<segment<<'\t'<<segment_axis_mask<<'\t'<<segment_button_count<<'\t'
            <<paddle_released<<'\n';
        paddle_released=0;
        direct_seen=paddle_seen=neutral_gaps=direct_conflicts=paddle_chords=mixed_rows=0;
        adc_min={{255,255,255}};adc_max={};
        ++total;live=eligible=first=mapped=0;
    };
    for(std::size_t i=0;i<t.rows.size();++i){
        const auto& r=t.rows[i];
        if(!r.live||r.segment!=segment){flush();segment=r.segment;}
        if(!r.live)continue;
        if(!live){first_live_ms=r.ms;segment_axis_mask=r.available;segment_button_count=r.count;}
        last_live_ms=r.ms;
        ++live;
        DaytonaCabinetInput cabinet;
        std::uint8_t gear_bits=0;
        // For gear evidence use the structural mapper on every row, so
        // enabled startup interlocks do not hide measured switch conflicts.
        if(RearmObservation(t,r,mapping,&cabinet,&gear_bits)){
            ++mapped;observe_adc(cabinet,r);observe_gear(r,gear_bits);
        }else continue;
        if(RearmObservation(t,r,profile)){
            if(!eligible){first=static_cast<unsigned>(i+1);first_eligible_ms=r.ms;}
            last_eligible_ms=r.ms;
            ++eligible;
        }else{
            for(std::size_t k=0;k<flags.size();++k)if(profile.*flags[k]){
                auto single=mapping;single.*flags[k]=true;
                if(!RearmObservation(t,r,single)){++blocked[k];++segment_blocked[k];}
            }
        }
    }
    flush();
    std::cout<<"live_segments\t"<<total<<'\n'
        <<"profile_mapping_rejected_rows\t"<<total_unmapped<<'\n'
        <<"rearm_interlock_rejected_rows\t"<<total_interlocked<<'\n'
        <<"rearm_steering_blocked_rows\t"<<blocked[0]<<'\n'
        <<"rearm_pedals_blocked_rows\t"<<blocked[1]<<'\n'
        <<"rearm_shifter_blocked_rows\t"<<blocked[2]<<'\n'
        <<"rearm_paddles_blocked_rows\t"<<blocked[3]<<'\n'
        <<"segment_adc_range\tmapped_rows\tsteering_min\tsteering_max\tgas_min\tgas_max\tbrake_min\tbrake_max\n"
        <<adc_details.str()
        <<"segment_raw_axis_range\tmapped_rows\tsteering_min\tsteering_max\tgas_min\tgas_max\tbrake_min\tbrake_max\n"
        <<raw_details.str()
        <<"segment_observation_ms\tfirst_live\tlast_live\tfirst_eligible\tlast_eligible\n"
        <<time_details.str()
        <<"segment_gear_observations\tdirect_seen_mask\tpaddle_seen_mask\trelease_neutral_rows\tdirect_conflict_rows\tpaddle_chord_rows\tmixed_rows\n"
        <<gear_details.str()
        <<"segment_capabilities\taxis_mask\tbutton_count\tmapped_paddle_released_rows\n"
        <<capability_details.str()
        <<"segment_rejections\tprofile_mapping\tinterlock\tsteering\tpedals\tshifter\tpaddles\n"
        <<segment_details.str();
    Require(bool(std::cout),"rearm observation report write failed");
}
double Deadzone(const std::string& text){
    std::istringstream in(text);in.imbue(std::locale::classic());double value{};
    Require(bool(in>>value)&&DaytonaValidDeadzone(value),"deadzone must be a fraction in 0..0.25");
    in>>std::ws;Require(in.eof(),"invalid deadzone argument");return value;
}
double ResponseExponent(const std::string& text){
    std::istringstream in(text);in.imbue(std::locale::classic());double value{};
    Require(bool(in>>value)&&DaytonaValidResponse(value),"response exponent must be in 0.5..2");
    in>>std::ws;Require(in.eof(),"invalid response exponent; separate values and options with whitespace");return value;
}
std::string Build(const Trace& t,const std::array<std::string,15>& args,
                  const std::optional<std::array<double,3>>& deadzones,bool release_neutral,
                  const std::optional<std::array<unsigned,2>>& pedal_release_rows,
                  const std::optional<std::array<double,2>>& saturation,
                  const std::optional<std::array<double,2>>& steering_saturation,const std::optional<std::array<double,3>>& response,bool pedals_release_rearm,bool shifter_neutral_rearm,bool steering_center_rearm,bool paddle_release_rearm){
    std::array<unsigned,3> axis{};for(unsigned i=0;i<3;++i){axis[i]=Number<unsigned>(args[i]);Require(axis[i]<8,"axis index out of range");}
    Require(std::set<unsigned>(axis.begin(),axis.end()).size()==3,"axes must be distinct");
    const auto mask=(1u<<axis[0])|(1u<<axis[1])|(1u<<axis[2]);
    std::array<const Row*,5> sample{};std::set<unsigned> seqs;
    for(unsigned i=0;i<5;++i){const auto seq=Number<unsigned>(args[3+i]);
        Require(seq>0&&seq<=t.rows.size()&&seqs.insert(seq).second,"sample rows must be distinct valid sequence numbers");
        const auto& r=t.rows[seq-1];Require(r.live&&(r.available&mask)==mask,"sample lacks all selected axes");
        Require(!i||r.segment==sample[0]->segment,"samples cross device loss");sample[i]=&r;}
    // Legacy captures use the common center/released row. Optionally take
    // two additional independently labelled release observations in the
    // same live device segment, without changing the production profile.
    std::array<const Row*,2> released{sample[1],sample[1]};
    if(pedal_release_rows)for(unsigned i=0;i<released.size();++i){
        const auto seq=(*pedal_release_rows)[i];
        Require(seq>0&&seq<=t.rows.size()&&seqs.insert(seq).second,"pedal release rows must be distinct valid sequence numbers");
        const auto& r=t.rows[seq-1];
        Require(r.live&&(r.available&mask)==mask&&r.segment==sample[0]->segment,
            "pedal release rows must share the live calibration segment and selected axes");
        released[i]=&r;
    }
    const auto left=sample[0]->axes[axis[0]],center=sample[1]->axes[axis[0]],right=sample[2]->axes[axis[0]];
    std::array<int,7> buttons{};std::set<int> used;
    for(unsigned i=0;i<7;++i){const int b=Number<int>(args[8+i]);buttons[i]=b;
        Require(b>=-1&&b<32,"button out of range");if(b<0)continue;
        Require(used.insert(b).second,"duplicate button binding");bool pressed=false,released=false;
        for(const auto& r:t.rows)if(r.live&&r.segment==sample[0]->segment&&
            (r.available&mask)==mask&&unsigned(b)<r.count){
            if(r.buttons&(std::uint32_t(1)<<b))pressed=true;else released=true;}
        Require(pressed&&released,"mapped button press/release not observed in calibration segment");}
    if(release_neutral||shifter_neutral_rearm){
        Require(buttons[5]<0&&buttons[6]<0,"physical neutral rearm cannot mix paddles");
        Require(release_neutral?buttons[0]<0:buttons[0]>=0,"physical neutral requires release-neutral or an explicit neutral switch");
        std::uint32_t gear_mask=0;unsigned required_count=0;
        const unsigned first=release_neutral?1u:0u;
        for(unsigned g=first;g<=4;++g){
            Require(buttons[g]>=0,"physical neutral rearm requires all four gears");
            gear_mask|=std::uint32_t(1)<<buttons[g];
            required_count=std::max(required_count,unsigned(buttons[g]+1));
        }
        // Each exclusive physical position must be observed in the same
        // calibration segment, including explicit neutral where configured.
        unsigned observed=0;
        for(const auto& r:t.rows)if(r.live&&r.segment==sample[0]->segment&&
            (r.available&mask)==mask&&r.count>=required_count){
            const auto bits=r.buttons&gear_mask;
            if(release_neutral&&!bits)observed|=1u;
            for(unsigned g=first;g<=4;++g)
                if(bits==(std::uint32_t(1)<<buttons[g]))observed|=1u<<g;
        }
        Require(observed==31,"physical neutral requires observed neutral and each exclusive gear in one segment");
    }
    std::ostringstream out;out.imbue(std::locale::classic());out<<t.id<<'\n'<<axis[0]<<' '<<axis[1]<<' '<<axis[2]<<'\n'
        <<std::min(left,right)<<' '<<center<<' '<<std::max(left,right)<<' '<<(left>right?1:0)<<' '
        <<released[0]->axes[axis[1]]<<' '<<sample[3]->axes[axis[1]]<<' '
        <<released[1]->axes[axis[2]]<<' '<<sample[4]->axes[axis[2]]<<'\n';
    for(auto b:buttons)out<<b<<' ';
    out<<'\n';
    if(deadzones)out<<"deadzone "<<std::setprecision(std::numeric_limits<double>::max_digits10)
                    <<(*deadzones)[0]<<' '<<(*deadzones)[1]<<' '<<(*deadzones)[2]<<'\n';
    if(saturation)out<<"pedal_saturation "<<std::setprecision(std::numeric_limits<double>::max_digits10)
        <<(*saturation)[0]<<' '<<(*saturation)[1]<<'\n';
    if(steering_saturation)out<<"steering_saturation "<<std::setprecision(std::numeric_limits<double>::max_digits10)
        <<(*steering_saturation)[0]<<' '<<(*steering_saturation)[1]<<'\n';
    if(response)out<<"response_curve "<<std::setprecision(std::numeric_limits<double>::max_digits10)
        <<(*response)[0]<<' '<<(*response)[1]<<' '<<(*response)[2]<<'\n';
    if(release_neutral)out<<"hpattern_release_neutral\n";
    if(pedals_release_rearm)out<<"pedals_release_rearm\n";
    if(shifter_neutral_rearm)out<<"shifter_neutral_rearm\n";
    if(steering_center_rearm)out<<"steering_center_rearm\n";
    if(paddle_release_rearm)out<<"paddle_release_rearm\n";
    const auto profile=out.str();
    std::istringstream check(profile);check.imbue(std::locale::classic());
    const auto parsed=SelectedWheelProfile::Parse(check);
    Require(parsed.mode==SelectedWheelMode::Explicit,"measured samples do not form a valid production profile");
    // Even without optional neutral rearm, the actual gameplay mapper
    // converts conflicting physical direct switches to neutral. Mere bit
    // assertions are not proof that a configured gear is reachable. Check
    // each mapped direct position using the actual independent poll mapper,
    // disabling only startup interlocks (joint rearm is checked below).
    auto direct_mapping=parsed;
    direct_mapping.steering_center_rearm=direct_mapping.pedals_release_rearm=
        direct_mapping.shifter_neutral_rearm=direct_mapping.paddle_release_rearm=false;
    unsigned required_direct=0,observed_direct=0;
    std::uint32_t direct_mask=0;
    for(unsigned g=0;g<5;++g)if(buttons[g]>=0){
        required_direct|=1u<<g;
        direct_mask|=std::uint32_t(1)<<buttons[g];
    }
    if(required_direct)for(const auto& r:t.rows){
        if(!r.live||r.segment!=sample[0]->segment)continue;
        const auto raw_direct=r.buttons&direct_mask;
        if(!raw_direct||(raw_direct&(raw_direct-1)))continue;
        SelectedWheelState state(direct_mapping);
        std::array<std::int32_t,8> raw{};std::copy(r.axes.begin(),r.axes.end(),raw.begin());
        const auto now=SelectedWheelState::Clock::time_point{};
        if(!state.PublishFromPoll(t.id,raw,static_cast<std::uint8_t>(r.available),r.buttons,r.count,now,now))continue;
        const auto bits=state.Read(now).gear_bits&0x1fu;
        for(unsigned g=0;g<5;++g)if(buttons[g]>=0&&raw_direct==(std::uint32_t(1)<<buttons[g])&&bits==(1u<<g))
            observed_direct|=1u<<g;
    }
    Require(observed_direct==required_direct,"each mapped direct gear requires one exclusive usable observation in the calibration segment");
    // Paddles need a released level and an exclusive usable assertion,
    // even in legacy profiles without the optional startup interlock.
    // Check the actual mapper and cabinet gear step at a synthetic mid-gear;
    // sparse calibration rows are independent observations, NOT timing proof.
    if(buttons[5]>=0||buttons[6]>=0){
        std::uint32_t paddle_mask=0;
        unsigned required_paddles=0,observed_paddles=0;
        for(unsigned g=5;g<7;++g)if(buttons[g]>=0){
            paddle_mask|=std::uint32_t(1)<<buttons[g];
            required_paddles|=1u<<g;
        }
        const auto mapped_mask=direct_mask|paddle_mask;
        bool released_observed=false;
        for(const auto& r:t.rows){
            if(!r.live||r.segment!=sample[0]->segment)continue;
            const auto raw_buttons=r.buttons&mapped_mask;
            if((raw_buttons&paddle_mask)&&(raw_buttons&(raw_buttons-1)))continue;
            SelectedWheelState state(direct_mapping);
            std::array<std::int32_t,8> raw{};std::copy(r.axes.begin(),r.axes.end(),raw.begin());
            const auto now=SelectedWheelState::Clock::time_point{};
            if(!state.PublishFromPoll(t.id,raw,static_cast<std::uint8_t>(r.available),r.buttons,r.count,now,now))continue;
            const auto bits=state.Read(now).gear_bits;
            // A direct selector can remain asserted during a genuine
            // paddle release; only the assertion must be exclusive.
            if(!(raw_buttons&paddle_mask)&&!(bits&0x60))released_observed=true;
            for(unsigned g=5;g<7;++g)if(buttons[g]>=0&&raw_buttons==(std::uint32_t(1)<<buttons[g])&&bits==(1u<<g)){
                std::uint8_t previous=0x60;
                const auto released_gear=DaytonaGearStep(0,2,previous);
                const auto shifted=DaytonaGearStep(bits,released_gear,previous);
                if(released_gear==2&&shifted==(g==5?1:3))observed_paddles|=1u<<g;
            }
        }
        Require(released_observed&&observed_paddles==required_paddles,
            "each mapped paddle requires released and exclusive usable observations in the calibration segment");
    }
    if(pedals_release_rearm||shifter_neutral_rearm||steering_center_rearm||paddle_release_rearm){
        // Prove only that a labelled calibration segment contains an
        // observation that can pass the production rearm predicate.
        // Never infer that this establishes a complete live recovery.
        bool observed=false;
        for(const auto& r:t.rows)if(r.live&&r.segment==sample[0]->segment&&(r.available&mask)==mask){
            if(RearmObservation(t,r,parsed)){
                observed=true;break;
            }
        }
        Require(observed,"configured steering/pedal/shifter/paddle rearm conditions require one joint live observation");
    }
    return profile;
}
// Derive a new profile from one bounded native-handle snapshot. Only the
// existing response_curve tokens may change; the exact selected device ID,
// measured endpoints, bindings and other options remain byte-for-byte.
std::string TuneResponse(const std::filesystem::path& source,bool native,const std::array<double,3>& values){
    std::array<char,4097> bytes{};std::size_t count=0;
    Require(DaytonaReadProfileBytes(source,bytes,count),"missing or oversized input profile");
    std::string data(bytes.data(),count);
    const auto valid=[&](const std::string& text){
        std::istringstream in(text);in.imbue(std::locale::classic());
        return native?DaytonaNativeCalibration::Parse(in).mode==DaytonaNativeCalibration::Mode::Calibrated:
            SelectedWheelProfile::Parse(in).mode==SelectedWheelMode::Explicit;
    };
    Require(valid(data),"source profile is invalid for the selected calibration mode");
    for(double v:values)Require(DaytonaValidResponse(v),"invalid response exponent");
    std::ostringstream option;option.imbue(std::locale::classic());
    option<<"response_curve "<<std::setprecision(std::numeric_limits<double>::max_digits10)
        <<values[0]<<' '<<values[1]<<' '<<values[2];
    // The selected profile's first line is opaque identity, not grammar.
    // After successful strict parsing, a body token equal to response_curve
    // can only be the unique option name, never a numeric field.
    constexpr auto ws=" \t\r\n\v\f";
    std::size_t pos=native?0:data.find('\n')+1;
    bool replaced=false;
    while((pos=data.find_first_not_of(ws,pos))!=std::string::npos){
        const auto end=data.find_first_of(ws,pos);
        const auto token=data.substr(pos,end==std::string::npos?end:end-pos);
        if(token=="response_curve"){
            auto finish=end;
            for(unsigned i=0;i<3;++i){
                Require(finish!=std::string::npos,"missing response exponent");
                const auto value=data.find_first_not_of(ws,finish);
                Require(value!=std::string::npos,"missing response exponent");
                finish=data.find_first_of(ws,value);
                // Formatted extraction may accept e.g. "1pedals_release_rearm".
                // Require a complete number before replacing this whole token.
                (void)ResponseExponent(data.substr(value,finish==std::string::npos?finish:finish-value));
            }
            data.replace(pos,finish==std::string::npos?finish:finish-pos,option.str());
            replaced=true;break;
        }
        if(end==std::string::npos)break;
        pos=end;
    }
    if(!replaced){
        if(data.back()!='\n')data+='\n';
        data+=option.str();data+='\n';
    }
    Require(data.size()<=4096&&valid(data),"derived response profile exceeds bounds or is invalid");
    return data;
}
void WriteNew(const std::filesystem::path& path,const std::string& profile){
    // Binary mode is essential when tuning a CRLF profile on Windows:
    // text-mode fwrite would translate its existing CRLF to CRCRLF.
    auto* file=DaytonaOpenNewPath(path.c_str(),true);Require(file!=nullptr,"cannot create a new profile (existing file not overwritten)");
    const bool wrote=std::fwrite(profile.data(),1,profile.size(),file)==profile.size();
    const bool closed=std::fclose(file)==0;
    if(!wrote||!closed){std::error_code ec;std::filesystem::remove(path,ec);throw std::runtime_error("profile write failed");}
}
}
template<class Char> int Run(int argc,Char** argv){
    try{
        if(argc==3&&std::filesystem::path(argv[1])=="--inspect"){Inspect(ReadTrace(argv[2]));return 0;}
        if(argc==4&&std::filesystem::path(argv[1])=="--preview"){
            Preview(ReadTrace(argv[2]),SelectedWheelProfile::Read(std::filesystem::path(argv[3])));return 0;}
        if(argc==4&&std::filesystem::path(argv[1])=="--check-rearm"){
            CheckRearm(ReadTrace(argv[2]),SelectedWheelProfile::Read(std::filesystem::path(argv[3])));return 0;}
        if(argc==5&&std::filesystem::path(argv[1])=="--compare-response"){
            const auto trace=ReadTrace(argv[2]);
            const auto a=SelectedWheelProfile::Read(std::filesystem::path(argv[3]));
            const auto b=SelectedWheelProfile::Read(std::filesystem::path(argv[4]));
            CompareResponse(trace,a,b);return 0;}
        if(argc==4&&std::filesystem::path(argv[1])=="--compare-native-response"){
            const auto a=DaytonaNativeCalibration::Read(std::filesystem::path(argv[2]));
            const auto b=DaytonaNativeCalibration::Read(std::filesystem::path(argv[3]));
            CompareNativeResponse(a,b);return 0;}
        if(argc==3&&std::filesystem::path(argv[1])=="--describe-response"){
            const auto p=SelectedWheelProfile::Read(std::filesystem::path(argv[2]));
            Require(p.mode==SelectedWheelMode::Explicit,"invalid selected wheel profile");
            std::cout<<DaytonaResponseProfileLine(true,p.steering,p.gas,p.brake);
            Require(bool(std::cout),"response description write failed");return 0;}
        if(argc==3&&std::filesystem::path(argv[1])=="--describe-native-response"){
            const auto p=DaytonaNativeCalibration::Read(std::filesystem::path(argv[2]));
            Require(p.mode==DaytonaNativeCalibration::Mode::Calibrated,"invalid native MAME input profile");
            std::cout<<DaytonaResponseProfileLine(false,p.steering,p.gas,p.brake);
            Require(bool(std::cout),"response description write failed");return 0;}
        if(argc==3&&std::filesystem::path(argv[1])=="--validate"){
            Require(SelectedWheelProfile::Read(std::filesystem::path(argv[2])).mode==SelectedWheelMode::Explicit,"invalid selected wheel profile");return 0;}
        // The capture launcher must bind FFB evidence to the exact native
        // parser result, not a second interpretation of the profile grammar.
        if(argc==3&&std::filesystem::path(argv[1])=="--describe-selected"){
            const auto profile=SelectedWheelProfile::Read(std::filesystem::path(argv[2]));
            Require(profile.mode==SelectedWheelMode::Explicit,"invalid selected wheel profile");
            const auto hex=DaytonaWheelIdHex(profile.id);
            Require(!hex.empty(),"invalid selected wheel identity");
            std::cout<<"DAYTONA_SELECTED1\t"<<hex<<'\t'<<profile.axes[0]<<'\n';
            Require(bool(std::cout),"selected profile description write failed");
            return 0;
        }
        if(argc==3&&std::filesystem::path(argv[1])=="--validate-native"){
            Require(DaytonaNativeCalibration::Read(std::filesystem::path(argv[2])).mode==
                DaytonaNativeCalibration::Mode::Calibrated,"invalid native MAME input profile");return 0;}
        if(argc>=2&&(std::filesystem::path(argv[1])=="--tune-response"||
                     std::filesystem::path(argv[1])=="--tune-native-response")){
            Require(argc==7,"usage: --tune-response|--tune-native-response source-profile new-profile steering gas brake");
            const bool native=std::filesystem::path(argv[1])=="--tune-native-response";
            const std::array<double,3> values{
                ResponseExponent(std::filesystem::path(argv[4]).string()),
                ResponseExponent(std::filesystem::path(argv[5]).string()),
                ResponseExponent(std::filesystem::path(argv[6]).string())};
            const auto data=TuneResponse(std::filesystem::path(argv[2]),native,values);
            WriteNew(std::filesystem::path(argv[3]),data);
            std::cout<<"New response profile written; source unchanged. Physical calibration and rearm require verification. No torque enabled.\n";
            return 0;
        }
        // The operator supplies measured native MAME ADC endpoints; no
        // raw-device or torque inference. Validate with the actual game parser
        // before creating a new file, using the existing exclusive writer.
        const bool native_values=argc>=2&&std::filesystem::path(argv[1])=="--create-native";
        const bool native_capture=argc>=2&&std::filesystem::path(argv[1])=="--create-native-from-timeline";
        if(native_values||native_capture){
            DaytonaNativeEndpoints adc{};
            const int first=native_capture?4:3;
            Require(argc>=first+static_cast<int>(adc.size())&&argc<=first+static_cast<int>(adc.size())+14,
                "invalid native calibration argument count");
            if(native_capture){
                const auto path=std::filesystem::path(argv[2]);
                Require(std::filesystem::is_regular_file(path),"timeline must be a regular file");
                std::ifstream in(path,std::ios::binary|std::ios::ate);
                Require(bool(in)&&in.tellg()>0&&in.tellg()<=std::streamoff(DaytonaTimelineReader::MaxBytes),
                    "missing or oversized timeline");
                in.seekg(0);
                DaytonaNativeCaptureRows rows{};
                for(unsigned i=0;i<rows.size();++i)rows[i]=Number<std::uint64_t>(std::filesystem::path(argv[first+i]).string());
                Require(DaytonaReadNativeCapture(in,rows,adc),
                    "native endpoint rows must be valid raw ADC observations in one active lifecycle segment");
            }else{
                for(unsigned i=0;i<adc.size();++i)
                    adc[i]=Number<unsigned>(std::filesystem::path(argv[first+i]).string());
            }
            std::optional<std::array<double,3>> deadzones,response;
            std::optional<std::array<double,2>> saturation,steering_saturation;
            for(int i=first+static_cast<int>(adc.size());i<argc;){
                const auto option=std::filesystem::path(argv[i++]);
                if(option=="--deadzone"&&!deadzones){
                    Require(i+3<=argc,"missing deadzone values");
                    deadzones=std::array<double,3>{Deadzone(std::filesystem::path(argv[i]).string()),
                        Deadzone(std::filesystem::path(argv[i+1]).string()),Deadzone(std::filesystem::path(argv[i+2]).string())};
                    i+=3;
                }else if(option=="--pedal-saturation"&&!saturation){
                    Require(i+2<=argc,"missing pedal saturation values");
                    saturation=std::array<double,2>{Deadzone(std::filesystem::path(argv[i]).string()),
                        Deadzone(std::filesystem::path(argv[i+1]).string())};
                    i+=2;
                }else if(option=="--steering-saturation"&&!steering_saturation){
                    Require(i+2<=argc,"missing steering saturation values");
                    steering_saturation=std::array<double,2>{Deadzone(std::filesystem::path(argv[i]).string()),
                        Deadzone(std::filesystem::path(argv[i+1]).string())};
                    i+=2;
                }else if(option=="--response-curve"&&!response){
                    Require(i+3<=argc,"missing response exponent values");
                    response=std::array<double,3>{ResponseExponent(std::filesystem::path(argv[i]).string()),
                        ResponseExponent(std::filesystem::path(argv[i+1]).string()),ResponseExponent(std::filesystem::path(argv[i+2]).string())};
                    i+=3;
                }else Require(false,"unknown or duplicate native calibration option");
            }
            const auto data=DaytonaBuildNativeProfile(adc,deadzones,saturation,steering_saturation,response);
            Require(!data.empty(),"measured endpoints do not form a valid native profile");
            WriteNew(std::filesystem::path(argv[native_capture?3:2]),data);
            std::cout<<"Native ADC profile written; operator endpoints require physical verification. No torque enabled.\n";
            return 0;
        }
        if(argc==6&&std::filesystem::path(argv[1])=="--preview-native"){
            const auto profile=DaytonaNativeCalibration::Read(std::filesystem::path(argv[2]));
            Require(profile.mode==DaytonaNativeCalibration::Mode::Calibrated,"invalid native MAME input profile");
            std::array<std::uint8_t,3> adc{};
            for(unsigned i=0;i<adc.size();++i){
                const auto value=Number<unsigned>(std::filesystem::path(argv[3+i]).string());
                Require(value>=32&&value<=224,"native ADC value outside 32..224");
                adc[i]=static_cast<std::uint8_t>(value);
            }
            const auto mapped=profile.Apply(adc[0],adc[1],adc[2]);
            std::cout<<"steering\tgas\tbrake\n"<<unsigned(mapped.steering)<<'\t'
                <<unsigned(mapped.gas)<<'\t'<<unsigned(mapped.brake)<<'\n';
            return 0;
        }
        Require(argc>=18&&argc<=40,"usage: DaytonaWheelCalibrate --describe-response profile | --describe-native-response native-profile | --compare-response wheel.tsv before-profile after-profile | --compare-native-response before-profile after-profile | --tune-response source new steering gas brake | --tune-native-response source new steering gas brake | --inspect wheel.tsv | --preview wheel.tsv profile.txt | --check-rearm wheel.tsv profile.txt | --validate profile.txt | --describe-selected profile.txt | --validate-native native-profile.txt | --preview-native native-profile.txt steering gas brake | --create-native new-profile.txt left center right gas-released gas-pressed brake-released brake-pressed [--deadzone steering gas brake] | --create-native-from-timeline drive-timeline.tsv new-profile.txt left-row center-row right-row gas-released-row gas-pressed-row brake-released-row brake-pressed-row [--deadzone steering gas brake] | wheel.tsv new-profile.txt steering-axis gas-axis brake-axis left-row center-released-row right-row gas-pressed-row brake-pressed-row neutral-button gear1 gear2 gear3 gear4 paddle-down paddle-up (-1 for unused) [--deadzone steering gas brake] [--hpattern-release-neutral] [--pedal-release-rows gas-released-row brake-released-row] [--pedal-saturation gas brake] [--steering-saturation left right] [--pedals-release-rearm] [--shifter-neutral-rearm] [--steering-center-rearm] [--paddle-release-rearm] [--response-curve steering gas brake] (native creation also accepts both saturation options and response curve)");
        std::optional<std::array<double,3>> deadzones,response;bool release_neutral=false,pedals_release_rearm=false,shifter_neutral_rearm=false,steering_center_rearm=false,paddle_release_rearm=false;
        std::optional<std::array<unsigned,2>> pedal_release_rows;
        std::optional<std::array<double,2>> saturation,steering_saturation;
        for(int i=18;i<argc;){
            const auto option=std::filesystem::path(argv[i++]);
            if(option=="--deadzone"&&!deadzones){
                Require(i+3<=argc,"missing deadzone values");
                deadzones=std::array<double,3>{Deadzone(std::filesystem::path(argv[i]).string()),
                    Deadzone(std::filesystem::path(argv[i+1]).string()),Deadzone(std::filesystem::path(argv[i+2]).string())};
                i+=3;
            }else if(option=="--hpattern-release-neutral"&&!release_neutral)release_neutral=true;
            else if(option=="--pedals-release-rearm"&&!pedals_release_rearm)pedals_release_rearm=true;
            else if(option=="--shifter-neutral-rearm"&&!shifter_neutral_rearm)shifter_neutral_rearm=true;
            else if(option=="--steering-center-rearm"&&!steering_center_rearm)steering_center_rearm=true;
            else if(option=="--paddle-release-rearm"&&!paddle_release_rearm)paddle_release_rearm=true;
            else if(option=="--pedal-release-rows"&&!pedal_release_rows){
                Require(i+2<=argc,"missing pedal release row numbers");
                pedal_release_rows=std::array<unsigned,2>{
                    Number<unsigned>(std::filesystem::path(argv[i]).string()),
                    Number<unsigned>(std::filesystem::path(argv[i+1]).string())};
                i+=2;
            }else if(option=="--pedal-saturation"&&!saturation){
                Require(i+2<=argc,"missing pedal saturation values");
                saturation=std::array<double,2>{Deadzone(std::filesystem::path(argv[i]).string()),
                    Deadzone(std::filesystem::path(argv[i+1]).string())};
                i+=2;
            }else if(option=="--steering-saturation"&&!steering_saturation){
                Require(i+2<=argc,"missing steering saturation values");
                steering_saturation=std::array<double,2>{Deadzone(std::filesystem::path(argv[i]).string()),
                    Deadzone(std::filesystem::path(argv[i+1]).string())};
                i+=2;
            }else if(option=="--response-curve"&&!response){
                Require(i+3<=argc,"missing response exponent values");
                response=std::array<double,3>{ResponseExponent(std::filesystem::path(argv[i]).string()),
                    ResponseExponent(std::filesystem::path(argv[i+1]).string()),ResponseExponent(std::filesystem::path(argv[i+2]).string())};
                i+=3;
            }else Require(false,"unknown or duplicate calibration option");
        }
        std::array<std::string,15> args;
        for(unsigned i=0;i<args.size();++i)args[i]=std::filesystem::path(argv[3+i]).string();
        WriteNew(std::filesystem::path(argv[2]),Build(ReadTrace(std::filesystem::path(argv[1])),args,deadzones,release_neutral,pedal_release_rows,saturation,steering_saturation,response,pedals_release_rearm,shifter_neutral_rearm,steering_center_rearm,paddle_release_rearm));
        std::cout<<"Measured selected-wheel profile written. Operator row/axis labels still require physical verification; no torque enabled.\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
#ifdef _WIN32
int wmain(int argc,wchar_t** argv){return Run(argc,argv);}
#else
int main(int argc,char** argv){return Run(argc,argv);}
#endif
