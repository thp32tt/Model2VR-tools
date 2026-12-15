// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_timeline_reader.hpp"
#include "daytona_cabinet_controls.hpp"
#include <charconv>
#include <algorithm>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string_view>
#include <vector>
using namespace model2vr_mame;
namespace {
void Require(bool ok,const char* reason){if(!ok)throw std::runtime_error(reason);}
template<class T> T Number(std::string_view field){
    T v{};const auto result=std::from_chars(field.data(),field.data()+field.size(),v);
    Require(!field.empty()&&result.ec==std::errc{}&&result.ptr==field.data()+field.size(),"invalid numeric field");
    return v;
}
std::array<std::string_view,7> Fields(const std::string& line){
    std::array<std::string_view,7> fields{};
    std::string_view remaining(line);
    for(std::size_t i=0;i<fields.size();++i){
        const auto pos=remaining.find('\t');
        if(i+1==fields.size()){Require(pos==std::string_view::npos,"too many fields");fields[i]=remaining;}
        else{Require(pos!=std::string_view::npos,"missing field");fields[i]=remaining.substr(0,pos);remaining.remove_prefix(pos+1);}
    }
    return fields;
}
struct Segment{
    std::uint64_t first=0,last=0;
    std::int64_t startSec=0,startAtto=0,endSec=0,endAtto=0;
};
struct Observation{
    std::uint64_t id,epoch;
    std::int64_t sec,atto;
    char kind;
    unsigned channel,value,source;
    std::uint64_t cabinet_epoch=0; // every actual lifecycle or generation fence
};
// Only original callback observations, never a reconstructed motor state.
using CallbackKey=std::pair<char,unsigned>;
// A raw observation grouped under the most recent main CPU command in
// the same lifecycle. This is chronology only, never causal attribution.
struct CommandCallbackRange {
    std::uint64_t observations=0,first_row=0,last_row=0;
    unsigned minimum=255,maximum=0;
    void Add(const Observation& o){
        if(!observations)first_row=o.id;
        ++observations;last_row=o.id;
        minimum=std::min(minimum,o.value);maximum=std::max(maximum,o.value);
    }
};
// Keep command occurrences distinct even when the byte repeats. The EOF
// bucket is right-censored, not proof that the command had no response.
struct CommandIntervalSummary {
    std::uint64_t intervals=0,with_callbacks=0,without_callbacks=0,callbacks=0;
    void Add(std::uint64_t n){
        ++intervals;callbacks+=n;
        if(n)++with_callbacks;else ++without_callbacks;
    }
};
// Exact normalized emulated-time offsets, not host latency. Keep
// seconds and attoseconds separate to avoid multiplication overflow.
using EmulatedOffset=std::pair<std::int64_t,std::int64_t>;
EmulatedOffset Offset(const Observation& from,const Observation& to){
    Require(from.epoch==to.epoch&&to.id>=from.id&&
            (to.sec>from.sec||(to.sec==from.sec&&to.atto>=from.atto)),
            "invalid command callback offset");
    auto sec=to.sec-from.sec,atto=to.atto-from.atto;
    if(atto<0){--sec;atto+=1000000000000000000LL;}
    return {sec,atto};
}
// Passive timeline evidence. Only a complete ordered MSM6253 D0 shift
// and a nested same-tick write/echo count. No interpolation or torque.
struct BoardAudit {
    struct Coverage {
        std::array<bool,256> seen{};
        unsigned count=0,distinct=0,lo=0,hi=0,center=0;
        void Add(unsigned x){
            if(!count)lo=hi=x;
            ++count;lo=std::min(lo,x);hi=std::max(hi,x);
            if(!seen[x]){seen[x]=true;++distinct;}
            if(x>=126&&x<=130)++center;
        }
        const char* State()const noexcept{
            if(!count)return "NO_SCANS";
            if(lo==255)return "ALL_FF";
            if(lo<32||hi>224)return "OUT_OF_RANGE";
            if(lo==hi)return "FIXED";
            return lo<=120&&hi>=136&&center?"BOTH_SIDES":"PARTIAL";
        }
    } all{},selected{};
    std::array<Observation,19> buf{};
    unsigned size=0,pins=0,linked=0,transition=0,unknown=0,broken=0;
    unsigned family1=0,family2=0,unexpected=0;
    Observation command{},prior{},generation{},steer{},latched{},matched{};
    static bool Recent(const Observation& a,const Observation& b,std::int64_t limit){
        return a.id&&a.cabinet_epoch==b.cabinet_epoch&&Offset(a,b)<EmulatedOffset{0,limit};
    }
    bool Is(unsigned n,char k,unsigned ch)const{
        return buf[n].kind==k&&buf[n].channel==ch;
    }
    bool Echo(unsigned n,unsigned ch,char callback='O')const {
        const auto& w=buf[n];const auto& e=buf[n+1];
        return Is(n,'W',ch)&&Is(n+1,callback,callback=='P'?0:ch)&&
            e.value==w.value&&e.id==w.id+1&&e.sec==w.sec&&e.atto==w.atto;
    }
    bool Scan(const Observation& pin){
        if((size!=17&&size!=19)||!Is(0,'W',128)||!Is(9,'R',38)||!Echo(10,66)||
           !Echo(12,67)||!Is(14,'R',39)||(size==19&&!Echo(15,35,'P'))||
           !Echo(size-2,70)||!Recent(buf[0],pin,1000000000000000LL))return false;
        unsigned adc=0;
        for(unsigned i=1;i<=8;++i){
            if(!Is(i,'R',128)||((buf[i].value^buf[1].value)&0xfe))return false;
            adc=2*adc+(buf[i].value&1);
        }
        all.Add(adc);
        // A0 is a separate callback. This checks observed agreement in
        // the final selected generation, never substitutes for GUID proof.
        if(generation.id&&latched.id<buf[0].id&&Recent(latched,pin,40000000000000000LL)&&latched.value==adc){
            selected.Add(adc);matched=pin;
        }
        const auto& current=buf[14];
        const bool same=Recent(prior,current,20000000000000000LL)&&prior.value==current.value;
        prior=current;
        if(!Recent(command,pin,20000000000000000LL)){++unknown;return true;}
        if(current.value!=command.value||buf[9].value!=current.value){++broken;return true;}
        if(size==17){++transition;return true;}
        if(!same||buf[15].value!=current.value){++unknown;return true;}
        ++linked;
        // Report raw family contrasts only; the two upper bits do not
        // establish road direction, gain, sign or a physical actuator.
        const unsigned family=current.value&0xf8,tag=pin.value>>6;
        if(family==0x50){if(tag==1)++family1;else ++unexpected;}
        if(family==0x60){if(tag==2)++family2;else ++unexpected;}
        return true;
    }
    void Add(const Observation& o){
        if(o.kind=='V')return;
        if(o.kind=='G'||o.kind=='L'){
            size=0;prior={};command={};latched={};
            if(o.kind=='L'&&o.channel==4){
                if(!matched.id||matched.epoch!=o.epoch||Offset(matched,o)>=EmulatedOffset{0,40000000000000000LL})selected={};
                return;
            }
            steer={};matched={};generation={};selected={};
            if(o.kind=='G'&&o.source==2)generation=o;
            return;
        }
        if(o.kind=='A'){
            if(o.channel==0&&o.source==2)steer=o;
            return;
        }
        if(o.kind=='C'){command=o;size=0;return;}
        if(o.kind=='W'&&o.channel==128){
            // The MSM6253 latches at the address write, before the eight
            // shifts. A later A0 callback is evidence for a future scan,
            // not for this one (even at the same emulated timestamp).
            size=0;latched=steer;
        }
        if(size<buf.size()&&(size||(o.kind=='W'&&o.channel==128)))buf[size++]=o;
        else size=0;
        if(o.kind=='O'&&o.channel==70){
            ++pins;
            if(!Scan(o)){++broken;prior={};}
            size=0;
        }
    }
    void Print()const{
        std::cout<<"board_adc_serial\t"<<all.count<<'\t'<<all.distinct<<'\t'<<all.lo<<'\t'<<all.hi<<'\t'<<all.State()<<'\n';
        std::cout<<"board_selected_adc\t"<<(generation.id?std::to_string(generation.channel):"NONE")<<'\t'
            <<selected.count<<'\t'<<selected.lo<<'\t'<<selected.hi<<'\t'<<selected.center<<'\t'<<selected.State()<<'\n';
        std::cout<<"board_path_totals\t"<<pins<<'\t'<<linked<<'\t'<<transition<<'\t'<<unknown<<'\t'<<broken<<'\n';
        std::cout<<"board_constant_contrast\t"<<family1<<'\t'<<family2<<'\t'<<unexpected<<'\n';
    }
};
struct CommandFirstObservation {
    std::uint64_t intervals=0;
    EmulatedOffset minimum{},maximum{};
    void Add(EmulatedOffset offset){
        if(!intervals){minimum=offset;maximum=offset;}
        else{minimum=std::min(minimum,offset);maximum=std::max(maximum,offset);}
        ++intervals;
    }
};
bool ValidGear(const Observation& o) noexcept {
    const int gear=DaytonaGearFromCabinetCode(o.value);
    return gear>=0&&(o.source==0||o.source==2||(o.source==3&&gear==0));
}
bool CompatibleGear(unsigned adc,unsigned gear) noexcept {
    return ((adc==0||adc==1)&&gear==0)||(adc==2&&gear==2);
}
struct CameraCallbackState {
    unsigned parse;
    std::uint64_t marker_row;
    std::map<CallbackKey,Observation> last;
    unsigned camera_steps;
    bool camera_paused;
};
bool CameraCallbackKind(char kind) noexcept {
    return kind=='C'||kind=='P'||kind=='O'||kind=='T'||kind=='A';
}
void Inspect(const std::filesystem::path& path,std::uint64_t first=0,std::uint64_t last=0,
             unsigned camera_parse=0,unsigned radius=0){
    if(camera_parse)Require(radius<=2047,"camera window radius must be 0..2047 rows");
    if(first||last)
        Require(first>0&&last>=first&&last<=DaytonaDriveTimeline::CaptureLimit&&last-first<4096,
                "window must contain 1..4096 rows within the timeline limit");
    Require(std::filesystem::is_regular_file(path),"not a regular timeline trace");
    std::ifstream in(path,std::ios::binary|std::ios::ate);
    std::size_t byte_limit=DaytonaTimelineReader::MaxBytes;
    Require(bool(in)&&in.tellg()>0&&in.tellg()<=std::streamoff(byte_limit),"missing or oversized timeline trace");
    in.seekg(0);
    std::string line;std::size_t total_bytes=0;
    auto next=[&](){
        line.clear();char ch=0;
        while(in.get(ch)){
            Require(++total_bytes<=byte_limit&&ch!='\0',"oversized or invalid timeline trace");
            if(ch=='\n'){if(!line.empty()&&line.back()=='\r')line.pop_back();return true;}
            Require(line.size()<128,"oversized timeline row");line.push_back(ch);
        }
        Require(line.empty()&&in.eof()&&!in.bad(),"partial or invalid timeline row");return false;
    };
    Require(next(),"missing timeline header");
    DaytonaTimelineReader reader(line);
    const auto version=reader.version;
    Require(version!=0,"unknown timeline format");
    byte_limit=reader.ByteLimit();
    const auto row_limit=reader.RowLimit();
    Require(last<=row_limit,"window exceeds timeline version limit");
    std::uint64_t count=0;
    std::int64_t sec=0,atto=0;
    bool exit=false;
    std::uint64_t cabinet_epoch=0;
    std::vector<Observation> generation_boundaries;
    std::map<std::pair<char,unsigned>,std::uint64_t> counts;
    std::vector<Segment> segments;
    std::vector<Observation> window,camera,observed;
    std::map<CallbackKey,Observation> latest_callbacks;
    std::vector<CameraCallbackState> camera_states;
    if(camera_parse)Require(version>=4,"timeline has no observed camera markers");
    unsigned last_camera_parse=0;
    unsigned camera_steps=0;
    bool camera_paused=false;
    // 256 command bytes x bounded original callback keys; no per-command
    // unbounded history. 256 is an explicit UNKNOWN sentinel, not a byte.
    constexpr unsigned unknown_command=256;
    unsigned current_command=unknown_command;
    std::map<unsigned,std::uint64_t> command_counts;
    std::map<std::pair<unsigned,CallbackKey>,CommandCallbackRange> command_callbacks;
    std::map<std::pair<unsigned,char>,CommandIntervalSummary> command_intervals;
    std::uint64_t interval_callbacks=0;
    Observation command_start{};
    // At most one first observation per callback key per occurrence;
    // group only by byte, key and close reason (including censored EOF).
    struct OffsetSpan {
        EmulatedOffset first,last;
        unsigned first_value,last_value;
        std::uint64_t first_row,last_row,observations;
    };
    std::map<CallbackKey,OffsetSpan> observed_offsets;
    using CommandKey=std::pair<std::pair<unsigned,char>,CallbackKey>;
    std::map<CommandKey,CommandFirstObservation> command_first,command_last;
    using EndpointKey=std::pair<CommandKey,unsigned>;
    std::map<EndpointKey,std::uint64_t> command_first_values,command_last_values;
    // Marginal FIRST/LAST histograms alone cannot show whether those
    // values occurred in the same command occurrence. Preserve the pair.
    using EndpointPairKey=std::pair<CommandKey,std::pair<unsigned,unsigned>>;
    std::map<EndpointPairKey,std::uint64_t> command_endpoint_pairs;
    // Adjacent observations of the same original callback key only, within
    // a single command occurrence. Equal values are retained separately
    // from changes; interleaved channels never become a fabricated edge.
    struct CallbackTransition {std::uint64_t observations=0,intervals=0;};
    using TransitionKey=std::pair<CallbackKey,std::pair<unsigned,unsigned>>;
    std::map<CallbackKey,Observation> previous_values;
    // Original row endpoints for every adjacent same-key observation.
    // At most one edge is emitted per callback row; bounded by trace limit.
    struct OccurrenceEdge {
        std::uint64_t command_row;
        CallbackKey key;
        std::uint64_t from_row,to_row;
        unsigned from_value,to_value;
        EmulatedOffset elapsed;
    };
    std::vector<OccurrenceEdge> occurrence_edges;
    std::map<TransitionKey,std::uint64_t> occurrence_transitions;
    std::map<std::pair<std::pair<unsigned,char>,TransitionKey>,CallbackTransition> command_transitions;
    // A bounded row index links each occurrence to original trace rows.
    // No lifecycle clock arithmetic: reset may rewind emulated time.
    struct CommandOccurrence {
        Observation start;
        char reason;
        std::uint64_t close_row,first_callback,last_callback,callbacks;
    };
    std::vector<CommandOccurrence> command_occurrences;
    // Each emitted key record consumes at least one actual callback row.
    // The trace row limit therefore also bounds this chronological index.
    struct OccurrenceKey {
        std::uint64_t command_row;
        CallbackKey key;
        OffsetSpan span;
    };
    std::vector<OccurrenceKey> occurrence_keys;
    // Cabinet ADC/gear observations are separate from motor callbacks.
    // Keep the original row, channel and source under the open command only.
    struct CabinetOccurrence {std::uint64_t command_row;Observation sample;EmulatedOffset offset;};
    std::vector<CabinetOccurrence> cabinet_occurrences;
    std::vector<Observation> gear_reads; // actual committed A3 only, bounded by trace limit
    // A0/A1/A2 last-read sets are not simultaneous samples. Retain exact
    // row identities and span using the emulated clock, not the F11 host clock.
    struct AdcSet {std::array<Observation,3> channel;EmulatedOffset span;};
    std::vector<AdcSet> adc_sets;
    std::array<Observation,3> adc_last{};
    unsigned adc_mask=0,adc_source=4;
    Observation last_gear{};
    bool gear_seen=false,joint_gear_seen=false;
    struct InputContext {
        Observation marker;
        std::array<Observation,3> axes;
        Observation gear;
        EmulatedOffset adc_age,gear_age;
        bool adc_valid,gear_valid,joint,mixed;
    };
    std::vector<InputContext> input_contexts;
    // At most one row per actual C callback; unlike a prior completed
    // set, re-evaluate the oldest observation at the command timestamp.
    struct CommandAdcSet {std::uint64_t command_row;std::array<Observation,3> channel;EmulatedOffset oldest_age;};
    std::vector<CommandAdcSet> command_adc_sets;
    const auto adc_oldest=[&]() -> const Observation& {
        return *std::min_element(adc_last.begin(),adc_last.end(),
            [](const auto& a,const auto& b){return a.id<b.id;});
    };
    // Independent leases: do not promote raw history or a safe-neutral
    // gear to a jointly compatible input context. A marker never renews either.
    const auto input_context=[&](const Observation& marker){
        InputContext c{marker,adc_last,last_gear,{},{},false,false,false,false};
        constexpr EmulatedOffset lease{0,250000000000000000LL};
        if(adc_mask==7){c.adc_age=Offset(adc_oldest(),marker);c.adc_valid=c.adc_age<lease;}
        if(gear_seen){c.gear_age=Offset(last_gear,marker);c.gear_valid=c.gear_age<lease;}
        c.joint=c.adc_valid&&c.gear_valid&&joint_gear_seen&&CompatibleGear(adc_source,last_gear.source);
        // The generated MAME gearbox callback returns source 0 for a
        // fresh selected analog profile with no gear override, by design.
        // Do not call this a selected-wheel gear: it is a mixed binding.
        c.mixed=c.adc_valid&&c.gear_valid&&joint_gear_seen&&adc_source==2&&last_gear.source==0;
        if(c.adc_valid||c.gear_valid)input_contexts.push_back(c);
    };
    // Latest actual cabinet observation before each command, not a held
    // state. At most four records per command; clear at every lifecycle.
    std::array<Observation,4> prior_cabinet{};
    std::array<bool,4> prior_seen{};
    struct CabinetBefore {std::uint64_t command_row;Observation sample;EmulatedOffset age;};
    std::vector<CabinetBefore> cabinet_before;
    std::uint64_t first_callback=0,last_callback=0;
    auto close_command=[&](char reason,std::uint64_t close_row){
        if(current_command!=unknown_command){
            command_intervals[{current_command,reason}].Add(interval_callbacks);
            command_occurrences.push_back({command_start,reason,close_row,first_callback,last_callback,interval_callbacks});
            for(const auto& entry:observed_offsets){
                const CommandKey key{{current_command,reason},entry.first};
                occurrence_keys.push_back({command_start.id,entry.first,entry.second});
                command_first[key].Add(entry.second.first);
                command_last[key].Add(entry.second.last);
                ++command_first_values[{key,entry.second.first_value}];
                ++command_last_values[{key,entry.second.last_value}];
                ++command_endpoint_pairs[{key,{entry.second.first_value,entry.second.last_value}}];
            }
            for(const auto& entry:occurrence_transitions){
                auto& total=command_transitions[{{current_command,reason},entry.first}];
                total.observations+=entry.second;++total.intervals;
            }
        }
        observed_offsets.clear();previous_values.clear();occurrence_transitions.clear();
        current_command=unknown_command;interval_callbacks=0;first_callback=last_callback=0;
    };

    // Snapshot only observations preceding the requested V marker.
    // A missing channel remains unknown, not a guessed neutral value.
    std::array<Observation,4> latest_cabinet{},marker_cabinet{};
    std::array<bool,4> cabinet_seen{},marker_seen{};
    BoardAudit board;
    std::uint64_t board_reads=0,board_writes=0;
    if(first)window.reserve(static_cast<std::size_t>(last-first+1));
    while(next()){
        Require(!exit&&count<row_limit,"row after exit or row limit exceeded");
        const auto f=Fields(line);
        const auto id=Number<std::uint64_t>(f[0]);
        const auto s=Number<std::int64_t>(f[1]),t=Number<std::int64_t>(f[2]);
        Require(f[3].size()==1,"invalid event kind");
        const char kind=f[3][0];
        const auto channel=Number<unsigned>(f[4]),value=Number<unsigned>(f[5]),source=Number<unsigned>(f[6]);
        Require(id==count+1&&s>=0&&t>=0&&t<1000000000000000000LL,"invalid sequence or timestamp");
        if(const auto* error=reader.EventError(kind,channel,value,source))throw std::runtime_error(error);
        const bool boundary=DaytonaDriveBoundary(kind,channel);
        Require(!count||boundary||s>sec||(s==sec&&t>=atto),"unmarked time rewind");
        if(!count||boundary)segments.push_back({id,id,s,t,s,t});
        // Camera V markers and cabinet A callbacks are not Z80 bus access.
        // Count only the observed drive reads/writes in this clock segment.
        if(boundary)board_reads=board_writes=0;
        if(kind=='R')++board_reads;
        if(kind=='W')++board_writes;
        auto& segment=segments.back();segment.last=id;segment.endSec=s;segment.endAtto=t;
        if(kind=='L'||kind=='G')++cabinet_epoch;
        const Observation observation{id,static_cast<std::uint64_t>(segments.size()),s,t,kind,channel,value,source,cabinet_epoch};
        if(version>=5)board.Add(observation);
        if(kind=='G')generation_boundaries.push_back(observation);
        // All lifecycle callbacks fence evidence, including pause/resume at
        // equal emulated time. Only actual observed callbacks are retained.
        if(version>=4){
            if(kind=='L')latest_callbacks.clear();
            else if(kind=='G'){for(unsigned i=0;i<4;++i)latest_callbacks.erase({'A',i});}
            else if(CameraCallbackKind(kind))latest_callbacks.insert_or_assign({kind,channel},observation);
        }
        // The native probe resets sampling on each reset/postload and on
        // actual changes of the pause flag, not repeated notifications or
        // selected-wheel G fences. Count only steps between recorded parses.
        if(version>=6&&kind=='L'){
            if(boundary)++camera_steps;
            else if(channel<=1&&camera_paused!=(channel==0)){
                camera_paused=channel==0;
                ++camera_steps;
            }
        }
        if(kind=='V'){
            Require(channel>last_camera_parse&&camera.size()<600,"invalid camera marker order or count");
            last_camera_parse=channel;
            camera.push_back(observation);
            camera_states.push_back({channel,id,latest_callbacks,camera_states.empty()?0u:camera_steps,camera_paused});
            camera_steps=0;
        }
        // All L events, not merely clock rewinds, close association.
        // Same-tick ordering is the recorded sequence; raw bus writes are
        // not conflated with actual emitted port/CNT callbacks.
        if(kind=='L'){
            close_command('L',id);prior_seen.fill(false);adc_mask=0;adc_source=4;
            gear_seen=joint_gear_seen=false;
        }
        else if(kind=='G'){
            // Generation changes do not terminate a motor command; only
            // cabinet observations are invalidated at this actual boundary.
            prior_seen.fill(false);adc_mask=0;adc_source=4;gear_seen=joint_gear_seen=false;
        }
        else if(kind=='C'){
            close_command('C',id);current_command=value;command_start=observation;++command_counts[value];
            input_context(observation);
            if(adc_mask==7){
                const auto age=Offset(adc_oldest(),observation);
                if(age<EmulatedOffset{0,250000000000000000LL})
                    command_adc_sets.push_back({id,adc_last,age});
            }
            for(unsigned k=0;k<prior_seen.size();++k)
                if(prior_seen[k])cabinet_before.push_back({id,prior_cabinet[k],Offset(prior_cabinet[k],observation)});
        }
        else if(kind=='P'||kind=='O'||kind=='T'){
            command_callbacks[{current_command,{kind,channel}}].Add(observation);
            if(current_command!=unknown_command){
                ++interval_callbacks;
                if(!first_callback)first_callback=id;
                last_callback=id;
                const auto offset=Offset(command_start,observation);
                auto it=observed_offsets.try_emplace({kind,channel},OffsetSpan{offset,offset,value,value,id,id,0}).first;
                it->second.last=offset;it->second.last_value=value;it->second.last_row=id;
                ++it->second.observations;
                const CallbackKey key{kind,channel};
                const auto previous=previous_values.find(key);
                if(previous!=previous_values.end()){
                    const auto& prior=previous->second;
                    ++occurrence_transitions[{key,{prior.value,value}}];
                    occurrence_edges.push_back({command_start.id,key,prior.id,id,prior.value,value,Offset(prior,observation)});
                }
                previous_values.insert_or_assign(key,observation);
            }
        }
        if(kind=='A'){
            if(channel==3){
                gear_reads.push_back(observation);
                last_gear=observation;gear_seen=ValidGear(observation);
                joint_gear_seen=gear_seen&&source!=3;
                if(source==3&&adc_source==2){adc_mask=0;adc_source=4;}
            }else {
                // Fence joint evidence at every known ADC source change
                // or invalid reading; retain independent raw gear evidence.
                if(adc_source!=source){
                    if(adc_source!=4)joint_gear_seen=false;
                    adc_mask=0;adc_source=source;
                }
                if(source>2||(source!=0&&(value<32||value>224))){
                    adc_mask=0;joint_gear_seen=false;
                }else{
                    adc_last[channel]=observation;adc_mask|=1u<<channel;
                    if(adc_mask==7){
                        const auto span=Offset(adc_oldest(),observation);
                        // Strictly below 250 ms in EMULATED time. This is
                        // not equivalent to the renderer's wall-clock lease.
                        if(span<EmulatedOffset{0,250000000000000000LL})adc_sets.push_back({adc_last,span});
                    }
                }
            }
            prior_cabinet[channel]=observation;prior_seen[channel]=true;
            if(current_command!=unknown_command)
                cabinet_occurrences.push_back({command_start.id,observation,Offset(command_start,observation)});
        }
        if(kind=='V')input_context(observation);
        ++counts[{kind,channel}];
        if(camera_parse){
            // Invalidate at every actual L callback, not merely clock
            // rewinds: same-tick pause/resume must not inherit ADC state.
            if(kind=='L'||kind=='G')cabinet_seen.fill(false);
            if(kind=='A'){latest_cabinet[channel]=observation;cabinet_seen[channel]=true;}
            if(kind=='V'&&channel==camera_parse){marker_cabinet=latest_cabinet;marker_seen=cabinet_seen;}
            observed.push_back(observation);
        }
        if(first&&id>=first&&id<=last)
            window.push_back({id,static_cast<std::uint64_t>(segments.size()),s,t,kind,channel,value,source});
        ++count;sec=s;atto=t;
        exit=kind=='L'&&channel==4;
    }
    Require(in.eof()&&!in.bad()&&count>0,"empty or unreadable timeline");
    close_command('E',0);
    Require(!first||(last<=count&&window.size()==last-first+1),"window exceeds recorded rows");
    if(camera_parse){
        const auto marker=std::find_if(camera.begin(),camera.end(),[&](const Observation& o){return o.channel==camera_parse;});
        Require(marker!=camera.end(),"camera parse marker was not observed");
        const auto center=static_cast<std::size_t>(marker->id-1);
        auto begin=center>radius?center-radius:0;
        auto end=std::min(observed.size(),center+radius+1);
        // Never cross any lifecycle marker, even pause/resume at identical
        // emulated time. Keep the existing clock epoch distinct.
        for(auto i=center;i>begin;--i)if(observed[i-1].kind=='L'){begin=i;break;}
        for(auto i=center+1;i<end;++i)if(observed[i].kind=='L'){end=i;break;}
        window.assign(observed.begin()+begin,observed.begin()+end);
        first=window.front().id;last=window.back().id;
    }
    // Only emit results after complete structural validation. A valid prefix
    // without terminal exit is still useful but never proof of completeness.
    std::cout<<"version\t"<<version<<"\nrows\t"<<count<<"\nsegments\t"<<segments.size()
             <<"\ntermination\t"<<(exit?"EXIT_RECORDED":count==row_limit?"LIMIT_REACHED":"UNKNOWN")<<'\n';
    std::cout<<"segment\tfirst_row\tlast_row\tstart_sec\tstart_atto\tend_sec\tend_atto\n";
    for(std::size_t i=0;i<segments.size();++i){const auto& g=segments[i];
        std::cout<<i+1<<'\t'<<g.first<<'\t'<<g.last<<'\t'<<g.startSec<<'\t'<<g.startAtto<<'\t'<<g.endSec<<'\t'<<g.endAtto<<'\n';}
    if(version>=5)board.Print();
    std::cout<<"event\tchannel\tobservations\n";
    for(const auto& entry:counts)std::cout<<entry.first.first<<'\t'<<entry.first.second<<'\t'<<entry.second<<'\n';
    std::cout<<"command_byte\tobservations\n";
    for(const auto& entry:command_counts)
        std::cout<<entry.first<<'\t'<<entry.second<<'\n';
    std::cout<<"command_interval_summary\tcommand_byte\tclosed_by\tintervals\twith_callbacks\twithout_callbacks\tcallbacks\n";
    for(const auto& entry:command_intervals){
        const auto reason=entry.first.second;
        const auto& v=entry.second;
        std::cout<<"command_interval\t"<<entry.first.first<<'\t'
                 <<(reason=='C'?"NEXT_COMMAND":reason=='L'?"LIFECYCLE":"TRACE_END")<<'\t'
                 <<v.intervals<<'\t'<<v.with_callbacks<<'\t'<<v.without_callbacks<<'\t'<<v.callbacks<<'\n';
    }
    std::cout<<"Command intervals end at next command, lifecycle or trace end; TRACE_END is right-censored, no response or torque inferred\n";
    std::cout<<"command_occurrence_index\tcommand_row\tepoch\tsec\tatto\tcommand_byte\tclosed_by\tclose_row\tfirst_callback_row\tlast_callback_row\tcallbacks\n";
    for(const auto& occurrence:command_occurrences){
        const auto& start=occurrence.start;
        std::cout<<"command_occurrence\t"<<start.id<<'\t'<<start.epoch<<'\t'<<start.sec<<'\t'<<start.atto<<'\t'<<start.value<<'\t'
                 <<(occurrence.reason=='C'?"NEXT_COMMAND":occurrence.reason=='L'?"LIFECYCLE":"TRACE_END")<<'\t';
        if(occurrence.close_row)std::cout<<occurrence.close_row;else std::cout<<'-';
        std::cout<<'\t';
        if(occurrence.first_callback)std::cout<<occurrence.first_callback<<'\t'<<occurrence.last_callback;
        else std::cout<<"-\t-";
        std::cout<<'\t'<<occurrence.callbacks<<'\n';
    }
    std::cout<<"Occurrence row index refers to original trace rows; missing endpoints are unobserved, TRACE_END has no closing event, no causal inference\n";
    std::cout<<"command_occurrence_callback_index\tcommand_row\tkind\tchannel\tfirst_row\tlast_row\tfirst_value\tlast_value\tobservations\n";
    for(const auto& entry:occurrence_keys){
        const auto& v=entry.span;
        std::cout<<"command_occurrence_callback\t"<<entry.command_row<<'\t'<<entry.key.first<<'\t'
                 <<entry.key.second<<'\t'<<v.first_row<<'\t'<<v.last_row<<'\t'
                 <<v.first_value<<'\t'<<v.last_value<<'\t'<<v.observations<<'\n';
    }
    std::cout<<"Join callback keys to command_occurrence by command_row; absent keys are unobserved, not neutral motor state\n";
    std::cout<<"command_occurrence_offset_index\tcommand_row\tkind\tchannel\tfirst_row\tlast_row\tfirst_sec\tfirst_atto\tlast_sec\tlast_atto\n";
    for(const auto& entry:occurrence_keys){
        const auto& v=entry.span;
        std::cout<<"command_occurrence_offset\t"<<entry.command_row<<'\t'<<entry.key.first<<'\t'
                 <<entry.key.second<<'\t'<<v.first_row<<'\t'<<v.last_row
                 <<'\t'<<v.first.first<<'\t'<<v.first.second
                 <<'\t'<<v.last.first<<'\t'<<v.last.second<<'\n';
    }
    std::cout<<"Occurrence offsets are observed callback times relative to their command, never physical response latency or torque\n";
    std::cout<<"command_occurrence_edge_index\tcommand_row\tkind\tchannel\tfrom_row\tto_row\tfrom_value\tto_value\n";
    for(const auto& edge:occurrence_edges){
        std::cout<<"command_occurrence_edge\t"<<edge.command_row<<'\t'<<edge.key.first<<'\t'<<edge.key.second
                 <<'\t'<<edge.from_row<<'\t'<<edge.to_row<<'\t'<<edge.from_value<<'\t'<<edge.to_value<<'\n';
    }
    std::cout<<"Edges join adjacent same-key raw callbacks within one command occurrence; equal values are observations, not motor changes\n";
    std::cout<<"command_occurrence_edge_time_index\tcommand_row\tkind\tchannel\tfrom_row\tto_row\telapsed_sec\telapsed_atto\n";
    for(const auto& edge:occurrence_edges){
        std::cout<<"command_occurrence_edge_time\t"<<edge.command_row<<'\t'<<edge.key.first<<'\t'<<edge.key.second
                 <<'\t'<<edge.from_row<<'\t'<<edge.to_row<<'\t'<<edge.elapsed.first<<'\t'<<edge.elapsed.second<<'\n';
    }
    std::cout<<"Edge times are normalized emulated-clock differences, not physical motor latency\n";
    std::cout<<"command_occurrence_cabinet_index\tcommand_row\trow\tchannel\tvalue\tsource\tsec\tatto\n";
    for(const auto& entry:cabinet_occurrences){
        const auto& o=entry.sample;
        std::cout<<"command_occurrence_cabinet\t"<<entry.command_row<<'\t'<<o.id<<'\t'<<o.channel
                 <<'\t'<<o.value<<'\t'<<o.source<<'\t'<<o.sec<<'\t'<<o.atto<<'\n';
    }
    std::cout<<"command_occurrence_cabinet_offset_index\tcommand_row\trow\tchannel\tsource\toffset_sec\toffset_atto\n";
    for(const auto& entry:cabinet_occurrences)
        std::cout<<"command_occurrence_cabinet_offset\t"<<entry.command_row<<'\t'<<entry.sample.id
                 <<'\t'<<entry.sample.channel<<'\t'<<entry.sample.source
                 <<'\t'<<entry.offset.first<<'\t'<<entry.offset.second<<'\n';
    std::cout<<"command_cabinet_before_index\tcommand_row\trow\tchannel\tvalue\tsource\tage_sec\tage_atto\n";
    for(const auto& entry:cabinet_before)
        std::cout<<"command_cabinet_before\t"<<entry.command_row<<'\t'<<entry.sample.id
                 <<'\t'<<entry.sample.channel<<'\t'<<entry.sample.value<<'\t'<<entry.sample.source
                 <<'\t'<<entry.age.first<<'\t'<<entry.age.second<<'\n';
    std::cout<<"Cabinet rows are recorded input observations only; absent rows are unknown, not inferred held values or motor responses\n";
    std::cout<<"cabinet_adc_set_index\tcompleted_row\tepoch\tsource\tsteer_row\tgas_row\tbrake_row\tsteering\tgas\tbrake\tspan_sec\tspan_atto\n";
    for(const auto& set:adc_sets){
        const auto& a=set.channel;
        const auto completed=std::max({a[0].id,a[1].id,a[2].id});
        std::cout<<"cabinet_adc_set\t"<<completed<<'\t'<<a[0].epoch<<'\t'<<a[0].source
                 <<'\t'<<a[0].id<<'\t'<<a[1].id<<'\t'<<a[2].id
                 <<'\t'<<a[0].value<<'\t'<<a[1].value<<'\t'<<a[2].value
                 <<'\t'<<set.span.first<<'\t'<<set.span.second<<'\n';
    }
    std::cout<<"ADC sets use last committed A0/A1/A2 rows of one source and lifecycle, span <250 ms EMULATED; not simultaneous samples, F11 host-clock admission or motor evidence\n";
    std::cout<<"command_cabinet_adc_set_index\tcommand_row\tepoch\tsource\tsteer_row\tgas_row\tbrake_row\tsteering\tgas\tbrake\toldest_age_sec\toldest_age_atto\n";
    for(const auto& set:command_adc_sets){
        const auto& a=set.channel;
        std::cout<<"command_cabinet_adc_set\t"<<set.command_row<<'\t'<<a[0].epoch<<'\t'<<a[0].source
                 <<'\t'<<a[0].id<<'\t'<<a[1].id<<'\t'<<a[2].id
                 <<'\t'<<a[0].value<<'\t'<<a[1].value<<'\t'<<a[2].value
                 <<'\t'<<set.oldest_age.first<<'\t'<<set.oldest_age.second<<'\n';
    }
    std::cout<<"Command ADC sets precede actual C callbacks, oldest age <250 ms EMULATED; absent sets are unknown, no causal or motor inference\n";
    std::cout<<"marker_input_context_index\tkind\tmarker_row\tcamera_parse\tepoch\tadc_source\tsteer_row\tgas_row\tbrake_row\tadc_age_sec\tadc_age_atto\tgear_row\tgear_source\tgear\tgear_age_sec\tgear_age_atto\tassociation\n";
    for(const auto& c:input_contexts){
        std::cout<<"marker_input_context\t"<<c.marker.kind<<'\t'<<c.marker.id<<'\t';
        if(c.marker.kind=='V')std::cout<<c.marker.channel;else std::cout<<'-';
        std::cout<<'\t'<<c.marker.epoch<<'\t';
        if(c.adc_valid)
            std::cout<<c.axes[0].source<<'\t'<<c.axes[0].id<<'\t'<<c.axes[1].id<<'\t'<<c.axes[2].id
                     <<'\t'<<c.adc_age.first<<'\t'<<c.adc_age.second;
        else std::cout<<"-\t-\t-\t-\t-\t-";
        std::cout<<'\t';
        if(c.gear_valid)
            std::cout<<c.gear.id<<'\t'<<c.gear.source<<'\t'<<DaytonaGearFromCabinetCode(c.gear.value)
                     <<'\t'<<c.gear_age.first<<'\t'<<c.gear_age.second;
        else std::cout<<"-\t-\t-\t-\t-";
        std::cout<<'\t'<<(c.joint?"COMPATIBLE":c.mixed?"MIXED_BINDINGS":c.adc_valid&&c.gear_valid?"INDEPENDENT":c.adc_valid?"ADC_ONLY":"GEAR_ONLY")<<'\n';
    }
    std::cout<<"Marker input contexts retain independent <250 ms emulated leases; COMPATIBLE and MIXED_BINDINGS identify source/lifecycle relationships, not simultaneous samples, a physical gear or torque\n";
    // Same mapping used by the actual MAME gearbox callback. Preserve even
    // unrecognized historical values; never invent a valid gear or shift.
    std::cout<<"gear_latch_read_index\trow\tepoch\tsec\tatto\tencoded\tsource\tgear\tstatus\n";
    for(const auto& o:gear_reads){
        const int gear=DaytonaGearFromCabinetCode(o.value);
        const bool valid=ValidGear(o);
        std::cout<<"gear_latch_read\t"<<o.id<<'\t'<<o.epoch<<'\t'<<o.sec<<'\t'<<o.atto
                 <<'\t'<<o.value<<'\t'<<o.source<<'\t';
        if(valid)std::cout<<(gear?std::to_string(gear):"N")<<'\t'
                           <<(o.source==0?"NATIVE":o.source==2?"SELECTED":"SAFE_NEUTRAL");
        else std::cout<<"UNKNOWN\tUNRECOGNIZED";
        std::cout<<'\n';
    }
    // Adjacent valid A3 observations only, never interpolate missing rows
    // or cross a lifecycle, selected generation, unrecognized callback, or source change.
    std::cout<<"gear_latch_pair_index\tfrom_row\tto_row\tepoch\tsource\tfrom_gear\tto_gear\tsec\tatto\n";
    const Observation* previous_gear=nullptr;
    for(const auto& o:gear_reads){
        const int g=DaytonaGearFromCabinetCode(o.value);
        const bool valid=ValidGear(o);
        if(!valid){previous_gear=nullptr;continue;}
        if(previous_gear&&previous_gear->cabinet_epoch==o.cabinet_epoch&&previous_gear->source==o.source){
            const auto elapsed=Offset(*previous_gear,o);
            const auto before=DaytonaGearFromCabinetCode(previous_gear->value);
            std::cout<<"gear_latch_pair\t"<<previous_gear->id<<'\t'<<o.id<<'\t'<<o.epoch
                     <<'\t'<<o.source<<'\t'<<before<<'\t'<<g<<'\t'<<elapsed.first<<'\t'<<elapsed.second<<'\n';
        }
        previous_gear=&o;
    }
    std::cout<<"Gear reads and adjacent pairs are recorded callback results, not physical shifter positions, inferred transitions or FFB\n";
    std::cout<<"command_first_observation_offset\tcommand_byte\tclosed_by\tkind\tchannel\tintervals\tmin_sec\tmin_atto\tmax_sec\tmax_atto\n";
    for(const auto& entry:command_first){
        const auto& group=entry.first.first;
        const auto& key=entry.first.second;
        const auto& v=entry.second;
        std::cout<<"command_first_offset\t"<<group.first<<'\t'
                 <<(group.second=='C'?"NEXT_COMMAND":group.second=='L'?"LIFECYCLE":"TRACE_END")
                 <<'\t'<<key.first<<'\t'<<key.second<<'\t'<<v.intervals
                 <<'\t'<<v.minimum.first<<'\t'<<v.minimum.second
                 <<'\t'<<v.maximum.first<<'\t'<<v.maximum.second<<'\n';
    }
    std::cout<<"command_last_observation_offset\tcommand_byte\tclosed_by\tkind\tchannel\tintervals\tmin_sec\tmin_atto\tmax_sec\tmax_atto\n";
    for(const auto& entry:command_last){
        const auto& group=entry.first.first;
        const auto& key=entry.first.second;
        const auto& v=entry.second;
        std::cout<<"command_last_offset\t"<<group.first<<'\t'
                 <<(group.second=='C'?"NEXT_COMMAND":group.second=='L'?"LIFECYCLE":"TRACE_END")
                 <<'\t'<<key.first<<'\t'<<key.second<<'\t'<<v.intervals
                 <<'\t'<<v.minimum.first<<'\t'<<v.minimum.second
                 <<'\t'<<v.maximum.first<<'\t'<<v.maximum.second<<'\n';
    }
    std::cout<<"Offsets are first and last observed callback per key after a command in recorded emulated time; no causality, response latency or torque inferred\n";
    std::cout<<"command_callback_endpoint\tcommand_byte\tclosed_by\tkind\tchannel\tendpoint\tvalue\tintervals\n";
    const auto emit_endpoints=[&](const char* endpoint,const auto& values){
        for(const auto& entry:values){
            const auto& key=entry.first.first;const auto& group=key.first;
            std::cout<<"command_endpoint\t"<<group.first<<'\t'
                     <<(group.second=='C'?"NEXT_COMMAND":group.second=='L'?"LIFECYCLE":"TRACE_END")
                     <<'\t'<<key.second.first<<'\t'<<key.second.second<<'\t'<<endpoint
                     <<'\t'<<entry.first.second<<'\t'<<entry.second<<'\n';
        }
    };
    emit_endpoints("FIRST",command_first_values);emit_endpoints("LAST",command_last_values);
    std::cout<<"Endpoints are first/last recorded values per callback key per occurrence, not physical command state; TRACE_END is censored\n";
    std::cout<<"command_callback_endpoint_pair\tcommand_byte\tclosed_by\tkind\tchannel\tfirst_value\tlast_value\tintervals\n";
    for(const auto& entry:command_endpoint_pairs){
        const auto& key=entry.first.first;const auto& group=key.first;
        std::cout<<"command_endpoint_pair\t"<<group.first<<'\t'
                 <<(group.second=='C'?"NEXT_COMMAND":group.second=='L'?"LIFECYCLE":"TRACE_END")
                 <<'\t'<<key.second.first<<'\t'<<key.second.second
                 <<'\t'<<entry.first.second.first<<'\t'<<entry.first.second.second<<'\t'<<entry.second<<'\n';
    }
    std::cout<<"Endpoint pairs retain the first and last raw callback values from the same occurrence; equal endpoints do not prove no intermediate changes\n";
    std::cout<<"command_callback_transition\tcommand_byte\tclosed_by\tkind\tchannel\tfrom_value\tto_value\tobservations\tintervals\n";
    for(const auto& entry:command_transitions){
        const auto& group=entry.first.first;const auto& transition=entry.first.second;
        const auto& v=entry.second;
        std::cout<<"command_transition\t"<<group.first<<'\t'
                 <<(group.second=='C'?"NEXT_COMMAND":group.second=='L'?"LIFECYCLE":"TRACE_END")
                 <<'\t'<<transition.first.first<<'\t'<<transition.first.second
                 <<'\t'<<transition.second.first<<'\t'<<transition.second.second
                 <<'\t'<<v.observations<<'\t'<<v.intervals<<'\n';
    }
    std::cout<<"Transitions compare successive observations of the same callback key within one command occurrence; equal values are not changes, no causal or torque inference\n";
    std::cout<<"command_callback_range\tcommand_byte\tkind\tchannel\tobservations\tmin\tmax\tfirst_row\tlast_row\n";
    for(const auto& entry:command_callbacks){
        const auto command=entry.first.first;
        const auto& key=entry.first.second;
        const auto& range=entry.second;
        std::cout<<"command_callback\t";
        if(command==unknown_command)std::cout<<"UNKNOWN";else std::cout<<command;
        std::cout<<'\t'<<key.first<<'\t'<<key.second<<'\t'<<range.observations
                 <<'\t'<<range.minimum<<'\t'<<range.maximum<<'\t'<<range.first_row<<'\t'<<range.last_row<<'\n';
    }
    std::cout<<"Command callback ranges group raw observations by preceding command within a lifecycle; not command response, motor state or torque\n";
    if(version>=6)std::cout<<"clock_basis\tscheduler_slice_base\n";
    if(version>=5){
        std::cout<<"selected_generation_index\trow\tepoch\tsec\tatto\tgeneration\tstate\n";
        for(const auto& o:generation_boundaries)
            std::cout<<"selected_generation\t"<<o.id<<'\t'<<o.epoch<<'\t'<<o.sec<<'\t'<<o.atto<<'\t'<<o.channel<<'\t'<<(o.source==2?"LIVE":"NONFRESH")<<'\n';
    }
    if(version>=4){
        std::cout<<"camera_parse\trow\tepoch\tsec\tatto\n";
        for(const auto& o:camera)std::cout<<o.channel<<'\t'<<o.id<<'\t'<<o.epoch<<'\t'<<o.sec<<'\t'<<o.atto<<'\n';
        std::cout<<"capture_camera_markers\t"<<camera.size()<<'\n';
        for(const auto& o:camera)std::cout<<"capture_camera_marker\t"<<o.channel<<'\t'<<o.sec<<'\t'<<o.atto<<'\n';
        // A fully linked camera prefix may belong to a previous clock
        // segment. Only reset/postload create drive-clock segments; pause
        // callback fences and camera epochs are not the same measurement.
        if(version>=6){
            for(const auto& state:camera_states){
                std::cout<<"capture_marker_step\t"<<state.parse<<'\t';
                if(state.camera_paused)std::cout<<"PAUSED\n";
                else std::cout<<state.camera_steps<<'\n';
            }
            std::cout<<"capture_exit_board_io\t";
            if(exit)std::cout<<board_reads<<'\t'<<board_writes<<'\n';
            else std::cout<<"UNKNOWN\n";
            std::cout<<"capture_exit_camera\t";
            if(!exit)std::cout<<"UNKNOWN\n";
            else if(camera.empty()||camera.back().epoch!=segments.size())std::cout<<"NONE\n";
            else{
                const auto& last_marker=camera.back();
                std::cout<<last_marker.channel<<'\t'<<last_marker.sec<<'\t'<<last_marker.atto<<'\n';
            }
        }
        // Deterministic bounded index (at most 27 callback keys per marker).
        // A missing key remains unobserved, not a zero or a hardware state.
        for(const auto& state:camera_states){
            std::cout<<"capture_camera_state\t"<<state.parse<<'\t'<<state.marker_row<<'\t'<<state.last.size()<<'\n';
            for(const auto& entry:state.last){
                const auto& o=entry.second;
                std::cout<<"capture_camera_value\t"<<state.parse<<'\t'<<o.kind<<'\t'<<o.channel<<'\t'
                    <<o.id<<'\t'<<o.epoch<<'\t'<<o.sec<<'\t'<<o.atto<<'\t'<<o.value<<'\t'<<o.source<<'\n';
            }
        }
        std::cout<<"Camera marker callback values are last observations before the marker within its lifecycle; absent keys are UNKNOWN, not zero or torque\n";
        std::cout<<"Camera marker links only within the same launch; missing markers do not imply missing geometry\n";
    }
    if(camera_parse){
        std::cout<<"camera_window\t"<<camera_parse<<'\t'<<first<<'\t'<<last<<"\nLifecycle-bounded raw observations; camera and drive epochs are distinct\n";
        std::cout<<"Last observed cabinet ADC/gear values before camera marker (same lifecycle, independent of radius; not instantaneous physical state)\n"
                 <<"cabinet_channel\tstatus\trow\tepoch\tsec\tatto\tvalue\tsource\n";
        for(unsigned ch=0;ch<marker_seen.size();++ch){
            std::cout<<ch<<'\t';
            if(!marker_seen[ch])std::cout<<"UNKNOWN\t-\t-\t-\t-\t-\t-\n";
            else{
                const auto& o=marker_cabinet[ch];
                std::cout<<"OBSERVED\t"<<o.id<<'\t'<<o.epoch<<'\t'<<o.sec<<'\t'<<o.atto
                         <<'\t'<<o.value<<'\t'<<o.source<<'\n';
            }
        }
    }
    if(first){
        // Preserve the original sequence, emulated clock and lifecycle epoch.
        // Nearby values are observations, not a decoded motor command.
        std::cout<<"row\tepoch\tsec\tatto\tevent\tchannel\tvalue\tsource\n";
        for(const auto& o:window)
            std::cout<<o.id<<'\t'<<o.epoch<<'\t'<<o.sec<<'\t'<<o.atto<<'\t'<<o.kind
                     <<'\t'<<o.channel<<'\t'<<o.value<<'\t'<<o.source<<'\n';
    }
    std::cout<<"Raw emulated observations only; motor protocol and FFB UNTESTED\n";
}
template<class Char> int Run(int argc,Char** argv){
    if(argc!=2&&argc!=5){
        std::cerr<<"Usage: DaytonaDriveCheck <drive-timeline.tsv> [--window FIRST LAST | --camera-window PARSE RADIUS]\n";return 2;}
    try{
        if(argc==2)Inspect(std::filesystem::path(argv[1]));
        else if(std::filesystem::path(argv[2])=="--camera-window"){
            const auto parse=Number<unsigned>(std::filesystem::path(argv[3]).string());
            const auto radius=Number<unsigned>(std::filesystem::path(argv[4]).string());
            Require(parse>0,"camera parse must be positive");
            Inspect(std::filesystem::path(argv[1]),0,0,parse,radius);
        }else{
            Require(std::filesystem::path(argv[2])=="--window","unknown option");
            const auto first=Number<std::uint64_t>(std::filesystem::path(argv[3]).string());
            const auto last=Number<std::uint64_t>(std::filesystem::path(argv[4]).string());
            Require(first>0,"window begins at row 1 or later");
            Inspect(std::filesystem::path(argv[1]),first,last);
        }
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
}
#ifdef _WIN32
int wmain(int argc,wchar_t** argv){return Run(argc,argv);}
#else
int main(int argc,char** argv){return Run(argc,argv);}
#endif
