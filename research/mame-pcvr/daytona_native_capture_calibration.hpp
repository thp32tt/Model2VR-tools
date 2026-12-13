// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "daytona_native_calibration.hpp"
#include "daytona_timeline_reader.hpp"
#include <charconv>
#include <iomanip>
#include <optional>
#include <sstream>
#include <string_view>
namespace model2vr_mame {
using DaytonaNativeEndpoints=std::array<unsigned,7>;
using DaytonaNativeCaptureRows=std::array<std::uint64_t,7>;
// Shared profile generation for explicit measured values and captured native
// ADC endpoints. Both must pass the real MAME calibration parser.
inline std::string DaytonaBuildNativeProfile(const DaytonaNativeEndpoints& adc,
    const std::optional<std::array<double,3>>& deadzones={},
    const std::optional<std::array<double,2>>& saturation={},
    const std::optional<std::array<double,2>>& steering_saturation={},
    const std::optional<std::array<double,3>>& response={}){
    for(auto v:adc)if(v<32||v>224)return {};
    if(deadzones)for(double v:*deadzones)if(!DaytonaValidDeadzone(v))return {};
    if(saturation)for(double v:*saturation)if(!DaytonaValidDeadzone(v))return {};
    if(steering_saturation)for(double v:*steering_saturation)if(!DaytonaValidDeadzone(v))return {};
    if(response)for(double v:*response)if(!DaytonaValidResponse(v))return {};
    std::ostringstream out;out.imbue(std::locale::classic());
    out<<std::min(adc[0],adc[2])<<' '<<adc[1]<<' '<<std::max(adc[0],adc[2])<<' '
       <<(adc[0]>adc[2]?1:0)<<' '<<adc[3]<<' '<<adc[4]<<' '<<adc[5]<<' '<<adc[6]<<'\n';
    if(deadzones)out<<"deadzone "<<std::setprecision(std::numeric_limits<double>::max_digits10)
        <<(*deadzones)[0]<<' '<<(*deadzones)[1]<<' '<<(*deadzones)[2]<<'\n';
    if(saturation)out<<"pedal_saturation "<<std::setprecision(std::numeric_limits<double>::max_digits10)
        <<(*saturation)[0]<<' '<<(*saturation)[1]<<'\n';
    if(steering_saturation)out<<"steering_saturation "<<std::setprecision(std::numeric_limits<double>::max_digits10)
        <<(*steering_saturation)[0]<<' '<<(*steering_saturation)[1]<<'\n';
    if(response)out<<"response_curve "<<std::setprecision(std::numeric_limits<double>::max_digits10)
        <<(*response)[0]<<' '<<(*response)[1]<<' '<<(*response)[2]<<'\n';
    const auto text=out.str();
    std::istringstream check(text);check.imbue(std::locale::classic());
    return DaytonaNativeCalibration::Parse(check).mode==DaytonaNativeCalibration::Mode::Calibrated?text:std::string{};
}
template<class T> inline bool DaytonaCaptureNumber(std::string_view f,T& result){
    const auto n=std::from_chars(f.data(),f.data()+f.size(),result);
    return !f.empty()&&n.ec==std::errc{}&&n.ptr==f.data()+f.size();
}
// V3 and later have explicit lifecycle records. Select distinct, operator-labelled
// raw native ADC rows in one uninterrupted active input segment. A structural
// prefix can supply observations but never proves trace completeness,
// physical endpoint semantics, wheel identity, or motor protocol.
inline bool DaytonaReadNativeCapture(std::istream& in,const DaytonaNativeCaptureRows& selected,
    DaytonaNativeEndpoints& endpoints){
    std::size_t bytes=0,byte_limit=DaytonaTimelineReader::MaxBytes;
    std::string line;
    auto next=[&](){
        // Bound allocation before reading an untrusted row. getline followed
        // by a length check would allocate the entire oversized row first.
        line.clear();
        for(char ch;in.get(ch);){
            if(++bytes>byte_limit)return false;
            if(ch=='\n'){
                if(!line.empty()&&line.back()=='\r')line.pop_back();
                return true;
            }
            if(ch=='\0'||line.size()>=128)return false;
            line.push_back(ch);
        }
        return false; // missing final newline or I/O failure
    };
    if(!next())return false;
    DaytonaTimelineReader reader(line);
    if(reader.version<3)return false;
    byte_limit=reader.ByteLimit();
    for(unsigned i=0;i<selected.size();++i){
        if(!selected[i]||selected[i]>reader.RowLimit())return false;
        for(unsigned j=0;j<i;++j)if(selected[i]==selected[j])return false;
    }
    DaytonaNativeEndpoints candidate{};
    constexpr std::array<unsigned,7> channels{0,0,0,1,1,2,2};
    std::uint64_t count=0,segment=1,selected_segment=0;
    std::int64_t last_sec=0,last_atto=0;
    unsigned found=0,last_camera=0,camera_count=0;
    bool paused=false,exited=false;
    while(in.peek()!=std::char_traits<char>::eof()){
        if(!next()||exited||count>=reader.RowLimit())return false;
        std::array<std::string_view,7> f{};
        std::string_view rest(line);
        for(unsigned i=0;i<f.size();++i){
            const auto pos=rest.find('\t');
            if(i+1==f.size()){if(pos!=std::string_view::npos)return false;f[i]=rest;}
            else{if(pos==std::string_view::npos)return false;f[i]=rest.substr(0,pos);rest.remove_prefix(pos+1);}
        }
        std::uint64_t id=0;std::int64_t sec=0,atto=0;unsigned channel=0,value=0,source=0;
        if(!DaytonaCaptureNumber(f[0],id)||id!=count+1||!DaytonaCaptureNumber(f[1],sec)||
           !DaytonaCaptureNumber(f[2],atto)||sec<0||atto<0||atto>=1000000000000000000LL||
           f[3].size()!=1||!DaytonaCaptureNumber(f[4],channel)||!DaytonaCaptureNumber(f[5],value)||
           !DaytonaCaptureNumber(f[6],source))return false;
        const char kind=f[3][0];
        if(reader.EventError(kind,channel,value,source))return false;
        if(count&&!DaytonaDriveBoundary(kind,channel)&&(sec<last_sec||(sec==last_sec&&atto<last_atto)))return false;
        if(kind=='V'){
            if(channel<=last_camera||++camera_count>600)return false;
            last_camera=channel;
        }
        // Every pause/resume/reset/postload is a calibration boundary, as
        // is any non-native cabinet ADC. Do not mix calibrated/raw values.
        if(kind=='L'){
            ++segment;
            if(channel==0)paused=true;
            if(channel==1)paused=false;
            if(channel==4)exited=true;
        }else if(kind=='G'||(kind=='A'&&channel<3&&source!=0))++segment;
        for(unsigned i=0;i<selected.size();++i)if(id==selected[i]){
            if(paused||kind!='A'||source!=0||channel!=channels[i]||value<32||value>224||
               (selected_segment&&selected_segment!=segment))return false;
            selected_segment=segment;candidate[i]=value;found|=1u<<i;
        }
        ++count;last_sec=sec;last_atto=atto;
    }
    if(in.bad()||!in.eof()||found!=127)return false;
    endpoints=candidate;return true;
}
}
