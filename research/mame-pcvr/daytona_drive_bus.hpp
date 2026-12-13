// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "daytona_native_path.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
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
// Lifecycle markers identify emulated time discontinuities, not torque.
enum class DaytonaDriveLifecycle : unsigned { Pause=0, Resume=1, Reset=2, Postload=3, Exit=4 };
inline bool DaytonaDriveBoundary(char kind,unsigned channel) noexcept {
    return kind=='L'&&(channel==2||channel==3);
}
inline bool DaytonaDriveEventValid(char kind,unsigned channel,unsigned value,unsigned source) noexcept {
    const bool bus=(channel>=0x20&&channel<=0x2f)||(channel>=0x40&&channel<=0x4f)||
                   (channel>=0x80&&channel<=0x83);
    const bool output=((channel>=0x20&&channel<=0x27&&channel!=0x23)||
                       (channel>=0x40&&channel<=0x47));
    const bool control=((channel>=0x20&&channel<=0x22)||(channel>=0x40&&channel<=0x42));
    return value<=255&&(((kind=='C'||kind=='P')&&channel==0&&source==0)||
                         (kind=='O'&&output&&source==0)||
                         (kind=='T'&&control&&source==0&&value<=1)||
                         ((kind=='R'||kind=='W')&&bus&&source==0)||
                         (kind=='A'&&channel<4&&source<4)||
                         (kind=='L'&&channel<=4&&value==0&&source==0)||
                         (kind=='V'&&channel>0&&value==0&&source==0)||
                         (kind=='G'&&value==0&&(source==2||source==3)));
}
// Optional single chronology for real original callbacks. No inferred motor
// meaning: C=main command, P=board 1 port D, R/W=Z80 bus, A=cabinet ADC/gear.
// O=original 315-5296 port callback (0x20..27 or 0x40..47, excluding 0x23=P),
// T=original CNT level callback (0x20..22 or 0x40..42). Reset and direction
// changes can emit callbacks too; a level is not a direction, PWM or torque.
// Record before bus writes and after original reads; nested port callbacks
// retain their actual call order even when emulated timestamps are equal.
enum class DaytonaTimelineState { Disabled, InvalidStart, OpenFailed, Waiting, Recording,
    InvalidEvent, ClockRewind, IoError, LimitReached, ExitRecorded, ExitBeforeStart };
