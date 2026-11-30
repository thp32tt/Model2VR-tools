#pragma once
// Private, independently calibrated profile; no source proof inferred here.
#include "../vr/model2_cpu_stereo.hpp"
#include <array>
#include <istream>
#include <string>
#include <utility>
namespace m2vr::daytona {
enum class CalibratedPass : unsigned { Unknown=0, World=1, Sky=2, Hud=3, Auxiliary=4 };
struct CameraRule {unsigned family=0,caller=0;CalibratedPass pass=CalibratedPass::Unknown;};
struct CameraProfile {
    std::string exe_sha256;
    vr::Model2CameraCalibration calibration{};
    float far_m=0;
    std::array<CameraRule,128> rules{};
    unsigned count=0;
    CalibratedPass Find(unsigned family,unsigned caller)const noexcept {
        for(unsigned i=0;i<count;++i)
            if(rules[i].family==family && rules[i].caller==caller)return rules[i].pass;
        return CalibratedPass::Unknown;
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
    if(!(in>>version>>p.exe_sha256)||version!="MODEL2VR_CAMERA_V1"||
       !ValidDigest(p.exe_sha256))return false;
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
           rule.family>4u||!rule.caller||pass<1u||pass>4u)return false;
        rule.pass=static_cast<CalibratedPass>(pass);
        for(unsigned j=0;j<i;++j)
            if(p.rules[j].family==rule.family&&p.rules[j].caller==rule.caller)return false;
        world|=rule.pass==CalibratedPass::World;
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
// D3D9 row vectors: original view -> calibrated XR metres -> inverse eye
// rotation and translation -> positive-Z D3D9 camera. No game world mutation.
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
    const float n=c.min_depth_m,f=profile.far_m;
    if(!std::isfinite(f)||f<=n)return false;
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
            {b[i]/c.units_per_meter,b[3+i]/c.units_per_meter,b[6+i]/c.units_per_meter});
        delta[i*4]=q.x;delta[i*4+1]=q.y;delta[i*4+2]=-q.z;
    }
    if(pass==CalibratedPass::World){
        const auto t=RotateInverse(eye.orientation_xyzw,
            {-eye.position_m[0],-eye.position_m[1],-eye.position_m[2]});
        delta[12]=t.x;delta[13]=t.y;delta[14]=-t.z;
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
}
