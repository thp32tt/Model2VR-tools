#pragma once
// Independent original RT/DS identities, bounded to a single D3D9 device.
// No auxiliary surface is treated as a static mono texture after a write.
#include <d3d9.h>
#include <array>
#include <cstdint>
#include <cstddef>
namespace m2vr::daytona {
template<class T> inline void ReleaseTarget(T*& p) noexcept {if(p){p->Release();p=nullptr;}}
struct CalibratedColorTarget {
    IDirect3DSurface9* source=nullptr;
    IDirect3DTexture9* texture=nullptr;
    std::array<IDirect3DSurface9*,2> eye{};
    std::array<IDirect3DTexture9*,2> eye_texture{};
    D3DSURFACE_DESC desc{};
    bool ready=false,world=false;
    std::uint64_t touched=0;
    void Reset()noexcept{
        for(auto& p:eye)ReleaseTarget(p);
        for(auto& p:eye_texture)ReleaseTarget(p);
        ReleaseTarget(texture);ReleaseTarget(source);ready=false;world=false;desc={};touched=0;
    }
};
// A D3D9 depth surface may be larger than its color target. Track
// only rectangles actually initialized in both eyes, never the bounding
// box of two incomparable clears. At most eight nondominated extents.
struct EyeDepthCoverage {
    std::array<std::array<UINT,2>,8> extents{};
    bool Covers(const D3DVIEWPORT9& v)const noexcept{
        if(!v.Width||!v.Height)return false;
        for(const auto& e:extents)
            if(std::uint64_t(v.X)+v.Width<=e[0]&&
               std::uint64_t(v.Y)+v.Height<=e[1])return true;
        return false;
    }
    void Record(UINT w,UINT h)noexcept{
        if(!w||!h)return;
        if(Covers(D3DVIEWPORT9{0,0,w,h,0.f,1.f}))return;
        for(auto& e:extents)if(e[0]<=w&&e[1]<=h)e={};
        for(auto& e:extents)if(!e[0]){e={w,h};return;}
    }
};
inline bool EyeDepthCompatible(const D3DSURFACE_DESC& color,
                              const D3DSURFACE_DESC& depth)noexcept{
    return depth.Width>=color.Width&&depth.Height>=color.Height&&
        depth.MultiSampleType==color.MultiSampleType&&
        depth.MultiSampleQuality==color.MultiSampleQuality;
}
inline bool EyeFullClearScissor(DWORD enabled,const RECT& r,
                                UINT w,UINT h)noexcept{
    return enabled==FALSE||(enabled==TRUE&&r.left<=0&&r.top<=0&&
        std::int64_t(r.right)>=w&&std::int64_t(r.bottom)>=h);
}
struct CalibratedDepthTarget {
    IDirect3DSurface9* source=nullptr;
    std::array<IDirect3DSurface9*,2> eye{};
    D3DSURFACE_DESC desc{};
    EyeDepthCoverage ready{},stencil{};
    std::uint64_t touched=0;
    void Reset()noexcept{
        for(auto& p:eye)ReleaseTarget(p);
        ReleaseTarget(source);ready={};stencil={};desc={};touched=0;
    }
};
inline bool EyeTargetLayout(const D3DSURFACE_DESC& x)noexcept{
    return x.Pool==D3DPOOL_DEFAULT&&x.Width&&x.Height&&
        x.Width<=2048u&&x.Height<=2048u;
}
inline bool EyeTargetSameExtent(const D3DSURFACE_DESC& a,const D3DSURFACE_DESC& b)noexcept{
    return a.Width==b.Width&&a.Height==b.Height&&
        a.MultiSampleType==b.MultiSampleType&&a.MultiSampleQuality==b.MultiSampleQuality;
}
// A previous-frame target is eligible for replacement only because
// NextFrame revoked ALL its color/depth readiness and world ownership.
// Current-frame targets can still be sampled or restored: never evict.
template<class Target,std::size_t N>
Target* ReusableEyeTarget(std::array<Target,N>& targets,std::uint64_t frame)noexcept{
    Target* oldest=nullptr;
    for(auto& item:targets){
        if(!item.source)return &item;
        if(item.touched!=frame&&(!oldest||item.touched<oldest->touched))
            oldest=&item;
    }
    return oldest;
}
class CalibratedTargetPool {
public:
    ~CalibratedTargetPool(){Reset();}
    CalibratedTargetPool()=default;
    CalibratedTargetPool(const CalibratedTargetPool&)=delete;
    void Reset()noexcept{
        for(auto& t:colors_)t.Reset();
        for(auto& t:depths_)t.Reset();
        frame_=1u;
    }
    void NextFrame()noexcept{
        if(++frame_==0u){Reset();return;}
        for(auto& t:colors_){t.ready=false;t.world=false;}
        for(auto& t:depths_){t.ready={};t.stencil={};}
    }
    CalibratedColorTarget* Color(IDirect3DDevice9* d,IDirect3DSurface9* source,
                                 bool create)noexcept{
        if(!source)return nullptr;
        for(auto& t:colors_)if(t.source==source){t.touched=frame_;return &t;}
        if(!create||!d)return nullptr;
        auto* free=ReusableEyeTarget(colors_,frame_);
        if(!free)return nullptr;
        // Old contents are not ready in this frame. Release their COM
        // resources before allocating the replacement; preserve other slots.
        free->Reset();
        auto& t=*free;
        if(FAILED(source->GetDesc(&t.desc))||!EyeTargetLayout(t.desc)||
            !(t.desc.Usage&D3DUSAGE_RENDERTARGET))return nullptr;
        // Texture-backed render targets get actual independent textures,
        // not standalone surfaces that cannot feed later shader samples.
        const HRESULT container=source->GetContainer(IID_IDirect3DTexture9,
            reinterpret_cast<void**>(&t.texture));
        if(SUCCEEDED(container)&&t.texture){
            IDirect3DSurface9* level=nullptr;
            const bool exact=t.texture->GetLevelCount()==1u&&
                t.desc.MultiSampleType==D3DMULTISAMPLE_NONE&&
                SUCCEEDED(t.texture->GetSurfaceLevel(0,&level))&&level==source;
            ReleaseTarget(level);
            if(!exact){t.Reset();return nullptr;}
        }else{
            ReleaseTarget(t.texture);
            // Reject cube/volume/unknown containers; only a standalone
            // surface with an actual device container is supported.
            IDirect3DDevice9* owner=nullptr;
            const bool standalone=SUCCEEDED(source->GetContainer(IID_IDirect3DDevice9,
                reinterpret_cast<void**>(&owner)))&&owner==d;
            ReleaseTarget(owner);
            if(!standalone){t.Reset();return nullptr;}
        }
        for(unsigned i=0;i<2;++i){
            HRESULT hr=E_FAIL;
            if(t.texture){
                hr=d->CreateTexture(t.desc.Width,t.desc.Height,1,D3DUSAGE_RENDERTARGET,
                    t.desc.Format,D3DPOOL_DEFAULT,&t.eye_texture[i],nullptr);
                if(SUCCEEDED(hr)&&t.eye_texture[i])
                    hr=t.eye_texture[i]->GetSurfaceLevel(0,&t.eye[i]);
            }else hr=d->CreateRenderTarget(t.desc.Width,t.desc.Height,t.desc.Format,
                t.desc.MultiSampleType,t.desc.MultiSampleQuality,FALSE,&t.eye[i],nullptr);
            if(FAILED(hr)||!t.eye[i]){t.Reset();return nullptr;}
        }
        t.source=source;source->AddRef();t.touched=frame_;return &t;
    }
    CalibratedDepthTarget* Depth(IDirect3DDevice9* d,IDirect3DSurface9* source,
                                 bool create)noexcept{
        if(!source)return nullptr;
        for(auto& t:depths_)if(t.source==source){t.touched=frame_;return &t;}
        if(!create||!d)return nullptr;
        auto* free=ReusableEyeTarget(depths_,frame_);
        if(!free)return nullptr;
        free->Reset();
        auto& t=*free;
        if(FAILED(source->GetDesc(&t.desc))||!EyeTargetLayout(t.desc)||
            !(t.desc.Usage&D3DUSAGE_DEPTHSTENCIL))return nullptr;
        for(auto& e:t.eye)
            if(FAILED(d->CreateDepthStencilSurface(t.desc.Width,t.desc.Height,
                t.desc.Format,t.desc.MultiSampleType,t.desc.MultiSampleQuality,
                FALSE,&e,nullptr))||!e){t.Reset();return nullptr;}
        t.source=source;source->AddRef();t.touched=frame_;return &t;
    }
    CalibratedColorTarget* Texture(IDirect3DBaseTexture9* source)noexcept{
        if(!source)return nullptr;
        for(auto& t:colors_)if(t.texture==source){t.touched=frame_;return &t;}
        return nullptr;
    }
private:
    // Hard bounded resource allocation; only inactive previous-frame
    // slots can be reclaimed. No LRU eviction of live dependencies.
    std::uint64_t frame_=1u;
    std::array<CalibratedColorTarget,6> colors_{};
    std::array<CalibratedDepthTarget,6> depths_{};
};
// One physical source binding set. Snapshot first; never alter any state
// until all targets, depth and sampled eye textures have passed preflight.
class CalibratedBindings {
public:
    ~CalibratedBindings(){for(auto& p:original_)ReleaseTarget(p);
        ReleaseTarget(original_depth_);for(auto& p:textures_)ReleaseTarget(p.source);}
    CalibratedBindings()=default;
    CalibratedBindings(const CalibratedBindings&)=delete;
    bool Capture(IDirect3DDevice9* d,unsigned slots,CalibratedTargetPool& pool,
        IDirect3DSurface9* back,const std::array<IDirect3DSurface9*,2>& main,
        bool& main_ready,bool& main_world,bool create)noexcept{
        if(!d||!back||!main[0]||!main[1]||!slots||slots>4)return false;
        d_=d;slots_=slots;
        if(FAILED(d->GetViewport(&viewport_))||FAILED(d->GetScissorRect(&scissor_)))return false;
        for(unsigned slot=0;slot<slots_;++slot){
            const HRESULT hr=d->GetRenderTarget(slot,&original_[slot]);
            if(FAILED(hr)&&hr!=D3DERR_NOTFOUND)return false;
            auto* source=original_[slot];
            if(!source){if(!slot)return false;continue;}
            for(unsigned prior=0;prior<slot;++prior)if(original_[prior]==source)return false;
            D3DSURFACE_DESC desc{};
            if(FAILED(source->GetDesc(&desc))||!EyeTargetLayout(desc))return false;
            if(!slot)extent_=desc;
            else if(!EyeTargetSameExtent(extent_,desc))return false;
            if(source==back){
                if(slot)return false;
                color_[slot]=main;ready_[slot]=&main_ready;world_[slot]=&main_world;
            }else{
                auto* t=pool.Color(d,source,create);
                if(!t)return false;
                color_[slot]=t->eye;ready_[slot]=&t->ready;world_[slot]=&t->world;
            }
        }
        const HRESULT dh=d->GetDepthStencilSurface(&original_depth_);
        if(FAILED(dh)&&dh!=D3DERR_NOTFOUND)return false;
        if(original_depth_){
            depth_=pool.Depth(d,original_depth_,create);
            if(!depth_||!EyeDepthCompatible(extent_,depth_->desc))return false;
        }
        return viewport_.Width&&viewport_.Height&&
            std::uint64_t(viewport_.X)+viewport_.Width<=extent_.Width&&
            std::uint64_t(viewport_.Y)+viewport_.Height<=extent_.Height;
    }
    bool ReadyForDraw(bool complete_copy=false)noexcept{
        for(unsigned i=0;i<slots_;++i)
            if(ready_[i]&&!*ready_[i]&&!(complete_copy&&i==0u))return false;
        DWORD z=0,stencil=0;
        if(FAILED(d_->GetRenderState(D3DRS_ZENABLE,&z))||
           FAILED(d_->GetRenderState(D3DRS_STENCILENABLE,&stencil)))return false;
        return (!z||(depth_&&depth_->ready.Covers(viewport_)))&&
            (!stencil||(depth_&&depth_->stencil.Covers(viewport_)));
    }
    bool FullViewport()const noexcept{
        return viewport_.X==0&&viewport_.Y==0&&viewport_.Width==extent_.Width&&
            viewport_.Height==extent_.Height;
    }
    bool FullClearViewport()const noexcept{
        DWORD enabled=0;
        return FullViewport()&&SUCCEEDED(d_->GetRenderState(D3DRS_SCISSORTESTENABLE,&enabled))&&
            EyeFullClearScissor(enabled,scissor_,extent_.Width,extent_.Height);
    }
    bool AdmitClear(DWORD flags,bool full)const noexcept{
        if(flags&D3DCLEAR_TARGET)
            for(auto* ready:ready_)if(ready&&!*ready&&!full)return false;
        if(flags&(D3DCLEAR_ZBUFFER|D3DCLEAR_STENCIL)){
            if(!depth_)return false;
            if(!full&&((flags&D3DCLEAR_ZBUFFER&&!depth_->ready.Covers(viewport_))||
                        (flags&D3DCLEAR_STENCIL&&!depth_->stencil.Covers(viewport_))))return false;
        }
        return true;
    }
    void RecordClear(DWORD flags,bool full)noexcept{
        if(!full)return;
        if(flags&D3DCLEAR_TARGET)for(unsigned i=0;i<slots_;++i){
            if(ready_[i])*ready_[i]=true;
            if(world_[i])*world_[i]=false;
        }
        if(depth_){
            if(flags&D3DCLEAR_ZBUFFER)depth_->ready.Record(extent_.Width,extent_.Height);
            if(flags&D3DCLEAR_STENCIL)depth_->stencil.Record(extent_.Width,extent_.Height);
        }
    }
    bool CaptureTextures(CalibratedTargetPool& pool,bool vertex_textures)noexcept{
        const unsigned count=vertex_textures?20u:16u;
        for(unsigned n=0;n<count;++n){
            const DWORD stage=n<16u?n:D3DVERTEXTEXTURESAMPLER0+n-16u;
            IDirect3DBaseTexture9* src=nullptr;
            if(FAILED(d_->GetTexture(stage,&src))){ReleaseTarget(src);return false;}
            if(!src)continue;
            auto* mapped=pool.Texture(src);
            if(mapped){
                bool feedback=false;
                for(auto* p:original_)feedback|=p==mapped->source;
                if(feedback||!mapped->ready||!mapped->eye_texture[0]||!mapped->eye_texture[1]){
                    ReleaseTarget(src);return false;
                }
                textures_[n]={stage,src,mapped};
            }else{
                // Ordinary static textures retain the exact game object.
                // Unknown render-to-texture output may NOT be read mono.
                bool supported=true;
                if(src->GetType()==D3DRTYPE_TEXTURE){
                    D3DSURFACE_DESC desc{};
                    auto* texture=static_cast<IDirect3DTexture9*>(src);
                    supported=SUCCEEDED(texture->GetLevelDesc(0,&desc))&&
                        !(desc.Usage&(D3DUSAGE_RENDERTARGET|D3DUSAGE_DEPTHSTENCIL));
                }else if(src->GetType()==D3DRTYPE_CUBETEXTURE){
                    D3DSURFACE_DESC desc{};
                    auto* texture=static_cast<IDirect3DCubeTexture9*>(src);
                    supported=SUCCEEDED(texture->GetLevelDesc(0,&desc))&&
                        !(desc.Usage&(D3DUSAGE_RENDERTARGET|D3DUSAGE_DEPTHSTENCIL));
                }
                ReleaseTarget(src);if(!supported)return false;
            }
        }
        return true;
    }
    bool Bind(unsigned eye)noexcept{
        if(eye>1u)return false;
        bool ok=UnbindTextures();
        ok=SUCCEEDED(d_->SetDepthStencilSurface(nullptr))&&ok;
        for(unsigned i=1;i<slots_;++i)ok=SUCCEEDED(d_->SetRenderTarget(i,nullptr))&&ok;
        if(!ok)return false;
        if(FAILED(d_->SetRenderTarget(0,color_[0][eye])))return false;
        for(unsigned i=1;i<slots_;++i)
            if(color_[i][eye]&&FAILED(d_->SetRenderTarget(i,color_[i][eye])))return false;
        if(FAILED(d_->SetDepthStencilSurface(depth_?depth_->eye[eye]:nullptr))||
           FAILED(d_->SetViewport(&viewport_))||FAILED(d_->SetScissorRect(&scissor_)))return false;
        for(auto& t:textures_)if(t.source&&
            FAILED(d_->SetTexture(t.stage,t.mapped->eye_texture[eye])))return false;
        return true;
    }
    bool Restore()noexcept{
        // Attempt every restoration even if a preceding COM call failed.
        bool ok=UnbindTextures();
        ok=SUCCEEDED(d_->SetDepthStencilSurface(nullptr))&&ok;
        for(unsigned i=1;i<slots_;++i)ok=SUCCEEDED(d_->SetRenderTarget(i,nullptr))&&ok;
        ok=SUCCEEDED(d_->SetRenderTarget(0,original_[0]))&&ok;
        for(unsigned i=1;i<slots_;++i)ok=SUCCEEDED(d_->SetRenderTarget(i,original_[i]))&&ok;
        ok=SUCCEEDED(d_->SetDepthStencilSurface(original_depth_))&&ok;
        ok=SUCCEEDED(d_->SetViewport(&viewport_))&&ok;
        ok=SUCCEEDED(d_->SetScissorRect(&scissor_))&&ok;
        for(auto& t:textures_)if(t.source)ok=SUCCEEDED(d_->SetTexture(t.stage,t.source))&&ok;
        return ok;
    }
    bool HasWorldCopySource(unsigned sampler)const noexcept{
        if(sampler>=16||!textures_[sampler].mapped||!textures_[sampler].mapped->world||
           !FullViewport()||extent_.MultiSampleType!=D3DMULTISAMPLE_NONE)return false;
        for(unsigned i=1;i<slots_;++i)if(original_[i])return false;
        return true;
    }
    void RecordCompositeColor()noexcept{
        if(ready_[0])*ready_[0]=true;
        RecordWorldColor();
    }
    // Slot zero only: bound auxiliary textures do not prove final color.
    void RecordWorldColor()noexcept{if(world_[0])*world_[0]=true;}
    const D3DSURFACE_DESC& Extent()const noexcept{return extent_;}
    bool MainSource(IDirect3DSurface9* back)const noexcept{return original_[0]==back;}
private:
    bool UnbindTextures()noexcept{
        bool ok=true;
        for(auto& t:textures_)if(t.source)ok=SUCCEEDED(d_->SetTexture(t.stage,nullptr))&&ok;
        return ok;
    }
    struct TextureBinding {DWORD stage=0;IDirect3DBaseTexture9* source=nullptr;
        CalibratedColorTarget* mapped=nullptr;};
    IDirect3DDevice9* d_=nullptr;
    unsigned slots_=0;
    D3DVIEWPORT9 viewport_{};RECT scissor_{};D3DSURFACE_DESC extent_{};
    std::array<IDirect3DSurface9*,4> original_{};
    std::array<std::array<IDirect3DSurface9*,2>,4> color_{};
    std::array<bool*,4> ready_{},world_{};
    IDirect3DSurface9* original_depth_=nullptr;
    CalibratedDepthTarget* depth_=nullptr;
    std::array<TextureBinding,20> textures_{};
};
}
