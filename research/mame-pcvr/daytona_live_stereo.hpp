// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "daytona_scene_mailbox.hpp"
#include "daytona_view_profile.hpp"
#include "stereo_packet.hpp"
#include <algorithm>
#include <functional>
#include <limits>
namespace model2vr_mame {
struct DaytonaEye {
    std::array<double,3> position_m{};
    std::array<double,4> orientation_xyzw{};
    std::array<double,4> fov_tangents{}; // left,right,down,up
};
inline bool NormalizeEye(DaytonaEye& e){
    double norm=0;
    for(double x:e.position_m)if(!Bounded(x))return false;
    for(double x:e.orientation_xyzw){if(!Bounded(x))return false;norm+=x*x;}
    if(std::abs(norm-1)>1e-4)return false;
    for(auto& x:e.orientation_xyzw)x/=std::sqrt(norm);
    const auto& f=e.fov_tangents;
    for(double x:f)if(!std::isfinite(x)||std::abs(x)>100)return false;
    // OpenXR 1.1 §2.20 permits off-axis and reversed bounds (flipped
    // content). Keep signed spans in ProjectDaytonaEye, never sort them.
    return std::abs(f[1]-f[0])>=1e-4&&std::abs(f[3]-f[2])>=1e-4;
}
inline std::array<double,3> Cross(const std::array<double,3>& a,const std::array<double,3>& b){
    return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};
}
inline bool ProjectDaytonaEye(const DaytonaEye& e,const std::array<double,3>& p,
    double near_m,double far_m,std::array<float,4>& result){
    const auto& q=e.orientation_xyzw;
    const std::array<double,3> u{-q[0],-q[1],-q[2]};
    std::array<double,3> v{};
    for(unsigned i=0;i<3;++i)v[i]=p[i]-e.position_m[i];
    auto t=Cross(u,v);for(auto& x:t)x*=2;
    const auto c=Cross(u,t);
    for(unsigned i=0;i<3;++i)v[i]+=q[3]*t[i]+c[i];
    const double d=-v[2];
    const auto& f=e.fov_tangents;
    const std::array<double,4> clip{(2*v[0]-(f[1]+f[0])*d)/(f[1]-f[0]),
        (2*v[1]-(f[3]+f[2])*d)/(f[3]-f[2]),far_m/(far_m-near_m)*(d-near_m),d};
    std::array<float,4> candidate{};
    for(unsigned i=0;i<4;++i){if(!Bounded(clip[i]))return false;candidate[i]=static_cast<float>(clip[i]);}
    result=candidate;return true;
}
// Shared game stereo admission, including recenter. This is the existing
// renderer's supported separation range, not a physical IPD measurement.
inline bool DaytonaStereoBaselineValid(const std::array<DaytonaEye,2>& eyes) noexcept {
    double baseline2=0;
    for(unsigned i=0;i<3;++i){const double d=eyes[0].position_m[i]-eyes[1].position_m[i];baseline2+=d*d;}
    return std::isfinite(baseline2)&&baseline2>=.01*.01&&baseline2<=.12*.12;
}
enum class DaytonaStereoBuildFailure { None, Cancelled, InvalidData, ViewAbsent, ViewMixed, Projection, DepthClipped, OutsideFov };
// Metadata-only preflight also serves the one-layer F11 path. It never
// projects geometry, copies tile/material data or asserts that pixels exist.
// The count is committed only after complete source-key/order admission.
template<class Cancelled>
DaytonaStereoBuildFailure PreflightDaytonaView(const LiveScene& s,const DaytonaViewProfile& p,
    const Cancelled& cancelled,unsigned& out_selected){
    using Failure=DaytonaStereoBuildFailure;
    if(cancelled())return Failure::Cancelled;
    if(!ValidateView(p)||s.polygons.empty()||s.polygons.size()>32768)return Failure::InvalidData;
    unsigned selected=0;
    for(std::size_t idx=0;idx<s.polygons.size();++idx){
        if((idx%64)==0&&cancelled())return Failure::Cancelled;
        const auto& poly=s.polygons[idx];
        if(poly.bucket<0||poly.bucket>65535||poly.window<0||poly.window>255||
           poly.corners<3||poly.corners>8||poly.luma>255)return Failure::InvalidData;
        if(idx){
            const auto& prev=s.polygons[idx-1];
            if(poly.window>prev.window||(poly.window==prev.window&&poly.bucket<prev.bucket))return Failure::InvalidData;
        }
        const auto match=DaytonaClassifyView(p,poly.window,poly.viewport,poly.center,
            poly.source.kind==GeometryKind::Object,poly.source.focus_x,poly.source.focus_y);
        if(match==DaytonaViewMatch::Mixed)return Failure::ViewMixed;
        if(match==DaytonaViewMatch::Match)++selected;
    }
    if(cancelled())return Failure::Cancelled;
    if(!selected)return Failure::ViewAbsent;
    out_selected=selected;return Failure::None;
}
// Source -> both eyes in a single temporary packet. Original bucket/window
// traversal remains untouched. Unclassified views are omitted, not called HUD.
namespace detail {
// D3D11 depth clipping with the submitted float coordinates: w > 0,
// 0 <= z <= w. Reject only a triangle entirely outside one half-space.
// Different corners can satisfy each condition, so crossings survive.
// This necessary test says nothing about screen coverage or visible pixels.
inline bool MaySurviveDepthClip(const Triangle& t,unsigned eye) noexcept {
    bool front=false,near_ok=false,far_ok=false;
    for(const auto& v:t.vertices){
        const auto& c=v.clip[eye];
        front=front||c[3]>0;
        near_ok=near_ok||c[2]>=0;
        far_ok=far_ok||c[2]<=c[3];
    }
    return front&&near_ok&&far_ok;
}
// Admission only. A corner outside two planes may survive the six
// individual plane tests yet have no intersection with the clip prism.
// Do not edit the submitted vertices, assume coverage, or divide by w.
// This slow path is reached only before each eye has found a candidate.
inline bool MayIntersectDaytonaFov(const Triangle& t,unsigned eye) noexcept {
    unsigned common=63,any=0;
    for(const auto& vertex:t.vertices){
        const auto& c=vertex.clip[eye];
        const unsigned outside=(c[0]<-c[3]?1u:0u)|(c[0]>c[3]?2u:0u)|
            (c[1]<-c[3]?4u:0u)|(c[1]>c[3]?8u:0u)|(c[2]<0?16u:0u)|(c[2]>c[3]?32u:0u);
        if(!outside&&c[3]>0)return true;
        common&=outside;any|=outside;
    }
    if(common)return false;
    using Point=std::array<double,4>;
    // A triangle clipped by six half spaces needs at most nine vertices.
    // Keep slack for duplicates and conservatively retain uncertain edges.
    Point a[12],b[12];Point* in=a;Point* out=b;
    double scale=0;
    for(unsigned i=0;i<3;++i)for(unsigned k=0;k<4;++k){
        in[i][k]=t.vertices[i].clip[eye][k];
        scale=std::max(scale,std::abs(in[i][k]));
    }
    const double margin=scale*64*std::numeric_limits<double>::epsilon();
    unsigned n=3;
    for(unsigned plane=0;plane<6;++plane){
        // The untouched half spaces contain the whole convex hull.
        if(!(any&(1u<<plane)))continue;
        const auto distance=[&](const Point& p){
            const double value=p[plane/2];
            return (plane==4?value:p[3]+((plane&1)?-value:value))+margin;
        };
        unsigned used=0;
        unsigned prev=n-1;
        double start=distance(in[prev]);
        for(unsigned i=0;i<n;++i){
            const double end=distance(in[i]);
            if((start<0)!=(end<0)){
                if(used>=12)return true;
                const double t0=start/(start-end);
                for(unsigned k=0;k<4;++k)
                    out[used][k]=in[prev][k]+t0*(in[i][k]-in[prev][k]);
                ++used;
            }
            if(end>=0){
                if(used>=12)return true;
                out[used++]=in[i];
            }
            prev=i;start=end;
        }
        if(!used)return false;
        n=used;std::swap(in,out);
    }
    return true;
}
template<class Packet,class BindPayload>
bool BuildDaytonaStereoPacket(const LiveScene& s,const DaytonaViewProfile& p,
    std::array<DaytonaEye,2> eyes,Packet& out,BindPayload&& bind_payload,
    const std::atomic<bool>* stop_requested,const std::function<bool()>& admit,
    DaytonaStereoBuildFailure* failure){
    const auto report=[&](DaytonaStereoBuildFailure reason){if(failure)*failure=reason;};
    report(DaytonaStereoBuildFailure::InvalidData);
    const auto stopped=[&](){return stop_requested&&stop_requested->load();};
    // Admission may wait on the scene mailbox. Recheck stop after it
    // returns, including the final check immediately before publishing.
    const auto cancelled=[&](){
        if(stopped()||(admit&&!admit())||stopped()){
            report(DaytonaStereoBuildFailure::Cancelled);return true;
        }
        return false;
    };
    if(cancelled())return false;
    if(!ValidateView(p)||!NormalizeEye(eyes[0])||!NormalizeEye(eyes[1])||
       s.polygons.empty()||s.polygons.size()>32768||s.material.size()!=MaterialBytes)return false;
    if(!DaytonaStereoBaselineValid(eyes))return false;
    const auto& c=s.clip;
    if(c[0]<0||c[1]<0||c[2]<c[0]||c[3]<c[1]||c[2]>=512||c[3]>=512)return false;
    unsigned selected=0;
    const auto selection=PreflightDaytonaView(s,p,cancelled,selected);
    if(selection!=DaytonaStereoBuildFailure::None){report(selection);return false;}
    Packet next;
    unsigned depth_eyes=0,fov_eyes=0;
    next.frame=s.frame;next.total=static_cast<std::uint32_t>(s.polygons.size());next.source_depth=true;
    next.layer_left=static_cast<unsigned>(c[0]);next.layer_top=static_cast<unsigned>(c[1]);
    next.layer_width=static_cast<unsigned>(c[2]-c[0]+1);next.layer_height=static_cast<unsigned>(c[3]-c[1]+1);
    const auto bytes=std::size_t(next.layer_width)*next.layer_height*4;
    if(s.background.size()!=bytes||s.foreground.size()!=bytes)return false;
    for(std::size_t i=3;i<bytes;i+=4){
        if((i%16384)==3&&cancelled())return false;
        if(s.background[i]!=255||(s.foreground[i]!=0&&s.foreground[i]!=255))return false;
    }
    try{
        for(std::uint32_t idx=0;idx<next.total;++idx){
            // Bound cancellation latency during real scene conversion,
            // without exposing a partially constructed stereo packet.
            if((idx%64)==0&&cancelled())return false;
            const auto& poly=s.polygons[idx];
            if(!SameDaytonaView(p,poly.window,poly.viewport,poly.center))continue;
            for(float x:poly.source.matrix)if(!std::isfinite(x))return false;
            Triangle t;
            t.polygon=idx;t.bucket=static_cast<std::uint16_t>(poly.bucket);
            t.window=static_cast<std::uint16_t>(poly.window);t.luma=poly.luma;t.lod=poly.lod;
            for(unsigned j=0;j<4;++j){
                if(poly.texture[j]>65535)return false;
                t.texture[j]=static_cast<std::uint16_t>(poly.texture[j]);
            }
            std::array<EyeVertex,8> projected{};
            for(unsigned j=0;j<poly.corners;++j){
                const auto& v=poly.vertices[j];
                if(!Bounded(v.x)||!Bounded(v.y)||!Bounded(v.z)||!Bounded(v.u)||!Bounded(v.v))return false;
                // x/y are already focus-scaled; object matrix is already applied.
                const std::array<double,3> raw{double(v.x)/p.focus[0],double(v.y)/p.focus[1],v.z};
                std::array<double,3> point{};
                // Same signed origin/scale transform as the packaged
                // nominal depth-envelope diagnostic; preserve source UV/Z.
                if(!DaytonaSourceToTracking(p,raw,point)){
                    report(DaytonaStereoBuildFailure::Projection);return false;
                }
                auto& dest=projected[j];
                for(unsigned e=0;e<2;++e)
                    if(!ProjectDaytonaEye(eyes[e],point,p.near_m,p.far_m,dest.clip[e])){
                        report(DaytonaStereoBuildFailure::Projection);return false;
                    }
                dest.uv={v.u,v.v};dest.source_z=v.z;
            }
            for(unsigned j=1;j+1<poly.corners;++j){
                t.vertices={projected[0],projected[j],projected[j+1]};
                if(fov_eyes!=3)for(unsigned e=0;e<2;++e){
                    const unsigned bit=1u<<e;
                    if((fov_eyes&bit)||!MaySurviveDepthClip(t,e))continue;
                    depth_eyes|=bit;
                    if(MayIntersectDaytonaFov(t,e))fov_eyes|=bit;
                }
                next.triangles.push_back(t);
            }
            ++next.selected;
        }
        if(next.selected!=selected||cancelled())return false;
        if(depth_eyes!=3){report(DaytonaStereoBuildFailure::DepthClipped);return false;}
        if(fov_eyes!=3){report(DaytonaStereoBuildFailure::OutsideFov);return false;}
        if(!bind_payload(next,[&](){return !cancelled();}))return false;
    }catch(...){return false;}
    if(cancelled())return false;
    out=std::move(next);report(DaytonaStereoBuildFailure::None);return true;
}
} // namespace detail

