// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
namespace model2vr_mame {
// Actual main I/O board ADC read values (channels 0,1,2) and encoded
// gearbox read (3); NOT the unverified Z80 drive ADC channel or torque.
// Source: 0 native MAME, 1 post-port calibration, 2 explicit DirectInput,
// 3 invalid/lost input. Changed values only, common emulated timebase.
class DaytonaCabinetTrace {
    std::FILE* file_;
    std::uint64_t count_=0;
    std::int64_t seconds_=0,attoseconds_=0;
    std::array<unsigned,4> last_{{1024,1024,1024,1024}};
    bool observed_=false,stopped_=false;
public:
    explicit DaytonaCabinetTrace(std::FILE* file)noexcept:file_(file){}
    bool Record(unsigned channel,unsigned value,unsigned source,std::int64_t sec,std::int64_t atto)noexcept{
        if(!file_||stopped_||count_>=65536)return false;
        if(channel>3||value>255||source>3||sec<0||atto<0||atto>=1000000000000000000LL||
           (observed_&&(sec<seconds_||(sec==seconds_&&atto<attoseconds_)))){stopped_=true;return false;}
        observed_=true;seconds_=sec;attoseconds_=atto;
        const unsigned code=value+256*source;
        if(last_[channel]==code)return true;
        if(!count_&&std::fprintf(file_,"M2CABINET1\tdaytona\n")<0){stopped_=true;return false;}
        if(std::fprintf(file_,"%llu\t%lld\t%lld\t%u\t%u\t%u\n",
           static_cast<unsigned long long>(count_+1),static_cast<long long>(sec),static_cast<long long>(atto),
           channel,value,source)<0||std::fflush(file_)!=0){stopped_=true;return false;}
        last_[channel]=code;++count_;return true;
    }
};
inline void RecordDaytonaCabinet(unsigned channel,unsigned value,unsigned source,std::int64_t sec,std::int64_t atto)noexcept{
    struct Sink{
        std::FILE* file;
        DaytonaCabinetTrace trace;
        static std::FILE* Open()noexcept{
            const char* p=std::getenv("MODEL2VR_DAYTONA_CABINET_TRACE");
            return p&&*p?std::fopen(p,"wx"):nullptr;
        }
        Sink():file(Open()),trace(file){}
        ~Sink(){if(file)std::fclose(file);}
    };
    static Sink sink;sink.trace.Record(channel,value,source,sec,atto);
}
}
