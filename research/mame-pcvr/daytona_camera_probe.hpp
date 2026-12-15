// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "daytona_native_path.hpp"
#include "daytona_rig_witness.hpp"
#include "model2vr_geometry_source.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
namespace model2vr_mame {
// mame0289 model2_state::lamp_output_w maps output bits 2..7 to
// lamp[0..5]. Daytona VR1..4 lamps are bits 3..6. Read only resolved
// output values (not input ports). One or more lamps may be lit during
// service/attract; they do not identify a valid cockpit or metric scale.
template<class Lamps>
inline int DaytonaCabinetViewLampMask(const Lamps& lamps) noexcept {
    int mask=0;
    for(unsigned i=0;i<4;++i){
        const int value=lamps[i+1];
        if(value!=0&&value!=1)return -1;
        mask|=value<<i;
    }
    return mask;
}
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
    // Native polygon slots survive z sorting; do not infer identity from
    // traversal order or approximate focus. A slot contains the one-based
    // M2CAMERA3 group index, cleared once on native projection.
    std::array<unsigned char,32768> raster_slots_{};
    struct RasterCounts {unsigned retained=0,projected=0,corners=0,positive_z=0;};
    std::array<RasterCounts,64> raster_counts_{};
    enum class RasterState { Idle, Pending, Active, Bypassed, Invalid };
    RasterState raster_state_=RasterState::Idle;
    unsigned raster_size_=0,raster_group_=0;
    int raster_x_=0,raster_y_=0;
    unsigned size_=0,polys_=0,records_=0;
    std::uint64_t parse_=0,eligible_=0,sealed_parse_=0;
    std::int64_t epoch_=1,last_sec_=-1,last_atto_=0,begin_sec_=0,begin_atto_=0;
    const int start_seconds_,sample_parses_;
    bool active_=false,stopped_=false,finished_=false,suspended_=false;
    DaytonaCameraTerminal failure_=DaytonaCameraTerminal::NoRecords;
    std::FILE* file_=nullptr;
    std::uint64_t rig_after_=0,rig_until_=0;
    DaytonaRigClock::time_point rig_expires_{};
    bool rig_done_=false;
    bool RigPending(DaytonaRigClock::time_point now) noexcept {
        if(rig_until_&&(parse_>rig_until_||now>=rig_expires_))rig_until_=0;
        return rig_until_!=0;
    }
    bool Write(const std::string& s) noexcept {
        if(std::fwrite(s.data(),1,s.size(),file_)!=s.size()||std::fflush(file_)!=0){
            stopped_=true;failure_=DaytonaCameraTerminal::WriteFailed;return false;
        }
        return true;
    }
public:
    explicit DaytonaCameraProbe(std::FILE* file=nullptr,int start_seconds=0,int sample_parses=60) noexcept:
        start_seconds_(start_seconds),sample_parses_(sample_parses),file_(file){}
    // This request is set by the actual F12 UI event, not by a synthetic
    // frame or the automatic end-of-timer screenshot. Wait for a new parse.
    bool RequestRigStill(bool configured,DaytonaRigClock::time_point now=DaytonaRigClock::now()) noexcept {
        constexpr std::uint64_t budget=120;
        if(!configured||!file_||finished_||stopped_||suspended_||rig_done_||records_>=600||
           parse_>static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())-budget||
           RigPending(now))return false;
        rig_after_=parse_;rig_until_=parse_+budget;
        rig_expires_=now+std::chrono::seconds(5);
        return true;
    }
    void Invalidate() noexcept {
        active_=false;size_=0;polys_=0;
        raster_state_=RasterState::Idle;raster_size_=0;raster_group_=0;
    }
    // Lifecycle discontinuities discard partial geometry and restart sampling
    // at the first eligible parse. Keep globally increasing IDs and limits.
    // Actual machine exit is terminal, unlike reset or pause.
    bool Finish(DaytonaCameraReport* report=nullptr) noexcept {
        if(finished_)return false;
        finished_=true;rig_until_=0;Invalidate();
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
        rig_until_=0;Invalidate();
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
        const bool regular=(eligible_++%static_cast<unsigned>(sample_parses_))==0;
        active_=regular||(rig_until_&&RigPending(DaytonaRigClock::now()));
    }
    bool Active()const noexcept{return active_;}
    std::uint64_t LastSealedParse()const noexcept{return sealed_parse_;}
    template<class Object,class View,class Center>
    void Capture(const Object& object,unsigned corners,int window,const View& view,
                 const Center& center,const GeometrySource& source) noexcept {
        if(!active_)return;
        if(corners<3||corners>4||window<0||window>255||polys_>=32768||
           !DaytonaGeometrySourceValid(source)){Invalidate();return;}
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
            raster_counts_[size_]={};
            groups_[size_++]=g;
        }
        auto& found=groups_[i];
        found.zmin=std::min(found.zmin,g.zmin);found.zmax=std::max(found.zmax,g.zmax);
        found.xmin=std::min(found.xmin,g.xmin);found.xmax=std::max(found.xmax,g.xmax);
        found.ymin=std::min(found.ymin,g.ymin);found.ymax=std::max(found.ymax,g.ymax);
        ++found.polys;found.corners+=corners;++polys_;
        raster_group_=i+1;
    }
    // Native clip_polygon creates zero or one list slot per source polygon.
    // Broken raster accounting must not invalidate the independent camera TSV.
    void RetainRasterSlot(unsigned slot) noexcept {
        if(!active_||raster_state_==RasterState::Invalid)return;
        if(!raster_group_||slot!=raster_size_||slot>=raster_slots_.size()){
            raster_state_=RasterState::Invalid;return;
        }
        raster_slots_[raster_size_++]=static_cast<unsigned char>(raster_group_);
        ++raster_counts_[raster_group_-1].retained;
        raster_group_=0;
    }
    bool BeginRaster(std::uint64_t id,bool draw,int xoffset,int yoffset,unsigned native_count) noexcept {
        if(!id||id!=sealed_parse_||raster_state_!=RasterState::Pending)return false;
        if(draw&&native_count!=raster_size_){raster_state_=RasterState::Invalid;return false;}
        raster_state_=draw?RasterState::Active:RasterState::Bypassed;
        raster_x_=xoffset;raster_y_=yoffset;return draw;
    }
    bool RasterActive()const noexcept{return raster_state_==RasterState::Active;}
    // Called between actual model2_3d_project and model2_3d_render, while
    // p[0] still holds native z, not the textured renderer's reciprocal.
    template<class Poly> void ProjectedRaster(unsigned slot,const Poly& poly,int window) noexcept {
        if(!RasterActive())return;
        if(slot>=raster_size_||!raster_slots_[slot]||poly.num_vertices<3||poly.num_vertices>8){
            raster_state_=RasterState::Invalid;return;
        }
        const unsigned i=raster_slots_[slot]-1;
        raster_slots_[slot]=0;
        const auto& key=groups_[i];
        const auto& source=poly.model2vr_source;
        if(window!=key.window||source.kind!=key.kind||source.focus_x!=key.fx||source.focus_y!=key.fy||
           !std::equal(key.viewport.begin(),key.viewport.end(),&poly.viewport[0])||
           !std::equal(key.center.begin(),key.center.end(),&poly.center[0])){
            raster_state_=RasterState::Invalid;return;
        }
        bool positive=true;
        for(unsigned j=0;j<poly.num_vertices;++j){
            const auto& v=poly.v[j];
            if(!std::isfinite(v.x)||!std::isfinite(v.y)||!std::isfinite(v.p[0])){
                raster_state_=RasterState::Invalid;return;
            }
            positive=positive&&v.p[0]>0;
        }
        auto& counts=raster_counts_[i];
        ++counts.projected;counts.corners+=poly.num_vertices;
        if(positive)++counts.positive_z;
    }
    // Emit only aggregate metadata, never individual vertices or assets.
    // COMPLETE means all retained slots reached projection exactly once;
    // it does not prove coverage, cockpit identity, stereo or HMD delivery.
    bool FinishRaster(std::FILE* out,std::uint64_t id,std::uint64_t frame,int lamps=-1,
                      bool full_visible=false,DaytonaRigKey* rig=nullptr) noexcept {
        if(rig)*rig={};
        if(!id||id!=sealed_parse_||active_||raster_state_==RasterState::Idle)return false;
        bool complete=RasterActive();
        for(unsigned i=0;i<size_;++i)
            if(raster_counts_[i].retained!=raster_counts_[i].projected)complete=false;
        const auto status=complete?"COMPLETE":raster_state_==RasterState::Bypassed?"BYPASSED":"INVALID";
        raster_state_=RasterState::Idle;
        if(!out)return false;
        const auto parse_id=static_cast<unsigned long long>(id),screen_frame=static_cast<unsigned long long>(frame);
        if(complete)for(unsigned i=0;i<size_;++i){
            const auto& key=groups_[i];const auto& count=raster_counts_[i];
            // Native raster origin with CRTC offsets, not a physical pose.
            if(std::fprintf(out,"DaytonaVR camera raster: parse=%llu frame=%llu group=%u preclip=%u retained=%u projected=%u corners=%u positive_z=%u origin=%lld,%lld\n",
                parse_id,screen_frame,i+1,key.polys,count.retained,count.projected,count.corners,count.positive_z,
                static_cast<long long>(raster_x_)+key.center[0],384LL-key.center[1]+raster_y_)<0)return false;
        }
        if(std::fprintf(out,"DaytonaVR camera raster end: parse=%llu frame=%llu status=%s groups=%u\n",
            parse_id,screen_frame,status,complete?size_:0)<0)return false;
        if(complete&&lamps>=0&&lamps<=15&&
            std::fprintf(out,"DaytonaVR cabinet lamps: epoch=%lld parse=%llu frame=%llu vr_mask=%d cockpit=UNVERIFIED\n",
                static_cast<long long>(epoch_),parse_id,screen_frame,lamps)<0)return false;
        if(rig&&complete&&full_visible&&rig_until_&&id>rig_after_&&RigPending(DaytonaRigClock::now())){
            bool has_forward_object=false;
            for(unsigned i=0;i<size_;++i)
                has_forward_object=has_forward_object||(groups_[i].kind==GeometryKind::Object&&
                    raster_counts_[i].positive_z&&groups_[i].fx!=0&&groups_[i].fy!=0);
            if(has_forward_object){
                *rig={epoch_,last_sec_,last_atto_,id,frame,size_,lamps>=0&&lamps<=15?lamps:-1};
                rig_done_=true;rig_until_=0;
            }
        }
        return true;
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
            if(!s||!Write(s.str())){Invalidate();stopped_=true;failure_=DaytonaCameraTerminal::WriteFailed;return false;}
            active_=false;
            if(raster_state_!=RasterState::Invalid)raster_state_=RasterState::Pending;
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
inline void RequestDaytonaRigStill() noexcept {
    const auto* path=DaytonaPathEnv(DaytonaRigStillEnv);
    const auto* profile=DaytonaPathEnv("DAYTONAVR_PROFILE");
    const auto* menu=DaytonaPathEnv("DAYTONAVR_MENU_ONLY");
    if(path&&*path&&!(profile&&*profile)&&!(menu&&*menu)&&DaytonaCameraObservations().RequestRigStill(true))
        std::fprintf(stderr,"DaytonaVR rig still request: waiting for next complete native frame.\n");
}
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
