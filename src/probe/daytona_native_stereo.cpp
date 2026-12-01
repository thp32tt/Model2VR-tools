// Experimental native Daytona GPU eye replay. The game executes only its
// original mono Draw once; this module renders original GPU commands into
// independent left/right D3D9 surfaces, shifting only the verified shader-UP
// scene caller. Unsupported sources remain flat/HUD-safe in both eyes.
// Source-space shift is not a calibrated physical IPD or head rotation.
#include "daytona_native_stereo.hpp"
#include "daytona_up_decl_witness.hpp"
#include "daytona_shader_scene_gate.hpp"
#include "daytona_eye_pose_gate.hpp"
#include "daytona_source_pose_commit_gate.hpp"
#include "daytona_triangle_eye_shift.hpp"
#include "daytona_readback_scale.hpp"
#include "daytona_original_mono_fallback.hpp"
#include "daytona_mono_content_evidence.hpp"
#include "daytona_stereo_color_evidence.hpp"
#include "daytona_surface_transfer_gate.hpp"
#include "daytona_auxiliary_surface_gate.hpp"
#include "daytona_camera_profile_file.hpp"
#include "daytona_clip_shader_runtime.hpp"
#include "d3d9_projected_vb_observer.hpp"
#include "daytona_calibrated_targets.hpp"
#include "daytona_fullscreen_copy_runtime.hpp"
#include "original_d3d9_draw_target_coverage.hpp"
#include "verified_world_projection_epoch.hpp"
#include "../vr/model2_head_recenter.hpp"
#include "logger.h"
#include "../common/stereo_frame_ipc.h"
#include "../common/daytona_producer_health.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <mutex>
#include <vector>

extern "C" BOOL __stdcall Model2VR_OpenStereoWriter();
extern "C" BOOL __stdcall Model2VR_ReadPredictedEyeViews(
    m2vr::pose::Frame* output);
// Associate the full original x86 GPU-eye pair with the ONE OpenXR
// predicted view pair latched before the first game Draw of this frame.
extern "C" BOOL __stdcall Model2VR_SubmitStereoRGBAWithPose(
    const unsigned char*,const unsigned char*,unsigned long long,
    unsigned int,unsigned int,unsigned int,unsigned long long);
// A real original D3D9 backbuffer is allowed as a MONO visual fallback.
// It never uses GameStereo and never grants the world/camera source proof.
extern "C" BOOL __stdcall Model2VR_SubmitOriginalGameMonoRGBA(
    const unsigned char*,unsigned long long,
    unsigned int,unsigned int,unsigned int);

