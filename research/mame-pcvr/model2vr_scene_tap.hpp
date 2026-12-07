// SPDX-License-Identifier: GPL-2.0-or-later
// Independent opt-in local diagnostic scene tap for MAME 0.289.
#pragma once
#include "model2vr_geometry_source.hpp"
#include "model2vr_material.hpp"
#include "daytona_scene_mailbox.hpp"
#include "daytona_preclip_stage.hpp"
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <memory>
#include <sstream>
#include <string>
namespace model2vr_mame {
class SceneFrame {
public:
    SceneFrame(std::uint64_t frame,int cx,int cy,int l,int t,int r,int b,bool enabled=true,bool daytona_live=false) noexcept
        :left_(l),top_(t),right_(r),bottom_(b) {
        if(!enabled)return;
        if(daytona_live)try {
            live_epoch_=DaytonaScenes().ProducerEpoch();
            if(live_epoch_) {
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
        if(!live_||live_preclip_)return false;
        live_preclip_=stage.Transfer(live_epoch_,live_->polygons);
        return live_preclip_;
    }
    void Materials(const std::uint16_t* palette,const std::uint16_t* colors,const std::uint8_t* luma,
        const std::uint8_t* gamma,const std::uint32_t* sheet0,std::size_t bytes0,
        const std::uint32_t* sheet1,std::size_t bytes1) noexcept {
        // A second material snapshot cannot be paired with geometry/planes
        // captured against the first. Treat it exactly like a duplicate plane.
        if(Active()&&(!material_.empty()||
            !CaptureMaterial(material_,palette,colors,luma,gamma,sheet0,bytes0,sheet1,bytes1)))Invalidate();
    }
    template<class Bitmap>
    void Plane(const Bitmap& bitmap,bool foreground) noexcept {
        if(!Active())return;
        if(left_<0||top_<0||right_<left_||bottom_<top_||
           right_>=bitmap.width()||bottom_>=bitmap.height()||
           right_-left_>=512||bottom_-top_>=512){Invalidate();return;}
        try{
            auto& bytes=foreground?foreground_:background_;
            if(!bytes.empty()){Invalidate();return;}
            bytes.reserve(std::size_t(right_-left_+1)*std::size_t(bottom_-top_+1)*4);
            for(int y=top_;y<=bottom_;++y)for(int x=left_;x<=right_;++x){
                const std::uint32_t pixel=bitmap.pix(y,x);
                bytes.push_back(std::uint8_t(pixel>>16));
                bytes.push_back(std::uint8_t(pixel>>8));
                bytes.push_back(std::uint8_t(pixel));
                bytes.push_back((!foreground||pixel!=0)?255:0);
            }
        }catch(...){Invalidate();}
    }
    template<class Polygon>
    void PolygonBeforeProjection(const Polygon& p,int bucket,int window) noexcept {
        // A transferred preclip scene already owns complete geometry. The
        // subsequent clipped traversal is only an optional diagnostic.
        if(!Active()||(live_preclip_&&!rows_))return;
        if(count_>=32768u||p.num_vertices<3u||p.num_vertices>8u){InvalidatePolygon();return;}
        for(unsigned j=0;j<p.num_vertices;++j){
            const auto& v=p.v[j];
            if(!std::isfinite(v.x)||!std::isfinite(v.y)||!std::isfinite(v.p[0])||
               !std::isfinite(v.p[1])||!std::isfinite(v.p[2])){InvalidatePolygon();return;}
        }
        try{
            if(live_&&!live_preclip_){
                // Match the native bridge contract before publishing into
                // the source mailbox. A malformed clipped fallback must
                // not evict the previous complete scene merely to be
                // rejected later by the DLL. Keep the desktop and optional
                // diagnostic traversal independent.
                bool valid=bucket>=0&&bucket<=65535&&window>=0&&window<=255&&
                    static_cast<unsigned>(p.luma)<=255&&
                    DaytonaWindowDataValid(p.viewport,p.center)&&
                    DaytonaGeometrySourceValid(p.model2vr_source);
                for(unsigned i=0;i<4;++i)
                    valid=valid&&static_cast<unsigned>(p.texheader[i])<=65535;
                for(unsigned i=0;i<p.num_vertices;++i){
                    const auto& v=p.v[i];
                    for(float value:{v.x,v.y,v.p[0],v.p[1],v.p[2]})
                        valid=valid&&std::abs(value)<=1e12f;
                }
                if(!live_->polygons.empty()){
                    const auto& prev=live_->polygons.back();
                    valid=valid&&(window<prev.window||(window==prev.window&&bucket>=prev.bucket));
                }
                if(!valid)live_.reset();
            }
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
    using Clock=std::chrono::steady_clock;
    void Finish(Clock::time_point completed=Clock::time_point::min()) noexcept {
        if(!Active()||(!count_&&(!live_||live_->polygons.empty())))return;
        if(background_.empty()!=foreground_.empty()||
           (!background_.empty()&&(background_.size()!=foreground_.size()||material_.empty())))return;
        // A trace-enabled frame is complete BEFORE optional synchronous TSV
        // serialization and disk I/O. That work must not renew its original
        // 100 ms live lease. Trace-only and ordinary live paths are unchanged.
        const auto source_expires=live_&&rows_&&count_?
            (completed==Clock::time_point::min()?Clock::now():completed)+std::chrono::milliseconds(100):
            Clock::time_point::max();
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
        if(live_)try{
            live_->material=std::move(material_);
            live_->background=std::move(background_);
            live_->foreground=std::move(foreground_);
            DaytonaScenes().Publish(live_epoch_,std::move(live_),source_expires);
        }catch(...){live_.reset();}
    }
private:
    bool Active()const noexcept{return bool(rows_)||bool(live_);}
    void Invalidate()noexcept{rows_.reset();live_.reset();}
    void InvalidatePolygon()noexcept{rows_.reset();if(!live_preclip_)live_.reset();}
    std::uint64_t live_epoch_=0;
    bool live_preclip_=false;
    std::unique_ptr<LiveScene> live_;
    inline static thread_local unsigned attempts_=0;
    unsigned count_=0;
    std::string path_;
    std::vector<std::uint8_t> material_,background_,foreground_;
    int left_,top_,right_,bottom_;
    std::unique_ptr<std::ostringstream> rows_;
};
}
