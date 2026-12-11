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
enum class DaytonaGeometryOutcome : unsigned { NoParse, Incomplete, NoAdmission, EpochMismatch, Ready, Expired };
using DaytonaGeometryClock=std::chrono::steady_clock;
struct DaytonaGeometryAdmission {
    DaytonaGeometryOutcome outcome=DaytonaGeometryOutcome::NoParse;
    DaytonaGeometryClock::time_point expires=DaytonaGeometryClock::time_point::max();
    std::uint64_t camera_parse=0;
    DaytonaPublicationTicket publication{};
};
class DaytonaGeometryTicket {
    enum class State { Empty, Parsing, Incomplete, Complete };
    std::uint64_t epoch_=0;
    State state_=State::Empty;
    DaytonaGeometryClock::time_point sealed_at_{};
    std::uint64_t camera_parse_=0;
    DaytonaPublicationTicket publication_{};
public:
    using Clock=DaytonaGeometryClock;
    void Invalidate() noexcept {epoch_=0;state_=State::Empty;sealed_at_={};camera_parse_=0;publication_={};}
    // A successfully written sample must have exactly one terminal disposition:
    // screen callback, or explicit retirement by a newer parse/lifecycle boundary.
    std::uint64_t RetireCameraParse() noexcept {const auto id=camera_parse_;Invalidate();return id;}
    void Begin(std::uint64_t epoch) noexcept {Invalidate();epoch_=epoch;state_=State::Parsing;}
    // Real parse admission snapshots the original mailbox timeline, before
    // geometry is produced. An empty ticket still permits camera diagnostics.
    void BeginCaptured(const DaytonaPublicationTicket& publication) noexcept {
        Begin(publication.owner?publication.epoch:0);
        publication_=publication;
    }
    void Seal(bool complete,Clock::time_point now=Clock::now()) noexcept {
        // A repeated seal cannot revive an incomplete or consumed parse,
        // nor renew the lifetime of a successfully completed parse.
        if(state_==State::Parsing){
            state_=complete?State::Complete:State::Incomplete;
            sealed_at_=now;
        }
    }
    // Only a successfully written camera sample from this exact completed
    // parse may be linked to the next actual screen callback.
    bool AttachCameraParse(std::uint64_t id) noexcept {
        if(state_!=State::Complete||!id||camera_parse_)return false;
        camera_parse_=id;return true;
    }
    // Advisory only: ask MAME to deliver its normal screen callback even if
    // desktop rendering would skip it. Never consume or renew the real ticket.
    std::uint64_t PendingScreenEpoch(Clock::time_point now=Clock::now()) const noexcept {
        return state_==State::Complete&&epoch_&&publication_.owner&&
            publication_.owner->PublicationCurrent(publication_)&&now>=sealed_at_&&
            now-sealed_at_<std::chrono::milliseconds(100)?epoch_:0;
    }
    DaytonaGeometryAdmission TakeAdmission(std::uint64_t epoch,Clock::time_point now=Clock::now()) noexcept {
        using Outcome=DaytonaGeometryOutcome;
        const auto expires=sealed_at_+std::chrono::milliseconds(100);
        const auto result=state_==State::Empty?Outcome::NoParse:
            state_!=State::Complete?Outcome::Incomplete:
            !epoch_?Outcome::NoAdmission:
            epoch!=epoch_||(publication_.owner&&!publication_.owner->PublicationCurrent(publication_))?Outcome::EpochMismatch:
            now<sealed_at_||now>=expires?Outcome::Expired:Outcome::Ready;
        const auto camera_parse=camera_parse_;
        const auto publication=result==Outcome::Ready?publication_:DaytonaPublicationTicket{};
        Invalidate();return {result,result==Outcome::Ready?expires:Clock::time_point::max(),camera_parse,publication};
    }
    DaytonaGeometryOutcome TakeOutcome(std::uint64_t epoch) noexcept {return TakeAdmission(epoch).outcome;}
    bool Take(std::uint64_t epoch) noexcept {return TakeOutcome(epoch)==DaytonaGeometryOutcome::Ready;}
};
// Per geometrizer parse, independent of the original raster list. Capture
// only polygons that passed original hardware culling, before its four
// screen-plane clips. Never modify desktop geometry or ordering.
class DaytonaPreclipStage {
    std::vector<LivePolygon> polygons_;
    std::uint64_t epoch_=0;
    bool sealed_=false;
public:
    using StagingCheck=bool (*)(std::uint64_t);
private:
    StagingCheck check_=nullptr;
    DaytonaPublicationTicket publication_{};
    bool Current() noexcept {
        if(!epoch_)return false;
        const auto current=[this](){return !publication_.owner||
            (publication_.epoch==epoch_&&publication_.owner->PublicationCurrent(publication_));};
        if(!current()||(check_&&!check_(epoch_))||!current()){Invalidate();return false;}
        return true;
    }
public:
    void Invalidate() noexcept {polygons_.clear();epoch_=0;sealed_=false;check_=nullptr;publication_={};}
    void Begin(std::uint64_t epoch,StagingCheck check=nullptr,DaytonaPublicationTicket publication={}) noexcept {
        Invalidate();epoch_=epoch;check_=check;publication_=publication;
    }
    bool Active()const noexcept{return epoch_&&!sealed_;}
    bool HasSealed()const noexcept{return epoch_&&sealed_&&!polygons_.empty();}
    template<class Object,class View,class Center>
    void Capture(const Object& object,unsigned corners,int bucket,int window,
        const View& viewport,const Center& center,const GeometrySource& source) noexcept {
        if(!Active())return;
        // Bound remote polling cost while collecting the original parse.
        // A revoked stage never restarts until the next explicit Begin.
        if(polygons_.size()%64==0&&!Current())return;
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
        if(!Active()||!complete||polygons_.empty()||!Current()){Invalidate();return;}
        try{
            // Original linked list inserts each polygon at the bucket head.
            // Original traversal: descending window, ascending bucket, newest
            // first for equal keys. Reverse first, stable-sort the two keys.
            std::reverse(polygons_.begin(),polygons_.end());
            std::stable_sort(polygons_.begin(),polygons_.end(),[](const auto& a,const auto& b){
                if(a.window!=b.window)return a.window>b.window;
                return a.bucket<b.bucket;
            });
            if(!Current())return;
            sealed_=true;
        }catch(...){Invalidate();}
    }
    bool Transfer(std::uint64_t epoch,std::vector<LivePolygon>& out) noexcept {
        if(!HasSealed()||!epoch||epoch!=epoch_||!out.empty()||!Current()){Invalidate();return false;}
        out.swap(polygons_);Invalidate();return true;
    }
};
}
