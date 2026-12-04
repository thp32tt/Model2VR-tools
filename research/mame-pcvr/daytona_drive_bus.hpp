// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
namespace model2vr_mame {
// Read-only trace of original drive Z80 I/O writes. Addresses identify a
// device/register, not motor direction, PWM, or torque. Separate from M2DRIVE1.
class DaytonaDriveBusTrace {
    std::FILE* file_;
    std::uint64_t count_=0;
    std::int64_t seconds_=0,attoseconds_=0;
    bool stopped_=false;
public:
    static constexpr std::uint64_t Limit=65536;
    explicit DaytonaDriveBusTrace(std::FILE* f) noexcept:file_(f){}
    DaytonaDriveBusTrace(const DaytonaDriveBusTrace&)=delete;
    DaytonaDriveBusTrace& operator=(const DaytonaDriveBusTrace&)=delete;
    bool Record(unsigned address,unsigned data,std::int64_t sec,std::int64_t atto) noexcept {
        if(!file_||stopped_||count_>=Limit)return false;
        const bool known=(address>=0x20&&address<=0x2f)||(address>=0x40&&address<=0x4f)||
                         (address>=0x80&&address<=0x83);
        if(!known||data>255||sec<0||atto<0||atto>=1000000000000000000LL||
           (count_&&(sec<seconds_||(sec==seconds_&&atto<attoseconds_)))){
            stopped_=true;return false;
        }
        if(!count_&&std::fprintf(file_,"M2DRIVEBUS1\tdaytona\n")<0){stopped_=true;return false;}
        if(std::fprintf(file_,"%llu\t%lld\t%lld\t%u\t%u\n",static_cast<unsigned long long>(count_+1),
                        static_cast<long long>(sec),static_cast<long long>(atto),address,data)<0||
           std::fflush(file_)!=0){stopped_=true;return false;}
        ++count_;seconds_=sec;attoseconds_=atto;return true;
    }
};
// Unified original Z80 I/O chronology. Every read bit (including repeats) and
// write shares one sequence; raw register values are not motor semantics.
class DaytonaDriveTransactionTrace {
    std::FILE* file_;
    std::uint64_t count_=0;
    std::int64_t seconds_=0,attoseconds_=0;
    bool stopped_=false;
public:
    explicit DaytonaDriveTransactionTrace(std::FILE* f) noexcept:file_(f){}
    bool Record(bool write,unsigned address,unsigned data,std::int64_t sec,std::int64_t atto) noexcept {
        if(!file_||stopped_||count_>=DaytonaDriveBusTrace::Limit)return false;
        const bool known=(address>=0x20&&address<=0x2f)||(address>=0x40&&address<=0x4f)||
                         (address>=0x80&&address<=0x83);
        if(!known||data>255||sec<0||atto<0||atto>=1000000000000000000LL||
           (count_&&(sec<seconds_||(sec==seconds_&&atto<attoseconds_)))){stopped_=true;return false;}
        if(!count_&&std::fprintf(file_,"M2DRIVEIO1\tdaytona\n")<0){stopped_=true;return false;}
        if(std::fprintf(file_,"%llu\t%lld\t%lld\t%c\t%u\t%u\n",
           static_cast<unsigned long long>(count_+1),static_cast<long long>(sec),
           static_cast<long long>(atto),write?'W':'R',address,data)<0||std::fflush(file_)!=0){
            stopped_=true;return false;
        }
        ++count_;seconds_=sec;attoseconds_=atto;return true;
    }
};
inline void RecordDaytonaDriveTransaction(bool write,unsigned address,unsigned data,std::int64_t sec,std::int64_t atto) noexcept {
    struct Sink {
        std::FILE* file;
        DaytonaDriveTransactionTrace trace;
        static std::FILE* Open() noexcept {
            const char* p=std::getenv("MODEL2VR_DAYTONA_DRIVE_IO_TRACE");
            return p&&*p?std::fopen(p,"wx"):nullptr;
        }
        Sink():file(Open()),trace(file){}
        ~Sink(){if(file)std::fclose(file);}
    };
    static Sink sink;
    sink.trace.Record(write,address,data,sec,atto);
}
// Only the emulation thread writes. Exclusive creation preserves prior traces.
inline void RecordDaytonaBusWrite(unsigned address,unsigned data,std::int64_t sec,std::int64_t atto) noexcept {
    struct Sink {
        std::FILE* file;
        DaytonaDriveBusTrace trace;
        static std::FILE* Open() noexcept {
            const char* p=std::getenv("MODEL2VR_DAYTONA_DRIVE_BUS_TRACE");
            return p&&*p?std::fopen(p,"wx"):nullptr;
        }
        Sink():file(Open()),trace(file){}
        ~Sink(){if(file)std::fclose(file);}
    };
    static Sink sink;
    sink.trace.Record(address,data,sec,atto);
    RecordDaytonaDriveTransaction(true,address,data,sec,atto);
}
}
