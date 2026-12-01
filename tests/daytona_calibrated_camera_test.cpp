#include "../src/probe/daytona_calibrated_targets.hpp"
#include "../src/probe/daytona_calibrated_camera.hpp"
#include "../src/probe/daytona_clip_shader_runtime.hpp"
#include "../src/probe/daytona_fullscreen_copy.hpp"
#include <sstream>
#include <cmath>
using namespace m2vr::daytona;
int main(){
    const std::string digest(64,'a');
    std::istringstream in("MODEL2VR_CAMERA_V1 "+digest+
        " 1 0 0 0 1 0 0 0 -1 10 .05 1000 4 1 10 1 2 20 2 3 30 3 4 40 4");
    CameraProfile p{};
    if(!ReadCameraProfile(in,p)||p.Find(1,10)!=CalibratedPass::World||
       p.Find(2,20)!=CalibratedPass::Sky||p.Find(3,30)!=CalibratedPass::Hud||
       p.Find(4,40)!=CalibratedPass::Auxiliary||p.Find(1,30)!=CalibratedPass::Unknown)return 1;
    std::istringstream bad("MODEL2VR_CAMERA_V1 "+digest+
        " 1 0 0 0 1 0 0 0 -1 10 .05 1000 2 1 10 1 1 10 3");
    if(ReadCameraProfile(bad,p)||p.count!=4)return 2;
    CameraMatrix identity{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    m2vr::pose::EyeView a{},b{};
    for(auto* e:{&a,&b}){
        e->fov_left_right_up_down[0]=-.7f;e->fov_left_right_up_down[1]=.9f;
        e->fov_left_right_up_down[2]=.8f;e->fov_left_right_up_down[3]=-.6f;
    }
    EyeMatrices left{},right{},sky{};
    a.position_m[0]=-.032f;b.position_m[0]=.032f;
    if(!BuildCalibratedEye(identity,p,a,CalibratedPass::World,left)||
       !BuildCalibratedEye(identity,p,b,CalibratedPass::World,right)||
       !BuildCalibratedEye(identity,p,b,CalibratedPass::Sky,sky))return 3;
    const auto close=[](float x,float y){return std::abs(x-y)<1.e-5f;};
    if(!close(left.view[12],.32f)||!close(right.view[12],-.32f)||
       !close(left.view[10],1.f)||!close(sky.view[12],0.f)||
       close(left.projection[8],0.f)||!close(left.projection[11],1.f))return 4;
    b.orientation_xyzw[1]=std::sqrt(.5f);b.orientation_xyzw[3]=std::sqrt(.5f);
    if(!BuildCalibratedEye(identity,p,b,CalibratedPass::Sky,sky)||
       !close(sky.view[10],0.f)||!close(std::abs(sky.view[8]),1.f))return 5;
    const auto prior=sky;
    if(BuildCalibratedEye(identity,p,b,CalibratedPass::Hud,sky)||sky.view!=prior.view)return 6;
    std::istringstream v2("MODEL2VR_CAMERA_V2 "+digest+
        " 1 0 0 0 1 0 0 0 -1 10 .05 1000 1 3 30 5 123 7 "+digest);
    CameraProfile clip_profile{};
    if(!ReadCameraProfile(v2,clip_profile)||!clip_profile.Rule(3,30)||
       clip_profile.Rule(3,30)->projector!=123)return 7;
    std::array<float,4> clip{};
    if(!ProjectCalibratedClip(left,{0,0,10},1.f,clip)||
       !close(clip[3],10.f)||clip[2]<=0.f||clip[2]>=clip[3])return 8;
    const std::uint32_t vs2[]{0xfffe0200u,0x0200001fu,0x80000000u,0x900f0000u,
        0x02000001u,0xc00f0000u,0x90e40000u,0x0000ffffu};
    const std::uint32_t vs3[]{0xfffe0300u,0x0200001fu,0x80000000u,0x900f0000u,
        0x0200001fu,0x80000000u,0xe00f0000u,
        0x02000001u,0xe00f0000u,0x90e40000u,0x0000ffffu};
    if(!ClipPositionPassthrough(vs2,std::size(vs2))||
       !ClipPositionPassthrough(vs3,std::size(vs3)))return 9;
    auto invalid=std::to_array(vs2);
    invalid[6]=0x90e40001u;
    if(ClipPositionPassthrough(invalid.data(),invalid.size())||
       ClipPositionPassthrough(vs2,std::size(vs2)-1))return 10;
    // Synthetic original projector witnesses exercise the production path.
    m2vr::pose::Frame frame{};
    frame.eyes[0]=a;frame.eyes[1]=a;frame.eyes[1].position_m[0]=.032f;
    D3DVIEWPORT9 vp{0,0,640,480,0.f,1.f};
    const float xyz[6][3]={{-2,-1,10},{2,-1,10},{0,2,10},
        {-3,-2,20},{4,1,20},{-1,4,20}};
    std::array<std::uint8_t,192> original{};
    original.fill(0x5a);
    for(unsigned i=0;i<6;++i){
        const auto& q=xyz[i];
        const float d=q[2];
        const float screen[3]={320.f+320.f*q[0]/d,240.f-240.f*q[1]/d,0.f};
        const float homogeneous[4]={q[0],q[1],10000.f/(10000.f-.5f)*(d-.5f),d};
        std::memcpy(original.data()+32*i,homogeneous,16);
        m2vr::drawprobe::ThreadProjectDrawCorrelator().Capture(
            m2vr::drawprobe::CurrentProjectDrawEpoch(),123,q,screen,1,1,7);
    }
    auto lp=original,rp=original;
    m2vr::drawprobe::PerspectiveCandidate fit{};
    const auto& rule=*clip_profile.Rule(3,30);
    if(!ReprojectOriginalClipUP(clip_profile,rule,frame,vp,2,
        lp.data(),rp.data(),lp.size(),fit)||lp==rp||lp==original)return 11;
    for(unsigned i=0;i<6;++i)for(unsigned j=16;j<32;++j)
        if(lp[32*i+j]!=original[32*i+j]||rp[32*i+j]!=original[32*i+j])return 12;
    auto badrule=rule;badrule.geometry_command=8;
    lp=original;rp=original;
    if(ReprojectOriginalClipUP(clip_profile,badrule,frame,vp,2,
        lp.data(),rp.data(),lp.size(),fit)||lp!=original||rp!=original)return 13;
    // Actual shader operations on independent varyings are allowed, and
    // temp-register position copies preserve exact component provenance.
    const std::uint32_t arithmetic[]{0xfffe0200u,
        0x0200001fu,0x80000000u,0x900f0000u,
        0x0200001fu,0x8000000au,0x900f0001u,
        0x02000001u,0x800f0000u,0x90e40000u,
        0x03000005u,0xd00f0000u,0x90e40001u,0xa0e40000u,
        0x02000001u,0xc00f0000u,0x80e40000u,0x0000ffffu};
    if(!ClipPositionPassthrough(arithmetic,std::size(arithmetic)))return 14;
    auto contaminated=std::to_array(arithmetic);
    contaminated[12]=0x90e40000u;
    if(ClipPositionPassthrough(contaminated.data(),contaminated.size()))return 15;
    // Shared vertices can now be used by the real triangle-strip/fan or
    // indexed-UP path; source IDs cannot borrow a different capture.
    const std::uint32_t shared[]{0,1,2,2,3,4,4,5,0};
    lp=original;rp=original;
    if(!ReprojectOriginalClipUP(clip_profile,rule,frame,vp,3,
        lp.data(),rp.data(),lp.size(),fit,shared,6)||lp==rp)return 16;
    for(unsigned i=0;i<6;++i)for(unsigned j=16;j<32;++j)
        if(lp[32*i+j]!=original[32*i+j]||rp[32*i+j]!=original[32*i+j])return 17;
    // A genuine small_vertices original draw cannot establish new camera optics,
    // but a prior exact same-frame fit can verify every current vertex.
    const auto prior_fit=fit;
    std::array<std::uint8_t,96> small_vertices{};
    std::memcpy(small_vertices.data(),original.data(),small_vertices.size());
    auto sl=small_vertices,sr=small_vertices;
    if(ReprojectOriginalClipUP(clip_profile,rule,frame,vp,1,sl.data(),sr.data(),sl.size(),fit)||
       sl!=small_vertices||sr!=small_vertices)return 29;
    if(!ReprojectOriginalClipUP(clip_profile,rule,frame,vp,1,sl.data(),sr.data(),sl.size(),fit,
        nullptr,0,nullptr,nullptr,nullptr,&prior_fit)||sl==sr)return 30;
    auto wrong_fit=prior_fit;wrong_fit.center_x+=2;
    sl=small_vertices;sr=small_vertices;
    if(ReprojectOriginalClipUP(clip_profile,rule,frame,vp,1,sl.data(),sr.data(),sl.size(),fit,
        nullptr,0,nullptr,nullptr,nullptr,&wrong_fit)||sl!=small_vertices||sr!=small_vertices)return 31;
    auto measured_rule=rule;measured_rule.optical_samples=6;
    measured_rule.measured_optics={.5f,.5f,.5f,-.5f};
    sl=small_vertices;sr=small_vertices;
    if(!ReprojectOriginalClipUP(clip_profile,measured_rule,frame,vp,1,
        sl.data(),sr.data(),sl.size(),fit)||sl==sr)return 32;
    measured_rule.measured_optics[0]=.6f;
    sl=small_vertices;sr=small_vertices;
    if(ReprojectOriginalClipUP(clip_profile,measured_rule,frame,vp,1,
        sl.data(),sr.data(),sl.size(),fit)||sl!=small_vertices||sr!=small_vertices)return 33;
    std::istringstream v3("MODEL2VR_CAMERA_V3 "+digest+
        " 1 0 0 0 1 0 0 0 -1 10 .05 1000 2 3 30 5 123 7 "+digest+" 3 31 7");
    if(!ReadCameraProfile(v3,clip_profile)||clip_profile.Find(3,31)!=CalibratedPass::Composite)return 18;
    const ScreenCopyVertex tl{-.5f,-.5f,0,1,0,0},tr{639.5f,-.5f,0,1,1,0},
        bl{-.5f,479.5f,0,1,0,1},br{639.5f,479.5f,0,1,1,1};
    std::array<ScreenCopyVertex,6> quad{tl,tr,bl,tr,br,bl};
    if(!FullScreenCopyTriangles(quad.data(),6,640,480))return 19;
    quad[4]=tl;
    if(FullScreenCopyTriangles(quad.data(),6,640,480))return 20;
    const std::uint32_t ps2[]{0xffff0200u,
        0x0200001fu,0x80000000u,0xb00f0000u,
        0x0200001fu,0x90000000u,0xa00f0801u,
        0x03000042u,0x800f0000u,0xb0e40000u,0xa0e40801u,
        0x02000001u,0x800f0800u,0x80e40000u,0xffffu};
    unsigned sampler=0;
    if(!PixelIdentityCopySampler(ps2,std::size(ps2),sampler)||sampler!=1)return 21;
    auto wrong=std::to_array(ps2);wrong[13]=0x80e40001u;
    if(PixelIdentityCopySampler(wrong.data(),wrong.size(),sampler))return 22;
    // V4 contextual source rules share a caller but not source identity.
    std::istringstream v4("MODEL2VR_CAMERA_V4 "+digest+
        " 1 0 0 0 1 0 0 0 -1 10 .05 1000 3 3 30 5 123 7 "+digest+
        " 1 2 0 "+digest+" - 3 30 5 123 8 "+digest+
        " 1 2 0 "+digest+" - 3 30 3 1 1 1 - -");
    if(!ReadCameraProfile(v4,clip_profile)||!clip_profile.contextual||
       clip_profile.Rule(3,30))return 23;
    CameraDrawContext ctx{1,2,0,7,digest,"-"};
    if(!clip_profile.Resolve(3,30,ctx)||clip_profile.Resolve(3,30,ctx)->geometry_command!=7)return 24;
    ctx.geometry=8;
    if(!clip_profile.Resolve(3,30,ctx)||clip_profile.Resolve(3,30,ctx)->geometry_command!=8)return 25;
    ctx.geometry=0;
    if(clip_profile.Resolve(3,30,ctx))return 26;
    ctx={1,1,1,0,"-","-"};
    if(!clip_profile.Resolve(3,30,ctx)||clip_profile.Resolve(3,30,ctx)->pass!=CalibratedPass::Hud)return 27;
    std::istringstream overlap("MODEL2VR_CAMERA_V4 "+digest+
        " 1 0 0 0 1 0 0 0 -1 10 .05 1000 2 3 30 5 123 7 "+digest+
        " 1 2 0 "+digest+" - 3 30 4 1 2 0 "+digest+" -");
    if(ReadCameraProfile(overlap,clip_profile))return 28;
    std::istringstream v5("MODEL2VR_CAMERA_V5 "+digest+
        " 1 0 0 0 1 0 0 0 -1 10 .05 1000 1 3 30 5 123 7 "+digest+
        " 1 2 0 "+digest+" - 6 .5 .5 .5 -.5");
    if(!ReadCameraProfile(v5,clip_profile)||clip_profile.rules[0].optical_samples!=6)return 34;
    std::istringstream bad_v5("MODEL2VR_CAMERA_V5 "+digest+
        " 1 0 0 0 1 0 0 0 -1 10 .05 1000 1 3 30 5 123 7 "+digest+
        " 1 2 0 "+digest+" - 6 .5 .5 -.5 -.5");
    if(ReadCameraProfile(bad_v5,clip_profile))return 35;
    std::istringstream v6("MODEL2VR_CAMERA_V6 "+digest+
        " 1 0 0 0 1 0 0 0 -1 10 .05 1000 3 3 30 5 123 7 "+digest+
        " 1 2 0 "+digest+" - 0 3 30 9 123 8 "+digest+
        " 1 2 1 "+digest+" - 0 3 31 10 1 1 1 - -");
    if(!ReadCameraProfile(v6,clip_profile)||!clip_profile.contextual)return 36;
    ctx={1,2,1,8,digest,"-"};
    const auto* shadow=clip_profile.Resolve(3,30,ctx);
    if(!shadow||!ShadowPass(shadow->pass)||!ClipPass(shadow->pass)||
       !WorldCameraPass(shadow->pass)||WorldPass(shadow->pass))return 37;
    ctx={1,1,1,0,"-","-"};
    const auto* effect=clip_profile.Resolve(3,31,ctx);
    if(!effect||!EffectPass(effect->pass)||!WorldCameraPass(effect->pass)||
       WorldPass(effect->pass))return 38;
    std::istringstream shadow_only("MODEL2VR_CAMERA_V6 "+digest+
        " 1 0 0 0 1 0 0 0 -1 10 .05 1000 1 3 30 9 123 8 "+digest+
        " 1 2 1 "+digest+" - 0");
    if(ReadCameraProfile(shadow_only,clip_profile))return 39;

    // Actual PS2 single texture + MAD directly to final color.
    const std::uint32_t tint[]{0xffff0200u,
        0x0200001fu,0x80000000u,0xb00f0000u,
        0x0200001fu,0x90000000u,0xa00f0801u,
        0x03000042u,0x800f0000u,0xb0e40000u,0xa0e40801u,
        0x04000004u,0x800f0800u,0x80e40000u,0xa0e40002u,0xa0e40003u,
        0xffffu};
    PixelWorldAffineCopy tint_rule{};
    if(PixelIdentityCopySampler(tint,std::size(tint),sampler)||
       !PixelWorldAffineSampler(tint,std::size(tint),tint_rule)||
       tint_rule.sampler!=1u||tint_rule.gain!=2u||tint_rule.bias!=3u)return 40;
    if(!WorldAffineColorPreserved({.5f,.75f,1.f,1.f},{.25f,.25f,0.f,0.f})||
       WorldAffineColorPreserved({0,1,1,1},{0,0,0,0})||
       WorldAffineColorPreserved({1,1,1,1},{.1f,0,0,0})||
       WorldAffineColorPreserved({1,1,1,.5f},{0,0,0,0}))return 41;
    auto bad_tint=std::to_array(tint);bad_tint[13]=0x80e40001u;
    if(PixelWorldAffineSampler(bad_tint.data(),bad_tint.size(),tint_rule))return 42;
    const std::uint32_t mul_move[]{0xffff0200u,
        0x0200001fu,0x80000000u,0xb00f0000u,
        0x0200001fu,0x90000000u,0xa00f0801u,
        0x03000042u,0x800f0000u,0xb0e40000u,0xa0e40801u,
        0x03000005u,0x800f0001u,0xa0e40002u,0x80e40000u,
        0x02000001u,0x800f0800u,0x80e40001u,0xffffu};
    if(!PixelWorldAffineSampler(mul_move,std::size(mul_move),tint_rule)||
       tint_rule.gain!=2u||tint_rule.bias!=2048u)return 43;
    // Pure selection regression: a full six-resource pool cannot evict
    // any identity already captured in the current original frame.
    struct Slot{int source=0;std::uint64_t touched=0;};
    std::array<Slot,3> slots{{{1,7},{2,8},{3,8}}};
    if(ReusableEyeTarget(slots,8)!=&slots[0])return 44;
    slots[0].touched=8;
    if(ReusableEyeTarget(slots,8)!=nullptr)return 45;
    slots[2].source=0;
    if(ReusableEyeTarget(slots,8)!=&slots[2])return 46;
    D3DSURFACE_DESC color{},depth{};
    color.Width=640;color.Height=480;depth.Width=1024;depth.Height=1024;
    if(!EyeDepthCompatible(color,depth)||EyeDepthCompatible(depth,color))return 47;
    depth.MultiSampleType=D3DMULTISAMPLE_2_SAMPLES;
    if(EyeDepthCompatible(color,depth))return 48;
    EyeDepthCoverage coverage{};
    const D3DVIEWPORT9 small_viewport{0,0,640,480,0.f,1.f},large_viewport{0,0,1024,1024,0.f,1.f};
    if(coverage.Covers(small_viewport))return 49;
    coverage.Record(640,480);
    if(!coverage.Covers(small_viewport)||coverage.Covers(large_viewport))return 50;
    coverage.Record(480,640);
    if(coverage.Covers(D3DVIEWPORT9{0,0,640,640,0.f,1.f}))return 51;
    coverage.Record(1024,1024);
    if(!coverage.Covers(large_viewport)||!coverage.Covers(D3DVIEWPORT9{640,640,384,384,0.f,1.f}))return 52;
    coverage={};
    if(coverage.Covers(small_viewport))return 53;
    if(!EyeFullClearScissor(FALSE,RECT{0,0,1,1},640,480)||
       EyeFullClearScissor(TRUE,RECT{0,0,639,480},640,480)||
       EyeFullClearScissor(TRUE,RECT{1,0,640,480},640,480)||
       !EyeFullClearScissor(TRUE,RECT{0,0,640,480},640,480))return 54;
    return 0;
}
