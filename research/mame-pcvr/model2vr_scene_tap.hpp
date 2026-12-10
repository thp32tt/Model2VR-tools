// SPDX-License-Identifier: GPL-2.0-or-later
// Independent opt-in local diagnostic scene tap for MAME 0.289.
#pragma once
#include "model2vr_geometry_source.hpp"
#include "model2vr_material.hpp"
#include "daytona_scene_mailbox.hpp"
#include "daytona_preclip_stage.hpp"
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
namespace model2vr_mame {
// MAME's screen_update may receive a partial clip. The XR renderer
// consumes a complete tile layer, not a cropped dirty rectangle.
template<class Rect> bool DaytonaFullVisibleClip(const Rect& clip,const Rect& visible) noexcept {
    return visible.left()>=0&&visible.top()>=0&&
        visible.right()>=visible.left()&&visible.bottom()>=visible.top()&&
        visible.right()<512&&visible.bottom()<512&&
        clip.left()==visible.left()&&clip.top()==visible.top()&&
        clip.right()==visible.right()&&clip.bottom()==visible.bottom();
}
// Observe the actual screen_update cadence without assuming that a partial
// update can be reconstructed. Counts are callbacks, not unique frames.
struct DaytonaClipCounts {
    unsigned full=0,partial=0,invalid=0,published=0;
    // Callback counts, not unique parses or frames. In desktop-only capture,
    // a complete parse can be observed without any active XR subscriber.
    std::array<unsigned,6> geometry{};
    std::uint64_t first_frame=0,last_frame=0;
    unsigned Total()const noexcept{return full+partial+invalid;}
};
class DaytonaClipCadence {
    DaytonaClipCounts current_{};
    unsigned reports_=0,details_=0;
public:
    // Keep enough raw dirty rectangles to establish actual coverage/order
    // without reconstructing partial frames or flooding the capture log.
    template<class Rect> bool Detail(const Rect& clip,const Rect& visible) noexcept {
        if(details_>=512||DaytonaFullVisibleClip(clip,visible))return false;
        ++details_;return true;
    }
    template<class Rect> bool Observe(std::uint64_t frame,const Rect& clip,
        const Rect& visible,bool published,DaytonaClipCounts& report,
        DaytonaGeometryOutcome geometry=DaytonaGeometryOutcome::NoParse) noexcept {
        if(reports_>=1024)return false;
        if(!current_.Total())current_.first_frame=frame;
        current_.last_frame=frame;
        if(DaytonaFullVisibleClip(clip,visible))++current_.full;
        else if(DaytonaFullVisibleClip(visible,visible)&&
            clip.left()>=visible.left()&&clip.top()>=visible.top()&&
            clip.right()<=visible.right()&&clip.bottom()<=visible.bottom()&&
            clip.right()>=clip.left()&&clip.bottom()>=clip.top())++current_.partial;
        else ++current_.invalid;
        if(published)++current_.published;
        const auto index=static_cast<unsigned>(geometry);
        if(index<current_.geometry.size())++current_.geometry[index];
        if(current_.Total()!=120)return false;
        report=current_;current_={};++reports_;return true;
    }
};
template<class Rect> void RecordDaytonaClipCadence(std::uint64_t frame,const Rect& clip,
    const Rect& visible,bool published,
    DaytonaGeometryOutcome geometry=DaytonaGeometryOutcome::NoParse) noexcept {
    // The existing capture launcher sets CAMERA_TRACE and collects stderr.
    // No new file, no trace during ordinary desktop/VR operation.
    static const bool enabled=[](){
        const auto* p=std::getenv("MODEL2VR_DAYTONA_CAMERA_TRACE");return p&&*p;
    }();
    if(!enabled)return;
    static thread_local DaytonaClipCadence cadence;
    DaytonaClipCounts report;
    if(cadence.Detail(clip,visible))
        std::fprintf(stderr,"DaytonaVR clip detail: frame=%llu clip=%d,%d,%d,%d visible=%d,%d,%d,%d published=%u\n",
            static_cast<unsigned long long>(frame),int(clip.left()),int(clip.top()),int(clip.right()),int(clip.bottom()),
            int(visible.left()),int(visible.top()),int(visible.right()),int(visible.bottom()),unsigned(published));
    if(cadence.Observe(frame,clip,visible,published,report,geometry)){
        std::fprintf(stderr,"DaytonaVR clip cadence: first=%llu last=%llu full=%u partial=%u invalid=%u published=%u\n",
            static_cast<unsigned long long>(report.first_frame),
            static_cast<unsigned long long>(report.last_frame),
            report.full,report.partial,report.invalid,report.published);
        std::fprintf(stderr,"DaytonaVR geometry cadence: first=%llu last=%llu no_parse=%u incomplete=%u no_admission=%u epoch_mismatch=%u ready=%u expired=%u\n",
            static_cast<unsigned long long>(report.first_frame),static_cast<unsigned long long>(report.last_frame),
            report.geometry[0],report.geometry[1],report.geometry[2],report.geometry[3],report.geometry[4],report.geometry[5]);
    }
}
// Same-launch metadata join for successfully written camera probes only.
// The consumed geometry ticket makes this at most one link per sample;
// the camera producer's existing 600-record cap bounds output.
inline bool WriteDaytonaCameraScreenLink(std::FILE* file,const DaytonaGeometryAdmission& admission,
    std::uint64_t frame,std::int64_t sec,std::int64_t atto,bool full,bool published,bool forwarded) noexcept {
    if(!file||!admission.camera_parse)return false;
    return std::fprintf(file,"DaytonaVR camera screen: parse=%llu frame=%llu sec=%lld atto=%lld geometry=%u full=%u published=%u forwarded=%u\n",
        static_cast<unsigned long long>(admission.camera_parse),static_cast<unsigned long long>(frame),
        static_cast<long long>(sec),static_cast<long long>(atto),unsigned(admission.outcome),
        unsigned(full),unsigned(published),unsigned(forwarded))>=0;
}
enum class DaytonaCameraRetireReason { NewParse, ResetOrLoad, PauseBoundary, Exit };
inline bool WriteDaytonaCameraRetirement(std::FILE* file,std::uint64_t id,
    DaytonaCameraRetireReason reason,std::int64_t sec,std::int64_t atto) noexcept {
    if(!file||!id)return false;
    const char* why=nullptr;
    switch(reason){
    case DaytonaCameraRetireReason::NewParse: why="new_parse";break;
    case DaytonaCameraRetireReason::ResetOrLoad: why="reset_or_load";break;
    case DaytonaCameraRetireReason::PauseBoundary: why="pause_boundary";break;
    case DaytonaCameraRetireReason::Exit: why="exit";break;
    }
    if(!why)return false;
    return std::fprintf(file,"DaytonaVR camera retire: parse=%llu sec=%lld atto=%lld reason=%s\n",
        static_cast<unsigned long long>(id),static_cast<long long>(sec),static_cast<long long>(atto),why)>=0;
}
// The clock callback is lazy: no time sampling or output in ordinary operation
// without a pending successfully written camera record. Retire before mutation.
template<class Time> void RetireDaytonaGeometry(DaytonaGeometryTicket& ticket,
    DaytonaCameraRetireReason reason,Time&& now) noexcept {
    const auto id=ticket.RetireCameraParse();
    if(id){const auto t=now();WriteDaytonaCameraRetirement(stderr,id,reason,t.seconds(),t.attoseconds());}
}
class SceneFrame {
public:
    using Clock=std::chrono::steady_clock;
    using StagingCheck=bool (*)(std::uint64_t);
    SceneFrame(std::uint64_t frame,int cx,int cy,int l,int t,int r,int b,bool enabled=true,bool daytona_live=false,
        std::optional<std::uint64_t> admitted_epoch=std::nullopt,
        Clock::time_point geometry_expires=Clock::time_point::max(),
        StagingCheck staging_check=nullptr,DaytonaPublicationTicket parse_publication={}) noexcept
        :geometry_expires_(geometry_expires),staging_check_(staging_check),
         left_(l),top_(t),right_(r),bottom_(b) {
        if(!enabled)return;
        if(daytona_live)try {
            // Production caller binds the completed parse's already checked token.
            // Never relabel it with a newer subscriber between admission and construction.
            live_epoch_=admitted_epoch?*admitted_epoch:DaytonaScenes().ProducerEpoch();
            publication_=parse_publication.owner?parse_publication:DaytonaScenes().BeginPublication(live_epoch_);
            if(publication_.epoch==live_epoch_&&DaytonaScenes().PublicationCurrent(publication_)&&
               Clock::now()<geometry_expires_) {
                live_=std::make_unique<LiveScene>();
                live_->frame=frame;live_->crtc={cx,cy};live_->clip={l,t,r,b};
            }
        }catch(...){live_.reset();}
        const char* path=std::getenv("MODEL2VR_MAME_SCENE_TRACE");
        if(!path||!*path||attempts_>=4)return;
        ++attempts_;
        try {
            path_=path;
            rows_=std::make_unique<std::ostringstream>();
            rows_->imbue(std::locale::classic());
            *rows_<<std::setprecision(std::numeric_limits<float>::max_digits10);
            *rows_<<"M2SCENE2\tBEGIN\t"<<frame<<'\t'<<cx<<'\t'<<cy
                  <<'\t'<<l<<'\t'<<t<<'\t'<<r<<'\t'<<b<<'\n';
        }catch(...){rows_.reset();}
    }
    SceneFrame(const SceneFrame&)=delete;
    bool UsePreclip(DaytonaPreclipStage& stage) noexcept {
        // The real render_polygons boundary consumes this parse, even if
        // the subscriber was lost/busy or the scene was already rejected.
        // A diagnostic-only/disabled frame must not leave it sealed for a
        // later screen-update to pair with a different resource snapshot.
        RefreshLive();
        if(!live_){stage.Invalidate();return false;}
        if(live_preclip_){stage.Invalidate();return false;}
        live_preclip_=stage.Transfer(live_epoch_,live_->polygons);
        return live_preclip_;
    }
    void Materials(const std::uint16_t* palette,const std::uint16_t* colors,const std::uint8_t* luma,
        const std::uint8_t* gamma,const std::uint32_t* sheet0,std::size_t bytes0,
        const std::uint32_t* sheet1,std::size_t bytes1) noexcept {
        // A second material snapshot cannot be paired with geometry/planes
        // captured against the first. Treat it exactly like a duplicate plane.
        if(CaptureActive()&&(!material_.empty()||
            !CaptureMaterialWith(material_,palette,colors,luma,gamma,sheet0,bytes0,sheet1,bytes1,
                [this](){return CaptureActive();})))Invalidate();
    }
    template<class Bitmap>
    void Plane(const Bitmap& bitmap,bool foreground) noexcept {
        if(!CaptureActive())return;
        if(left_<0||top_<0||right_<left_||bottom_<top_||
           right_>=bitmap.width()||bottom_>=bitmap.height()||
           right_-left_>=512||bottom_-top_>=512){Invalidate();return;}
        try{
            auto& bytes=foreground?foreground_:background_;
            if(!bytes.empty()){Invalidate();return;}
            bytes.reserve(std::size_t(right_-left_+1)*std::size_t(bottom_-top_+1)*4);
            for(int y=top_;y<=bottom_;++y){
                if((y-top_)%16==0&&!CaptureActive())return;
                for(int x=left_;x<=right_;++x){
                    const std::uint32_t pixel=bitmap.pix(y,x);
                    bytes.push_back(std::uint8_t(pixel>>16));
                    bytes.push_back(std::uint8_t(pixel>>8));
                    bytes.push_back(std::uint8_t(pixel));
                    bytes.push_back((!foreground||pixel!=0)?255:0);
                }
            }
            RefreshLive();
        }catch(...){Invalidate();}
    }
    template<class Polygon>
    void PolygonBeforeProjection(const Polygon& p,int bucket,int window) noexcept {
        // A transferred preclip scene already owns complete geometry. The
        // subsequent clipped traversal is only an optional diagnostic.
        if(count_%64==0)RefreshLive();
        if(!Active()||(live_preclip_&&!rows_))return;
        if(count_>=32768u||p.num_vertices<3u||p.num_vertices>8u){InvalidatePolygon();return;}
        // The diagnostic and clipped-live paths describe the same traversal.
        // Validate before emitting any row, including trace-only captures.
        // A bad diagnostic may not revoke independently sealed preclip data.
        bool valid=bucket>=0&&bucket<=65535&&window>=0&&window<=255&&
            static_cast<unsigned>(p.luma)<=255&&
            DaytonaWindowDataValid(p.viewport,p.center)&&
            DaytonaGeometrySourceValid(p.model2vr_source);
        for(unsigned i=0;i<4;++i)
            valid=valid&&static_cast<unsigned>(p.texheader[i])<=65535;
        for(unsigned i=0;i<p.num_vertices;++i){
            const auto& v=p.v[i];
            for(float value:{v.x,v.y,v.p[0],v.p[1],v.p[2]})
                valid=valid&&std::isfinite(value)&&std::abs(value)<=1e12f;
        }
        if(count_)
            valid=valid&&(window<last_window_||(window==last_window_&&bucket>=last_bucket_));
        if(!valid){InvalidatePolygon();return;}
        last_window_=window;last_bucket_=bucket;
        try{
            if(live_&&!live_preclip_){
                LivePolygon poly;
                poly.bucket=bucket;poly.window=window;poly.lod=p.texlod;poly.luma=p.luma;
                poly.corners=p.num_vertices;poly.source=p.model2vr_source;
                for(unsigned i=0;i<4;++i){poly.texture[i]=p.texheader[i];poly.viewport[i]=p.viewport[i];}
                for(unsigned i=0;i<2;++i)poly.center[i]=p.center[i];
                for(unsigned i=0;i<p.num_vertices;++i){
                    const auto& v=p.v[i];poly.vertices[i]={v.x,v.y,v.p[0],v.p[1],v.p[2]};
                }
                live_->polygons.push_back(poly);
            }
            if(!rows_){++count_;return;}
            *rows_<<"P\t"<<count_<<'\t'<<bucket<<'\t'<<window<<'\t'
                  <<unsigned(p.num_vertices)<<'\t'<<unsigned(p.luma)<<'\t'<<p.texlod;
            for(auto word:p.texheader)*rows_<<'\t'<<unsigned(word);
            for(auto edge:p.viewport)*rows_<<'\t'<<int(edge);
            for(auto center:p.center)*rows_<<'\t'<<int(center);
            *rows_<<'\n';
            const auto& source=p.model2vr_source;
            *rows_<<"G\t"<<count_<<'\t'<<unsigned(source.kind)
                  <<'\t'<<source.focus_x<<'\t'<<source.focus_y;
            for(float x:source.matrix)*rows_<<'\t'<<x;
            *rows_<<'\n';
            for(unsigned j=0;j<p.num_vertices;++j){
                const auto& v=p.v[j];
                *rows_<<"V\t"<<count_<<'\t'<<j<<'\t'<<v.x<<'\t'<<v.y
                      <<'\t'<<v.p[0]<<'\t'<<v.p[1]<<'\t'<<v.p[2]<<'\n';
            }
            if(!*rows_)InvalidatePolygon();else ++count_;
        }catch(...){InvalidatePolygon();}
    }
    bool Finish(Clock::time_point completed=Clock::time_point::min(),
        Clock::time_point geometry_expires=Clock::time_point::max()) noexcept {
        if(!CaptureActive())return false;
        // Finish is terminal even for incomplete frames: later calls cannot
        // fill missing buffers or revive a rejected frame.
        if((!count_&&(!live_||live_->polygons.empty()))||
           background_.empty()!=foreground_.empty()||
           (!background_.empty()&&(background_.size()!=foreground_.size()||material_.empty()))){
            Invalidate();return false;
        }
        // The real screen-update caller supplies its completion timestamp.
        // Diagnostic rejection/capping must not discard that deadline.
        // Keep implicit trace-only/fixture callers compatible, but never
        // let a supplied future timestamp extend the source lease.
        const auto now=Clock::now();
        const bool explicit_completion=completed!=Clock::time_point::min();
        const auto screen_expires=live_&&(explicit_completion||(rows_&&count_))?
            (explicit_completion?std::min(completed,now):now)+std::chrono::milliseconds(100):
            Clock::time_point::max();
        // The geometry parse may precede this callback (or its slow
        // diagnostics). Never renew its original lease at screen completion.
        const auto source_expires=std::min({screen_expires,geometry_expires,geometry_expires_});
        if(rows_&&count_)try{
            // M records follow all polygon rows; the final END publishes
            // geometry and material together. Legacy geometry-only remains V2.
            static constexpr char hex[]="0123456789abcdef";
            auto write_blocks=[&](char type,const std::vector<std::uint8_t>& bytes){
                for(std::size_t i=0;i<bytes.size();i+=256){
                    char line[512];
                    const std::size_t count=bytes.size()-i<256?bytes.size()-i:256;
                    for(std::size_t j=0;j<count;++j){
                        const auto v=bytes[i+j];line[j*2]=hex[v>>4];line[j*2+1]=hex[v&15];
                    }
                    *rows_<<type<<'\t'<<i<<'\t';rows_->write(line,count*2);*rows_<<'\n';
                }
            };
            write_blocks('M',material_);
            write_blocks('B',background_);
            write_blocks('F',foreground_);
            *rows_<<"M2SCENE2\tEND\t"<<count_;
            if(!material_.empty())*rows_<<'\t'<<material_.size();
            if(!background_.empty())*rows_<<'\t'<<background_.size();
            *rows_<<'\n';
            if(*rows_){
                std::ofstream output(path_,std::ios::binary|std::ios::app);
                if(output)output<<rows_->str();
            }
        }catch(...){}
        rows_.reset();
        RefreshLive();
        if(live_)try{
            live_->material=std::move(material_);
            live_->background=std::move(background_);
            live_->foreground=std::move(foreground_);
            return DaytonaScenes().PublishCaptured(publication_,std::move(live_),source_expires,[]() noexcept{return true;});
        }catch(...){live_.reset();}
        return false;
    }
private:
    bool Active()const noexcept{return bool(rows_)||bool(live_);}
    // Revocation affects live staging only; an explicitly requested offline
    // trace can still complete. No callback executes under the mailbox lock.
    void RefreshLive() noexcept {
        if(!live_)return;
        try{
            if(Clock::now()<geometry_expires_&&DaytonaScenes().PublicationCurrent(publication_)&&
               (!staging_check_||staging_check_(live_epoch_))&&
               DaytonaScenes().PublicationCurrent(publication_)&&Clock::now()<geometry_expires_)return;
        }catch(...){}
        live_.reset();
    }
    bool CaptureActive() noexcept {RefreshLive();return Active();}
    void Invalidate()noexcept{rows_.reset();live_.reset();}
    void InvalidatePolygon()noexcept{rows_.reset();if(!live_preclip_)live_.reset();}
    Clock::time_point geometry_expires_;
    StagingCheck staging_check_;
    DaytonaPublicationTicket publication_{};
    std::uint64_t live_epoch_=0;
    bool live_preclip_=false;
    std::unique_ptr<LiveScene> live_;
    inline static thread_local unsigned attempts_=0;
    unsigned count_=0;
    int last_window_=0,last_bucket_=0;
    std::string path_;
    std::vector<std::uint8_t> material_,background_,foreground_;
    int left_,top_,right_,bottom_;
    std::unique_ptr<std::ostringstream> rows_;
};
}