// The standalone/offline API still owns all bytes after the caller releases
// the source. It may never retain a borrowed LiveScene reference.
inline bool BuildLiveStereo(const LiveScene& s,const DaytonaViewProfile& p,
    std::array<DaytonaEye,2> eyes,StereoPacket& out,
    const std::atomic<bool>* stop_requested=nullptr,
    const std::function<bool()>& admit={},DaytonaStereoBuildFailure* failure=nullptr){
    return detail::BuildDaytonaStereoPacket(s,p,eyes,out,[&](StereoPacket& next,const auto& allowed){
        return CopyDaytonaSceneBytes(next.material,s.material.data(),s.material.size(),allowed)&&
            CopyDaytonaSceneBytes(next.background,s.background.data(),s.background.size(),allowed)&&
            CopyDaytonaSceneBytes(next.foreground,s.foreground.data(),s.foreground.size(),allowed);
    },stop_requested,admit,failure);
}

// One frame-local owner pins the exact, immutable DLL snapshot behind the
// current eye geometry. It is not MAME memory, a cross-frame cache or a new
// lease: a still-live shared_ptr cannot authorize rendering after reset.
class DaytonaLeasedStereoPacket : public DaytonaStereoGeometry {
    std::shared_ptr<const LiveScene> source_;
    static const std::vector<std::uint8_t>& Empty() noexcept {
        static const std::vector<std::uint8_t> empty;return empty;
    }
public:
    const auto& Material() const noexcept {return source_?source_->material:Empty();}
    const auto& Background() const noexcept {return source_?source_->background:Empty();}
    const auto& Foreground() const noexcept {return source_?source_->foreground:Empty();}
    bool Build(DaytonaSceneMailbox& box,const DaytonaSceneLease& lease,const DaytonaViewProfile& p,
        const std::array<DaytonaEye,2>& eyes,const std::atomic<bool>* stop_requested=nullptr,
        DaytonaStereoBuildFailure* failure=nullptr){
        if(!lease.scene){
            if(failure)*failure=DaytonaStereoBuildFailure::InvalidData;
            return false;
        }
        return detail::BuildDaytonaStereoPacket(*lease.scene,p,eyes,*this,
            [&](DaytonaLeasedStereoPacket& next,const auto&){next.source_=lease.scene;return true;},
            stop_requested,[&](){return box.Valid(lease);},failure);
    }
};
}
