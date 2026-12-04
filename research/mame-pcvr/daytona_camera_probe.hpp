// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "model2vr_geometry_source.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
namespace model2vr_mame {
// Independent, metadata-only observations of completed native geometry parses.
// No ROM bytes, textures, vertices, camera classification or metric inference.
class DaytonaCameraProbe {
    struct Group {
        int window=0;
        std::array<int,4> viewport{};
        std::array<int,2> center{};
        GeometryKind kind=GeometryKind::Unknown;
        float fx=0,fy=0,zmin=0,zmax=0;
        unsigned polys=0,corners=0;
        bool Matches(const Group& g)const noexcept {
            return window==g.window&&viewport==g.viewport&&center==g.center&&
                   kind==g.kind&&fx==g.fx&&fy==g.fy;
        }
    };
    std::array<Group,64> groups_{};
    unsigned size_=0,polys_=0,records_=0;
    std::uint64_t parse_=0;
    bool active_=false,stopped_=false;
    std::FILE* file_=nullptr;
    bool Write(const std::string& s) noexcept {
        if(std::fwrite(s.data(),1,s.size(),file_)!=s.size()||std::fflush(file_)!=0){
            stopped_=true;return false;
        }
        return true;
    }
public:
    explicit DaytonaCameraProbe(std::FILE* file=nullptr) noexcept:file_(file){}
    void Invalidate() noexcept {active_=false;size_=0;polys_=0;}
    void Begin() noexcept {
        Invalidate();
        if(!file_||stopped_||records_>=600)return;
        ++parse_;
        active_=(parse_%60)==1; // approximately one observation per 60 geometry parses
    }
    bool Active()const noexcept{return active_;}
    template<class Object,class View,class Center>
    void Capture(const Object& object,unsigned corners,int window,const View& view,
                 const Center& center,const GeometrySource& source) noexcept {
        if(!active_)return;
        if(corners<3||corners>4||window<0||window>255||polys_>=32768||
           !std::isfinite(source.focus_x)||!std::isfinite(source.focus_y)){Invalidate();return;}
        Group g;g.window=window;g.kind=source.kind;g.fx=source.focus_x;g.fy=source.focus_y;
        for(unsigned i=0;i<4;++i)g.viewport[i]=view[i];
        for(unsigned i=0;i<2;++i)g.center[i]=center[i];
        for(unsigned i=0;i<corners;++i){
            const float z=object.v[i].p[0];
            if(!std::isfinite(z)){Invalidate();return;}
            if(i==0)g.zmin=g.zmax=z;
            else{g.zmin=std::min(g.zmin,z);g.zmax=std::max(g.zmax,z);}
        }
        unsigned i=0;
        while(i<size_&&!groups_[i].Matches(g))++i;
        if(i==size_){
            if(size_==groups_.size()){Invalidate();return;}
            groups_[size_++]=g;
        }
        auto& found=groups_[i];
        found.zmin=std::min(found.zmin,g.zmin);found.zmax=std::max(found.zmax,g.zmax);
        ++found.polys;found.corners+=corners;++polys_;
    }
    bool Seal(bool complete,std::int64_t sec,std::int64_t atto) noexcept {
        if(!active_||!complete||!size_||sec<0||atto<0||atto>=1000000000000000000LL){
            Invalidate();return false;
        }
        try{
            std::ostringstream s;s.imbue(std::locale::classic());
            s<<std::setprecision(std::numeric_limits<float>::max_digits10);
            if(!records_)s<<"M2CAMERA1\tdaytona\n";
            s<<"BEGIN\t"<<parse_<<'\t'<<sec<<'\t'<<atto<<'\t'<<size_<<'\t'<<polys_<<'\n';
            for(unsigned i=0;i<size_;++i){
                const auto& g=groups_[i];
                s<<"G\t"<<g.window;
                for(int v:g.viewport)s<<'\t'<<v;
                for(int v:g.center)s<<'\t'<<v;
                s<<'\t'<<unsigned(g.kind)<<'\t'<<g.fx<<'\t'<<g.fy<<'\t'
                 <<g.polys<<'\t'<<g.corners<<'\t'<<g.zmin<<'\t'<<g.zmax<<'\n';
            }
            s<<"END\t"<<parse_<<'\n';
            Invalidate();
            if(!s||!Write(s.str())){stopped_=true;return false;}
            ++records_;return true;
        }catch(...){Invalidate();stopped_=true;return false;}
    }
};
inline DaytonaCameraProbe& DaytonaCameraObservations(){
    struct Sink{
        std::FILE* file;
        DaytonaCameraProbe probe;
        static std::FILE* Open()noexcept{
            const char* p=std::getenv("MODEL2VR_DAYTONA_CAMERA_TRACE");
            return p&&*p?std::fopen(p,"wx"):nullptr;
        }
        Sink():file(Open()),probe(file){}
        ~Sink(){if(file)std::fclose(file);}
    };
    static Sink sink;return sink.probe;
}
}