namespace {
// The game hooks D3D9::Clear. Initializing an eye target calls Clear
// through the device vtable while the eye mutex is held; do NOT recurse into
// MirrorClear or try to acquire the same mutex again on this render thread.
thread_local bool g_in_eye_replay=false;
struct StrictSourceWrite {
    bool strict;bool& failed;bool ok=false;
    ~StrictSourceWrite(){if(strict&&!ok)failed=true;}
};
struct ScopedEyeReplay final {
    ScopedEyeReplay()noexcept {g_in_eye_replay=true;}
    ~ScopedEyeReplay(){g_in_eye_replay=false;}
    ScopedEyeReplay(const ScopedEyeReplay&)=delete;
    ScopedEyeReplay& operator=(const ScopedEyeReplay&)=delete;
};
template<class T> void Drop(T*& p) noexcept {
    if(p){p->Release();p=nullptr;}
}
bool GuardedCopy(void* dst,const void* src,std::size_t size) noexcept {
    if(!dst||!src||!size||size>65536u)return false;
    __try {std::memcpy(dst,src,size);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
struct Surface {
    IDirect3DSurface9* color=nullptr;
    IDirect3DSurface9* depth=nullptr;
    IDirect3DSurface9* resolve=nullptr;
    IDirect3DSurface9* staging=nullptr;
    void Clear()noexcept{Drop(color);Drop(depth);Drop(resolve);Drop(staging);}
};
class EyeClones {
public:
    void Configure(bool enable,std::uint32_t shift)noexcept{
        std::lock_guard lock(mu_);
        enabled_=enable;
        calibrated_profile_={};profile_requested_=false;
        profile_valid_=enable && m2vr::daytona::LoadLocalCameraProfile(
            profile_requested_,calibrated_profile_);
        calibrated_origin_.Reset();
        restore_failed_=false;
        if(profile_requested_)m2vr::LogEvent("model2_vr_calibrated_profile",
            profile_valid_?1u:0u,0u,0u,0u);
        shift_=float((std::clamp)(shift,1u,250u))/1000.f;
        first_stereo_published_=false;
        first_mono_published_=false;
        Reset();
        last_bootstrap_reason_=0u;
        last_bootstrap_hr_=0u;
    }
    void ResetExternal()noexcept{
        std::lock_guard lock(mu_);
        Reset();restore_failed_=false;
        last_bootstrap_reason_=0u;
        last_bootstrap_hr_=0u;
    }
    void AbortReplay()noexcept{
        std::lock_guard lock(mu_);
        Reset();
        if(profile_requested_)source_original_failed_=true;
    }
    bool AcceptCalibratedCoverage(std::uint32_t flags,std::uint32_t unknown,
        std::uint32_t bad_depth,std::uint64_t draws)noexcept{
        std::lock_guard lock(mu_);
        using C=m2vr::drawprobe::OriginalPhysicalTargetDrawCoverage;
        // CPU direct-world remains restricted to a single fully attested
        // backbuffer. The GPU route independently captures exact RT/DS and
        // every actual original Draw. Never waive lifetime/foreign errors.
        constexpr auto allowed=C::kAuxiliarySource|C::kMrtActive|C::kUnverifiedRaster|
            C::kInvalidDepth|C::kUnownedTarget;
        return profile_requested_&&profile_valid_&&!restore_failed_&&
            !source_original_failed_&&!surface_pending_method_&&!unknown&&!(flags&~allowed)&&
            draws&&draws==mirrored_draws_&&bad_depth<=draws&&frame_started_&&scene_draws_&&main_world_ready_;
    }
    void MarkFailedOriginalScene(std::uint32_t transition,
                                 std::uint32_t original_hresult)noexcept{
        if((transition!=1u && transition!=2u) ||
           !(original_hresult&0x80000000u))return;
        std::lock_guard lock(mu_);
        if(!enabled_ || source_original_failed_)return;
        // Never mutate the original game backbuffer or reuse two partial
        // GPU-eye images after a failed original Begin/EndScene.
        source_original_failed_=true;
        m2vr::LogEvent("model2_vr_gpu_original_scene_failed",
            transition,original_hresult,scene_draws_,mirrored_draws_);
    }
    void MarkFailedOriginalClear(std::uint32_t flags,
                                 std::uint32_t original_hresult)noexcept{
        if(!(original_hresult&0x80000000u))return;
        std::lock_guard lock(mu_);
        if(!enabled_ || source_original_failed_)return;
        // Do not reuse a partially cleared independent stereo eye.
        // The original backbuffer is still eligible for tagged mono.
        source_original_failed_=true;
        m2vr::LogEvent("model2_vr_gpu_original_clear_failed",
            flags,original_hresult,scene_draws_,mirrored_clears_);
    }
    void MarkOriginalTextureUploadAfterEyes()noexcept{
        std::lock_guard lock(mu_);
        if(!enabled_ || source_original_failed_ ||
           (mirrored_draws_==0u && mirrored_stretches_==0u))return;
        source_original_failed_=true;
        m2vr::LogEvent("model2_vr_gpu_original_texture_upload_stale",
            scene_draws_,mirrored_draws_,mirrored_stretches_,0u);
    }
    void MarkOriginalGpuSurfaceMutationAfterEyes(std::uint32_t method)noexcept{
        if(method<1u || method>4u)return;
        std::lock_guard lock(mu_);
        if(!enabled_)return;
        if(profile_requested_&&profile_valid_){
            // A real original surface write must receive a matching
            // same-thread successful mirror before another draw/Present.
            if(surface_pending_method_||source_original_failed_)
                source_original_failed_=true;
            else{
                surface_pending_method_=method;
                surface_pending_owner_=GetCurrentThreadId();
            }
            return;
        }
        if(source_original_failed_ ||
           (mirrored_draws_==0u && mirrored_stretches_==0u))return;
        source_original_failed_=true;
        m2vr::LogEvent("model2_vr_gpu_original_gpu_surface_mutation_stale",
            method,scene_draws_,mirrored_draws_,mirrored_stretches_);
    }
    void MarkOriginalBufferMutationAfterEyes(std::uint32_t family)noexcept{
        if(family<1u || family>2u)return;
        std::lock_guard lock(mu_);
        if(!enabled_ || source_original_failed_ ||
           (mirrored_draws_==0u && mirrored_stretches_==0u))return;
        source_original_failed_=true;
        m2vr::LogEvent("model2_vr_gpu_original_buffer_mutation_stale",
            family,scene_draws_,mirrored_draws_,mirrored_stretches_);
    }
    void MarkOriginalPaletteMutationAfterEyes(std::uint32_t method)noexcept{
        if(method<1u || method>2u)return;
        std::lock_guard lock(mu_);
        if(!enabled_ || source_original_failed_ ||
           (mirrored_draws_==0u && mirrored_stretches_==0u))return;
        source_original_failed_=true;
        m2vr::LogEvent("model2_vr_gpu_original_palette_stale",
            method,scene_draws_,mirrored_draws_,mirrored_stretches_);
    }
    void MarkOriginalLineageMismatch()noexcept{
        std::lock_guard lock(mu_);
        if(!enabled_ || source_original_failed_)return;
        source_original_failed_=true;
        m2vr::LogEvent("model2_vr_gpu_original_lineage_mismatch",
            scene_draws_,mirrored_draws_,mirrored_stretches_,0u);
    }
    void MarkOriginalCameraComLifetimeUnsafe()noexcept {
        std::lock_guard lock(mu_);
        if(!enabled_ || original_camera_com_unsafe_)return;
        // Earlier generic rejection must NOT erase a later, more precise
        // genuine camera/PS/layout COM source-lifetime failure.
        source_original_failed_=true;
        original_camera_com_unsafe_=true;
        m2vr::LogEvent("model2_vr_gpu_original_camera_com_unsafe",
            scene_draws_,mirrored_draws_,mirrored_stretches_,0u);
    }
    std::uint32_t SourceFailureReason() const noexcept {
        return original_camera_com_unsafe_
            ?m2vr::producerhealth::OriginalCameraComUnsafe
            :m2vr::producerhealth::NoVerifiedScene;
    }
    void MarkFailedOriginalSurface(std::uint32_t method,
                                   std::uint32_t original_hresult)noexcept{
        // Keep in lockstep with original_d3d9_surface_result_gate.hpp:
        // 8/9=viewport/scissor; 10..15=geometry/shader;
        // 16..25=material/constants/instancing; 26..29=fixed-function,
        // 30=real UpdateTexture; 31/32=palette; 33..35=raster.
        // A failed original state mutation cannot publish GPU binocular eyes.
        if(method<1u || method>75u ||
           !(original_hresult&0x80000000u))return;
        std::lock_guard lock(mu_);
        if(!enabled_ || source_original_failed_)return;
        // A failed game-owned surface transfer invalidates speculative eyes,
        // not the actual original backbuffer/mono HMD backup.
        source_original_failed_=true;
        m2vr::LogEvent("model2_vr_gpu_original_surface_failed",
            method,original_hresult,scene_draws_,mirrored_stretches_);
    }
    void MarkFailedOriginalDraw(std::uint32_t family,
                                std::uint32_t original_hresult)noexcept{
        if(family<1u || family>4u || !(original_hresult&0x80000000u))return;
        std::lock_guard lock(mu_);
        if(!enabled_ || source_original_failed_)return;
        // No partial binocularity from this source Present; one original
        // backbuffer mono fallback is still eligible after real Present.
        source_original_failed_=true;
        m2vr::LogEvent("model2_vr_gpu_original_draw_failed",
            family,original_hresult,scene_draws_,mirrored_draws_);
    }
    template<class Replay>
    void DrawAny(IDirect3DDevice9* d,D3DPRIMITIVETYPE primitive,UINT count,
                 const void* source,UINT stride,std::uint32_t caller,
                 unsigned family,Replay&& replay,
                 const void* indices=nullptr,D3DFORMAT index_format=D3DFMT_UNKNOWN,
                 UINT min_vertex=0u,UINT declared_vertices=0u,
                 UINT vertex_or_index_start=0u,INT base_vertex=0) {
        // An ordinary source-backed VB/IB Draw is replayed without modifying
        // game-managed VB/IB data. Only the separately proven Daytona UP
        // shader scene may receive the experimental two-eye X adjustment.
        if(!enabled_||g_in_eye_replay)return;
        std::lock_guard lock(mu_);
        ScopedEyeReplay recursion_guard;
        struct CompleteDraw {
            bool strict;bool& failed;bool ok=false;
            ~CompleteDraw(){if(strict&&!ok)failed=true;}
        } complete{profile_requested_,source_original_failed_};
        if(!d||count==0||count>8192u)return;
        if(profile_requested_&&(!profile_valid_||restore_failed_||surface_pending_method_))return;
        if(source_original_failed_)return;
        // The OpenXR host supplies a coherent, fresh two-eye tracking pair.
        // Never allocate GPU resources, readback, or re-render when the Quest
        // host is absent, disconnected, stale or returning identical eyes.
        // Latch once per emulator frame, not every game Draw.
        if(!LivePoseForGameFrame() || !Ensure(d) ||
           !LivePoseForGameFrame())return;
        IDirect3DSurface9* target=nullptr;
        if(FAILED(d->GetRenderTarget(0,&target))||!target)return;
        const bool backbuffer=(target==backbuffer_);
        // Device caps are immutable: Ensure() proves them once per device.
        // Recheck actual extra MRT binding for every original draw.
        for(DWORD slot=1u;!profile_requested_&&slot<mrt_slots_;++slot){
            IDirect3DSurface9* other=nullptr;
            const HRESULT hr=d->GetRenderTarget(slot,&other);
            const bool bound=SUCCEEDED(hr)&&other;
            Drop(other);
            // GetRenderTarget returns D3DERR_NOTFOUND for a normal,
            // unbound optional MRT slot. Only reject genuinely unknown
            // errors or a second attached render target.
            if(bound || (FAILED(hr) && hr!=D3DERR_NOTFOUND)){
                Drop(target);return;
            }
        }
        D3DVIEWPORT9 original_vp{};
        if(FAILED(d->GetViewport(&original_vp))){Drop(target);return;}
        IDirect3DSurface9* original_depth=nullptr;
        const HRESULT depth_hr=d->GetDepthStencilSurface(&original_depth);
        const bool depth_bound=SUCCEEDED(depth_hr)&&original_depth;
        if(!depth_bound){
            // A real game HUD/menu pass can detach the depth buffer. Mirror
            // only if the original draw explicitly disabled Z testing.
            DWORD z_enabled=1u;
            if(depth_hr!=D3DERR_NOTFOUND || original_depth ||
               FAILED(d->GetRenderState(D3DRS_ZENABLE,&z_enabled)) ||
               z_enabled!=D3DZB_FALSE){
                Drop(original_depth);Drop(target);return;
            }
        }
        if(!profile_requested_ && backbuffer && depth_bound && !MainDepthMatches(original_depth)){
            Drop(original_depth);Drop(target);Reset();return;
        }
        const bool aux=!backbuffer &&
            target==aux_original_ && aux_eyes_[0].color &&
            (!depth_bound || original_depth==aux_original_depth_);
        if(!profile_requested_ && !backbuffer && (!aux || !aux_frame_started_)){
            Drop(original_depth);Drop(target);return;
        }
        auto& active_eyes=backbuffer?eyes_:aux_eyes_;
        bool& active_started=backbuffer?frame_started_:aux_frame_started_;
        bool& depth_ready=backbuffer?main_depth_ready_:aux_depth_ready_;
        // A prior color-only Clear may have initialized pixels but not Z.
        // Do not rasterize an uninitialized clone depth surface.
        const auto* source_rule=profile_requested_?ResolveSourceRule(d,family,caller,backbuffer):nullptr;
        const bool composite=source_rule&&source_rule->pass==m2vr::daytona::CalibratedPass::Composite;
        m2vr::daytona::CalibratedBindings strict_bindings;
        if(profile_requested_ && (!strict_bindings.Capture(d,mrt_slots_,calibrated_targets_,
                backbuffer_,{eyes_[0].color,eyes_[1].color},frame_started_,main_world_ready_,composite) ||
            !strict_bindings.ReadyForDraw(composite) ||
            !strict_bindings.CaptureTextures(calibrated_targets_,vertex_textures_))){
            Drop(original_depth);Drop(target);return;
        }
        if(!profile_requested_ && depth_bound && active_started && !depth_ready){
            Drop(original_depth);Drop(target);return;
        }
        // A camera candidate requires an exact independently observed
        // source callsite and complete original shader-up declaration.
        bool scene=false;
        bool calibrated_world=false,change_camera=false,clip_scene=false;
        m2vr::daytona::ShaderEyeReplay shader_replay;
        D3DMATRIX saved_view{},saved_projection{};
        std::array<D3DMATRIX,2> eye_view{},eye_projection{};
        if(profile_requested_){
            using namespace m2vr::daytona;
            const auto* rule=source_rule;
            const auto pass=rule?rule->pass:CalibratedPass::Unknown;
            bool valid=pass!=CalibratedPass::Unknown &&
                (backbuffer ? pass!=CalibratedPass::Auxiliary : true);
            if(valid && pass==CalibratedPass::Hud){
                DWORD z=0;
                valid=SUCCEEDED(d->GetRenderState(D3DRS_ZENABLE,&z)) && z==D3DZB_FALSE;
            }
            if(valid&&composite){
                unsigned sampler=0;
                valid=count==2u&&OriginalCopySampler(d,sampler,calibrated_profile_.contextual)&&
                    strict_bindings.HasWorldCopySource(sampler);
                if(valid){
                    try{
                        std::array<ScreenCopyVertex,6> corners{};
                        static_assert(sizeof(ScreenCopyVertex)==24u);
                        std::vector<std::uint32_t> sequence,expanded;
                        std::vector<std::uint8_t> buffer;
                        if(family<=2u){
                            valid=m2vr::drawprobe::CopyOriginalScreenVBTopology(d,family==2u,primitive,
                                vertex_or_index_start,base_vertex,min_vertex,declared_vertices,count,
                                buffer,expanded);
                            if(valid&&expanded.size()==6u)
                                for(unsigned i=0;i<6;++i){
                                    const auto offset=std::size_t(expanded[i])*24u;
                                    if(offset+24u>buffer.size()){valid=false;break;}
                                    std::memcpy(&corners[i],buffer.data()+offset,24u);
                                }
                            else valid=false;
                        }else{
                            const unsigned elements=m2vr::drawprobe::PrimitiveSourceElementCount(primitive,count);
                            valid=source&&stride==24u&&elements>0u&&elements<=6u;
                            if(valid&&family==4u){
                                std::array<std::uint8_t,24> copied{};
                                const auto bytes=std::size_t(elements)*(index_format==D3DFMT_INDEX16?2u:4u);
                                valid=indices&&GuardedCopy(copied.data(),indices,bytes)&&
                                    m2vr::drawprobe::RemapIndexedUPSourceElements(copied.data(),bytes,index_format,
                                        min_vertex,declared_vertices,elements,sequence);
                            }else if(valid){
                                sequence.resize(elements);for(unsigned i=0;i<elements;++i)sequence[i]=i;
                            }
                            valid=valid&&m2vr::drawprobe::ExpandOriginalTriangles(primitive,count,sequence,expanded)&&
                                expanded.size()==6u;
                            if(valid)for(unsigned i=0;i<6;++i){
                                const auto offset=std::uint64_t(expanded[i])*24u;
                                if(offset>65536u-24u||!GuardedCopy(&corners[i],
                                    static_cast<const std::uint8_t*>(source)+std::size_t(offset),24u)){
                                    valid=false;break;
                                }
                            }
                        }
                        valid=valid&&FullScreenCopyTriangles(corners.data(),6,
                            strict_bindings.Extent().Width,strict_bindings.Extent().Height);
                    }catch(...){valid=false;}
                }
            }
            const bool world_camera=WorldCameraPass(pass);
            change_camera=(world_camera&&!ClipPass(pass))||pass==CalibratedPass::Sky;
            calibrated_world=WorldPass(pass);
            const bool clip=ClipPass(pass);
            if(valid && world_camera){
                DWORD z=0;
                valid=SUCCEEDED(d->GetRenderState(D3DRS_ZENABLE,&z)) &&
                      ((EffectPass(pass)&&z==D3DZB_FALSE)||(depth_bound&&z==D3DZB_TRUE)) &&
                      (!calibrated_world_kind_||calibrated_world_kind_==(clip?2u:1u));
            }
            if(valid && (change_camera||clip)){
                DWORD planes=0;
                valid=SUCCEEDED(d->GetRenderState(D3DRS_CLIPPLANEENABLE,&planes)) && !planes;
                if(valid&&!calibrated_pose_ready_){
                    valid=calibrated_origin_.Rebase(calibrated_source_pose_,calibrated_pose_);
                    calibrated_pose_ready_=valid;
                }
            }
            if(valid && clip){
                const auto elements_count=m2vr::drawprobe::PrimitiveSourceElementCount(primitive,count);
                const bool buffer_draw=family<=2u;
                std::size_t source_count=family==4u?declared_vertices:elements_count;
                std::size_t clip_bytes=source_count*32u;
                IDirect3DVertexShader9* vs=nullptr;
                IDirect3DVertexDeclaration9* decl=nullptr;
                valid=(buffer_draw || (source&&stride==32u)) &&
                    elements_count && source_count && source_count<=2048u && count>=1u &&
                    count<=m2vr::drawprobe::ProjectDrawCorrelator::kMaxJoinTriangles &&
                    original_vp.X==0 && original_vp.Y==0 &&
                    original_vp.Width==strict_bindings.Extent().Width && original_vp.Height==strict_bindings.Extent().Height &&
                    original_vp.MinZ==0.f && original_vp.MaxZ==1.f &&
                    SUCCEEDED(d->GetVertexShader(&vs)) && vs &&
                    SUCCEEDED(d->GetVertexDeclaration(&decl)) && decl;
                if(valid){
                    std::array<D3DVERTEXELEMENT9,16> elements{};
                    UINT n=static_cast<UINT>(elements.size());
                    valid=SUCCEEDED(decl->GetDeclaration(elements.data(),&n)) &&
                        m2vr::drawprobe::ExactDaytonaUPDeclaration(elements.data(),n,buffer_draw?32u:stride);
                    // Shader digest computation can allocate; release COM
                    // references even if the host allocator fails.
                    try{
                        if(valid&&(buffer_draw||!ShaderDigestMatches(vs,rule->vertex_shader_sha256))){
                            auto* variant=calibrated_shaders_.Acquire(d,vs,rule->vertex_shader_sha256,max_vs_constants_);
                            valid=shader_replay.Prepare(d,variant);
                        }
                    }catch(...){valid=false;}
                }
                Drop(vs);Drop(decl);
                if(valid){
                    try{
                        std::vector<std::uint32_t> sequence,expanded;
                        if(buffer_draw){
                            valid=m2vr::drawprobe::CopyOriginalShaderVBTopology(d,family==2u,primitive,
                                vertex_or_index_start,base_vertex,min_vertex,declared_vertices,count,
                                scratch_[0],expanded);
                            clip_bytes=scratch_[0].size();source_count=clip_bytes/32u;
                        }else if(family==4u){
                            std::array<std::uint8_t,m2vr::drawprobe::kMaxOriginalProjectionSamples*4u> index_copy{};
                            const auto index_bytes=std::size_t(elements_count)*
                                (index_format==D3DFMT_INDEX16?2u:4u);
                            valid=indices && index_bytes<=index_copy.size() &&
                                GuardedCopy(index_copy.data(),indices,index_bytes) &&
                                m2vr::drawprobe::RemapIndexedUPSourceElements(index_copy.data(),index_bytes,
                                    index_format,min_vertex,declared_vertices,elements_count,sequence);
                        }else{
                            sequence.resize(elements_count);
                            for(unsigned i=0;i<elements_count;++i)sequence[i]=i;
                        }
                        if(!buffer_draw){
                            valid=valid&&m2vr::drawprobe::ExpandOriginalTriangles(primitive,count,sequence,expanded);
                            scratch_[0].resize(clip_bytes);
                            valid=valid&&GuardedCopy(scratch_[0].data(),source,clip_bytes);
                        }
                        scratch_[1].resize(clip_bytes);
                        if(valid){
                            std::memcpy(scratch_[1].data(),scratch_[0].data(),clip_bytes);
                            m2vr::drawprobe::PerspectiveCandidate fit{};
                            auto& optical_epoch=world_camera?calibrated_clip_epoch_:calibrated_sky_epoch_;
                            const m2vr::vrbridge::OriginalProjectionViewport viewport{
                                original_vp.X,original_vp.Y,original_vp.Width,original_vp.Height};
                            const auto* reference=optical_epoch.Reference(calibrated_pose_.sequence,rule->projector,viewport);
                            valid=ReprojectOriginalClipUP(calibrated_profile_,*rule,
                                calibrated_pose_,original_vp,count,scratch_[0].data(),
                                scratch_[1].data(),clip_bytes,fit,expanded.data(),source_count,
                                nullptr,shader_replay.variant?&shader_replay.transform:nullptr,
                                shader_replay.variant?&shader_replay:nullptr,reference);
                            if(valid){
                                const auto result=optical_epoch.Admit(
                                    calibrated_pose_.sequence,rule->projector,viewport,fit);
                                valid=m2vr::vrbridge::CameraPassAccepted(result);
                            }
                        }
                    }catch(...){valid=false;}
                }
                clip_scene=valid;
            }
            if(valid && change_camera){
                DWORD fvf=0;
                IDirect3DVertexShader9* vs=nullptr;
                IDirect3DPixelShader9* ps=nullptr;
                valid=original_vp.X==0 && original_vp.Y==0 &&
                    original_vp.Width==strict_bindings.Extent().Width && original_vp.Height==strict_bindings.Extent().Height &&
                    original_vp.MinZ==0.f && original_vp.MaxZ==1.f &&
                    (!WorldPass(pass) || depth_bound) &&
                    SUCCEEDED(d->GetFVF(&fvf)) &&
                    (fvf&D3DFVF_POSITION_MASK)==D3DFVF_XYZ &&
                    SUCCEEDED(d->GetVertexShader(&vs)) && !vs &&
                    SUCCEEDED(d->GetPixelShader(&ps)) && (!ps||calibrated_profile_.contextual) &&
                    SUCCEEDED(d->GetTransform(D3DTS_VIEW,&saved_view)) &&
                    SUCCEEDED(d->GetTransform(D3DTS_PROJECTION,&saved_projection));
                Drop(vs);Drop(ps);
                if(valid){
                    CameraMatrix original{},projection{};
                    std::memcpy(original.data(),&saved_view,sizeof saved_view);
                    std::memcpy(projection.data(),&saved_projection,sizeof saved_projection);
                    valid=FiniteMatrix(projection) &&
                        std::abs(std::abs(projection[11])-1.f)<1.e-5f &&
                        std::abs(projection[15])<1.e-5f;
                    // A single game camera must own the whole main world.
                    if(valid&&world_camera){
                        if(calibrated_fixed_view_ready_){
                            for(unsigned i=0;i<16;++i)
                                if(std::abs(original[i]-calibrated_fixed_view_[i])>1.e-4f||
                                   std::abs(projection[i]-calibrated_fixed_projection_[i])>1.e-4f)
                                    valid=false;
                        }else{
                            calibrated_fixed_view_=original;
                            calibrated_fixed_projection_=projection;
                            calibrated_fixed_view_ready_=true;
                        }
                    }
                    for(unsigned eye=0;valid&&eye<2;++eye){
                        EyeMatrices matrices{};
                        valid=BuildCalibratedEye(original,calibrated_profile_,
                            calibrated_pose_.eyes[eye],world_camera?CalibratedPass::World:CalibratedPass::Sky,matrices);
                        if(valid){
                            std::memcpy(&eye_view[eye],matrices.view.data(),sizeof saved_view);
                            std::memcpy(&eye_projection[eye],matrices.projection.data(),sizeof saved_projection);
                        }
                    }
                }
            }
            if(!valid){Drop(original_depth);Drop(target);return;}
            if(world_camera)calibrated_world_kind_=clip?2u:1u;
        }
        const bool bounded_up=source && stride>=16u && stride<=256u && count<=512u;
        const std::size_t bytes=bounded_up?std::size_t{count}*3u*stride:0u;
        if(!profile_requested_ && bounded_up && family==3u && caller==0x000BABADu && primitive==D3DPT_TRIANGLELIST &&
           stride==32u && bytes<=49152u) {
            DWORD fvf=1,z=0,alpha=1;
            IDirect3DVertexShader9* vs=nullptr;
            IDirect3DPixelShader9* ps=nullptr;
            IDirect3DVertexDeclaration9* decl=nullptr;
            if(SUCCEEDED(d->GetFVF(&fvf))&&fvf==0 &&
               SUCCEEDED(d->GetRenderState(D3DRS_ZENABLE,&z))&&z &&
               SUCCEEDED(d->GetRenderState(D3DRS_ALPHABLENDENABLE,&alpha))&&!alpha&&
               SUCCEEDED(d->GetVertexShader(&vs))&&vs &&
               SUCCEEDED(d->GetPixelShader(&ps))&&ps &&
               SUCCEEDED(d->GetVertexDeclaration(&decl))&&decl) {
                std::array<D3DVERTEXELEMENT9,16> elements{};
                UINT n=static_cast<UINT>(elements.size());
                if(SUCCEEDED(decl->GetDeclaration(elements.data(),&n)) &&
                   m2vr::drawprobe::ExactDaytonaUPDeclaration(elements.data(),n,stride))
                    scene=true;
            }
            Drop(vs);Drop(ps);Drop(decl);
            if(scene){
                ++scene_candidates_;
                const auto verdict=m2vr::daytona::CheckShaderUPCandidate(
                    d,original_vp,width_,height_);
                if(verdict!=m2vr::daytona::ShaderCandidateReject::None){
                    const auto index=static_cast<std::size_t>(verdict);
                    if(index<scene_rejections_.size())++scene_rejections_[index];
                    scene=false; // pass is copied flat rather than stereo
                }
            }
        }
        if(scene) {
            if(scratch_[0].size()<bytes)scratch_[0].resize(bytes);
            if(scratch_[1].size()<bytes)scratch_[1].resize(bytes);
            scene=GuardedCopy(scratch_[0].data(),source,bytes);
            if(scene) {
                std::memcpy(scratch_[1].data(),scratch_[0].data(),bytes);
                // Preserve negative/mixed/near-zero W TRIANGLES flat,
                // but do not let a single behind-camera triangle cancel
                // stereo for other safe triangles in the same original draw.
                const float eye_offset=shift_*ipd_scale_;
                const auto stats=m2vr::daytona::ShiftSafeUPTriangles(
                    scratch_[0].data(),scratch_[1].data(),bytes,count,
                    eye_offset);
                scene=stats.shifted>0u;
            }
        }
        const D3DVIEWPORT9 viewport=ClippedViewport(original_vp);
        bool both=true;
        for(unsigned eye=0;eye<2;++eye){
            // SetDepthStencilSurface(nullptr) first avoids surface size/MSAA
            // mismatch while switching the original render-target.
            if(profile_requested_){
                if(!strict_bindings.Bind(eye)){both=false;break;}
            }else if(FAILED(d->SetDepthStencilSurface(nullptr)) ||
               FAILED(d->SetRenderTarget(0,active_eyes[eye].color)) ||
               FAILED(d->SetDepthStencilSurface(depth_bound?active_eyes[eye].depth:nullptr)) ||
               FAILED(d->SetViewport(&viewport))) {
                both=false;break;
            }
            if(!profile_requested_ && !active_started) {
                // Preserve an actual source Z-only Clear already mirrored
                // before the first color draw. Only seed Z if still unknown.
                const DWORD clear_flags=D3DCLEAR_TARGET|
                    (depth_bound && !depth_ready?D3DCLEAR_ZBUFFER:0u);
                if(FAILED(d->Clear(0,nullptr,clear_flags,
                                   D3DCOLOR_XRGB(0,0,0),1.f,0))){
                    both=false;break;
                }
            }
            if(change_camera &&
               (FAILED(d->SetTransform(D3DTS_VIEW,&eye_view[eye])) ||
                FAILED(d->SetTransform(D3DTS_PROJECTION,&eye_projection[eye])))){
                both=false;break;
            }
            if(!shader_replay.Apply(d,eye)){both=false;break;}
            const void* vertices=(scene||clip_scene)?scratch_[eye].data():source;
            if(FAILED(replay(eye,vertices)))
                both=false;
        }
        // Restore original game's RT, DS and exact viewport even if one
        // stereo eye fails. Never suppress its original successful draw.
        const HRESULT detach=profile_requested_?S_OK:d->SetDepthStencilSurface(nullptr);
        const HRESULT target_restore=profile_requested_?S_OK:d->SetRenderTarget(0,target);
        const HRESULT depth_restore=profile_requested_?S_OK:d->SetDepthStencilSurface(original_depth);
        const HRESULT viewport_restore=profile_requested_?S_OK:d->SetViewport(&original_vp);
        const bool strict_restored=!profile_requested_||strict_bindings.Restore();
        const bool shader_restored=shader_replay.Restore(d);
        const HRESULT view_restore=change_camera?
            d->SetTransform(D3DTS_VIEW,&saved_view):S_OK;
        const HRESULT projection_restore=change_camera?
            d->SetTransform(D3DTS_PROJECTION,&saved_projection):S_OK;
        const bool restored=SUCCEEDED(detach)&&SUCCEEDED(target_restore)&&
            SUCCEEDED(depth_restore)&&SUCCEEDED(viewport_restore)&&
            SUCCEEDED(view_restore)&&SUCCEEDED(projection_restore)&&strict_restored&&shader_restored;
        Drop(original_depth);Drop(target);
        if(!restored&&profile_requested_)restore_failed_=true;
        if(!both || !restored){Reset();return;}
        // Only legacy mode may seed a synthetic first-draw clear.
        if(!profile_requested_){
            if(depth_bound && !active_started)depth_ready=true;
            active_started=true;
        }
        if(aux || (profile_requested_&&!backbuffer))++mirrored_aux_draws_;
        ++mirrored_draws_;
        if(family>=1u && family<=4u)++mirrored_family_[family-1u];
        if(scene || calibrated_world)++scene_draws_;
        if(profile_requested_&&calibrated_world)strict_bindings.RecordWorldColor();
        if(profile_requested_&&composite)strict_bindings.RecordCompositeColor();
        complete.ok=true;
    }
    void Draw(IDirect3DDevice9* d,D3DPRIMITIVETYPE p,UINT n,
              const void* v,UINT stride,std::uint32_t caller,
              m2vr::daytona::OriginalDrawUP original){
        if(!v||!original||!stride)return;
        DrawAny(d,p,n,v,stride,caller,3u,[=](unsigned,const void* source){
            return original(d,p,n,source,stride);
        });
    }
    void Primitive(IDirect3DDevice9* d,D3DPRIMITIVETYPE p,UINT start,
                   UINT n,std::uint32_t caller,m2vr::daytona::OriginalDrawPrimitive original){
        if(!original)return;
        DrawAny(d,p,n,nullptr,0u,caller,1u,[=](unsigned,const void*){
            return original(d,p,start,n);
        },nullptr,D3DFMT_UNKNOWN,0u,0u,start,0);
    }
    void Indexed(IDirect3DDevice9* d,D3DPRIMITIVETYPE p,INT base,
                 UINT min,UINT num,UINT start,UINT n,
                 std::uint32_t caller,m2vr::daytona::OriginalDrawIndexed original){
        if(!original)return;
        DrawAny(d,p,n,nullptr,0u,caller,2u,[=](unsigned,const void*){
            return original(d,p,base,min,num,start,n);
        },nullptr,D3DFMT_UNKNOWN,min,num,start,base);
    }
    void IndexedUP(IDirect3DDevice9* d,D3DPRIMITIVETYPE p,UINT min,
                   UINT num,UINT n,const void* indices,D3DFORMAT format,
                   const void* vertices,UINT stride,
                   std::uint32_t caller,m2vr::daytona::OriginalDrawIndexedUP original){
        if(!original||!indices||!vertices||!stride)return;
        // IndexedUP stream-relative source indexing is preserved verbatim;
        // no false per-vertex scene shift or unproven index remapping.
        DrawAny(d,p,n,vertices,stride,caller,4u,[=](unsigned,const void* eye_vertices){
            return original(d,p,min,num,n,indices,format,eye_vertices,stride);
        },indices,format,min,num);
    }
    // Restore a successful original system-memory-to-backbuffer copy into
    // both eyes. Validate geometry before issuing either eye call.
    void UpdateSurface(IDirect3DDevice9* d,IDirect3DSurface9* src,
                       const RECT* src_rect,IDirect3DSurface9* dst,
                       const POINT* dst_point,
                       m2vr::daytona::OriginalUpdateSurface original){
        if(!enabled_||!d||!src||!dst||!original||g_in_eye_replay)return;
        std::lock_guard lock(mu_);
        ScopedEyeReplay recursion_guard;
        StrictSourceWrite complete{profile_requested_,source_original_failed_};
        if(source_original_failed_||!ConsumeSurfaceReplay(2u))return;
        if(!LivePoseForGameFrame() || !Ensure(d) ||
           !LivePoseForGameFrame())return;
        if(profile_requested_){
            if(restore_failed_||!profile_valid_||src==backbuffer_||
               calibrated_targets_.Color(d,src,false))return;
            StrictTransferTarget out{};
            if(!TransferTarget(d,dst,true,out))return;
            D3DSURFACE_DESC source_desc{};
            bool full=false;
            if(FAILED(src->GetDesc(&source_desc))||
               (source_desc.Usage&D3DUSAGE_RENDERTARGET)||
               !m2vr::daytona::UpdateSurfaceBounds(src_rect,source_desc.Width,
                   source_desc.Height,dst_point,out.width,out.height,full)||
               !m2vr::daytona::CanMirrorSurfaceTransfer(true,true,full,*out.ready))return;
            for(auto* eye:out.eye)if(FAILED(original(d,src,src_rect,eye,dst_point)))return;
            if(full){*out.ready=true;*out.world=false;}
            ++mirrored_updates_;complete.ok=true;return;
        }
        const bool to_main=dst==backbuffer_;
        const bool to_aux=dst==aux_original_ && aux_eyes_[0].color;
        if((!to_main && !to_aux) || src==backbuffer_ ||
           src==aux_original_)return;
        D3DSURFACE_DESC source_desc{};
        if(FAILED(src->GetDesc(&source_desc)))return;
        bool full=false;
        auto& active_eyes=to_main?eyes_:aux_eyes_;
        bool& active_started=to_main?frame_started_:aux_frame_started_;
        if(!m2vr::daytona::UpdateSurfaceBounds(
               src_rect,source_desc.Width,source_desc.Height,dst_point,
               width_,height_,full) ||
           !m2vr::daytona::CanMirrorSurfaceTransfer(
               true,true,full,active_started))return;
        bool both=true;
        for(auto& eye:active_eyes){
            if(FAILED(original(d,src,src_rect,eye.color,dst_point))){
                both=false;break;
            }
        }
        if(!both){Reset();return;}
        active_started=true;
        ++mirrored_updates_;
        complete.ok=true;
    }
    // Mirror original offscreen-to-backbuffer GPU copies in exact call order.
    // Only full writes may seed a fresh eye; never read the original
    // backbuffer as if it were the earlier independent eye source.
    void StretchRect(IDirect3DDevice9* d,IDirect3DSurface9* src,
                     const RECT* src_rect,IDirect3DSurface9* dst,
                     const RECT* dst_rect,D3DTEXTUREFILTERTYPE filter,
                     m2vr::daytona::OriginalStretchRect original){
        if(!enabled_||!d||!src||!dst||!original||g_in_eye_replay)return;
        std::lock_guard lock(mu_);
        ScopedEyeReplay recursion_guard;
        StrictSourceWrite complete{profile_requested_,source_original_failed_};
        if(source_original_failed_||!ConsumeSurfaceReplay(3u))return;
        if(!LivePoseForGameFrame() || !Ensure(d) ||
           !LivePoseForGameFrame())return;
        if(profile_requested_){
            if(restore_failed_||!profile_valid_||src==dst)return;
            StrictTransferTarget out{},in{};
            if(!TransferTarget(d,dst,true,out))return;
            const bool mapped=TransferTarget(d,src,false,in);
            if(mapped){if(!*in.ready)return;}
            else{
                D3DSURFACE_DESC desc{};
                if(FAILED(src->GetDesc(&desc))||(desc.Usage&D3DUSAGE_RENDERTARGET))return;
            }
            const bool full=m2vr::daytona::FullSurfaceRect(dst_rect,out.width,out.height);
            if(!m2vr::daytona::CanMirrorSurfaceTransfer(true,true,full,*out.ready))return;
            for(unsigned i=0;i<2;++i)if(FAILED(original(d,mapped?in.eye[i]:src,
                src_rect,out.eye[i],dst_rect,filter)))return;
            if(full){
                *out.ready=true;
                *out.world=mapped&&*in.world&&m2vr::daytona::FullSurfaceRect(src_rect,in.width,in.height);
            }
            if(mapped)++mirrored_aux_blits_;
            ++mirrored_stretches_;complete.ok=true;return;
        }
        const bool to_main=dst==backbuffer_;
        const bool to_aux=dst==aux_original_ && aux_eyes_[0].color;
        const auto route=m2vr::daytona::RouteOriginalToMain(
            to_main,src==backbuffer_,src==aux_original_,
            aux_frame_started_,
            m2vr::daytona::FullSurfaceRect(dst_rect,width_,height_),
            frame_started_);
        if(to_main && route==m2vr::daytona::MainBlitSource::Skip)return;
        if(!to_main && (!to_aux || src==dst || src==backbuffer_))return;
        auto& active_eyes=to_main?eyes_:aux_eyes_;
        bool& active_started=to_main?frame_started_:aux_frame_started_;
        if(!to_main && !m2vr::daytona::CanMirrorSurfaceTransfer(
               true,true,
               m2vr::daytona::FullSurfaceRect(dst_rect,width_,height_),
               active_started))return;
        const bool stereo_source=to_main &&
            route==m2vr::daytona::MainBlitSource::StereoAuxiliary;
        bool both=true;
        for(unsigned eye=0;eye<2;++eye){
            auto* eye_source=stereo_source?aux_eyes_[eye].color:src;
            if(FAILED(original(d,eye_source,src_rect,
                               active_eyes[eye].color,dst_rect,filter))){
                both=false;break;
            }
        }
        if(!both){Reset();return;}
        if(stereo_source)++mirrored_aux_blits_;
        active_started=true;
        ++mirrored_stretches_;
        complete.ok=true;
    }
    void ColorFill(IDirect3DDevice9* d,IDirect3DSurface9* dst,
                   const RECT* rect,D3DCOLOR color,
                   m2vr::daytona::OriginalColorFill original){
        if(!enabled_||!d||!dst||!original||g_in_eye_replay)return;
        std::lock_guard lock(mu_);
        ScopedEyeReplay recursion_guard;
        StrictSourceWrite complete{profile_requested_,source_original_failed_};
        if(source_original_failed_||!ConsumeSurfaceReplay(4u))return;
        if(!LivePoseForGameFrame() || !Ensure(d) ||
           !LivePoseForGameFrame())return;
        if(profile_requested_){
            if(restore_failed_||!profile_valid_)return;
            StrictTransferTarget out{};
            if(!TransferTarget(d,dst,true,out))return;
            const bool full=m2vr::daytona::FullSurfaceRect(rect,out.width,out.height);
            if(!m2vr::daytona::CanMirrorSurfaceTransfer(true,true,full,*out.ready))return;
            for(auto* eye:out.eye)if(FAILED(original(d,eye,rect,color)))return;
            if(full){*out.ready=true;*out.world=false;}
            ++mirrored_fills_;complete.ok=true;return;
        }
        const bool to_main=dst==backbuffer_;
        const bool to_aux=dst==aux_original_ && aux_eyes_[0].color;
        if(!to_main && !to_aux)return;
        auto& active_eyes=to_main?eyes_:aux_eyes_;
        bool& active_started=to_main?frame_started_:aux_frame_started_;
        if(!m2vr::daytona::CanMirrorSurfaceTransfer(
               true,true,
               m2vr::daytona::FullSurfaceRect(rect,width_,height_),
               active_started))return;
        bool both=true;
        for(auto& eye:active_eyes){
            if(FAILED(original(d,eye.color,rect,color))){both=false;break;}
        }
        if(!both){Reset();return;}
        active_started=true;
        ++mirrored_fills_;
        complete.ok=true;
    }
    void Clear(IDirect3DDevice9* d,DWORD count,const D3DRECT* rects,
               DWORD flags,D3DCOLOR color,float z,DWORD stencil,
               m2vr::daytona::OriginalClear original){
        if(!enabled_||!d||!original||!flags || g_in_eye_replay ||
           (flags&~(D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER|D3DCLEAR_STENCIL)))return;
        std::lock_guard lock(mu_);
        ScopedEyeReplay recursion_guard;
        StrictSourceWrite complete{profile_requested_,source_original_failed_};
        if(source_original_failed_||!ConsumeSurfaceReplay(1u))return;
        if(!LivePoseForGameFrame() || !Ensure(d) ||
           !LivePoseForGameFrame())return;
        if(profile_requested_){
            using namespace m2vr::daytona;
            CalibratedBindings bindings;
            if(restore_failed_||!profile_valid_||
               !bindings.Capture(d,mrt_slots_,calibrated_targets_,backbuffer_,
                   {eyes_[0].color,eyes_[1].color},frame_started_,main_world_ready_,true))return;
            const auto& extent=bindings.Extent();
            // Full original Clear is the only initialization of a fresh
            // color/depth/stencil allocation; no synthetic guessed pixels.
            const bool full=bindings.FullClearViewport()&&
                FullInitialColorClear(count,rects,D3DCLEAR_TARGET,extent.Width,extent.Height);
            if(!bindings.AdmitClear(flags,full))return;
            bool ok=true;
            for(unsigned eye=0;eye<2;++eye)
                if(!bindings.Bind(eye)||FAILED(original(d,count,rects,flags,color,z,stencil))){
                    ok=false;break;
                }
            const bool calibrated_restored=bindings.Restore();
            if(!calibrated_restored)restore_failed_=true;
            if(!ok||!calibrated_restored)return;
            bindings.RecordClear(flags,full);
            ++mirrored_clears_;complete.ok=true;return;
        }
        IDirect3DSurface9* target=nullptr;
        if(FAILED(d->GetRenderTarget(0,&target))||!target)return;
        const bool backbuffer=target==backbuffer_;
        // Never reflect a multi-target clear into an unrelated stereo eye.
        for(DWORD slot=1;slot<mrt_slots_;++slot){
            IDirect3DSurface9* other=nullptr;
            const HRESULT hr=d->GetRenderTarget(slot,&other);
            const bool attached=SUCCEEDED(hr)&&other;
            Drop(other);
            if(attached || (FAILED(hr)&&hr!=D3DERR_NOTFOUND)){
                Drop(target);return;
            }
        }
        IDirect3DSurface9* original_depth=nullptr;
        const HRESULT depth_hr=d->GetDepthStencilSurface(&original_depth);
        const bool depth_bound=SUCCEEDED(depth_hr)&&original_depth;
        if(!depth_bound && (depth_hr!=D3DERR_NOTFOUND || original_depth ||
           (flags&(D3DCLEAR_ZBUFFER|D3DCLEAR_STENCIL))!=0u)){
            Drop(original_depth);Drop(target);return;
        }
        if(backbuffer && depth_bound && !MainDepthMatches(original_depth)){
            Drop(original_depth);Drop(target);Reset();return;
        }
        D3DVIEWPORT9 viewport{};
        if(FAILED(d->GetViewport(&viewport))){
            Drop(original_depth);Drop(target);return;
        }
        const bool full_color_clear=m2vr::daytona::FullOriginalColorClear(
            count,rects,flags,viewport,width_,height_);
        // A partial initial color clear cannot initialize the remainder of
        // a new eye surface. Depth-only clears remain independent of color.
        if(backbuffer && !frame_started_ &&
           (flags&D3DCLEAR_TARGET)!=0u && !full_color_clear){
            Drop(original_depth);Drop(target);return;
        }
        if(!backbuffer){
            const bool initialized=aux_frame_started_ || full_color_clear;
            if(!depth_bound || !initialized ||
               !EnsureAuxiliary(d,target,original_depth)){
                Drop(original_depth);Drop(target);return;
            }
        }
        auto& active_eyes=backbuffer?eyes_:aux_eyes_;
        bool& active_started=backbuffer?frame_started_:aux_frame_started_;
        bool& depth_ready=backbuffer?main_depth_ready_:aux_depth_ready_;
        const bool full_depth_clear=depth_bound &&
            m2vr::daytona::FullOriginalDepthClear(
                count,rects,flags,viewport,width_,height_);
        bool both=true;
        for(unsigned eye=0;eye<2;++eye){
            if(FAILED(d->SetDepthStencilSurface(nullptr)) ||
               FAILED(d->SetRenderTarget(0,active_eyes[eye].color)) ||
               FAILED(d->SetDepthStencilSurface(depth_bound?active_eyes[eye].depth:nullptr)) ||
               FAILED(d->SetViewport(&viewport)) ||
               FAILED(original(d,count,rects,flags,color,z,stencil))){
                both=false;break;
            }
        }
        const HRESULT detach=d->SetDepthStencilSurface(nullptr);
        const HRESULT target_restore=d->SetRenderTarget(0,target);
        const HRESULT depth_restore=d->SetDepthStencilSurface(original_depth);
        const HRESULT viewport_restore=d->SetViewport(&viewport);
        const bool restored=SUCCEEDED(detach)&&SUCCEEDED(target_restore)&&
            SUCCEEDED(depth_restore)&&SUCCEEDED(viewport_restore);
        Drop(original_depth);Drop(target);
        if(!both || !restored){Reset();return;}
        // A Z-only original Clear does not initialize the color plane;
        // a full-screen original color clear does. Preserve both separately.
        if(full_color_clear)active_started=true;
        if(full_depth_clear)depth_ready=true;
        ++mirrored_clears_;
        complete.ok=true;
    }
    void PreparePresent(IDirect3DDevice9* d,std::uint64_t frame,
                        bool verified_cpu_world_pending){
        if(!enabled_ || !frame)return;
        std::lock_guard lock(mu_);
        // MSAA resolves call device->StretchRect while this mutex is held.
        // That COM method is also hooked: its synthetic internal call must
        // never re-enter MirrorStretchRect and deadlock the render thread.
        ScopedEyeReplay recursion_guard;
        pending_present_frame_=frame;
        pending_present_reason_=0u;
        if(profile_requested_&&(!profile_valid_||restore_failed_||surface_pending_method_))source_original_failed_=true;
        if(source_original_failed_){
            // Original game pixels remain valid as a flat/mono fallback;
            // never publish either speculative eye after scene/Draw failure.
            pending_present_reason_=SourceFailureReason();
            PrepareOriginalMono(d,frame,pending_present_reason_);
            return;
        }
        if(verified_cpu_world_pending){
            // A complete separately proven CPU pair is ready but can still
            // fail Present/pose. Prefer ONE real game-mono rollback image.
            pending_present_reason_=
                m2vr::producerhealth::CpuWorldDeferredGpuReadback;
            PrepareOriginalMono(d,frame,pending_present_reason_);
            const auto backup=m2vr::daytona::ChooseCpuWorldBackup(
                verified_cpu_world_pending,pending_mono_ready_);
            if(frame==1u || frame%120u==0u)
                m2vr::LogEvent("model2_vr_cpu_world_backup",frame,
                    static_cast<unsigned>(backup),pending_mono_ready_?1u:0u,0u);
            if(backup==m2vr::daytona::CpuWorldBackupPath::OriginalMonoReady)
                return;
            // The real D3D9 backbuffer readback failed: recover via the
            // existing GPU eye staging rather than guarantee colored host
            // diagnostics when the CPU world subsequently loses its pose.
            pending_present_reason_=0u;
        }
        // Read the current game frame before the original Present can flip
        // its backbuffer. No transport writer or health is touched here.
        const bool fresh_pose=pose_admitted_ && LatchedStereoPoseStillLive();
        const std::uint32_t gate=
            (!frame_started_ ? 1u : 0u) |
            ((!scene_draws_ || (profile_requested_&&!main_world_ready_)) ? 2u : 0u) |
            (!d || d!=device_ ? 4u : 0u) |
            (!pose_admitted_ ? 8u : 0u) |
            (!fresh_pose ? 16u : 0u);
        if(gate){
            pending_present_reason_=gate;
            // No verified 3D world is NOT the same as no original game
            // pixels. Copy the game's actual pre-Present backbuffer as a
            // clearly tagged flat HMD fallback, never native stereo.
            PrepareOriginalMono(d,frame,gate);
            return;
        }
        bool ready=true;
        for(unsigned eye=0;eye<2;++eye){
            IDirect3DSurface9* readback_source=eyes_[eye].color;
            if(eyes_[eye].resolve){
                if(FAILED(d->StretchRect(eyes_[eye].color,nullptr,
                                         eyes_[eye].resolve,nullptr,
                                         D3DTEXF_NONE))){
                    ready=false;break;
                }
                readback_source=eyes_[eye].resolve;
            }
            if(FAILED(d->GetRenderTargetData(readback_source,
                                             eyes_[eye].staging))){
                ready=false;break;
            }
            D3DLOCKED_RECT locked{};
            if(FAILED(eyes_[eye].staging->LockRect(
                      &locked,nullptr,D3DLOCK_READONLY))){
                ready=false;break;
            }
            const bool converted=ConvertBGRA(locked,rgba_[eye]);
            eyes_[eye].staging->UnlockRect();
            if(!converted){ready=false;break;}
        }
        std::uint32_t reason=ready?0u:32u;
        // Alpha-only differences can come from different D3D9 render
        // target write masks or clears. They are NOT visible binocular
        // parallax and cannot establish a valid game-stereo x86 packet.
        if(ready && !m2vr::daytona::OriginalEyesHaveVisibleRgbDifference(
                rgba_[0],rgba_[1],m2vr::transport::kBytesPerEye)){
            ready=false;
            reason=64u; // preserve original backbuffer MONO fallback
            // A bounded original-game-only event distinguishes source eyes
            // with no visible parallax from disconnected OpenXR diagnostics.
            // Never emit pixel bytes, framebuffer hashes or game assets.
            if(frame==1u || frame%120u==0u)
                m2vr::LogEvent("model2_vr_original_eye_no_rgb_parallax",
                    frame,scene_draws_,mirrored_draws_,0u);
        }
        pending_present_reason_=reason;
        if(reason)PrepareOriginalMono(d,frame,reason);
    }
    void ReportVerifiedCpuWorld(std::uint64_t frame,std::uint32_t reason,
                                std::uint32_t draw_count)noexcept{
        if(!frame)return;
        std::lock_guard lock(mu_);
        if(!health_.Valid())health_.Create(GetCurrentProcessId());
        if(health_.Valid()){
            const std::array<std::uint32_t,4> none{};
            // No speculative GPU Draw family attribution for CPU-world
            // frames. Both source paths now advance the same frame sequence.
            health_.Publish(frame,reason,reason==0u?draw_count:0u,
                            0u,0u,none);
        }
    }
    void DiscardPreparedForCpuWorld(std::uint64_t frame)noexcept{
        if(!enabled_ || !frame)return;
        std::lock_guard lock(mu_);
        if(pending_present_frame_==frame)FinishFrame();
    }
    void FinishPresent(std::uint64_t frame,HRESULT original_result)noexcept{
        if(!enabled_ || !frame)return;
        std::lock_guard lock(mu_);
        // A missing/mismatched pre-Present stage cannot publish a previous
        // frame just because the game completed a later Present.
        const bool coherent=pending_present_frame_==frame;
        // A genuine Query/Surface/Palette source may become invalid AFTER
        // PreparePresent staged the eye images but BEFORE original Present
        // completed. Never publish those stale GameStereo surfaces.
        const std::uint32_t prepared=coherent
            ? (source_original_failed_
                ? SourceFailureReason()
                : pending_present_reason_)
            : 4u;
        const bool original_ok=SUCCEEDED(original_result);
        const bool pose_live=coherent && prepared==0u && original_ok
            ? LatchedStereoPoseStillLive() : true;
        std::uint32_t reason=m2vr::producerhealth::FinalPresentReason(
            prepared,original_ok,pose_live);
        if(!original_ok){
            // Log a transition and bounded heartbeat, not a 60fps error
            // flood on a lost D3D9 device.
            if(original_result!=last_failed_present_ ||
               frame==1u || frame%120u==0u)
                m2vr::LogEvent("model2_vr_original_present_failed",
                              frame,static_cast<std::uint32_t>(original_result),
                              prepared,0u);
            last_failed_present_=original_result;
        }else last_failed_present_=S_OK;
        if(m2vr::producerhealth::MayPublishGameStereo(reason)){
            if(!writer_ready_)writer_ready_=Model2VR_OpenStereoWriter()!=FALSE;
            if(!writer_ready_ || !pose_ticket_.sequence ||
               !Model2VR_SubmitStereoRGBAWithPose(
                   rgba_[0].data(),rgba_[1].data(),frame,
                   m2vr::transport::kWidth,m2vr::transport::kHeight,
                   m2vr::transport::kPitch,pose_ticket_.sequence))reason=128u;
        }
        if(reason && original_ok && pending_mono_ready_){
            // Only the original successful Present authorizes sending
            // a mono backbuffer. A missing/stale headset invalidates it.
            const bool mono_pose_live=LivePoseNow();
            if(m2vr::daytona::CanPublishOriginalMono(
                   pending_mono_ready_,original_ok,false,mono_pose_live)){
                if(!writer_ready_)writer_ready_=Model2VR_OpenStereoWriter()!=FALSE;
                if(writer_ready_ && Model2VR_SubmitOriginalGameMonoRGBA(
                    mono_rgba_.data(),frame,m2vr::transport::kWidth,
                    m2vr::transport::kHeight,m2vr::transport::kPitch)){
                    // Distinct successful MONO state, not fake GameStereo.
                    reason=m2vr::producerhealth::OriginalMonoFallback;
                }else{
                    reason|=m2vr::producerhealth::TransportFailed;
                }
            }else reason|=m2vr::producerhealth::PoseExpired;
        }
        // Health is committed after the *actual original* Present outcome.
        // x64 may revoke a cached older eye frame on a newer game failure.
        ReportFrame(frame,reason);
        FinishFrame();
    }
private:
    void ReportFrame(std::uint64_t frame,std::uint32_t reason)noexcept{
        if(!frame)return;
        if(!health_.Valid())health_.Create(GetCurrentProcessId());
        if(health_.Valid())health_.Publish(frame,reason,scene_draws_,
                                          mirrored_draws_,mirrored_clears_,
                                          mirrored_family_);
        const bool first=reason==0u && !first_stereo_published_;
        const bool first_mono=reason==m2vr::producerhealth::OriginalMonoFallback &&
                               !first_mono_published_;
        // Every 120 original Presents (roughly 2s at 60 Hz), plus the
        // first successful game source. The launcher keeps the CSV locally.
        if(frame==1u || frame%120u==0u || first || first_mono){
            const std::uint64_t replay_count=
                (std::uint64_t{mirrored_clears_}<<32)|mirrored_draws_;
            m2vr::LogEvent("model2_vr_producer_frame",frame,reason,
                           scene_draws_,replay_count);
            m2vr::LogEvent("model2_vr_surface_updates",frame,
                           mirrored_stretches_,mirrored_fills_,mirrored_updates_);
            m2vr::LogEvent("model2_vr_aux_surface_chain",frame,
                           mirrored_aux_draws_,mirrored_aux_blits_,0u);
            if(scene_candidates_){
                m2vr::LogEvent("model2_vr_scene_gate",frame,scene_candidates_,
                               scene_draws_,scene_rejections_[2]);
                for(std::size_t reason=1;reason<scene_rejections_.size();++reason)
                    if(scene_rejections_[reason])
                        m2vr::LogEvent("model2_vr_scene_reject_reason",frame,
                                       reason,scene_rejections_[reason],0u);
            }
            if(reason==m2vr::producerhealth::OriginalMonoFallback){
                m2vr::LogEvent("model2_vr_original_mono_fallback",frame,
                               pending_mono_source_reason_,mirrored_draws_,
                               (std::uint64_t{mono_width_}<<32)|mono_height_);
                // Aggregates alone, not copyrighted game screen pixels:
                // black/flat original backbuffer versus visible varied game.
                m2vr::LogEvent("model2_vr_original_mono_content",frame,
                               mono_evidence_.nonblack,mono_evidence_.varied,
                               mono_evidence_.sampled);
            }
            if(first || first_mono)m2vr::FlushLog();
        }
        if(first)first_stereo_published_=true;
        if(first_mono)first_mono_published_=true;
    }
    bool LivePoseNow()noexcept {
        m2vr::pose::Frame frame{};
        if(!Model2VR_ReadPredictedEyeViews(&frame))return false;
        LARGE_INTEGER ticks{},frequency{};
        if(!QueryPerformanceCounter(&ticks) ||
           !QueryPerformanceFrequency(&frequency) ||
           ticks.QuadPart<=0 || frequency.QuadPart<=0)return false;
        return m2vr::daytona::AdmitLiveEyePose(
            frame,static_cast<std::uint64_t>(ticks.QuadPart),
            static_cast<std::uint64_t>(frequency.QuadPart)).valid;
    }
    bool LatchedStereoPoseStillLive()noexcept {
        if(!pose_admitted_ || !pose_ticket_.published_qpc)return false;
        m2vr::pose::Frame newest{};
        if(!Model2VR_ReadPredictedEyeViews(&newest))return false;
        LARGE_INTEGER ticks{},frequency{};
        if(!QueryPerformanceCounter(&ticks) ||
           !QueryPerformanceFrequency(&frequency) ||
           ticks.QuadPart<=0 || frequency.QuadPart<=0)return false;
        return m2vr::daytona::OriginalStereoPoseStillLiveAtPresent(
            pose_ticket_,newest,
            static_cast<std::uint64_t>(ticks.QuadPart),
            static_cast<std::uint64_t>(frequency.QuadPart));
    }
    bool LivePoseForGameFrame()noexcept {
        if(pose_checked_)return pose_admitted_;
        pose_checked_=true;
        pose_admitted_=false;
        pose_ticket_={};
        m2vr::pose::Frame frame{};
        if(!Model2VR_ReadPredictedEyeViews(&frame))return false;
        LARGE_INTEGER ticks{},frequency{};
        if(!QueryPerformanceCounter(&ticks) ||
           !QueryPerformanceFrequency(&frequency) ||
           ticks.QuadPart<=0 || frequency.QuadPart<=0)return false;
        // These eyes are generated at the ORIGINAL Draw. A newly tracked
        // Present pose must not retroactively authorize stale eye pixels.
        const auto admitted=m2vr::daytona::AdmitOriginalGpuDrawEyePose(
            frame,static_cast<std::uint64_t>(ticks.QuadPart),
            static_cast<std::uint64_t>(frequency.QuadPart));
        pose_admitted_=admitted.valid &&
            m2vr::daytona::CanTagGameStereoPose(admitted.sequence);
        if(pose_admitted_){
            pose_ticket_=m2vr::daytona::OriginalSourcePoseTicket::FromDraw(frame);
            ipd_scale_=admitted.ipd_scale;
            calibrated_source_pose_=frame;
        }
        return pose_admitted_;
    }
    void FinishFrame()noexcept{
        pending_present_frame_=0u;pending_present_reason_=0u;
        source_original_failed_=false;
        original_camera_com_unsafe_=false;
        pending_mono_ready_=false;pending_mono_source_reason_=0u;
        frame_started_=false;main_world_ready_=false;scene_draws_=0;
        main_depth_ready_=false;aux_depth_ready_=false;
        mirrored_draws_=0;mirrored_clears_=0;
        mirrored_stretches_=0;mirrored_fills_=0;mirrored_updates_=0;
        mirrored_aux_draws_=0;mirrored_aux_blits_=0;
        aux_frame_started_=false;
        scene_candidates_=0;
        scene_rejections_.fill(0u);
        mirrored_family_.fill(0u);
        pose_checked_=false;pose_admitted_=false;pose_ticket_={};
        calibrated_pose_ready_=false;calibrated_source_pose_={};calibrated_pose_={};
        calibrated_world_kind_=0u;calibrated_clip_epoch_.Reset();calibrated_sky_epoch_.Reset();
        calibrated_fixed_view_ready_=false;
        calibrated_targets_.NextFrame();
        surface_pending_method_=0;surface_pending_owner_=0;
    }
    static D3DVIEWPORT9 Clip(D3DVIEWPORT9 vp,UINT w,UINT h)noexcept {
        if(vp.X>=w||vp.Y>=h){vp.X=0;vp.Y=0;vp.Width=w;vp.Height=h;}
        else{
            vp.Width=(std::min)(vp.Width,w-vp.X);
            vp.Height=(std::min)(vp.Height,h-vp.Y);
        }
        if(!vp.Width||!vp.Height){vp.X=0;vp.Y=0;vp.Width=w;vp.Height=h;}
        return vp;
    }
    D3DVIEWPORT9 ClippedViewport(D3DVIEWPORT9 vp)const noexcept{
        return Clip(vp,width_,height_);
    }
    // Admit the physical main depth only when the game actually binds it.
    // A previously started auxiliary eye frame cannot swap to unrelated Z.
    bool MainDepthMatches(IDirect3DSurface9* depth)noexcept{
        if(!depth || !eyes_[0].depth || !eyes_[1].depth)return false;
        D3DSURFACE_DESC actual{},left{},right{};
        if(FAILED(depth->GetDesc(&actual)) ||
           FAILED(eyes_[0].depth->GetDesc(&left)) ||
           FAILED(eyes_[1].depth->GetDesc(&right)) ||
           !m2vr::daytona::SameEyeDepthLayout(actual,left) ||
           !m2vr::daytona::SameEyeDepthLayout(actual,right))return false;
        if(main_depth_)return main_depth_==depth;
        if(aux_frame_started_ && aux_original_depth_ &&
           aux_original_depth_!=depth)return false;
        main_depth_=depth;
        main_depth_->AddRef();
        return true;
    }
    const m2vr::daytona::CameraRule* ResolveSourceRule(IDirect3DDevice9* d,
        unsigned family,unsigned caller,bool backbuffer)noexcept{
        if(!calibrated_profile_.contextual)return calibrated_profile_.Rule(family,caller);
        // A physical draw may share its code address with an unrelated
        // HUD or auxiliary pass. Do not select by caller alone in V4.
        IDirect3DVertexShader9* vs=nullptr;IDirect3DPixelShader9* ps=nullptr;
        const m2vr::daytona::CameraRule* result=nullptr;
        try{
            m2vr::daytona::CameraDrawContext ctx{};
            DWORD z=0,blend=0;
            if(SUCCEEDED(d->GetRenderState(D3DRS_ZENABLE,&z))&&z<=D3DZB_USEW&&
               SUCCEEDED(d->GetRenderState(D3DRS_ALPHABLENDENABLE,&blend))&&blend<=1u&&
               SUCCEEDED(d->GetVertexShader(&vs))&&SUCCEEDED(d->GetPixelShader(&ps))&&
               calibrated_vs_ids_.Digest(vs,ctx.source_vs)&&calibrated_ps_ids_.Digest(ps,ctx.source_ps)){
                ctx.target_kind=backbuffer?1u:2u;ctx.z_mode=z+1u;ctx.blend_mode=blend;
                ctx.geometry=m2vr::drawprobe::ThreadProjectDrawCorrelator().CommonGeometryCommand(
                    m2vr::drawprobe::CurrentProjectDrawEpoch());
                result=calibrated_profile_.Resolve(family,caller,ctx);
            }
        }catch(...){result=nullptr;}
        Drop(vs);Drop(ps);return result;
    }
    bool ConsumeSurfaceReplay(unsigned method)noexcept{
        if(!profile_requested_)return true;
        if(!profile_valid_||surface_pending_method_!=method||
           surface_pending_owner_!=GetCurrentThreadId())return false;
        surface_pending_method_=0;surface_pending_owner_=0;
        return true;
    }
    struct StrictTransferTarget {
        std::array<IDirect3DSurface9*,2> eye{};
        bool* ready=nullptr;bool* world=nullptr;UINT width=0,height=0;
    };
    bool TransferTarget(IDirect3DDevice9* d,IDirect3DSurface9* source,
                        bool create,StrictTransferTarget& out)noexcept{
        if(source==backbuffer_){
            out={{eyes_[0].color,eyes_[1].color},&frame_started_,&main_world_ready_,width_,height_};
            return out.eye[0]&&out.eye[1];
        }
        auto* entry=calibrated_targets_.Color(d,source,create);
        if(!entry)return false;
        out={entry->eye,&entry->ready,&entry->world,entry->desc.Width,entry->desc.Height};return true;
    }
    bool EnsureAuxiliary(IDirect3DDevice9* d,IDirect3DSurface9* target,
                         IDirect3DSurface9* depth){
        if(!target || !depth || target==backbuffer_ || !backbuffer_)
            return false;
        if(aux_original_)return aux_original_==target &&
            aux_original_depth_==depth && aux_eyes_[0].color &&
            aux_eyes_[1].color;
        D3DSURFACE_DESC color_desc{},depth_desc{},main_desc{};
        if(FAILED(target->GetDesc(&color_desc)) ||
           FAILED(depth->GetDesc(&depth_desc)) ||
           FAILED(backbuffer_->GetDesc(&main_desc)) ||
           !m2vr::daytona::SourceCompatibleWithMain(
                color_desc,depth_desc,main_desc))return false;
        std::array<Surface,2> created{};
        const bool shared_depth=depth==main_depth_ || !main_depth_;
        bool ok=true;
        for(unsigned eye=0;eye<2;++eye){
            if(FAILED(d->CreateRenderTarget(width_,height_,color_desc.Format,
                     color_desc.MultiSampleType,color_desc.MultiSampleQuality,
                     FALSE,&created[eye].color,nullptr))){
                ok=false;break;
            }
            if(shared_depth){
                created[eye].depth=eyes_[eye].depth;
                created[eye].depth->AddRef();
            }else if(FAILED(d->CreateDepthStencilSurface(width_,height_,
                  depth_desc.Format,depth_desc.MultiSampleType,
                  depth_desc.MultiSampleQuality,TRUE,
                  &created[eye].depth,nullptr))){
                ok=false;break;
            }
        }
        if(!ok){
            for(auto& eye:created)eye.Clear();
            return false;
        }
        for(unsigned eye=0;eye<2;++eye){
            aux_eyes_[eye].color=created[eye].color;
            aux_eyes_[eye].depth=created[eye].depth;
        }
        aux_original_=target;aux_original_->AddRef();
        aux_original_depth_=depth;aux_original_depth_->AddRef();
        return true;
    }
    bool RejectBootstrap(std::uint32_t code,HRESULT hr,
                         const D3DSURFACE_DESC* source=nullptr)noexcept {
        // No repetitive GPU Draw log storm: one first failure per distinct
        // code/HRESULT until the original device is reset or recovers.
        // Code: 1=backbuffer query, 2=backbuffer layout, 3=source RT/DS,
        // 4=multitarget caps, 5=scale plan, 6=color, 7=depth,
        // 8=MSAA resolve, 9=CPU staging. HR=0 denotes a policy gate.
        const auto original_hr=static_cast<std::uint32_t>(hr);
        if(last_bootstrap_reason_!=code || last_bootstrap_hr_!=original_hr){
            m2vr::LogEvent("model2_vr_eye_bootstrap_failure",code,
                original_hr,
                (std::uint64_t{source?source->Width:width_}<<32)|
                    (source?source->Height:height_),
                source?static_cast<std::uint32_t>(source->Format):0u);
            // Preserve the first precise bootstrap failure even when the
            // emulator exits immediately rather than reaching another Present.
            // This only runs on a new failure code/HRESULT, not every Draw.
            m2vr::FlushLog();
            last_bootstrap_reason_=code;
            last_bootstrap_hr_=original_hr;
        }
        return false;
    }
    bool Ensure(IDirect3DDevice9* d){
        if(d==device_ && backbuffer_ && eyes_[0].color&&eyes_[1].color)return true;
        Reset();
        IDirect3DSurface9* back=nullptr;
        const HRESULT back_hr=d->GetBackBuffer(
            0,0,D3DBACKBUFFER_TYPE_MONO,&back);
        if(FAILED(back_hr)||!back)
            return RejectBootstrap(1u,back_hr);
        D3DSURFACE_DESC desc{};
        const HRESULT desc_hr=back->GetDesc(&desc);
        if(FAILED(desc_hr) ||
           desc.Width<320u||desc.Width>2048u ||
           desc.Height<200u||desc.Height>2048u ||
           (desc.Format!=D3DFMT_A8R8G8B8 && desc.Format!=D3DFMT_X8R8G8B8)){
            Drop(back);
            return RejectBootstrap(2u,desc_hr,&desc);
        }
        // Original Daytona rendering can start on a full-size auxiliary
        // render target. Accept its verified format/depth layout; never
        // mistake a small UI or mirror target for the main scene.
        IDirect3DSurface9* current=nullptr;
        IDirect3DSurface9* depth=nullptr;
        D3DSURFACE_DESC source_desc{},dd{};
        // Calibrated mode allocates per-original-target depth independently.
        // A small or depthless offscreen first pass must not prevent stereo
        // bootstrap; its actual Clear/Draw still passes strict target checks.
        if(!profile_requested_ && (FAILED(d->GetRenderTarget(0,&current)) || !current ||
           FAILED(d->GetDepthStencilSurface(&depth)) || !depth ||
           FAILED(current->GetDesc(&source_desc)) ||
           FAILED(depth->GetDesc(&dd)) ||
           !m2vr::daytona::BootstrapTargetCompatible(
               source_desc,dd,desc))){
            Drop(depth);Drop(current);Drop(back);
            return RejectBootstrap(3u,S_OK,&desc);
        }
        const bool source_is_main=current==back;
        const D3DFORMAT depth_format=dd.Format;
        Drop(current);
        D3DCAPS9 caps{};
        const HRESULT caps_hr=d->GetDeviceCaps(&caps);
        if(FAILED(caps_hr) || caps.NumSimultaneousRTs<1u ||
           caps.NumSimultaneousRTs>4u){
            Drop(depth);Drop(back);
            return RejectBootstrap(4u,caps_hr,&desc);
        }
        mrt_slots_=caps.NumSimultaneousRTs;
        vertex_textures_=caps.VertexShaderVersion>=D3DVS_VERSION(3,0);
        max_vs_constants_=caps.MaxVertexShaderConst;
        // If bootstrap began on auxiliary, postpone main DS ownership.
        // Both provisional eye depths are shared with that auxiliary.
        if(source_is_main){main_depth_=depth;main_depth_->AddRef();}
        Drop(depth);
        backbuffer_=back;device_=d;
        width_=desc.Width;height_=desc.Height;
        if(!readback_scale_.Configure(width_,height_)){
            Reset();return RejectBootstrap(5u,S_OK,&desc);
        }
        for(auto& eye:eyes_){
            const HRESULT color_hr=d->CreateRenderTarget(
                width_,height_,desc.Format,desc.MultiSampleType,
                desc.MultiSampleQuality,FALSE,&eye.color,nullptr);
            if(FAILED(color_hr)){
                Reset();return RejectBootstrap(6u,color_hr,&desc);
            }
            if(!profile_requested_){
                const HRESULT depth_hr=d->CreateDepthStencilSurface(
                    width_,height_,depth_format,desc.MultiSampleType,
                    desc.MultiSampleQuality,TRUE,&eye.depth,nullptr);
                if(FAILED(depth_hr)){
                    Reset();return RejectBootstrap(7u,depth_hr,&desc);
                }
            }
            if(desc.MultiSampleType!=D3DMULTISAMPLE_NONE){
                const HRESULT resolve_hr=d->CreateRenderTarget(
                    width_,height_,desc.Format,D3DMULTISAMPLE_NONE,0,
                    FALSE,&eye.resolve,nullptr);
                if(FAILED(resolve_hr)){
                    Reset();return RejectBootstrap(8u,resolve_hr,&desc);
                }
            }
            const HRESULT staging_hr=d->CreateOffscreenPlainSurface(
                width_,height_,desc.Format,D3DPOOL_SYSTEMMEM,
                &eye.staging,nullptr);
            if(FAILED(staging_hr)){
                Reset();return RejectBootstrap(9u,staging_hr,&desc);
            }
        }
        for(auto& pixels:rgba_)pixels.resize(m2vr::transport::kBytesPerEye);
        // A successfully re-created original D3D9 source clears the cached
        // failure, so a later device-loss epoch reports the cause again.
        last_bootstrap_reason_=0u;
        last_bootstrap_hr_=0u;
        return true;
    }
    // Read exactly what the original emulator will present. This executes
    // before its physical Present and NEVER calls another game Draw/Present.
    // A verified stereo pair always wins; this is an explicit HMD flat
    // fallback for unverified scene/material/camera paths.
    bool ReadOriginalBackbuffer(IDirect3DDevice9* d) {
        if(!d)return false;
        IDirect3DSurface9* source=nullptr;
        const HRESULT back_hr=d->GetBackBuffer(
            0u,0u,D3DBACKBUFFER_TYPE_MONO,&source);
        if(FAILED(back_hr) || !source)
            return RejectOriginalMono(m2vr::daytona::OriginalMonoFailure::GetBackbuffer,
                                      back_hr);
        D3DSURFACE_DESC desc{};
        const HRESULT desc_hr=source->GetDesc(&desc);
        const bool packed16=desc.Format==D3DFMT_R5G6B5 ||
                            desc.Format==D3DFMT_X1R5G5B5 ||
                            desc.Format==D3DFMT_A1R5G5B5 ||
                            desc.Format==D3DFMT_A4R4G4B4;
        const bool alternate32=desc.Format==D3DFMT_A8B8G8R8 ||
                               desc.Format==D3DFMT_X8B8G8R8 ||
                               desc.Format==D3DFMT_A2R10G10B10 ||
                               desc.Format==D3DFMT_A2B10G10R10;
        if(FAILED(desc_hr) || desc.Width<320u ||
           desc.Width>m2vr::daytona::ReadbackScalePlan::kMaxSourceSide ||
           desc.Height<200u ||
           desc.Height>m2vr::daytona::ReadbackScalePlan::kMaxSourceSide ||
           std::uint64_t{desc.Width}*desc.Height>
               m2vr::daytona::ReadbackScalePlan::kMaxSourcePixels ||
           (!packed16 && !alternate32 &&
            desc.Format!=D3DFMT_A8R8G8B8 &&
            desc.Format!=D3DFMT_X8R8G8B8)){
            Drop(source);
            return RejectOriginalMono(m2vr::daytona::OriginalMonoFailure::BackbufferLayout,
                                      desc_hr,&desc);
        }
        // Cache resources across 60Hz game Presents. Re-create only when
        // the original swapchain layout changes (or on D3D9 Reset).
        const bool changed=!mono_staging_ || desc.Width!=mono_width_ ||
            desc.Height!=mono_height_ || desc.Format!=mono_format_ ||
            desc.MultiSampleType!=mono_sample_;
        if(changed){
            Drop(mono_resolve_);Drop(mono_staging_);
            mono_width_=mono_height_=0u;
            if(!mono_scale_.Configure(desc.Width,desc.Height)){
                Drop(source);
                return RejectOriginalMono(m2vr::daytona::OriginalMonoFailure::ScalePlan,
                                          S_OK,&desc);
            }
            HRESULT create_hr=d->CreateOffscreenPlainSurface(
                desc.Width,desc.Height,desc.Format,D3DPOOL_SYSTEMMEM,
                &mono_staging_,nullptr);
            if(FAILED(create_hr)){
                Drop(source);
                return RejectOriginalMono(m2vr::daytona::OriginalMonoFailure::CreateStaging,
                                          create_hr,&desc);
            }
            if(desc.MultiSampleType!=D3DMULTISAMPLE_NONE){
                create_hr=d->CreateRenderTarget(
                    desc.Width,desc.Height,desc.Format,
                    D3DMULTISAMPLE_NONE,0u,FALSE,&mono_resolve_,nullptr);
                if(FAILED(create_hr)){
                    Drop(mono_staging_);Drop(source);
                    return RejectOriginalMono(m2vr::daytona::OriginalMonoFailure::CreateResolve,
                                              create_hr,&desc);
                }
            }
            mono_width_=desc.Width;mono_height_=desc.Height;
            mono_format_=desc.Format;mono_sample_=desc.MultiSampleType;
        }
        IDirect3DSurface9* readback=source;
        if(mono_resolve_){
            const HRESULT resolved=d->StretchRect(
                source,nullptr,mono_resolve_,nullptr,D3DTEXF_NONE);
            if(FAILED(resolved)){
                Drop(source);
                return RejectOriginalMono(m2vr::daytona::OriginalMonoFailure::Resolve,
                                          resolved,&desc);
            }
            readback=mono_resolve_;
        }
        const HRESULT transfer=d->GetRenderTargetData(readback,mono_staging_);
        if(FAILED(transfer)){
            Drop(source);
            return RejectOriginalMono(m2vr::daytona::OriginalMonoFailure::Readback,
                                      transfer,&desc);
        }
        Drop(source);
        // Allocate before locking the original staging surface so an
        // allocation failure cannot strand D3D9's CPU lock.
        if(mono_rgba_.size()!=m2vr::transport::kBytesPerEye)
            mono_rgba_.resize(m2vr::transport::kBytesPerEye);
        D3DLOCKED_RECT locked{};
        const HRESULT lock_hr=mono_staging_->LockRect(
            &locked,nullptr,D3DLOCK_READONLY);
        if(FAILED(lock_hr))
            return RejectOriginalMono(m2vr::daytona::OriginalMonoFailure::Lock,
                                      lock_hr,&desc);
        // Preserve original 16-bit RGB frame content too: a 565/555/4444
        // emulator backbuffer is not a reason to display host clear colors.
        m2vr::daytona::OriginalPacked16Layout packed_layout=
            m2vr::daytona::OriginalPacked16Layout::R5G6B5;
        if(desc.Format==D3DFMT_X1R5G5B5)
            packed_layout=m2vr::daytona::OriginalPacked16Layout::X1R5G5B5;
        else if(desc.Format==D3DFMT_A1R5G5B5)
            packed_layout=m2vr::daytona::OriginalPacked16Layout::A1R5G5B5;
        else if(desc.Format==D3DFMT_A4R4G4B4)
            packed_layout=m2vr::daytona::OriginalPacked16Layout::A4R4G4B4;
        const auto* locked_pixels=
            static_cast<const std::uint8_t*>(locked.pBits);
        const auto alt32_layout=
            (desc.Format==D3DFMT_A8B8G8R8 ||
             desc.Format==D3DFMT_X8B8G8R8)
            ?m2vr::daytona::OriginalAlternate32Layout::Rgba8
            :(desc.Format==D3DFMT_A2R10G10B10
              ?m2vr::daytona::OriginalAlternate32Layout::A2R10G10B10
              :m2vr::daytona::OriginalAlternate32Layout::A2B10G10R10);
        const bool ready=packed16
            ?mono_scale_.ConvertPacked16(
                locked_pixels,locked.Pitch,mono_rgba_.data(),
                mono_rgba_.size(),packed_layout)
            :(alternate32
                ?mono_scale_.ConvertAlternate32(
                    locked_pixels,locked.Pitch,mono_rgba_.data(),
                    mono_rgba_.size(),alt32_layout)
                :mono_scale_.Convert(
                    locked_pixels,locked.Pitch,mono_rgba_.data(),
                    mono_rgba_.size()));
        mono_staging_->UnlockRect();
        if(!ready)
            return RejectOriginalMono(m2vr::daytona::OriginalMonoFailure::Convert,
                                      S_OK,&desc);
        last_mono_failure_stage_=0u;last_mono_failure_hr_=0u;
        mono_evidence_=m2vr::daytona::InspectOriginalMonoRGBA(
            mono_rgba_.data(),mono_rgba_.size(),m2vr::transport::kWidth,
            m2vr::transport::kHeight,m2vr::transport::kPitch);
        return true;
    }
    bool RejectOriginalMono(m2vr::daytona::OriginalMonoFailure stage,HRESULT hr,
                            const D3DSURFACE_DESC* desc=nullptr) noexcept {
        const auto stage_code=static_cast<std::uint32_t>(stage);
        const auto error=static_cast<std::uint32_t>(hr);
        if(stage_code!=last_mono_failure_stage_ || error!=last_mono_failure_hr_){
            m2vr::LogEvent("model2_vr_original_mono_capture_failure",
                stage_code,error,
                (std::uint64_t{desc?desc->Width:0u}<<32)|
                    (desc?desc->Height:0u),
                desc?static_cast<std::uint32_t>(desc->Format):0u);
            m2vr::FlushLog();
            last_mono_failure_stage_=stage_code;last_mono_failure_hr_=error;
        }
        return false;
    }
    void PrepareOriginalMono(IDirect3DDevice9* d,std::uint64_t frame,
                             std::uint32_t stereo_rejection) {
        if(pending_mono_ready_)return;
        if(!m2vr::daytona::CanStageOriginalMono(
                enabled_,d!=nullptr,stereo_rejection!=0u,
                LivePoseNow(),frame))return;
        pending_mono_ready_=ReadOriginalBackbuffer(d);
        if(pending_mono_ready_){
            pending_mono_source_reason_=stereo_rejection;
        }else if(!first_mono_published_ || frame%120u==0u){
            // A missing original 2D source is separately distinguishable
            // from an OpenXR host which merely draws its two clear colors.
            m2vr::LogEvent("model2_vr_original_mono_readback_unavailable",
                           frame,stereo_rejection,0u,0u);
        }
    }
    bool ConvertBGRA(const D3DLOCKED_RECT& source,
                     std::vector<std::uint8_t>& output)noexcept{
        // Original D3D9 staging surfaces are BGRA8 and may have padded rows.
        // Reject an invalid or negative driver pitch rather than treating
        // it as an enormous positive offset into an unmapped buffer.
        return readback_scale_.Convert(
            static_cast<const std::uint8_t*>(source.pBits),
            source.Pitch,output.data(),output.size());
    }
    void Reset()noexcept{
        Drop(mono_resolve_);Drop(mono_staging_);
        mono_width_=mono_height_=0u;
        last_mono_failure_stage_=last_mono_failure_hr_=0u;
        mono_scale_=m2vr::daytona::ReadbackScalePlan{};
        mono_evidence_={};
        calibrated_vs_ids_.Reset();calibrated_ps_ids_.Reset();
        calibrated_shaders_.Reset();
        calibrated_targets_.Reset();
        for(auto& eye:aux_eyes_)eye.Clear();
        Drop(aux_original_);Drop(aux_original_depth_);
        for(auto& eye:eyes_)eye.Clear();
        Drop(main_depth_);Drop(backbuffer_);
        device_=nullptr;width_=height_=0u;mrt_slots_=0u;
        readback_scale_=m2vr::daytona::ReadbackScalePlan{};
        FinishFrame();
    }
    std::mutex mu_;
    m2vr::producerhealth::Link health_;
    bool enabled_=false,frame_started_=false,writer_ready_=false;
    bool main_world_ready_=false;
    bool source_original_failed_=false,original_camera_com_unsafe_=false;
    std::uint64_t pending_present_frame_=0u;
    std::uint32_t pending_present_reason_=0u;
    HRESULT last_failed_present_=S_OK;
    bool pose_checked_=false,pose_admitted_=false;
    m2vr::daytona::OriginalSourcePoseTicket pose_ticket_{};
    bool first_stereo_published_=false,first_mono_published_=false;
    bool pending_mono_ready_=false;
    std::uint32_t pending_mono_source_reason_=0u;
    std::uint32_t last_mono_failure_stage_=0u,last_mono_failure_hr_=0u;
    std::uint32_t last_bootstrap_reason_=0u,last_bootstrap_hr_=0u;
    bool profile_requested_=false,profile_valid_=false,calibrated_pose_ready_=false;
    bool restore_failed_=false,vertex_textures_=false;
    unsigned surface_pending_method_=0;
    DWORD surface_pending_owner_=0;
    m2vr::daytona::CalibratedTargetPool calibrated_targets_{};
    m2vr::daytona::ShaderVariantCache calibrated_shaders_{};
    m2vr::daytona::OriginalShaderIdentityCache<IDirect3DVertexShader9> calibrated_vs_ids_{};
    m2vr::daytona::OriginalShaderIdentityCache<IDirect3DPixelShader9> calibrated_ps_ids_{};
    unsigned max_vs_constants_=0;
    m2vr::daytona::CameraProfile calibrated_profile_{};
    unsigned calibrated_world_kind_=0u;
    bool calibrated_fixed_view_ready_=false;
    m2vr::daytona::CameraMatrix calibrated_fixed_view_{},calibrated_fixed_projection_{};
    m2vr::vrbridge::OriginalProjectedCameraEpoch calibrated_clip_epoch_{},calibrated_sky_epoch_{};
    m2vr::vr::Model2HeadRecenter calibrated_origin_{};
    m2vr::pose::Frame calibrated_source_pose_{},calibrated_pose_{};
    float ipd_scale_=1.f;
    UINT width_=0,height_=0;
    DWORD mrt_slots_=0u;
    std::uint32_t mirrored_draws_=0u,mirrored_clears_=0u;
    std::uint32_t mirrored_stretches_=0u,mirrored_fills_=0u;
    std::uint32_t mirrored_updates_=0u;
    std::uint32_t mirrored_aux_draws_=0u,mirrored_aux_blits_=0u;
    bool aux_frame_started_=false;
    bool main_depth_ready_=false,aux_depth_ready_=false;
    std::array<std::uint32_t,4> mirrored_family_{};
    float shift_=0.10f;
    unsigned scene_draws_=0,scene_candidates_=0;
    std::array<std::uint32_t,m2vr::daytona::kShaderCandidateReasons>
        scene_rejections_{};
    IDirect3DDevice9* device_=nullptr; // non-owning, Reset hook releases
    IDirect3DSurface9* backbuffer_=nullptr;
    IDirect3DSurface9* main_depth_=nullptr;
    // One full-size, source-proven auxiliary pass per device generation.
    IDirect3DSurface9* aux_original_=nullptr;
    IDirect3DSurface9* aux_original_depth_=nullptr;
    std::array<Surface,2> aux_eyes_{};
    std::array<Surface,2> eyes_{};
    std::array<std::vector<std::uint8_t>,2> scratch_{};
    std::array<std::vector<std::uint8_t>,2> rgba_{};
    m2vr::daytona::ReadbackScalePlan readback_scale_{};
    // Purely original mono backbuffer capture for flat HMD fallback.
    // Never aliases either independent stereo render target.
    IDirect3DSurface9* mono_resolve_=nullptr;
    IDirect3DSurface9* mono_staging_=nullptr;
    UINT mono_width_=0u,mono_height_=0u;
    D3DFORMAT mono_format_=D3DFMT_UNKNOWN;
    D3DMULTISAMPLE_TYPE mono_sample_=D3DMULTISAMPLE_NONE;
    m2vr::daytona::ReadbackScalePlan mono_scale_{};
    std::vector<std::uint8_t> mono_rgba_;
    m2vr::daytona::OriginalMonoContentEvidence mono_evidence_{};
};
EyeClones g_eye;
} // namespace

namespace m2vr::daytona {
bool IsEyeReplayActive()noexcept{return g_in_eye_replay;}
bool AcceptCalibratedTargetCoverage(std::uint32_t flags,std::uint32_t unknown,
    std::uint32_t bad_depth,std::uint64_t draws)noexcept{
    return g_eye.AcceptCalibratedCoverage(flags,unknown,bad_depth,draws);
}
void Configure(bool enabled,std::uint32_t shift)noexcept{
    g_eye.Configure(enabled,shift);
}
void MirrorDraw(IDirect3DDevice9* d,D3DPRIMITIVETYPE p,UINT n,
                const void* v,UINT stride,std::uint32_t caller,
                OriginalDrawUP original)noexcept{
    try {g_eye.Draw(d,p,n,v,stride,caller,original);}
    catch(...){g_eye.AbortReplay();}
}
void MirrorPrimitive(IDirect3DDevice9* d,D3DPRIMITIVETYPE p,UINT start,
                     UINT count,std::uint32_t caller,OriginalDrawPrimitive original)noexcept{
    try{g_eye.Primitive(d,p,start,count,caller,original);}
    catch(...){g_eye.AbortReplay();}
}
void MirrorIndexed(IDirect3DDevice9* d,D3DPRIMITIVETYPE p,INT base,
                   UINT min,UINT num,UINT start,UINT count,
                   std::uint32_t caller,OriginalDrawIndexed original)noexcept{
    try{g_eye.Indexed(d,p,base,min,num,start,count,caller,original);}
    catch(...){g_eye.AbortReplay();}
}
void MirrorIndexedUP(IDirect3DDevice9* d,D3DPRIMITIVETYPE p,UINT min,
                     UINT num,UINT count,const void* indices,D3DFORMAT format,
                     const void* vertices,UINT stride,
                     std::uint32_t caller,OriginalDrawIndexedUP original)noexcept{
    try{g_eye.IndexedUP(d,p,min,num,count,indices,format,vertices,stride,caller,original);}
    catch(...){g_eye.AbortReplay();}
}
void MarkFailedOriginalSurface(std::uint32_t method,
                               std::uint32_t original_hresult)noexcept{
    g_eye.MarkFailedOriginalSurface(method,original_hresult);
}
void MarkOriginalLineageMismatch()noexcept{
    g_eye.MarkOriginalLineageMismatch();
}
void MarkOriginalCameraComLifetimeUnsafe()noexcept{
    g_eye.MarkOriginalCameraComLifetimeUnsafe();
}
void MarkOriginalTextureUploadAfterEyes()noexcept{
    g_eye.MarkOriginalTextureUploadAfterEyes();
}
void MarkOriginalGpuSurfaceMutationAfterEyes(std::uint32_t method)noexcept{
    g_eye.MarkOriginalGpuSurfaceMutationAfterEyes(method);
}
void MarkOriginalPaletteMutationAfterEyes(std::uint32_t method)noexcept{
    g_eye.MarkOriginalPaletteMutationAfterEyes(method);
}
void MarkOriginalBufferMutationAfterEyes(std::uint32_t family)noexcept{
    g_eye.MarkOriginalBufferMutationAfterEyes(family);
}
void MarkFailedOriginalClear(std::uint32_t flags,
                             std::uint32_t original_hresult)noexcept{
    g_eye.MarkFailedOriginalClear(flags,original_hresult);
}
void MirrorClear(IDirect3DDevice9* d,DWORD count,const D3DRECT* rects,
                 DWORD flags,D3DCOLOR color,float z,DWORD stencil,
                 OriginalClear original)noexcept{
    try{g_eye.Clear(d,count,rects,flags,color,z,stencil,original);}
    catch(...){g_eye.AbortReplay();}
}
void MirrorUpdateSurface(IDirect3DDevice9* d,IDirect3DSurface9* src,
                         const RECT* src_rect,IDirect3DSurface9* dst,
                         const POINT* dst_point,
                         OriginalUpdateSurface original)noexcept{
    try{g_eye.UpdateSurface(d,src,src_rect,dst,dst_point,original);}
    catch(...){g_eye.AbortReplay();}
}
void MirrorStretchRect(IDirect3DDevice9* d,IDirect3DSurface9* src,
                       const RECT* src_rect,IDirect3DSurface9* dst,
                       const RECT* dst_rect,D3DTEXTUREFILTERTYPE filter,
                       OriginalStretchRect original)noexcept{
    try{g_eye.StretchRect(d,src,src_rect,dst,dst_rect,filter,original);}
    catch(...){g_eye.AbortReplay();}
}
void MirrorColorFill(IDirect3DDevice9* d,IDirect3DSurface9* dst,
                     const RECT* rect,D3DCOLOR color,
                     OriginalColorFill original)noexcept{
    try{g_eye.ColorFill(d,dst,rect,color,original);}
    catch(...){g_eye.AbortReplay();}
}
void PrepareFrameBeforePresent(IDirect3DDevice9* d,std::uint64_t frame,
                               bool verified_cpu_world_pending)noexcept{
    try{g_eye.PreparePresent(d,frame,verified_cpu_world_pending);}
    catch(...){g_eye.AbortReplay();}
}
void FinishFrameAfterPresent(std::uint64_t frame,HRESULT hr)noexcept{
    try{g_eye.FinishPresent(frame,hr);}
    catch(...){g_eye.AbortReplay();}
}
void DiscardPreparedFrameAfterCpuWorld(std::uint64_t frame)noexcept{
    try{g_eye.DiscardPreparedForCpuWorld(frame);}
    catch(...){g_eye.AbortReplay();}
}
void ReportVerifiedCpuWorldPresent(std::uint64_t frame,std::uint32_t reason,
                                   std::uint32_t draw_count)noexcept{
    try{g_eye.ReportVerifiedCpuWorld(frame,reason,draw_count);}
    catch(...){g_eye.AbortReplay();}
}
void MarkFailedOriginalScene(std::uint32_t transition,
                             std::uint32_t original_hresult) noexcept{
    g_eye.MarkFailedOriginalScene(transition,original_hresult);
}
void MarkFailedOriginalDraw(std::uint32_t family,
                            std::uint32_t original_hresult) noexcept{
    g_eye.MarkFailedOriginalDraw(family,original_hresult);
}
void ResetResources()noexcept{g_eye.ResetExternal();}
}
