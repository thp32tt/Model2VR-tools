// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "daytona_scene_mailbox.hpp"
#include <algorithm>
#include <cstdlib>
#include <cstring>
namespace model2vr_mame {
inline bool DaytonaPreclipEnabled() noexcept {
    static const bool enabled=[]{
        const char* p=std::getenv("DAYTONAVR_PRECLIP");
        return p&&std::strcmp(p,"1")==0;
    }();
    return enabled;
}
// Both ordinary clipped geometry and optional preclip geometry belong to
// the parse that created them, not to the later screen-update callback.
// Consume at every screen boundary, including partial/test-mode updates.
class DaytonaGeometryTicket {
    std::uint64_t epoch_=0;
    bool sealed_=false;
public:
    void Invalidate() noexcept {epoch_=0;sealed_=false;}
    void Begin(std::uint64_t epoch) noexcept {Invalidate();epoch_=epoch;}
    void Seal(bool complete) noexcept {
        if(!complete||!epoch_){Invalidate();return;}
        sealed_=true;
    }
    bool Take(std::uint64_t epoch) noexcept {
        const bool ready=epoch&&epoch==epoch_&&sealed_;
        Invalidate();return ready;
    }
};
// Per geometrizer parse, independent of the original raster list. Capture
// only polygons that passed original hardware culling, before its four
// screen-plane clips. Never modify desktop geometry or ordering.
class DaytonaPreclipStage {
    std::vector<LivePolygon> polygons_;
    std::uint64_t epoch_=0;
    bool sealed_=false;
public:
    void Invalidate() noexcept {polygons_.clear();epoch_=0;sealed_=false;}
    void Begin(std::uint64_t epoch) noexcept {Invalidate();epoch_=epoch;}
    bool Active()const noexcept{return epoch_&&!sealed_;}
    bool HasSealed()const noexcept{return epoch_&&sealed_&&!polygons_.empty();}
    template<class Object,class View,class Center>
    void Capture(const Object& object,unsigned corners,int bucket,int window,
        const View& viewport,const Center& center,const GeometrySource& source) noexcept {
        if(!Active())return;
        if(polygons_.size()>=32768||corners<3||corners>4||
           bucket<0||bucket>65535||window<0||window>255||
           !DaytonaWindowDataValid(viewport,center)||!DaytonaGeometrySourceValid(source)||
           static_cast<unsigned>(object.luma)>255){Invalidate();return;}
        for(unsigned i=0;i<4;++i)
            if(static_cast<unsigned>(object.texheader[i])>65535){Invalidate();return;}
        try{
            LivePolygon p;
            p.bucket=bucket;p.window=window;p.corners=corners;p.source=source;
            p.luma=object.luma;p.lod=object.texlod;
            for(unsigned i=0;i<4;++i){p.texture[i]=object.texheader[i];p.viewport[i]=viewport[i];}
            for(unsigned i=0;i<2;++i)p.center[i]=center[i];
            for(unsigned i=0;i<corners;++i){
                const auto& v=object.v[i];
                // Reject before replacing the clipped scene, not later
                // during the EXE/DLL transfer. Preserve original fallback.
                for(float value:{v.x,v.y,v.p[0],v.p[1],v.p[2]})
                    if(!std::isfinite(value)||std::abs(value)>1e12f){Invalidate();return;}
                p.vertices[i]={v.x,v.y,v.p[0],v.p[1],v.p[2]};
            }
            polygons_.push_back(p);
        }catch(...){Invalidate();}
    }
    void Seal(bool complete) noexcept {
        if(!Active()||!complete||polygons_.empty()){Invalidate();return;}
        try{
            // Original linked list inserts each polygon at the bucket head.
            // Original traversal: descending window, ascending bucket, newest
            // first for equal keys. Reverse first, stable-sort the two keys.
            std::reverse(polygons_.begin(),polygons_.end());
            std::stable_sort(polygons_.begin(),polygons_.end(),[](const auto& a,const auto& b){
                if(a.window!=b.window)return a.window>b.window;
                return a.bucket<b.bucket;
            });
            sealed_=true;
        }catch(...){Invalidate();}
    }
    bool Transfer(std::uint64_t epoch,std::vector<LivePolygon>& out) noexcept {
        if(!HasSealed()||!epoch||epoch!=epoch_||!out.empty()){Invalidate();return false;}
        out.swap(polygons_);Invalidate();return true;
    }
};
}
