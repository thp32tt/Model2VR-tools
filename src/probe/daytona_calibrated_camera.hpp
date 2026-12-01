#pragma once
// Private, independently calibrated profile; no source proof inferred here.
#include "../vr/model2_cpu_stereo.hpp"
#include <array>
#include <istream>
#include <string>
#include <utility>
namespace m2vr::daytona {
enum class CalibratedPass : unsigned { Unknown=0, World=1, Sky=2, Hud=3, Auxiliary=4, ClipWorld=5, ClipSky=6, Composite=7,
    Shadow=8, ClipShadow=9, Effect=10, ClipEffect=11 };
struct CameraRule {
    unsigned family=0,caller=0;
    CalibratedPass pass=CalibratedPass::Unknown;
    unsigned projector=0,geometry_command=0;
    std::string vertex_shader_sha256;
    // V4 exact original physical context. 1 main, 2 offscreen;
    // Z mode is D3DZBUFFERTYPE + 1. '-' means no shader.
    unsigned target_kind=0,z_mode=0,blend_mode=0;
    std::string source_vs,source_ps;
    // V5 independently measured normalized projection (cx,cy,fx,fy).
    std::array<float,4> measured_optics{};
    unsigned optical_samples=0;
};
struct CameraDrawContext {
    unsigned target_kind=0,z_mode=0,blend_mode=0,geometry=0;
    std::string source_vs,source_ps;
};
inline constexpr bool ClipPass(CalibratedPass p) noexcept {
    return p==CalibratedPass::ClipWorld||p==CalibratedPass::ClipSky||
        p==CalibratedPass::ClipShadow||p==CalibratedPass::ClipEffect;
}
inline constexpr bool WorldPass(CalibratedPass p) noexcept {
    return p==CalibratedPass::World||p==CalibratedPass::ClipWorld;
}
inline constexpr bool ShadowPass(CalibratedPass p)noexcept{
    return p==CalibratedPass::Shadow||p==CalibratedPass::ClipShadow;
}
inline constexpr bool EffectPass(CalibratedPass p)noexcept{
    return p==CalibratedPass::Effect||p==CalibratedPass::ClipEffect;
}
inline constexpr bool WorldCameraPass(CalibratedPass p)noexcept{
    return WorldPass(p)||ShadowPass(p)||EffectPass(p);
}
struct CameraProfile {
    std::string exe_sha256;
    vr::Model2CameraCalibration calibration{};
    float far_m=0;
    std::array<CameraRule,128> rules{};
    unsigned count=0;
    bool contextual=false;
    const CameraRule* Rule(unsigned family,unsigned caller)const noexcept {
        if(contextual)return nullptr;
        for(unsigned i=0;i<count;++i)
            if(rules[i].family==family && rules[i].caller==caller)return &rules[i];
        return nullptr;
    }
    const CameraRule* Resolve(unsigned family,unsigned caller,const CameraDrawContext& ctx)const noexcept {
        if(!contextual)return Rule(family,caller);
        const CameraRule* result=nullptr;
        for(unsigned i=0;i<count;++i){
            const auto& rule=rules[i];
            if(rule.family!=family||rule.caller!=caller||
               rule.target_kind!=ctx.target_kind||rule.z_mode!=ctx.z_mode||
               rule.blend_mode!=ctx.blend_mode||rule.source_vs!=ctx.source_vs||
               rule.source_ps!=ctx.source_ps||
               (ClipPass(rule.pass)&&rule.geometry_command!=ctx.geometry))continue;
            if(result)return nullptr;
            result=&rule;
        }
        return result;
    }
    CalibratedPass Find(unsigned family,unsigned caller)const noexcept {
        const auto* rule=Rule(family,caller);
        return rule?rule->pass:CalibratedPass::Unknown;
    }
};
inline bool ValidDigest(const std::string& s) noexcept {
    if(s.size()!=64)return false;
    for(char c:s)if(!((c>='0'&&c<='9')||(c>='a'&&c<='f')))return false;
    return true;
}
inline bool ReadCameraProfile(std::istream& in,CameraProfile& out) {
    CameraProfile p{};
    std::string version;
    if(!(in>>version>>p.exe_sha256)||
       (version!="MODEL2VR_CAMERA_V1"&&version!="MODEL2VR_CAMERA_V2"&&version!="MODEL2VR_CAMERA_V3"&&version!="MODEL2VR_CAMERA_V4"&&version!="MODEL2VR_CAMERA_V5"&&version!="MODEL2VR_CAMERA_V6")||
       !ValidDigest(p.exe_sha256))return false;
    const bool v6=version=="MODEL2VR_CAMERA_V6";
    const bool measured=version=="MODEL2VR_CAMERA_V5"||v6;
    p.contextual=version=="MODEL2VR_CAMERA_V4"||measured;
    const unsigned max_pass=v6?11u:(p.contextual||version=="MODEL2VR_CAMERA_V3")?7u:version=="MODEL2VR_CAMERA_V2"?6u:4u;
    for(float& x:p.calibration.view_to_xr)if(!(in>>x))return false;
    if(!(in>>p.calibration.units_per_meter>>p.calibration.min_depth_m>>p.far_m>>p.count))
        return false;
    p.calibration.runtime_confirmed=true; // explicit LOCAL operator assertion
    if(!vr::ValidCalibration(p.calibration)||!std::isfinite(p.far_m)||
       p.far_m<=p.calibration.min_depth_m||p.far_m>1000000.f||
       p.calibration.min_depth_m<.001f||p.calibration.units_per_meter<.0001f||
       p.calibration.units_per_meter>1000000.f||!p.count||p.count>p.rules.size())return false;
    bool world=false;
    for(unsigned i=0;i<p.count;++i){
        unsigned pass=0;auto& rule=p.rules[i];
        if(!(in>>rule.family>>rule.caller>>pass)||rule.family<1u||
           rule.family>4u||!rule.caller||pass<1u||pass>max_pass)return false;
        rule.pass=static_cast<CalibratedPass>(pass);
        if(ClipPass(rule.pass) && (
           !(in>>rule.projector>>rule.geometry_command>>rule.vertex_shader_sha256) ||
           !rule.projector||!rule.geometry_command||!ValidDigest(rule.vertex_shader_sha256)))
            return false;
        if(p.contextual){
            if(!(in>>rule.target_kind>>rule.z_mode>>rule.blend_mode>>rule.source_vs>>rule.source_ps)||
               rule.target_kind<1u||rule.target_kind>2u||rule.z_mode<1u||rule.z_mode>3u||
               rule.blend_mode>1u||
               (rule.source_vs!="-"&&!ValidDigest(rule.source_vs))||
               (rule.source_ps!="-"&&!ValidDigest(rule.source_ps))||
               (ClipPass(rule.pass)&&rule.source_vs!=rule.vertex_shader_sha256)||
               (rule.pass==CalibratedPass::Hud&&rule.z_mode!=1u)||
               (ShadowPass(rule.pass)&&rule.z_mode!=2u))return false;
        }
        if(measured&&ClipPass(rule.pass)){
            if(!(in>>rule.optical_samples)||rule.optical_samples>384u||
               (rule.optical_samples<6u&&(!v6||rule.optical_samples)))return false;
            if(rule.optical_samples){
            for(auto& x:rule.measured_optics)if(!(in>>x)||!std::isfinite(x))return false;
            const auto& optics=rule.measured_optics;
            if(optics[0]<-1.f||optics[0]>2.f||optics[1]<-1.f||optics[1]>2.f||
               std::abs(optics[2])<.0001f||std::abs(optics[3])<.0001f||
               std::abs(optics[2])>1000.f||std::abs(optics[3])>1000.f||
               (optics[2]>0)!=(p.calibration.view_to_xr[0]>0)||
               (optics[3]>0)!=(p.calibration.view_to_xr[4]<0))return false;
            }
        }
        for(unsigned j=0;j<i;++j){
            const auto& prior=p.rules[j];
            if(prior.family!=rule.family||prior.caller!=rule.caller)continue;
            if(!p.contextual)return false;
            if(prior.target_kind==rule.target_kind&&prior.z_mode==rule.z_mode&&
               prior.blend_mode==rule.blend_mode&&prior.source_vs==rule.source_vs&&
               prior.source_ps==rule.source_ps&&
               (!ClipPass(prior.pass)||!ClipPass(rule.pass)||prior.geometry_command==rule.geometry_command))
                return false; // overlapping contextual rules are never ordered by priority
        }
        world|=WorldPass(rule.pass);
    }
    std::string extra;
    if(!world||(in>>extra)||!in.eof())return false;
    out=std::move(p);return true;
}
using CameraMatrix=std::array<float,16>;
struct EyeMatrices {CameraMatrix view{},projection{};};
inline bool FiniteMatrix(const CameraMatrix& a) noexcept {
    for(float x:a)if(!std::isfinite(x))return false;
    return true;
}
inline CameraMatrix MultiplyCamera(const CameraMatrix& a,const CameraMatrix& b) noexcept {
    CameraMatrix out{};
    for(unsigned i=0;i<4;++i)for(unsigned j=0;j<4;++j)
        for(unsigned k=0;k<4;++k)out[i*4+j]+=a[i*4+k]*b[k*4+j];
    return out;
}
// D3D9 row vectors: original view -> calibrated XR axes -> inverse eye
// rotation and metric eye translation in GAME UNITS -> positive-Z camera.
// Keeping view units preserves source fog/light distances.
inline bool BuildCalibratedEye(const CameraMatrix& original_view,
    const CameraProfile& profile,const pose::EyeView& eye,
    CalibratedPass pass,EyeMatrices& out) noexcept {
    using namespace vr;
    if((pass!=CalibratedPass::World&&pass!=CalibratedPass::Sky)||
       !ValidCalibration(profile.calibration)||!FiniteMatrix(original_view)||
       std::abs(original_view[3])>1.e-5f||std::abs(original_view[7])>1.e-5f||
       std::abs(original_view[11])>1.e-5f||std::abs(original_view[15]-1.f)>1.e-5f||
       !QuaternionValid(eye.orientation_xyzw))return false;
    const auto& c=profile.calibration;
    const float n=c.min_depth_m*c.units_per_meter,f=profile.far_m*c.units_per_meter;
    if(!std::isfinite(n)||!std::isfinite(f)||n<=0.f||f<=n)return false;
    for(float v:eye.position_m)if(!Finite(v)||std::abs(v)>10000.f)return false;
    const auto& angles=eye.fov_left_right_up_down;
    for(float a:angles)if(!Finite(a)||std::abs(a)>=1.55f)return false;
    const float l=std::tan(angles[0]),r=std::tan(angles[1]);
    const float u=std::tan(angles[2]),d=std::tan(angles[3]);
    if(!(l<0.f&&r>0.f&&d<0.f&&u>0.f)||r-l<.01f||u-d<.01f)return false;
    CameraMatrix delta{};
    const auto& b=c.view_to_xr;
    for(unsigned i=0;i<3;++i){
        const auto q=RotateInverse(eye.orientation_xyzw,
            {b[i],b[3+i],b[6+i]});
        delta[i*4]=q.x;delta[i*4+1]=q.y;delta[i*4+2]=-q.z;
    }
    if(pass==CalibratedPass::World){
        const auto t=RotateInverse(eye.orientation_xyzw,
            {-eye.position_m[0],-eye.position_m[1],-eye.position_m[2]});
        delta[12]=t.x*c.units_per_meter;delta[13]=t.y*c.units_per_meter;
        delta[14]=-t.z*c.units_per_meter;
    }
    delta[15]=1.f;
    EyeMatrices candidate{};
    candidate.view=MultiplyCamera(original_view,delta);
    auto& p=candidate.projection;
    p[0]=2.f/(r-l);p[5]=2.f/(u-d);
    p[8]=-(r+l)/(r-l);p[9]=-(u+d)/(u-d);
    p[10]=f/(f-n);p[11]=1.f;p[14]=-n*(f/(f-n));
    if(!FiniteMatrix(candidate.view)||!FiniteMatrix(p))return false;
    out=candidate;return true;
}
// Homogeneous shader input: let the original GPU clip triangles crossing
// the new eye frustum; do not clamp individual vertices or discard one eye.
inline bool ProjectCalibratedClip(const EyeMatrices& eye,
    const std::array<float,3>& source,float w_scale,
    std::array<float,4>& output) noexcept {
    if(!std::isfinite(w_scale)||w_scale<=0.f)return false;
    const auto combined=MultiplyCamera(eye.view,eye.projection);
    std::array<float,4> next{};
    for(unsigned j=0;j<4;++j){
        next[j]=(source[0]*combined[j]+source[1]*combined[4+j]+
                 source[2]*combined[8+j]+combined[12+j])*w_scale;
        if(!std::isfinite(next[j]))return false;
    }
    output=next;return true;
}
}