inline const char* DaytonaTimelineStateName(DaytonaTimelineState state) noexcept {
    switch(state){
    case DaytonaTimelineState::Disabled:return "DISABLED";
    case DaytonaTimelineState::InvalidStart:return "INVALID_START";
    case DaytonaTimelineState::OpenFailed:return "OPEN_FAILED";
    case DaytonaTimelineState::Waiting:return "WAITING_FOR_START";
    case DaytonaTimelineState::Recording:return "RECORDING";
    case DaytonaTimelineState::InvalidEvent:return "INVALID_EVENT";
    case DaytonaTimelineState::ClockRewind:return "CLOCK_REWIND";
    case DaytonaTimelineState::IoError:return "IO_ERROR";
    case DaytonaTimelineState::LimitReached:return "LIMIT_REACHED";
    case DaytonaTimelineState::ExitRecorded:return "EXIT_RECORDED";
    case DaytonaTimelineState::ExitBeforeStart:return "EXIT_BEFORE_START";
    }
    return "UNKNOWN";
}
class DaytonaDriveTimeline {
    std::FILE* file_;
    std::int64_t start_sec_;
    std::uint64_t count_=0;
    std::int64_t seconds_=0,attoseconds_=0;
    std::array<unsigned,4> cabinet_{{1024,1024,1024,1024}};
    std::array<std::int64_t,4> cabinet_sec_{},cabinet_atto_{};
    unsigned adc_source_=4; // unknown; source changes fence all three axes
    static constexpr std::int64_t CabinetHeartbeat=200000000000000000LL;
    bool CabinetDue(unsigned channel,std::int64_t sec,std::int64_t atto) const noexcept {
        auto elapsed_sec=sec-cabinet_sec_[channel],elapsed_atto=atto-cabinet_atto_[channel];
        if(elapsed_atto<0){--elapsed_sec;elapsed_atto+=1000000000000000000LL;}
        return elapsed_sec>0||(elapsed_sec==0&&elapsed_atto>=CabinetHeartbeat);
    }
    bool scheduler_clock_=false,generation_events_=false,generation_seen_=false,generation_fresh_=false;
    std::uint64_t generation_=0;
    bool observed_=false;
    unsigned last_camera_parse_=0,camera_markers_=0;
    DaytonaTimelineState state_;
public:
    // v6: enough headroom for 90 s at >5,800 callbacks/s. Keep v1-v5
    // and the separate raw I/O traces at their original bounds.
    static constexpr std::uint64_t CaptureLimit=524288;
    explicit DaytonaDriveTimeline(std::FILE* file,std::int64_t start_sec=0,bool requested=false,bool generation_events=false,
                                  bool scheduler_clock=false) noexcept
        :file_(file),start_sec_(start_sec),scheduler_clock_(scheduler_clock),
         generation_events_(generation_events||scheduler_clock),state_(start_sec<0?DaytonaTimelineState::InvalidStart:
            file?DaytonaTimelineState::Waiting:requested?DaytonaTimelineState::OpenFailed:DaytonaTimelineState::Disabled){}
    DaytonaTimelineState State()const noexcept{return state_;}
    std::uint64_t Count()const noexcept{return count_;}
    bool Active()const noexcept{return state_==DaytonaTimelineState::Waiting||state_==DaytonaTimelineState::Recording;}
    DaytonaDriveTimeline(const DaytonaDriveTimeline&)=delete;
    DaytonaDriveTimeline& operator=(const DaytonaDriveTimeline&)=delete;
    bool Record(char kind,unsigned channel,unsigned value,unsigned source,
                std::int64_t sec,std::int64_t atto) noexcept {
        if(!Active())return false;
        const bool boundary=DaytonaDriveBoundary(kind,channel);
        if(!DaytonaDriveEventValid(kind,channel,value,source)||(kind=='G'&&!generation_events_)||sec<0||atto<0||
           atto>=1000000000000000000LL){
            state_=DaytonaTimelineState::InvalidEvent;return false;
        }
        if(observed_&&!boundary&&(sec<seconds_||(sec==seconds_&&atto<attoseconds_))){
            if(scheduler_clock_)std::fprintf(stderr,
                "Daytona capture clock fault: previous=%lld.%018lld rejected=%lld.%018lld kind=%c channel=%u\n",
                static_cast<long long>(seconds_),static_cast<long long>(attoseconds_),
                static_cast<long long>(sec),static_cast<long long>(atto),kind,channel);
            state_=DaytonaTimelineState::ClockRewind;return false;
        }
        // Arm once on emulated time. Once recording, preserve explicit reset/
        // postload boundaries even when the restored clock precedes the arm time.
        if(!observed_&&sec<start_sec_){
            // Actual machine exit is terminal even before the requested
            // capture window. Do not invent a timeline row outside it.
            if(kind=='L'&&channel==4)state_=DaytonaTimelineState::ExitBeforeStart;
            return true;
        }
        // V marks a successfully written camera parse from this same launch.
        // No motor meaning; never rewind/reuse a parse identifier.
        if(kind=='V'&&(channel<=last_camera_parse_||camera_markers_>=600)){
            state_=DaytonaTimelineState::InvalidEvent;return false;
        }
        // Every lifecycle transition starts a new observation segment.
        // Re-emit unchanged ADC/gear values after resume; do not borrow
        // a pre-pause value for native calibration or drive correlation.
        if(kind=='L'||kind=='G'){cabinet_.fill(1024);adc_source_=4;}
        if(kind=='L')generation_seen_=false;
        // A source transition invalidates all cached axes, not just the
        // triggering channel. Never retain values from an earlier source run.
        if(kind=='A'&&channel<3&&source!=adc_source_){
            for(unsigned i=0;i<3;++i)cabinet_[i]=1024;
            if(adc_source_!=4)cabinet_[3]=1024;
            adc_source_=source;
        }
        // A committed A3 safe-neutral read is positive evidence that the
        // selected input was not fresh, even if no A0-A2 were read at loss.
        // Re-arm all three actual ADC callbacks for the next recovery.
        if(kind=='A'&&channel==3&&source==3&&adc_source_==2){
            for(unsigned i=0;i<3;++i)cabinet_[i]=1024;
            adc_source_=4;cabinet_[3]=1024;
        }
        observed_=true;seconds_=sec;attoseconds_=atto;
        const unsigned code=value+256*source;
        // Actual unchanged callbacks supply bounded heartbeat observations.
        // No timer-generated input, no reconstructed held values; unchanged
        // gear and ADC use independent emulated-time deadlines.
        if(kind=='A'&&cabinet_[channel]==code&&!CabinetDue(channel,sec,atto))return true;
        if(!count_&&std::fprintf(file_,"M2DRIVETIMELINE%u\tdaytona\n",scheduler_clock_?6u:generation_events_?5u:4u)<0){state_=DaytonaTimelineState::IoError;return false;}
        if(std::fprintf(file_,"%llu\t%lld\t%lld\t%c\t%u\t%u\t%u\n",
           static_cast<unsigned long long>(count_+1),static_cast<long long>(sec),
           static_cast<long long>(atto),kind,channel,value,source)<0||std::fflush(file_)!=0){
            state_=DaytonaTimelineState::IoError;return false;
        }
        if(kind=='A'){cabinet_[channel]=code;cabinet_sec_[channel]=sec;cabinet_atto_[channel]=atto;}
        if(kind=='V'){last_camera_parse_=channel;++camera_markers_;}
        ++count_;
        state_=(kind=='L'&&channel==4)?DaytonaTimelineState::ExitRecorded:
            count_==(scheduler_clock_?CaptureLimit:DaytonaDriveBusTrace::Limit)?DaytonaTimelineState::LimitReached:DaytonaTimelineState::Recording;
        return true;
    }
    // A real committed selected callback carries the sample generation. A
    // loss/reacquire entirely between two reads still fences previous axes.
    // G is a boundary observation, not a synthetic ADC or motor event.
    bool RecordSelectedCabinet(unsigned channel,unsigned value,unsigned source,
        std::int64_t sec,std::int64_t atto,std::uint64_t generation,bool fresh) noexcept {
        if(!Active())return false;
        if(!generation_events_||channel>3||value>255||generation>std::numeric_limits<unsigned>::max()||
           (generation_seen_&&generation<generation_)||
           (fresh?(channel==3?(source!=0&&source!=2):source!=2):source!=3)){
            state_=DaytonaTimelineState::InvalidEvent;return false;
        }
        if(!generation_seen_||generation_!=generation||generation_fresh_!=fresh){
            const auto before=count_;
            if(!Record('G',static_cast<unsigned>(generation),0,fresh?2u:3u,sec,atto))return false;
            if(count_!=before){generation_seen_=true;generation_=generation;generation_fresh_=fresh;}
        }
        return Record('A',channel,value,source,sec,atto);
    }
};
inline std::int64_t DaytonaTimelineStart(const char* value) noexcept {
    if(!value||!*value)return 0;
    std::int64_t seconds=0;
    for(;*value;++value){
        if(*value<'0'||*value>'9')return -1;
        const auto digit=*value-'0';
        if(seconds>(std::numeric_limits<std::int64_t>::max()-digit)/10)return -1;
        seconds=seconds*10+digit;
    }
    return seconds;
}
inline void RecordDaytonaTimeline(char kind,unsigned channel,unsigned value,unsigned source,
                                  std::int64_t sec,std::int64_t atto,bool selected=false,
                                  std::uint64_t generation=0,bool fresh=false) noexcept {
    struct Sink {
        std::int64_t start;
        bool requested;
        std::FILE* file;
        DaytonaDriveTimeline trace;
        bool reported=false;
        static bool Requested() noexcept {
            const auto* path=DaytonaPathEnv("MODEL2VR_DAYTONA_DRIVE_TIMELINE");
            return path&&*path;
        }
        static std::FILE* Open(std::int64_t start) noexcept {
            return start>=0?DaytonaOpenTrace("MODEL2VR_DAYTONA_DRIVE_TIMELINE"):nullptr;
        }
        Sink():start(DaytonaTimelineStart(std::getenv("MODEL2VR_DAYTONA_DRIVE_TIMELINE_START_SECONDS"))),
            requested(Requested()),file(requested?Open(start):nullptr),trace(file,start,requested,true,true){}
        void Report() noexcept {
            if(!requested||reported)return;
            reported=true;
            std::fprintf(stderr,"Daytona drive timeline: %s, rows=%llu (raw evidence; no torque)\n",
                DaytonaTimelineStateName(trace.State()),static_cast<unsigned long long>(trace.Count()));
        }
        ~Sink(){Report();if(file)std::fclose(file);}
    };
    static Sink sink;
    if(selected&&kind=='A')sink.trace.RecordSelectedCabinet(channel,value,source,sec,atto,generation,fresh);
    else sink.trace.Record(kind,channel,value,source,sec,atto);
    if(!sink.trace.Active())sink.Report();
}
inline void RecordDaytonaCameraMarker(std::uint64_t parse,std::int64_t sec,std::int64_t atto) noexcept {
    if(parse&&parse<=std::numeric_limits<unsigned>::max())
        RecordDaytonaTimeline('V',static_cast<unsigned>(parse),0,0,sec,atto);
}
inline void RecordDaytonaDriveLifecycle(DaytonaDriveLifecycle event,std::int64_t sec,std::int64_t atto) noexcept {
    RecordDaytonaTimeline('L',static_cast<unsigned>(event),0,0,sec,atto);
}
inline void RecordDaytonaDriveTransaction(bool write,unsigned address,unsigned data,std::int64_t sec,std::int64_t atto) noexcept {
    struct Sink {
        std::FILE* file;
        DaytonaDriveTransactionTrace trace;
        static std::FILE* Open() noexcept {
            return DaytonaOpenTrace("MODEL2VR_DAYTONA_DRIVE_IO_TRACE");
        }
        Sink():file(Open()),trace(file){}
        ~Sink(){if(file)std::fclose(file);}
    };
    static Sink sink;
    sink.trace.Record(write,address,data,sec,atto);
    RecordDaytonaTimeline(write?'W':'R',address,data,0,sec,atto);
}
// Only the emulation thread writes. Exclusive creation preserves prior traces.
inline void RecordDaytonaBusWrite(unsigned address,unsigned data,std::int64_t sec,std::int64_t atto) noexcept {
    struct Sink {
        std::FILE* file;
        DaytonaDriveBusTrace trace;
        static std::FILE* Open() noexcept {
            return DaytonaOpenTrace("MODEL2VR_DAYTONA_DRIVE_BUS_TRACE");
        }
        Sink():file(Open()),trace(file){}
        ~Sink(){if(file)std::fclose(file);}
    };
    static Sink sink;
    sink.trace.Record(address,data,sec,atto);
    RecordDaytonaDriveTransaction(true,address,data,sec,atto);
}
}
