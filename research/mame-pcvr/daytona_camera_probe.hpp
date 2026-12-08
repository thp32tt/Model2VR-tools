// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "daytona_native_path.hpp"
#include "model2vr_geometry_source.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
namespace model2vr_mame {
// Strict bounded decimal option parser; malformed settings disable the
// optional diagnostic rather than silently changing its sampling window.
inline int DaytonaCameraOption(const char* value,int fallback,int min,int max) noexcept {
    if(!value||!*value)return fallback;
    int n=0;
    for(;*value;++value){
        if(*value<'0'||*value>'9')return -1;
        const int digit=*value-'0';
        if(n>max/10||(n==max/10&&digit>max%10))return -1;
        n=n*10+digit;
    }
    return n>=min?n:-1;
}
enum class DaytonaCameraTerminal { InvalidOptions, OpenFailed, NoRecords, SealedPrefix, RecordLimit, CounterLimit, WriteFailed };
struct DaytonaCameraReport {
    DaytonaCameraTerminal status=DaytonaCameraTerminal::NoRecords;
    unsigned records=0;
    std::uint64_t last_parse=0;
};
inline const char* DaytonaCameraTerminalLabel(DaytonaCameraTerminal s) noexcept {
    switch(s){
    case DaytonaCameraTerminal::InvalidOptions:return "INVALID_OPTIONS";
    case DaytonaCameraTerminal::OpenFailed:return "OPEN_FAILED";
    case DaytonaCameraTerminal::NoRecords:return "NO_RECORDS";
    case DaytonaCameraTerminal::SealedPrefix:return "SEALED_PREFIX";
    case DaytonaCameraTerminal::RecordLimit:return "RECORD_LIMIT";
    case DaytonaCameraTerminal::CounterLimit:return "COUNTER_LIMIT";
    case DaytonaCameraTerminal::WriteFailed:return "WRITE_FAILED";
    }
    return "UNKNOWN";
}
// Independent, metadata-only observations of completed native geometry parses.
// Aggregate native x/y/z bounds only; no ROM bytes, textures, individual
// vertices, camera classification or metric inference.
class DaytonaCameraProbe {
    struct Group {
        int window=0;
        std::array<int,4> viewport{};
        std::array<int,2> center{};
        GeometryKind kind=GeometryKind::Unknown;
        float fx=0,fy=0,zmin=0,zmax=0,xmin=0,xmax=0,ymin=0,ymax=0;
        unsigned polys=0,corners=0;
        bool Matches(const Group& g)const noexcept {
            return window==g.window&&viewport==g.viewport&&center==g.center&&
                   kind==g.kind&&fx==g.fx&&fy==g.fy;
        }
    };
    std::array<Group,64> groups_{};
    unsigned size_=0,polys_=0,records_=0;
    std::uint64_t parse_=0,eligible_=0,sealed_parse_=0;
    std::int64_t epoch_=1,last_sec_=-1,last_atto_=0,begin_sec_=0,begin_atto_=0;
    const int start_seconds_,sample_parses_;
    bool active_=false,stopped_=false,finished_=false,suspended_=false;
    DaytonaCameraTerminal failure_=DaytonaCameraTerminal::NoRecords;
    std::FILE* file_=nullptr;
    bool Write(const std::string& s) noexcept {
        if(std::fwrite(s.data(),1,s.size(),file_)!=s.size()||std::fflush(file_)!=0){
            stopped_=true;failure_=DaytonaCameraTerminal::WriteFailed;return false;
        }
        return true;
    }
public:
    explicit DaytonaCameraProbe(std::FILE* file=nullptr,int start_seconds=0,int sample_parses=60) noexcept:
        start_seconds_(start_seconds),sample_parses_(sample_parses),file_(file){}
    void Invalidate() noexcept {active_=false;size_=0;polys_=0;}
    // Lifecycle discontinuities discard partial geometry and restart sampling
    // at the first eligible parse. Keep globally increasing IDs and limits.
    // Actual machine exit is terminal, unlike reset or pause.
    bool Finish(DaytonaCameraReport* report=nullptr) noexcept {
        if(finished_)return false;
        finished_=true;Invalidate();
        if(report){
            report->records=records_;report->last_parse=sealed_parse_;
            report->status=start_seconds_<0||start_seconds_>86400||sample_parses_<1||sample_parses_>60?
                DaytonaCameraTerminal::InvalidOptions:
                !file_?DaytonaCameraTerminal::OpenFailed:
                stopped_?failure_:
                records_>=600?DaytonaCameraTerminal::RecordLimit:
                records_?DaytonaCameraTerminal::SealedPrefix:DaytonaCameraTerminal::NoRecords;
        }
        stopped_=true;return true;
    }
    void ResetSampling() noexcept {
        Invalidate();
        if(stopped_)return;
        eligible_=0;last_sec_=-1;last_atto_=0;
        if(epoch_==std::numeric_limits<std::int64_t>::max()){
            stopped_=true;failure_=DaytonaCameraTerminal::CounterLimit;
        }
        else ++epoch_;
    }
    // Paused MAME redraws or debugger-driven geometry are not active
    // calibration observations. Preserve the pause across reset/postload;
    // only the real resume callback starts another sampling epoch.
    void SetSuspended(bool suspended) noexcept {
        if(stopped_||suspended_==suspended)return;
        suspended_=suspended;ResetSampling();
    }
    void Begin(std::int64_t sec=0,std::int64_t atto=0) noexcept {
        Invalidate();
        if(!file_||stopped_||suspended_||records_>=600||start_seconds_<0||start_seconds_>86400||
            sample_parses_<1||sample_parses_>60||sec<0||atto<0||atto>=1000000000000000000LL)return;
        if(parse_>=static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())){
            stopped_=true;failure_=DaytonaCameraTerminal::CounterLimit;return;
        }
        ++parse_;
        if(sec<start_seconds_)return;
        // Capture the native parse start independently from its completion.
        // A clock rewind within a parse must never create a linked marker.
        begin_sec_=sec;begin_atto_=atto;
        // An obsolete parse is not an eligible sampling opportunity.
        // It must not shift the cadence of subsequent valid observations.
        // Preserve the global parse ID, and open a new time epoch only
        // through the actual reset/pause lifecycle.
        if(sec<last_sec_||(sec==last_sec_&&atto<last_atto_))return;
        active_=(eligible_++%static_cast<unsigned>(sample_parses_))==0;
    }
    bool Active()const noexcept{return active_;}
    std::uint64_t LastSealedParse()const noexcept{return sealed_parse_;}
    template<class Object,class View,class Center>
    void Capture(const Object& object,unsigned corners,int window,const View& view,
                 const Center& center,const GeometrySource& source) noexcept {
        if(!active_)return;
        if(corners<3||corners>4||window<0||window>255||polys_>=32768||
           static_cast<unsigned>(source.kind)>static_cast<unsigned>(GeometryKind::Direct)||
           !std::isfinite(source.focus_x)||!std::isfinite(source.focus_y)){Invalidate();return;}
        // Match the packaged reader's signed 12-bit Window Data contract
        // before narrowing or sealing. One unrepresentable group must
        // discard only this parse, never poison the earlier capture.
        // Inverted/degenerate but representable windows remain evidence.
        if(!DaytonaWindowDataValid(view,center)){Invalidate();return;}
        Group g;g.window=window;g.kind=source.kind;g.fx=source.focus_x;g.fy=source.focus_y;
        for(unsigned i=0;i<4;++i)g.viewport[i]=view[i];
        for(unsigned i=0;i<2;++i)g.center[i]=center[i];
        for(unsigned i=0;i<corners;++i){
            // Identical coordinate fields to the preclip producer. x/y
            // remain focus-scaled; p[0] is original source depth, not UV.
            const float x=object.v[i].x,y=object.v[i].y,z=object.v[i].p[0];
            if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(z)){Invalidate();return;}
            if(i==0){g.xmin=g.xmax=x;g.ymin=g.ymax=y;g.zmin=g.zmax=z;}
            else{
                g.xmin=std::min(g.xmin,x);g.xmax=std::max(g.xmax,x);
                g.ymin=std::min(g.ymin,y);g.ymax=std::max(g.ymax,y);
                g.zmin=std::min(g.zmin,z);g.zmax=std::max(g.zmax,z);
            }
        }
        unsigned i=0;
        while(i<size_&&!groups_[i].Matches(g))++i;
        if(i==size_){
            if(size_==groups_.size()){Invalidate();return;}
            groups_[size_++]=g;
        }
        auto& found=groups_[i];
        found.zmin=std::min(found.zmin,g.zmin);found.zmax=std::max(found.zmax,g.zmax);
        found.xmin=std::min(found.xmin,g.xmin);found.xmax=std::max(found.xmax,g.xmax);
        found.ymin=std::min(found.ymin,g.ymin);found.ymax=std::max(found.ymax,g.ymax);
        ++found.polys;found.corners+=corners;++polys_;
    }
    bool Seal(bool complete,std::int64_t sec,std::int64_t atto) noexcept {
        if(!active_||!complete||!size_||sec<start_seconds_||atto<0||atto>=1000000000000000000LL||
           sec<begin_sec_||(sec==begin_sec_&&atto<begin_atto_)||
           sec<last_sec_||(sec==last_sec_&&atto<last_atto_)){
            Invalidate();return false;
        }
        try{
            std::ostringstream s;s.imbue(std::locale::classic());
            s<<std::setprecision(std::numeric_limits<float>::max_digits10);
            if(!records_)s<<"M2CAMERA3\tdaytona\n";
            s<<"BEGIN\t"<<parse_<<'\t'<<sec<<'\t'<<atto<<'\t'<<size_<<'\t'<<polys_<<'\t'<<epoch_<<'\n';
            for(unsigned i=0;i<size_;++i){
                const auto& g=groups_[i];
                s<<"G\t"<<g.window;
                for(int v:g.viewport)s<<'\t'<<v;
                for(int v:g.center)s<<'\t'<<v;
                s<<'\t'<<unsigned(g.kind)<<'\t'<<g.fx<<'\t'<<g.fy<<'\t'
                 <<g.polys<<'\t'<<g.corners<<'\t'<<g.zmin<<'\t'<<g.zmax
                 <<'\t'<<g.xmin<<'\t'<<g.xmax<<'\t'<<g.ymin<<'\t'<<g.ymax<<'\n';
            }
            s<<"END\t"<<parse_<<'\n';
            Invalidate();
            if(!s||!Write(s.str())){stopped_=true;failure_=DaytonaCameraTerminal::WriteFailed;return false;}
            ++records_;sealed_parse_=parse_;last_sec_=sec;last_atto_=atto;return true;
        }catch(...){Invalidate();stopped_=true;failure_=DaytonaCameraTerminal::WriteFailed;return false;}
    }
};
struct DaytonaCameraSink {
    const bool requested;
    const int start,sample;
    std::FILE* file;
    DaytonaCameraProbe probe;
    static bool Requested() noexcept {
        const auto* path=DaytonaPathEnv("MODEL2VR_DAYTONA_CAMERA_TRACE");
        return path&&*path;
    }
    DaytonaCameraSink():requested(Requested()),
        start(DaytonaCameraOption(std::getenv("MODEL2VR_DAYTONA_CAMERA_START_SECONDS"),0,0,86400)),
        sample(DaytonaCameraOption(std::getenv("MODEL2VR_DAYTONA_CAMERA_SAMPLE_PARSES"),60,1,60)),
        file(requested&&start>=0&&sample>=1?DaytonaOpenTrace("MODEL2VR_DAYTONA_CAMERA_TRACE"):nullptr),
        probe(file,start,sample){}
    ~DaytonaCameraSink(){if(file)std::fclose(file);}
};
inline DaytonaCameraSink& DaytonaCameraCaptureSink(){
    static DaytonaCameraSink sink;return sink;
}
inline DaytonaCameraProbe& DaytonaCameraObservations(){return DaytonaCameraCaptureSink().probe;}
// Called only by actual machine exit. Report flushed complete records,
// not a complete race, calibrated camera, or delivered stereo frames.
inline void FinishDaytonaCameraObservations() noexcept {
    auto& sink=DaytonaCameraCaptureSink();
    DaytonaCameraReport report;
    if(sink.probe.Finish(&report)&&sink.requested)
        std::fprintf(stderr,"DaytonaVR camera probe terminal: status=%s records=%u last_parse=%llu; metadata only; HMD UNTESTED\n",
            DaytonaCameraTerminalLabel(report.status),report.records,static_cast<unsigned long long>(report.last_parse));
}
}
