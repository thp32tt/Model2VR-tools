// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "daytona_drive_bus.hpp"
#include <cstddef>
#include <string_view>
namespace model2vr_mame {
// Both offline readers must agree on the producer's dialect and selected
// input epochs. Legacy versions never inherit v6's scheduler-trace budget.
struct DaytonaTimelineReader {
    static constexpr std::size_t MaxBytes=64*1024*1024;
    unsigned version=0;
    std::size_t ByteLimit() const noexcept {return version==6?MaxBytes:8*1024*1024;}
    std::uint64_t RowLimit() const noexcept {
        return version==6?DaytonaDriveTimeline::CaptureLimit:DaytonaDriveBusTrace::Limit;
    }
    explicit DaytonaTimelineReader(std::string_view header) noexcept {
        constexpr std::string_view magic="M2DRIVETIMELINE";
        if(header.size()>magic.size()&&header.substr(0,magic.size())==magic&&
           header.substr(magic.size()+1)=="\tdaytona"){
            const auto v=header[magic.size()];
            if(v>='1'&&v<='6')version=unsigned(v-'0');
        }
    }
    // nullptr means admitted. A reset or pause/resume fences the prior
    // generation; an A3 native gearbox is valid beside live selected axes.
    const char* EventError(char kind,unsigned channel,unsigned value,unsigned source) noexcept {
        if(!version||!DaytonaDriveEventValid(kind,channel,value,source)||
           (version<2&&(kind=='O'||kind=='T'))||(version<3&&kind=='L')||
           (version<4&&kind=='V')||(version<5&&kind=='G'))return "invalid event for timeline version";
        if(kind=='L')seen_=false;
        if(kind=='G'){
            if(seen_&&channel<generation_)return "selected generation rewind";
            if(seen_&&channel==generation_&&live_==(source==2))return "duplicate selected generation boundary";
            seen_=true;generation_=channel;live_=source==2;
        }
        if(version>=5&&kind=='A'){
            if(source==2&&(!seen_||!live_))return "selected ADC/gear without live generation";
            if(seen_&&!(live_?(channel==3?(source==0||source==2):source==2):source==3))
                return "cabinet source disagrees with selected generation";
        }
        return nullptr;
    }
private:
    unsigned generation_=0;
    bool seen_=false,live_=false;
};
}
