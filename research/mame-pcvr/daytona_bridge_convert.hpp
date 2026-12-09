// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "daytona_bridge_abi.h"
#include "daytona_scene_mailbox.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <type_traits>
namespace model2vr_mame {
static_assert(sizeof(float)==4&&std::numeric_limits<float>::is_iec559);
static_assert(sizeof(int)==4&&sizeof(unsigned)==4);
inline bool BridgeFrameShape(const DaytonaBridgeFrame& f){
    if(f.size!=sizeof(f)||f.version!=DAYTONA_BRIDGE_VERSION||f.reserved||
       !f.polygon_count||f.polygon_count>32768||!f.polygons||
       !f.material||f.material_bytes!=MaterialBytes||!f.background||!f.foreground)return false;
    const auto* c=f.clip;
    if(c[0]<0||c[1]<0||c[2]<c[0]||c[3]<c[1]||c[2]>=512||c[3]>=512)return false;
    return f.plane_bytes==static_cast<uint32_t>((c[2]-c[0]+1)*(c[3]-c[1]+1)*4);
}
inline bool BridgePolygonValid(const DaytonaBridgePolygon& p){
    if(p.bucket<0||p.bucket>65535||p.window<0||p.window>255||
       p.luma>255||p.corners<3||p.corners>8||p.kind>2||
       !DaytonaWindowDataValid(p.viewport,p.center))return false;
    for(auto t:p.texture)if(t>65535)return false;
    for(auto x:p.focus)if(!std::isfinite(x))return false;
    for(auto x:p.matrix)if(!std::isfinite(x))return false;
    if(p.kind==1&&(p.focus[0]==0||p.focus[1]==0))return false;
    if(p.kind!=1){
        for(auto x:p.focus)if(x!=0)return false;
        for(auto x:p.matrix)if(x!=0)return false;
    }
    for(unsigned j=0;j<p.corners;++j)
        for(float x:p.vertices[j])if(!std::isfinite(x)||std::abs(x)>1e12f)return false;
    return true;
}
// Admission is deliberately polled outside the mailbox lock; callers
// retain their own lifetime and exact epoch, and publication rechecks it.
using BridgeAdmission=std::function<bool()>;
template<class Publish> inline bool ExportBridgeFrameWith(const LiveScene& s,Publish publish,
    const BridgeAdmission& admit={}){
    const auto valid=[&](){return !admit||admit();};
    if(!valid()||s.polygons.empty()||s.polygons.size()>32768||
       s.material.size()!=MaterialBytes||s.background.size()>512u*512u*4u||
       s.foreground.size()!=s.background.size())return false;
    try{
        std::vector<DaytonaBridgePolygon> polys(s.polygons.size());
        for(std::size_t i=0;i<s.polygons.size();++i){
            if((i%64)==0&&!valid())return false;
            const auto& p=s.polygons[i];auto& d=polys[i];
            if(p.corners<3||p.corners>8)return false;
            d.bucket=p.bucket;d.window=p.window;d.lod=p.lod;d.luma=p.luma;d.corners=p.corners;
            std::copy(p.texture.begin(),p.texture.end(),d.texture);
            std::copy(p.viewport.begin(),p.viewport.end(),d.viewport);
            std::copy(p.center.begin(),p.center.end(),d.center);
            d.kind=static_cast<uint32_t>(p.source.kind);d.focus[0]=p.source.focus_x;d.focus[1]=p.source.focus_y;
            std::copy(p.source.matrix.begin(),p.source.matrix.end(),d.matrix);
            for(unsigned j=0;j<p.corners;++j){
                const auto& v=p.vertices[j];auto* q=d.vertices[j];
                q[0]=v.x;q[1]=v.y;q[2]=v.z;q[3]=v.u;q[4]=v.v;
            }
            if(!BridgePolygonValid(d))return false;
            if(i&&(d.window>polys[i-1].window||
                (d.window==polys[i-1].window&&d.bucket<polys[i-1].bucket)))return false;
        }
        DaytonaBridgeFrame f{};
        f.size=sizeof(f);f.version=DAYTONA_BRIDGE_VERSION;f.frame=s.frame;
        std::copy(s.crtc.begin(),s.crtc.end(),f.crtc);std::copy(s.clip.begin(),s.clip.end(),f.clip);
        f.polygon_count=static_cast<uint32_t>(polys.size());f.material_bytes=static_cast<uint32_t>(s.material.size());
        f.plane_bytes=static_cast<uint32_t>(s.background.size());
        f.polygons=polys.data();f.material=s.material.data();f.background=s.background.data();f.foreground=s.foreground.data();
        if(!BridgeFrameShape(f))return false;
        // Do not send a candidate the receiving ABI will reject. Keep the
        // original lease admission checks during the bounded alpha scan.
        for(std::size_t i=3;i<f.plane_bytes;i+=4){
            if((i%16384)==3&&!valid())return false;
            if(f.background[i]!=255||(f.foreground[i]!=0&&f.foreground[i]!=255))return false;
        }
        return valid()&&publish(&f)==1;
    }catch(...){return false;}
}
inline bool ExportBridgeFrame(const LiveScene& s,DaytonaBridgePublish publish){
    return publish&&ExportBridgeFrameWith(s,publish);
}
inline bool ExportBridgeFrameForEpoch(const LiveScene& s,uint64_t epoch,DaytonaBridgePublishEpoch publish){
    return epoch&&publish&&ExportBridgeFrameWith(s,[&](const DaytonaBridgeFrame* f){return publish(f,epoch);});
}
// A complete source snapshot can age while converting its polygon buffer.
// Check its original source lease immediately before the synchronous ABI
// call; do not renew the lease just because conversion has finished.
inline bool ExportBridgeLeaseForEpoch(DaytonaSceneMailbox& source,const DaytonaSceneLease& lease,
    uint64_t frame,uint64_t remote,DaytonaBridgePublishEpoch publish){
    if(!remote||!publish||!lease.scene||lease.scene->frame!=frame||!source.Valid(lease))return false;
    return ExportBridgeFrameWith(*lease.scene,[&](const DaytonaBridgeFrame* f){
        return source.Valid(lease)?publish(f,remote):0;
    },[&](){return source.Valid(lease);});
}
// Independent EXE/DLL toolchains need not share a steady_clock epoch.
// Encode using a QPC sample taken BEFORE the producer steady-clock sample;
// decode using a local steady-clock sample taken BEFORE the DLL QPC sample.
// Integer truncation and sample ordering conservatively shorten the budget.
struct BridgeClockSample { uint64_t ticks=0,frequency=0; };
using BridgeClock=std::chrono::steady_clock;
inline bool ValidBridgeClock(BridgeClockSample s){
    return s.ticks&&s.frequency>=10&&s.frequency<=1000000000ull;
}
inline uint64_t EncodeBridgeDeadline(BridgeClockSample s,BridgeClock::time_point now,
    BridgeClock::time_point expires){
    if(!ValidBridgeClock(s)||expires<=now)return 0;
    const auto us=std::chrono::duration_cast<std::chrono::microseconds>(
        std::min(expires-now,std::chrono::duration_cast<BridgeClock::duration>(std::chrono::milliseconds(100)))).count();
    const auto ticks=static_cast<uint64_t>(us)*s.frequency/1000000ull;
    return ticks&&s.ticks<=UINT64_MAX-ticks?s.ticks+ticks:0;
}
inline BridgeClock::time_point DecodeBridgeDeadline(BridgeClock::time_point now,
    BridgeClockSample s,uint64_t deadline){
    if(!ValidBridgeClock(s)||deadline<=s.ticks||deadline-s.ticks>s.frequency/10)return {};
    const auto us=(deadline-s.ticks)*1000000ull/s.frequency;
    return us?now+std::chrono::microseconds(us):BridgeClock::time_point{};
}
template<class Sample> inline bool ExportBridgeLeaseWithDeadline(DaytonaSceneMailbox& source,
    const DaytonaSceneLease& lease,uint64_t frame,uint64_t remote,Sample sample,
    DaytonaBridgePublishDeadline publish,const BridgeAdmission& confirm={}){
    if(!remote||!publish||!lease.scene||lease.scene->frame!=frame||!source.Valid(lease))return false;
    return ExportBridgeFrameWith(*lease.scene,[&](const DaytonaBridgeFrame* f){
        if(!source.Valid(lease))return 0;
        const auto counter=sample();
        // Conversion and QPC sampling may overlap an XR session change.
        // Confirm the original capture owner, never adopt a newer token.
        // No mailbox lock is held across this callback.
        if(!ValidBridgeClock(counter)||!source.Valid(lease)||(confirm&&!confirm()))return 0;
        const auto deadline=EncodeBridgeDeadline(counter,BridgeClock::now(),lease.expires);
        return deadline&&source.Valid(lease)?publish(f,remote,deadline):0;
    },[&](){return source.Valid(lease);});
}
// The paired ABI owns immutable buffers for the duration of this call.
// Bound obsolete material/plane copies as well as polygon conversion; no
// partially populated snapshot escapes cancellation. Reserve once to avoid
// repeated allocation/copy of the growing buffer.
inline bool ImportBridgeBytes(std::vector<std::uint8_t>& out,const std::uint8_t* data,
    std::size_t size,const BridgeAdmission& admit){
    constexpr std::size_t block=64u*1024u;
    if(admit&&!admit())return false;
    out.reserve(size);
    for(std::size_t offset=0;offset<size;){
        if(admit&&!admit())return false;
        const auto n=std::min(block,size-offset);
        out.insert(out.end(),data+offset,data+offset+n);
        offset+=n;
    }
    return !admit||admit();
}
inline std::unique_ptr<LiveScene> ImportBridgeFrame(const DaytonaBridgeFrame* f,
    const BridgeAdmission& admit={}){
    const auto valid=[&](){return !admit||admit();};
    if(!valid()||!f||!BridgeFrameShape(*f))return {};
    try{
        auto s=std::make_unique<LiveScene>();s->frame=f->frame;
        std::copy_n(f->crtc,2,s->crtc.begin());std::copy_n(f->clip,4,s->clip.begin());
        s->polygons.reserve(f->polygon_count);
        for(unsigned i=0;i<f->polygon_count;++i){
            if((i%64)==0&&!valid())return {};
            const auto& p=f->polygons[i];
            if(!BridgePolygonValid(p))return {};
            if(i&&(p.window>f->polygons[i-1].window||
                (p.window==f->polygons[i-1].window&&p.bucket<f->polygons[i-1].bucket)))return {};
            LivePolygon d;d.bucket=p.bucket;d.window=p.window;d.lod=p.lod;d.luma=p.luma;d.corners=p.corners;
            std::copy_n(p.texture,4,d.texture.begin());std::copy_n(p.viewport,4,d.viewport.begin());
            std::copy_n(p.center,2,d.center.begin());d.source.kind=static_cast<GeometryKind>(p.kind);
            d.source.focus_x=p.focus[0];d.source.focus_y=p.focus[1];
            std::copy_n(p.matrix,12,d.source.matrix.begin());
            for(unsigned j=0;j<p.corners;++j){
                const auto* v=p.vertices[j];d.vertices[j]={v[0],v[1],v[2],v[3],v[4]};
            }
            s->polygons.push_back(d);
        }
        for(std::size_t i=3;i<f->plane_bytes;i+=4){
            if((i%16384)==3&&!valid())return {};
            if(f->background[i]!=255||(f->foreground[i]!=0&&f->foreground[i]!=255))return {};
        }
        if(!valid())return {};
        if(!ImportBridgeBytes(s->material,f->material,f->material_bytes,admit)||
           !ImportBridgeBytes(s->background,f->background,f->plane_bytes,admit)||
           !ImportBridgeBytes(s->foreground,f->foreground,f->plane_bytes,admit))return {};
        return s;
    }catch(...){return {};}
}
}
