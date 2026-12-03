// SPDX-License-Identifier: GPL-2.0-or-later
// Independent opt-in local diagnostic scene tap for MAME 0.289.
#pragma once
#include "model2vr_geometry_source.hpp"
#include "model2vr_material.hpp"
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
    SceneFrame(std::uint64_t frame,int cx,int cy,int l,int t,int r,int b) noexcept {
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
    void Materials(const std::uint16_t* palette,const std::uint16_t* colors,const std::uint8_t* luma,
        const std::uint8_t* gamma,const std::uint32_t* sheet0,std::size_t bytes0,
        const std::uint32_t* sheet1,std::size_t bytes1) noexcept {
        if(rows_&&!CaptureMaterial(material_,palette,colors,luma,gamma,sheet0,bytes0,sheet1,bytes1))rows_.reset();
    }
    template<class Polygon>
    void PolygonBeforeProjection(const Polygon& p,int bucket,int window) noexcept {
        if(!rows_)return;
        if(count_>=32768u||p.num_vertices<3u||p.num_vertices>8u){rows_.reset();return;}
        for(unsigned j=0;j<p.num_vertices;++j){
            const auto& v=p.v[j];
            if(!std::isfinite(v.x)||!std::isfinite(v.y)||!std::isfinite(v.pz)||
               !std::isfinite(v.pu)||!std::isfinite(v.pv)){rows_.reset();return;}
        }
        try{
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
                      <<'\t'<<v.pz<<'\t'<<v.pu<<'\t'<<v.pv<<'\n';
            }
            if(!*rows_)rows_.reset();else ++count_;
        }catch(...){rows_.reset();}
    }
    void Finish() noexcept {
        if(!rows_||!count_)return;
        try{
            // M records follow all polygon rows; the final END publishes
            // geometry and material together. Legacy geometry-only remains V2.
            static constexpr char hex[]="0123456789abcdef";
            if(!material_.empty()){
                for(std::size_t i=0;i<material_.size();i+=256){
                    char line[512];
                    for(std::size_t j=0;j<256;++j){
                        const auto v=material_[i+j];line[j*2]=hex[v>>4];line[j*2+1]=hex[v&15];
                    }
                    *rows_<<"M\t"<<i<<'\t';rows_->write(line,512);*rows_<<'\n';
                }
            }
            *rows_<<"M2SCENE2\tEND\t"<<count_;
            if(!material_.empty())*rows_<<'\t'<<material_.size();
            *rows_<<'\n';
            if(*rows_){
                std::ofstream output(path_,std::ios::binary|std::ios::app);
                if(output)output<<rows_->str();
            }
        }catch(...){}
        rows_.reset();
    }
private:
    inline static thread_local unsigned attempts_=0;
    unsigned count_=0;
    std::string path_;
    std::vector<std::uint8_t> material_;
    std::unique_ptr<std::ostringstream> rows_;
};
}
