#pragma once
#include "daytona_calibrated_camera.hpp"
#include "daytona_shader_epilogue_runtime.hpp"
#include "daytona_clip_shader_profile.hpp"
#include "daytona_up_decl_witness.hpp"
#include "project_draw_correlator.hpp"
#include "d3d9_primitive_topology.hpp"
#include "d3d9_indexed_up_window.hpp"
#include <bcrypt.h>
#include <vector>
#include <cstring>
namespace m2vr::daytona {
inline bool ShaderDigest(IDirect3DVertexShader9* shader,
    std::array<unsigned char,32>& digest,bool& passthrough) {
    passthrough=false;
    if(!shader)return false;
    UINT bytes=0;
    if(FAILED(shader->GetFunction(nullptr,&bytes))||bytes<8u||
       bytes>65536u||bytes%4u)return false;
    std::vector<std::uint32_t> code(bytes/4u);
    UINT actual=bytes;
    if(FAILED(shader->GetFunction(code.data(),&actual))||actual!=bytes)return false;
    BCRYPT_ALG_HANDLE alg=nullptr;
    if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)return false;
    const auto hr=BCryptHash(alg,nullptr,0,reinterpret_cast<PUCHAR>(code.data()),
        bytes,digest.data(),static_cast<ULONG>(digest.size()));
    BCryptCloseAlgorithmProvider(alg,0);
    if(hr<0)return false;
    passthrough=ClipPositionPassthrough(code.data(),code.size());
    return true;
}
inline bool ShaderDigestMatches(IDirect3DVertexShader9* shader,const std::string& expected) {
    std::array<unsigned char,32> digest{};bool passthrough=false;
    if(!ValidDigest(expected)||!ShaderDigest(shader,digest,passthrough)||!passthrough)return false;
    constexpr char hex[]="0123456789abcdef";
    for(std::size_t i=0;i<digest.size();++i)
        if(expected[i*2]!=hex[digest[i]>>4]||expected[i*2+1]!=hex[digest[i]&15])return false;
    return true;
}
// Source projection fit signs must agree with the explicit profile axes.
inline bool ClipFitAxes(const drawprobe::PerspectiveCandidate& fit,
                        const vr::Model2CameraCalibration& c) noexcept {
    if(!fit.plausible)return false;
    const std::array<float,9> expected{
        fit.scale_x>0.f?1.f:-1.f,0,0,0,fit.scale_y>0.f?-1.f:1.f,0,
        0,0,fit.depth_positive?-1.f:1.f};
    for(unsigned i=0;i<9;++i)if(std::abs(c.view_to_xr[i]-expected[i])>.01f)return false;
    return true;
}
// A V5 local profile supplies independently measured optics, not new
// source vertices. The current Draw still needs its own complete CPU join.
inline bool MeasuredOpticalFit(const CameraProfile& profile,const CameraRule& rule,
    const D3DVIEWPORT9& vp,drawprobe::PerspectiveCandidate& out)noexcept{
    if(!rule.optical_samples||!vp.Width||!vp.Height)return false;
    const auto& m=rule.measured_optics;
    drawprobe::PerspectiveCandidate fit{};
    fit.accepted_samples=rule.optical_samples;
    fit.center_x=float(vp.X)+m[0]*float(vp.Width);
    fit.center_y=float(vp.Y)+m[1]*float(vp.Height);
    fit.scale_x=m[2]*float(vp.Width);fit.scale_y=m[3]*float(vp.Height);
    fit.depth_positive=profile.calibration.view_to_xr[8]<0.f;
    fit.plausible=std::isfinite(fit.center_x)&&std::isfinite(fit.center_y)&&
        std::isfinite(fit.scale_x)&&std::isfinite(fit.scale_y)&&
        std::abs(fit.scale_x)>=1.f&&std::abs(fit.scale_y)>=1.f;
    if(!ClipFitAxes(fit,profile.calibration))return false;
    out=fit;return true;
}
// All 32-byte source vertices are copied before this call. Use the actual
// same-thread original CPU projector batch, not guessed shader W as depth.
inline bool ReprojectOriginalClipUP(const CameraProfile& profile,const CameraRule& rule,
    const pose::Frame& pose,const D3DVIEWPORT9& vp,unsigned triangles,
    std::uint8_t* left,std::uint8_t* right,std::size_t bytes,
    drawprobe::PerspectiveCandidate& fit_out,
    const std::uint32_t* source_ids=nullptr,std::size_t source_count=0u,
    const ShaderAffineVec* affine=nullptr,std::array<CameraMatrix,2>* adjustment=nullptr,
    const ShaderEyeReplay* evaluator=nullptr,const drawprobe::PerspectiveCandidate* prior_fit=nullptr) noexcept {
    using namespace m2vr::drawprobe;
    if(!left||!right||left==right||!triangles||
       triangles>ProjectDrawCorrelator::kMaxJoinTriangles||
       !ClipPass(rule.pass)||(bool(affine||evaluator)!=bool(adjustment))||
       (affine&&evaluator))return false;
    const auto corners=std::size_t(triangles)*3u;
    if(!source_ids)source_count=corners;
    if(!source_count||source_count>2048u||bytes!=source_count*32u)return false;
    std::array<ProjectedDrawVertex,kMaxOriginalProjectionSamples> screen{};
    std::array<std::array<float,4>,kMaxOriginalProjectionSamples> original{};
    // Indexed triangles often reuse the same source vertex. Evaluate the
    // original shader once per actual vertex identity, not once per corner.
    std::array<std::uint16_t,2048> evaluated{};
    for(std::size_t i=0;i<corners;++i){
        const auto source_id=source_ids?source_ids[i]:i;
        if(source_id>=source_count)return false;
        ShaderVec input{};
        std::memcpy(input.data(),left+source_id*32u,16u);
        if(evaluated[source_id]){
            original[i]=original[evaluated[source_id]-1u];
        }else{
            if(evaluator){if(!evaluator->Evaluate(left+source_id*32u,original[i]))return false;}
            else if(affine){if(!EvaluateShaderAffine(*affine,input,original[i]))return false;}
            else original[i]=input;
            evaluated[source_id]=static_cast<std::uint16_t>(i+1u);
        }
        if(!CandidateClipToViewport(original[i].data(),vp.X,vp.Y,vp.Width,vp.Height,screen[i]))
            return false;
        if(original[i][2]<0.f||original[i][2]>original[i][3])return false;
    }
    drawprobe::PerspectiveCandidate measured{};
    if(rule.optical_samples){
        if(!MeasuredOpticalFit(profile,rule,vp,measured))return false;
        // Always enforce the measured profile, including the first Draw.
        prior_fit=&measured;
    }
    const auto joined=ThreadProjectDrawCorrelator().MatchTriangleList(
        CurrentProjectDrawEpoch(),screen.data(),corners,source_ids,prior_fit!=nullptr);
    if(!joined.StableOriginalProjectionProvenance(prior_fit!=nullptr)||
       joined.camera_sample_count!=corners||
       joined.common_source_caller_rva!=rule.projector||
       joined.common_geometry_command!=rule.geometry_command)return false;
    auto fit=FitSourcePerspective(joined.fit_samples.data(),joined.fit_sample_count,
        vp.X,vp.Y,vp.Width,vp.Height);
    if(prior_fit&&(!fit.plausible||rule.optical_samples)){
        // A small or ill-conditioned object may use established optics,
        // but its own fresh projector witnesses must independently match
        // every actual vertex. No previous vertex/depth is reused.
        if(!ClipFitAxes(*prior_fit,profile.calibration))return false;
        for(std::size_t i=0;i<corners;++i){
            const auto& sample=joined.camera_samples[i];
            const auto z=sample.source_xyz[2];
            if(!std::isfinite(z)||std::abs(z)<.0001f||
               (z>0)!=prior_fit->depth_positive)return false;
            const float px=prior_fit->center_x+prior_fit->scale_x*sample.source_xyz[0]/std::abs(z);
            const float py=prior_fit->center_y+prior_fit->scale_y*sample.source_xyz[1]/std::abs(z);
            if(!std::isfinite(px)||!std::isfinite(py)||
               std::hypot(px-screen[i].x,py-screen[i].y)>.5f)return false;
        }
        // The V5 measured optics are the reference for all Draws in this
        // route; never claim a small Draw created a new six-point fit.
        fit=*prior_fit;
    }
    if(!ClipFitAxes(fit,profile.calibration))return false;
    const float units=profile.calibration.units_per_meter;
    const float near_z=profile.calibration.min_depth_m*units,far_z=profile.far_m*units;
    if(!std::isfinite(near_z)||!std::isfinite(far_z)||near_z<=0.f||far_z<=near_z)return false;
    float w_scale=0;
    for(std::size_t i=0;i<corners;++i){
        const float depth=std::abs(joined.camera_samples[i].source_xyz[2]);
        if(depth<near_z||depth>far_z||(joined.camera_samples[i].source_xyz[2]>0)!=fit.depth_positive)return false;
        const float scale=original[i][3]/depth;
        if(!std::isfinite(scale)||scale<=0.f)return false;
        if(!i)w_scale=scale;
        else if(std::abs(scale-w_scale)>.02f*w_scale)return false;
        // Require the profile's source depth convention, not just screen XY.
        const float z=(far_z/(far_z-near_z))*(1.f-near_z/depth);
        if(std::abs(original[i][2]/original[i][3]-z)>.01f)return false;
    }
    const CameraMatrix identity{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    std::array<std::array<std::array<float,4>,kMaxOriginalProjectionSamples>,2> staged{};
    for(unsigned eye=0;eye<2;++eye){
        EyeMatrices camera{};
        if(!BuildCalibratedEye(identity,profile,pose.eyes[eye],
           rule.pass==CalibratedPass::ClipSky?CalibratedPass::Sky:CalibratedPass::World,camera))
            return false;
        for(std::size_t i=0;i<corners;++i)
            if(!ProjectCalibratedClip(camera,joined.camera_samples[i].source_xyz,
                w_scale,staged[eye][i]))return false;
    }
    if(adjustment){
        // Invert the measured original camera projection analytically.
        // Original homogeneous output -> source camera -> eye camera.
        const float sx=2.f*fit.scale_x/float(vp.Width);
        const float sy=-2.f*fit.scale_y/float(vp.Height);
        const float cx=2.f*(fit.center_x-float(vp.X))/float(vp.Width)-1.f;
        const float cy=1.f-2.f*(fit.center_y-float(vp.Y))/float(vp.Height);
        const float a=far_z/(far_z-near_z),b=-near_z*a;
        const float sign=fit.depth_positive?1.f:-1.f;
        if(std::abs(sx)<1.e-6f||std::abs(sy)<1.e-6f||std::abs(b)<1.e-6f)return false;
        CameraMatrix inverse{};
        inverse[0]=1.f/(w_scale*sx);inverse[5]=1.f/(w_scale*sy);
        inverse[11]=1.f/(w_scale*b);
        inverse[12]=-cx/(w_scale*sx);inverse[13]=-cy/(w_scale*sy);
        inverse[14]=sign/w_scale;inverse[15]=-a/(w_scale*b);
        std::array<CameraMatrix,2> next{};
        for(unsigned eye=0;eye<2;++eye){
            EyeMatrices camera{};
            if(!BuildCalibratedEye(identity,profile,pose.eyes[eye],
                rule.pass==CalibratedPass::ClipSky?CalibratedPass::Sky:CalibratedPass::World,camera))return false;
            next[eye]=MultiplyCamera(MultiplyCamera(inverse,camera.view),camera.projection);
            for(auto& x:next[eye])x*=w_scale;
            if(!FiniteMatrix(next[eye]))return false;
            // Check every original output against independent CPU-source
            // eye projection. Reject nonstandard or ill-conditioned depth.
            for(std::size_t i=0;i<corners;++i){
                const float tolerance=.005f*(std::max)(1.f,std::abs(staged[eye][i][3]));
                for(unsigned j=0;j<4;++j){
                    float v=0;
                    for(unsigned k=0;k<4;++k)v+=original[i][k]*next[eye][k*4+j];
                    if(!std::isfinite(v)||std::abs(v-staged[eye][i][j])>tolerance)return false;
                }
            }
        }
        *adjustment=next;fit_out=fit;return true; // original UP bytes untouched
    }
    // Preserve original color/specular/UV and material. Only clip POSITION
    // changes, and BOTH eyes are committed after the entire batch succeeds.
    for(std::size_t i=0;i<corners;++i){
        const auto source_id=source_ids?source_ids[i]:i;
        std::memcpy(left+source_id*32u,staged[0][i].data(),16u);
        std::memcpy(right+source_id*32u,staged[1][i].data(),16u);
    }
    fit_out=fit;
    return true;
}
}
