#pragma once
#include "model2_camera_projection_fit.hpp"
#include <array>
#include <algorithm>
#include <cmath>
namespace m2vr::daytona {
// Independent original source Z and actual shader homogeneous output.
// D3D9 forward perspective z/w = A + B / abs(source_z).
// A very distant far plane is ill-conditioned; reject rather than guess.
struct OriginalClipDepthFit {
    float near_units=0,far_units=0,w_scale=0,rms=0;
    bool valid=false;
};
inline OriginalClipDepthFit FitOriginalClipDepth(
    const drawprobe::SourceProjectionSample* samples,
    const std::array<float,4>* clip,std::size_t count)noexcept{
    if(!samples||!clip||count<6||count>drawprobe::kMaxOriginalProjectionSamples)return {};
    double sx=0,sy=0,sw=0,lo=1.e30,hi=0;
    int sign=0;
    for(std::size_t i=0;i<count;++i){
        const auto z=samples[i].source_xyz[2];const auto& v=clip[i];
        if(!std::isfinite(z)||std::abs(z)<1.e-5f||!std::isfinite(v[2])||
           !std::isfinite(v[3])||v[3]<=0||v[2]<0||v[2]>v[3])return {};
        if(sign&&sign!=(z>0?1:-1))return {};
        sign=z>0?1:-1;
        const double depth=std::abs(double(z));
        lo=(std::min)(lo,depth);hi=(std::max)(hi,depth);
        sx+=1/depth;sy+=double(v[2])/v[3];sw+=double(v[3])/depth;
    }
    if(hi<2*lo)return {};
    sx/=count;sy/=count;sw/=count;
    double xx=0,xy=0;
    for(std::size_t i=0;i<count;++i){
        const double d=std::abs(double(samples[i].source_xyz[2]));
        const double x=1/d-sx,y=double(clip[i][2])/clip[i][3]-sy;
        xx+=x*x;xy+=x*y;
        if(std::abs(double(clip[i][3])/d-sw)>.005*sw)return {};
    }
    if(xx<1.e-24)return {};
    const double b=xy/xx,a=sy-b*sx;
    if(!(a>1.00001&&b<0))return {};
    const double n=-b/a,f=-b/(a-1);
    if(!std::isfinite(n)||!std::isfinite(f)||n<=0||f<=n||
       n>lo*1.001||f<hi*.999||f>1.e12)return {};
    double squared=0,max_error=0;
    for(std::size_t i=0;i<count;++i){
        const double d=std::abs(double(samples[i].source_xyz[2]));
        const double error=std::abs(double(clip[i][2])/clip[i][3]-(a+b/d));
        squared+=error*error;max_error=(std::max)(max_error,error);
    }
    // Limit both per-point error and extrapolation error in the far plane.
    // No exact unit claim can be inferred from perspective alone.
    const double rms=std::sqrt(squared/count);
    const double intercept_error=rms*std::sqrt(1.0/count+sx*sx/xx);
    if(max_error>1.e-5||intercept_error*20> a-1)return {};
    OriginalClipDepthFit out{float(n),float(f),float(sw),float(rms),true};
    if(!std::isfinite(out.near_units)||!std::isfinite(out.far_units)||
       !std::isfinite(out.w_scale)||out.near_units<=0||out.w_scale<=0)return {};
    return out;
}
}
